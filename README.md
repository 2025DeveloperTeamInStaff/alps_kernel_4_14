# MT6771 (k71v1_64_bsp) 4.14.186 kernel — reproducible build

Source tree, build scripts and the ~8.7 MiB of stock payloads needed to rebuild
a flashable `boot.img` for a Chinese MT6771 tablet marketed as **"C1 PLUS L"**
(`ro.build.display.id = E01_71_6_128_3.99inch_20240815`, Android 11, 400x960
panel, MT6358 PMIC, ETA696X charger, ST7701S panel, GSL1680 touch).

The build is **bit-exact reproducible**: a clean clone plus `./build.sh`
produces the same three artifacts we flash.

| artifact | sha256 |
|---|---|
| `kernel/arch/arm64/boot/Image` | `56eaff43505a2aeb553a45f086321f536ff6d18bf9d56941ea930cb21bfb665d` |
| `kernel/arch/arm64/boot/Image.gz` | `c6d1c0c20cea0cb983bdad38f836dc4d1820377083a7ee795cddb2ee6495ccbc` |
| `boot.img` | `6fa76f77a7c08c4b8c435bb5da4a832dcc1f987f1472d9d2db609d0a5e96c1be` |

## Quick start

```sh
git clone <this repo> mt6771 && cd mt6771
JOBS=$(nproc) ./build.sh        # ~6.5 min on 10 threads, ~1.9 GB disk
```

The script ends with `RESULT: PASS` and compares the three hashes against
`data/expected_sha256.txt`.  Toolchain: see [TOOLCHAIN.md](TOOLCHAIN.md) —
clang 11.1.0 + lld 11 + aarch64 binutils 2.38, all from distro packages.

## Layout

```
kernel/        Linux 4.14.186 ALPS tree, arm64 only (patches applied in-tree)
data/          everything that cannot be regenerated, 8.7 MiB total
  stock_ramdisk.cpio.gz   8603819 B  vendor ramdisk, byte-identical, untouched
  stock_dtb.bin            111814 B  DTBO container + mt6771 FDT, untouched
  boot_header.json                    boot v2 header fields (page 2048, addrs,
                                      cmdline, MTK extension fields)
  vendor_module_versions.tsv          symbol CRCs the stock /vendor modules
                                      expect (see "why" below)
  expected_sha256.txt                 the three reference hashes
configs/       device.config (production), debug.config, qemu.config
scripts/       mkboot_mtk.py        assemble boot.img from the pieces above
               verify_boot_img.py   re-assemble in memory and diff bit for bit
               patch_vendor_crc.py  align __kcrctab with the vendor modules
               verify_crc_in_image.py, pin_build_id.py
               extract_versions.py  regenerate data/vendor_module_versions.tsv
               align_ko_versions.py, verify_vendor_ko.py  (module helpers)
allinc.manifest, shims.manifest, gen_links.sh   17k header shims (see below)
build.sh, README.md, REPRODUCIBILITY.md, TOOLCHAIN.md
```

No `boot_a.bin` dump, no vendor `.ko` files, no toolchain binaries, no build
output are stored in the repo: the 32 MiB partition image is replaced by the
8.7 MiB of payloads it actually contains (`mkboot_mtk.py` reproduces it bit for
bit, verified by `verify_boot_img.py`), and the vendor modules are reduced to a
2 KiB table of the CRCs the kernel has to expose.

## Why the header shim farm (`allinc/`)

The ALPS tree is built with `-I$(srctree)/../allinc`, a flat directory with
17,002 symlinks named after every header in the tree, plus 62 siblings at the
repo root.  This is how the original (AOSP-style, multi-tree) build resolved
bare `#include "foo.h"` — the manifests + `gen_links.sh` recreate it, so no
symlinks with absolute paths are committed.

## What is patched in `kernel/` vs a stock ALPS drop

* **ST7701S panel driver** (`drivers/misc/mediatek/lcm/st7701s_400x960_dsi_vdo_ips_boe_3p99/`),
  reverse engineered from the vendor image; init table is byte-identical to the
  vendor one.
* **ETA696X charger** (`drivers/power/supply/mediatek/charger/eta696x.c`),
  reverses the vendor's I2C sequences; I2C address 0x6B is confirmed by the
  device-tree overlay (`i2c1`).
* **GSL1680 touchscreen** (`drivers/input/touchscreen/mediatek/gsl1680/`) with
  the vendor firmware/config tables and an explicit raw→panel coordinate map
  (`px = (raw_y-44)*399/438`, `py = (raw_x-13)*959/1007`, empty-slot filter).
* **exFAT** (`fs/exfat/`, Samsung 1.2.9 + virtual xattr), **MSA311**
  accelerometer, **MTK-KO-RELAX** (module vermagic/CRC warnings instead of
  `-ENOEXEC`, harmless because the CRCs are aligned for real — see below).
* **Module CRC alignment**: the stock vendor modules (`wlan_drv_gen3.ko`,
  `wmt_drv.ko`, `bt_drv.ko`, …) were built against the vendor kernel whose 15
  net symbol CRCs differ from this tree; `patch_vendor_crc.py` rewrites those
  slots in `__kcrctab`, so they load with `MODVERSIONS=y` and no warning.
  `data/vendor_module_versions.tsv` is the extracted expectation table.
* Build-system fixes needed for reproducibility (compiler selection, absolute
  `allinc` path, cpio mtime, build-id notes): `REPRODUCIBILITY.md`.

## Flashing

```sh
adb reboot bootloader            # or: adb reboot fastboot
fastboot devices
fastboot flash boot boot.img     # only boot_a is touched; vendor stays as is
fastboot reboot
```

The image is for the `boot` partition (Android boot v2, page size 2048,
kernel 0x40080000, ramdisk 0x55000000, tags 0x54000000).  Keep a copy of the
original `boot_a` dump for rollback — it is not in this repo.

## Limits

* This is a bring-up kernel built from public sources + reverse engineering of
  the vendor image; the panel timing, charger registers and touch mapping were
  verified on the device but the rest of the BSP (camera, sensors, modem) is
  not exercised.
* Only `Image`/`Image.gz`/`boot.img` are covered by the reproducibility claim.
  `make modules` and `configs/debug.config` build different objects on purpose.
* No vendor binaries are redistributed here; the module CRC table is factual
  data extracted from the device's own `/vendor/lib/modules`.

## Provenance

`kernel/` is a MediaTek ALPS 4.14.186 tree (as published in various MT6771
device source drops) with the modifications listed above.  MediaTek's ALPS
source is not open source; use it only if you have the right to.  Everything in
`scripts/`, `data/` and the docs was written for this project (MIT).
