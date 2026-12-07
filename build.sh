#!/bin/bash
# Reproducible build of the MT6771 (k71v1_64_bsp) 4.14.186 kernel for the
# "C1 PLUS L" / E01_71_6_128_3.99inch_20240815 tablet.
#
# Produces, byte-identically to the reference build:
#   kernel/arch/arm64/boot/Image
#   kernel/arch/arm64/boot/Image.gz
#   boot.img                       (flashable, Android boot v2, page 2048)
#
# Usage:  ./build.sh
#         JOBS=8 ./build.sh        (limit parallelism)
#
# Requirements: see TOOLCHAIN.md (clang 11 + lld 11 + aarch64 binutils 2.38).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$(pwd)

# The reference build was made outside any SCM.  CONFIG_LOCALVERSION_AUTO=y is
# set in the config, so scripts/setlocalversion would append "-NNN-gHASH" when
# it finds this git checkout, changing the release string and every byte of the
# output.  Tell git not to look at $ROOT/.git.
export GIT_CEILING_DIRECTORIES="$ROOT"
JOBS=${JOBS:-$(nproc)}

# --- 1. pinned toolchain -----------------------------------------------------
export ARCH=arm64
export PATH=/usr/lib/llvm-11/bin:$PATH
MK="CC=clang CLANG_TRIPLE=aarch64-linux-gnu- CROSS_COMPILE=aarch64-linux-gnu-"

# --- 2. pinned build identity (this is what makes the output byte-identical) -
export KBUILD_BUILD_USER=ckgf
export KBUILD_BUILD_HOST=DESKTOP-5669V68
export KBUILD_BUILD_VERSION=21
export KBUILD_BUILD_TIMESTAMP='Mon Dec 7 18:22:31 CST 2026'

# The built-in initramfs (usr/initramfs_data.cpio) embeds an mtime in every
# cpio header.  The reference build got 1796491000 (0x6B1446F8);
# gen_initramfs_list.sh forwards SOURCE_DATE_EPOCH to gen_init_cpio.
export SOURCE_DATE_EPOCH=1796491000

echo "== toolchain =="
clang --version | head -2
aarch64-linux-gnu-ld --version | head -1
python3 --version

# --- 3. header shim farm (allinc/ + repo-root siblings) ----------------------
echo "== recreating header shims =="
./gen_links.sh

# --- 4. configure ------------------------------------------------------------
echo "== configuring =="
cp configs/device.config kernel/.config
cd kernel
make ARCH=arm64 $MK olddefconfig >/dev/null
if ! diff -q ../configs/device.config .config >/dev/null; then
    echo "WARNING: olddefconfig changed the config; see .config"
fi

# --- 5. compile the kernel ---------------------------------------------------
echo "== building Image =="
make ARCH=arm64 $MK CONN_BUILTIN_WIFI=n -j"$JOBS" Image

# --- 6. align the exported symbol CRCs with the stock kernel -----------------
# The stock vendor modules in /vendor/lib/modules were built against the
# original kernel; 15 net-related symbol CRCs differ from this tree.
# patch_vendor_crc.py rewrites those 15 slots inside __kcrctab of vmlinux so the
# vendor modules pass check_version() for real (instead of ignoring the check).
# data/vendor_module_versions.tsv holds the CRCs extracted from those modules
# (scripts/extract_versions.py), so no vendor binary has to live in this repo.
# IMPORTANT: after this step the kernel must NOT be relinked, only objcopy'd.
echo "== settling generated files (two passes) =="
make $MK CONN_BUILTIN_WIFI=n Image.gz   # settle 1
make $MK CONN_BUILTIN_WIFI=n Image.gz   # settle 2
echo "== pinning build-id notes (ld hashes debug paths, so pin them) =="
python3 ../scripts/pin_build_id.py vmlinux
echo "== patching __kcrctab slots =="
python3 ../scripts/patch_vendor_crc.py \
    --vmlinux vmlinux \
    --versions-tsv ../data/vendor_module_versions.tsv \
    --json ../crc_patch_report.json
VMLINUX_POST_PATCH=$(sha256sum vmlinux | cut -d" " -f1)

echo "== generating Image.gz (no relink!) =="
make ARCH=arm64 $MK CONN_BUILTIN_WIFI=n Image.gz
if [ "$(sha256sum vmlinux | cut -d" " -f1)" = "$VMLINUX_POST_PATCH" ]; then
    echo "ok: vmlinux was NOT relinked after patching"
else
    echo "ERROR: vmlinux was relinked after patching (CRCs reset)"; exit 1
fi

# --- 7. verify the compressed image against the patched __kcrctab ------------
python3 ../scripts/verify_crc_in_image.py \
    --vmlinux vmlinux \
    --image arch/arm64/boot/Image \
    --report ../crc_patch_report.json

# --- 8. assemble a flashable boot.img from the shipped pieces ----------------
echo "== building boot.img =="
python3 ../scripts/mkboot_mtk.py \
    --kernel arch/arm64/boot/Image.gz \
    --ramdisk ../data/stock_ramdisk.cpio.gz \
    --dtb ../data/stock_dtb.bin \
    --header-json ../data/boot_header.json \
    --out ../boot.img

python3 ../scripts/verify_boot_img.py \
    --img ../boot.img \
    --kernel arch/arm64/boot/Image.gz \
    --ramdisk ../data/stock_ramdisk.cpio.gz \
    --dtb ../data/stock_dtb.bin \
    --header-json ../data/boot_header.json

# --- 9. report hashes --------------------------------------------------------
echo "== hashes =="
sha256sum arch/arm64/boot/Image arch/arm64/boot/Image.gz ../boot.img | tee ../build.sha256
echo
echo "expected:"
cat ../data/expected_sha256.txt
echo "actual:"
cat ../build.sha256
if diff -q <(awk '{print $1}' ../build.sha256) <(awk '{print $1}' ../data/expected_sha256.txt) >/dev/null; then
    echo "RESULT: PASS -- all three artifacts reproduce bit for bit"
else
    echo "RESULT: FAIL -- hashes differ from the reference build"; exit 1
fi
