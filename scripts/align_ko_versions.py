#!/usr/bin/env python3
"""Align a .ko's __versions (modversion_info) CRCs with the kernel's patched
__kcrctab table.

Why this exists
---------------
patch_vendor_crc.py rewrites the *section bytes* of __kcrctab inside vmlinux,
which is what the running kernel actually compares against (module.c uses
__start___kcrctab + index). It cannot change the ABS symbol __crc_<sym> values
in the ELF symbol table, and modpost reads those when it generates a module's
__versions table. So modules we build ourselves still carry the original
genksyms CRCs. This tool rewrites those entries in the finished .ko so the
module and the kernel agree at load time.

Usage: align_ko_versions.py <symvers-aligned> <file.ko> [...]
"""
import struct, subprocess, sys, os

def read_sections(ko):
    out = subprocess.run(["aarch64-linux-gnu-readelf", "-SW", ko],
                         capture_output=True, text=True).stdout
    secs = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 7 or not line.strip().startswith("["):
            continue
        # [ N] name type addr off size ...
        try:
            name = parts[1]; typ = parts[2]
        except IndexError:
            continue
        if typ not in ("PROGBITS", "NOBITS"):
            continue
        try:
            off = int(parts[4], 16); size = int(parts[5], 16)
        except (ValueError, IndexError):
            continue
        secs.setdefault(name, (off, size))
    return secs

def load_symvers(path):
    m = {}
    for line in open(path):
        f = line.rstrip("\n").split("\t")
        if len(f) >= 2:
            m[f[1]] = int(f[0], 16)
    return m

def align(ko, wanted):
    secs = read_sections(ko)
    if "__versions" not in secs:
        return None
    off, size = secs["__versions"]
    data = bytearray(open(ko, "rb").read())
    changed = []
    for i in range(0, size // 64):
        base = off + i * 64
        crc = struct.unpack("<Q", data[base:base + 8])[0]
        name = bytes(data[base + 8:base + 64]).split(b"\0")[0].decode("utf-8", "replace")
        if name in wanted and crc != wanted[name]:
            data[base:base + 8] = struct.pack("<Q", wanted[name])
            changed.append((name, crc, wanted[name]))
    if changed:
        open(ko, "wb").write(bytes(data))
    return changed

def main():
    symvers, kos = sys.argv[1], sys.argv[2:]
    wanted = load_symvers(symvers)
    rc = 0
    for ko in kos:
        ch = align(ko, wanted)
        if ch is None:
            print(f"{ko}: no __versions section"); rc = 1; continue
        print(f"{os.path.basename(ko)}: {len(ch)} entr{'y' if len(ch)==1 else 'ies'} aligned")
        for n, old, new in ch:
            print(f"    {n:28s} 0x{old:08x} -> 0x{new:08x}")
    return rc

if __name__ == "__main__":
    sys.exit(main())
