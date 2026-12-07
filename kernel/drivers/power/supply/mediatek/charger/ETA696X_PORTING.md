# ETA696X charger driver for MT6771 (k71v1_64_bsp) — 4.14.186 port

Everything below was produced from two sources:

* the stock boot image `boot_a.bin` → decompressed raw arm64 `Image`
  (`/home/qkqisjl/work/orig_kernel.bin`, 27045888 bytes, 4.14.186, load addr 0x40080000),
* the public ETA6953/ETA696X register map
  (`https://github.com/mubashardev/android_kernel_xiaomi_earth_lineageos`, branch
  `lineage-24.0`, `drivers/power/supply/mediatek/charger/eta696x.h`).

Working tree: `/home/qkqisjl/kbuild/alps_chg` (copy of `alps_stock`; `alps_stock` untouched).

## 1. Files added / changed

| file | change |
|---|---|
| `drivers/power/supply/mediatek/charger/eta696x.c` | **new**, 1133 lines, `charger_class` driver |
| `drivers/power/supply/mediatek/charger/eta696x.h` | **new**, 199 lines, register map |
| `drivers/power/supply/mediatek/charger/Kconfig` | `+ config CHARGER_ETA696X` (`bool`, `default y`) before `config LOAD_SWITCH_RT9750` |
| `drivers/power/supply/mediatek/charger/Makefile` | `+ obj-$(CONFIG_CHARGER_ETA696X) += eta696x.o` (line 47) |
| `arch/arm64/boot/dts/mediatek/mt6771.dts` | `+ eta696x: eta696x { ... }` root node (the DTB really flashed is `CONFIG_BUILD_ARM64_APPENDED_DTB_IMAGE_NAMES="mediatek/mt6771"`) |
| `.config` | `+ CONFIG_CHARGER_ETA696X=y` |

`k71v1_64_bsp.dts` is a `/plugin/;` DT **overlay** with no Makefile target and no
`k71v1_64_bsp/` include directory in this tree, so it is *not* part of the built DTB —
the node had to go into `mt6771.dts`.

## 2. Build status (verified)

```
export PATH=/usr/lib/llvm-11/bin:$PATH
make ARCH=arm64 CC=clang CLANG_TRIPLE=aarch64-linux-gnu- \
     CROSS_COMPILE=aarch64-linux-gnu- \
     drivers/power/supply/mediatek/charger/ -j4
  CC      drivers/power/supply/mediatek/charger/eta696x.o
  AR      drivers/power/supply/mediatek/charger/built-in.o

make ARCH=arm64 ... mediatek/mt6771.dtb
  DTC     arch/arm64/boot/dts/mediatek/mt6771.dtb
```

Note the tree builds with `-Werror`; the first attempt failed with three
`-Werror,-Wunused-function` errors for setters that the init table replaces, they were
deleted.  All 32 undefined symbols of `eta696x.o` exist in the linked kernel.

## 3. Reverse-engineered facts (vaddr = file offset + 0xffffff8008080000)

Calibration K was taken from our own `vmlinux`/`System.map`
(`_text = ffffff8008080000`, LOAD 0x010000 → 0xffffff8008080000) and cross-checked in
the stock image: the 8-byte word at file `0x16be338` is `0xffffff8009124e0d`, and
`0x10a4e0d` is exactly the file offset of the string `"eta696x_chg_driver"`;
file `0x16be2c0` holds `K + 0x1087ec9`, `0x1087ec9` = `"eta696x"`.

| item | value | where |
|---|---|---|
| `struct file` path string | `drivers/power/supply/mediatek/charger/eta696x.c` | file `0x10e5740` |
| compatible / driver name | `mediatek,eta696x_chg_driver` / `eta696x_chg_driver` | `0x10a4e0d`, `0xf2bd68` |
| DT props read | `charger_name` (default `eta696x_chg_driver`), `alias_name` (default `eta696x`) | `0x10cee63`, `0x10cee46` |
| init log | `[eta696x_init] init start with i2c DTS` | `0xa61110` |
| `i2c_probe` | starts `0xa60c78`, board init writes `0xa60cc4..0xa60e48` | |
| register read helper | `0xa60138` | |
| register write helper | `0xa602e8` | |
| set ICHG | `REG02 mask 0x3f ← 0x37` (= 3300 mA) | `0xa613f8` |
| set VREG | `REG04 mask 0x1f<<3 ← 0x19` (= 4656 mV) | `0xa614ec` |
| set IINLIM | `REG00 mask 0x1f ← 0x20` (= 3300 mA) | `0xa6186c` |
| kick WDT | `REG01 bit6 = 1; REG05 mask 3<<4 ← 3` | `0xa61964` |
| enable/disable charging | `REG01 bit4` | `0xa6134c` |
| TA current pattern | 28 toggles of `REG00 bit7` | `0xa61a14` |

### Board init sequence (first 20 register accesses, in binary order)

| # | op | reg | val | mask / shift | meaning |
|---|---|---|---|---|---|
| 1 | R | 0x0B | – | 0xFF | device ID / PN check |
| 2 | W | 0x00 | 0x00 | 0x01 << 7 | ENHIZ = 0 (HIZ off) |
| 3 | W | 0x06 | 0x05 | 0x0F | VINDPM = 3900 + 5·100 = **4400 mV** |
| 4 | W | 0x0B | 0x01 | 0x01 << 7 | REG_RESET = 1 (soft reset) |
| 5 | W | 0x01 | 0x01 | 0x01 << 6 | WDT_RESET = 1 |
| 6 | W | 0x01 | 0x05 | 0x07 << 1 | SYS_MINV = 3.0 V + 5·0.1 V = **3.5 V** |
| 7 | W | 0x03 | 0x08 | 0x0F << 4 | IPRECHG = 60 + 8·60 = **540 mA** |
| 8 | W | 0x03 | 0x05 | 0x0F | ITERM = 60 + 5·60 = **360 mA** |
| 9 | W | 0x04 | 0x11 | 0x1F << 3 | VREG = 3856 + 17·32 = **4400 mV** |
| 10 | R | 0x01 | – | 0x01 << 5 | read OTG_CONFIG state |
| 11 | W | 0x01 | 0x00 | 0x01 << 7 | PFM enabled |
| 12 | W | 0x02 | 0x00 | 0x01 << 6 | Q1_FULLON = 0 |
| 13 | W | 0x01 | 0x01 | 0x01 << 0 | MIN_VBAT_SEL = 1 |
| 14 | W | 0x04 | 0x01 | 0x01 << 0 | VRECHG = 200 mV |
| 15 | W | 0x05 | 0x01 | 0x01 << 7 | EN_TERM = 1 |
| 16 | W | 0x05 | 0x00 | 0x03 << 4 | watchdog disabled |
| 17 | W | 0x05 | 0x00 | 0x01 << 3 | safety timer disabled |
| 18 | W | 0x0A | 0x00 | 0x03 | VINDPM/IINDPM interrupts unmasked |

(The driver reproduces writes 2–18 as a 16-entry `eta696x_init_seq[]` table.)

## 4. Confirmed vs. guessed

**Reverse-confirmed:** all register addresses, masks, shifts, the init sequence above,
`REG01 bit4` = CHG_CONFIG, `REG02 mask 0x3f · 60 mA` = ICHG, `REG04 mask 0x1f<<3 ·
32 mV + 3856 mV` = VREG, `REG00 mask 0x1f · 100 mA + 100 mA` = IINLIM,
`REG06 mask 0x0f · 100 mV + 3900 mV` = VINDPM, `REG0B bit7` = reset, driver/compatible
strings, DT property names.  The masks were found twice, independently: in the public
ETA6953 header *and* in the per-field setter wrappers at `0xa605b0..0xa60a90` of the
stock image.

**Guessed / not recoverable:**

1. **I²C slave address 0x6B.**  The stock base DTB has the `eta696x` node at `/` with no
   `reg` (all six `i2c@…` nodes in `boot_a`'s DTB have zero children) — the real
   address lives in a dtbo overlay that is not in `boot_a`.  0x6B is the ETA6953/BQ2589x
   family default.  Override with `eta696x_slave_addr=0x..` (also settable in DT `reg`).
   *If wrong: chip never detected, no charging, one log line — nothing is written.*
2. **I²C bus number.**  Unknown for the same reason.  The driver scans buses 0…15 and
   binds wherever a device answers at the configured address with a non-zero `REG0B`.
   `eta696x_i2c_bus=N` pins it.  *If wrong: no charging (same as above).*
3. **Values the vendor driver computes at runtime** (per-charger-type currents, JEITA
   steps, `get_charging_status` mapping of `REG08[4:3]`) follow the ETA6953/BQ2589x
   datasheet meaning, not the binary — the framework supplies its own limits from the
   `charger` DT node (`battery_cv = 4350000`, `ac_charger_current = 2050000`,
   `ac_charger_input_current = 3200000`, `ta_ac_charger_current = 3000000`), which are
   the same numbers the stock DT uses.
4. **`msleep(20)` after the soft reset** — my addition; the stock binary has no delay.

**Failure modes to watch for:** wrong address/bus → no charging at all (benign);
wrong IINLIM/ICHG scaling → too much current drawn from a weak charger (that is why the
driver clamps every value to the field mask and follows the stock init table);
`eta696x_force_enable=0` (default) keeps `CHG_CONFIG` untouched at probe, so the
framework alone decides when to charge.  `eta696x_skip_hw_init=1` disables the whole
register init sequence for debugging.

## 5. Module parameters

```
eta696x_slave_addr=0x6b   I2C address (default 0x6B)
eta696x_i2c_bus=-1        -1 = scan 0..15, else pin the bus
eta696x_skip_hw_init=0    1 = do not run the reverse-engineered init sequence
eta696x_force_enable=0    1 = force CHG_CONFIG=1 right after init
```

They can be given on the kernel command line as
`eta696x.eta696x_slave_addr=0x6b` etc. (built-in driver ⇒ `module_param` name is
`<param>` with the `eta696x.` prefix).

## 6. DT node (already added to `arch/arm64/boot/dts/mediatek/mt6771.dts`)

```
	eta696x: eta696x {
		compatible = "mediatek,eta696x_chg_driver";
		charger_name = "primary_chg";
		alias_name = "eta696x";
	};
```

`charger_name = "primary_chg"` is what makes the framework pick the chip up:
`mtk_switch_charging.c:808`, `mtk_dual_switch_charging.c:1013` and
`mtk_linear_charging.c:517` all do `info->chg1_dev = get_charger_by_name("primary_chg")`.
`mtk_charger_init()` is a `late_initcall` while this driver registers at
`device_initcall`, so the ordering is correct.

If the bus ever becomes known, this is the cleaner form (the driver supports it
unchanged, `i2c_driver` path):

```
&i2c6 {
	eta696x@6b {
		compatible = "mediatek,eta696x_chg_driver";
		reg = <0x6b>;
		charger_name = "primary_chg";
		alias_name = "eta696x";
		status = "okay";
	};
};
```

## 7. Runtime check

```
dmesg | grep -i eta696x          # "[eta696x_init] Success ...", "[eta696x] bound on i2c bus N"
ls /sys/class/power_supply/      # eta696x / primary_chg entry
cat /sys/devices/platform/eta696x-user/eta696x_access   # last read register
echo 0B > /sys/devices/platform/eta696x-user/eta696x_access; cat ...  # read REG0B
echo 04 11 > .../eta696x_access  # write 0x11 to REG04 (VREG)
```
