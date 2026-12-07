# Toolchain (not vendored in this repo)

The build is hash-exact only with these versions, because the compiler/linker
version strings end up inside the kernel image (the UTS banner is embedded in
`.rodata`, and the code generation of clang and ld is what it is).

| component | version used | where to get it |
|---|---|---|
| `clang` / `llc` | Ubuntu clang **11.1.0-6** (`clang version 11.1.0`) | `apt install clang-11` (Ubuntu 22.04 "jammy") |
| `lld` | **11.1.0** (`ld.lld --version` = 11.1.0) | `apt install lld-11` |
| `llvm-ar`, `llvm-objcopy`, … | **11.1.0** | `apt install llvm-11` |
| aarch64 `ld`/`ar`/`objcopy` | GNU binutils **2.38** (`GNU ld (GNU Binutils for Ubuntu) 2.38`) | `apt install binutils-aarch64-linux-gnu` |
| aarch64 cross gcc | any 9/10/11 (only `aarch64-linux-gnu-*` binutils are used by the kernel build) | `apt install gcc-aarch64-linux-gnu` |
| python | 3.8+ (standard library only) | `apt install python3` |

## One-shot, Ubuntu 22.04 (x86_64) — this is what the reference build used

```sh
sudo apt update
sudo apt install -y build-essential git make bc flex bison \
    libssl-dev libelf-dev cpio gzip rsync device-tree-compiler \
    clang-11 lld-11 llvm-11 gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu
```

Ubuntu 22.04 ships exactly clang 11.1.0-6 and binutils 2.38, so this gives the
same versions as the reference build.  Run `./build.sh` afterwards; it puts
`/usr/lib/llvm-11/bin` first in `PATH` and passes `CC=clang` as a make
argument (see pitfall 1 in `REPRODUCIBILITY.md` — exporting it is not enough).

## Other distributions / manual installs

* LLVM 11.1.0 prebuilt binaries:
  <https://releases.llvm.org/11.1.0/clang+llvm-11.1.0-x86_64-linux-gnu-ubuntu-20.10.tar.xz>
  (contains clang, lld, llvm-ar/objcopy/nm/readelf; unpack it and point
  `PATH` at `<dir>/bin`).
* Older/newer LLVM releases: <https://releases.llvm.org/download.html>
* GNU binutils 2.38 source: <https://ftp.gnu.org/gnu/binutils/binutils-2.38.tar.xz>
  (`--target=aarch64-linux-gnu`, then put `aarch64-linux-gnu-*` on `PATH`).
* Arm's own cross toolchain (works, but its binutils version differs from 2.38,
  so the `Image` hash will not match):
  <https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads>
* Debian/Ubuntu package archive (pin the exact versions):
  <http://archive.ubuntu.com/ubuntu/pool/main/l/llvm-toolchain-11/>
  <http://archive.ubuntu.com/ubuntu/pool/main/b/binutils/>

## Quick check

```sh
clang --version            # clang version 11.1.0
ld.lld --version           # LLD 11.1.0
aarch64-linux-gnu-ld --version | head -1   # GNU ld (GNU Binutils for Ubuntu) 2.38
```

`build.sh` prints these at the start of every run.
