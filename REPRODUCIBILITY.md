# Reproducible build of the shipped `boot.img`

A clean clone plus `./build.sh` reproduces, byte for byte:

| artifact | sha256 |
|---|---|
| `kernel/arch/arm64/boot/Image` | `56eaff43505a2aeb553a45f086321f536ff6d18bf9d56941ea930cb21bfb665d` |
| `kernel/arch/arm64/boot/Image.gz` | `c6d1c0c20cea0cb983bdad38f836dc4d1820377083a7ee795cddb2ee6495ccbc` |
| `boot.img` | `6fa76f77a7c08c4b8c435bb5da4a832dcc1f987f1472d9d2db609d0a5e96c1be` |

Kernel banner of the reference build:

```
Linux version 4.14.186 (ckgf@DESKTOP-5669V68) (Ubuntu clang version 11.1.0-6,
GNU ld (GNU Binutils for Ubuntu) 2.38) #21 SMP PREEMPT Mon Dec 7 18:22:31 CST 2026
```

## How to verify

```sh
git clone <this repo> /tmp/mt6771 && cd /tmp/mt6771
JOBS=$(nproc) ./build.sh
```

The script prints the three hashes, diffs them against
`data/expected_sha256.txt`, and ends with `RESULT: PASS`.  ~6.5 minutes on
10 threads, ~2.5 GB of disk.

## Inputs that are not regenerable (why the repo ships 8.7 MiB of payload)

`boot.img` is a container: header + kernel + ramdisk + DTB.  Only the kernel is
built.  The other two payloads come from the device and are shipped untouched:

| file | size | sha256 |
|---|---|---|
| `data/stock_ramdisk.cpio.gz` | 8,603,819 | `abb84ed0f1a020359371de7f8863347e2d73a67f9b2353ece5396144f59b33fe` |
| `data/stock_dtb.bin` | 111,814 | `a21a561bf95c1d85…` (64-byte DTBO container + mt6771 FDT) |

`data/boot_header.json` holds the rest of the header (page size 2048, header
version 2, os_version 0x16000153, kernel/ramdisk/tags addresses, cmdline, and
the three MTK extension bytes at header offsets 1644/1645/1655).
`scripts/mkboot_mtk.py` assembles the image; `scripts/verify_boot_img.py`
rebuilds it in memory and compares bit for bit, so a wrong header field or a
touched ramdisk cannot slip through.

## Environment

* Ubuntu 22.04, x86_64 (WSL2 works), 12 cores / 8 GB RAM is enough
* clang 11.1.0, lld 11.1.0, aarch64 binutils 2.38 — see `TOOLCHAIN.md`
* `flex bison libssl-dev libelf-dev bc rsync cpio gzip python3 device-tree-compiler`

Compiler and linker versions matter: their version strings are folded into the
UTS banner in `.rodata`, and the banner is part of `Image`.

## What `build.sh` pins

| variable | value |
|---|---|
| `KBUILD_BUILD_USER` | `qkqisjl` |
| `KBUILD_BUILD_HOST` | `DESKTOP-5669V68` |
| `KBUILD_BUILD_VERSION` | `21` |
| `KBUILD_BUILD_TIMESTAMP` | `Mon Dec 7 18:22:31 CST 2026` |
| `SOURCE_DATE_EPOCH` | `1796491000` (`0x6B1446F8`) |

## The seven pitfalls (all fixed in the tree — do not "clean them up")

1. **`kbuild` ignores exported `CC` / `CROSS_COMPILE`.**  The kernel Makefile
   assigns them with `=` (not `?=`), so `export CC=clang` is silently overridden
   by `aarch64-linux-gnu-gcc`.  Symptom: `always_inline` failures in
   `<linux/keyslot-manager.h>` and a `-Werror=format=` error in
   `sound/soc/mediatek/common/mtk-btcvsd.c`.  Fix: pass them **as make
   arguments** (`build.sh` uses `$MK`).
2. **The `allinc/` header farm must be on an absolute include path.**
   `kernel/scripts/Makefile.lib` appends `-I$(abspath $(srctree)/../allinc)`.
   A relative path makes clang resolve the farm through symlinks and mis-inline
   `inline` helpers, which reappears as the same `always_inline` errors.
3. **`CONFIG_LOCALVERSION_AUTO=y` + a git checkout.**  `scripts/setlocalversion`
   walks up, finds `../.git` and appends `-NNN-gHASH` to the release string,
   changing the banner and `.rodata`.  `build.sh` exports
   `GIT_CEILING_DIRECTORIES="$ROOT"`.
4. **`make Image.gz` must not relink `vmlinux` after the CRC patch.**  The 15
   `__kcrctab` slots are patched in `vmlinux`; a relink makes genksyms
   recompute them and `verify_crc_in_image.py` then reports `ok=0 bad=15`.
   Hence the two "settle" `make Image.gz` passes first, and the abort if
   `vmlinux` changed during the final objcopy.
5. **The CRC patch has to be applied to the built `vmlinux`, not to
   `Module.symvers`.**  modpost reads the CRCs from the `__crc_*` absolute
   symbols of `vmlinux`; editing `Module.symvers` only affects external modules.
6. **The built-in initramfs embeds build-time mtimes.**  With
   `CONFIG_INITRAMFS_SOURCE=""` the kernel still builds a tiny
   `usr/initramfs_data.cpio`, and `gen_init_cpio` stamps it with `time(NULL)`
   unless told otherwise.  `kernel/scripts/gen_initramfs_list.sh` forwards
   `SOURCE_DATE_EPOCH` as `gen_init_cpio -t <epoch>`.
7. **The GNU build-id note is not stable across build directories.**  `ld`
   hashes the linked output — including `.debug_*` with absolute source paths —
   into the 20-byte build-id.  This image has **two** such notes;
   `scripts/pin_build_id.py` pins both to the reference values.  This is the only
   place where bytes are forced rather than computed.

## Notes

* `git clone --no-hardlinks` is used when verifying; a plain clone is fine too
  (nothing reads git metadata — pitfall 3).
* Building the optional external modules (`make modules`, kheaders/tcp cc) is
  not part of the reproducibility claim; it additionally needs
  `/tools/build/cpio`.
* `configs/debug.config` (ftrace / kprobes / KALLSYMS_ALL) builds a different
  image on purpose.
* The connectivity (WLAN/BT/FM/GPS) driver sources are **not** included: the
  shipped kernel does not build them in (`CONN_BUILTIN_WIFI=n`), and the stock
  vendor modules from `/vendor/lib/modules` are used instead, which is exactly
  what the CRC alignment in pitfall 4/5 is for.
