#!/usr/bin/env python3
"""Extract the expected symbol CRCs from vendor .ko files into a small TSV.

The vendor modules from /vendor/lib/modules are binaries of ~8 MB; this repo
only needs the `__versions` table of each of them (symbol name + CRC), so this
script is run once on a machine that has the modules and its output is
committed as data/vendor_module_versions.tsv.

    extract_versions.py <modules dir> > data/vendor_module_versions.tsv
"""
import glob
import os
import struct
import subprocess
import sys

READELF = os.environ.get('READELF', 'aarch64-linux-gnu-readelf')


def versions_of(path):
    out = subprocess.run([READELF, '-SW', path], capture_output=True, text=True).stdout
    off = size = None
    for line in out.splitlines():
        if ' .__versions' in line or ' __versions ' in line:
            parts = line.split()
            try:
                i = parts.index('PROGBITS')
            except ValueError:
                continue
            off, size = int(parts[i + 2], 16), int(parts[i + 3], 16)
            break
    if off is None:
        return {}
    with open(path, 'rb') as f:
        f.seek(off)
        data = f.read(size)
    res = {}
    for i in range(0, len(data) - 63, 64):
        crc = struct.unpack('<Q', data[i:i + 8])[0] & 0xFFFFFFFF
        name = data[i + 8:i + 64].split(b'\0', 1)[0].decode('ascii', 'replace')
        if name:
            res[name] = crc
    return res


def main():
    d = sys.argv[1]
    kos = sorted(glob.glob(os.path.join(d, '*.ko')))
    if not kos:
        raise SystemExit('no .ko in ' + d)
    want, conflicts = {}, {}
    for ko in kos:
        v = versions_of(ko)
        print('# %s: %d version entries' % (os.path.basename(ko), len(v)), file=sys.stderr)
        for sym, crc in v.items():
            if sym in want and want[sym] != crc:
                conflicts.setdefault(sym, set()).update({want[sym], crc})
            want.setdefault(sym, crc)
    for sym in sorted(conflicts):
        print('# WARNING conflicting expectations for %s: %s'
              % (sym, sorted(hex(x) for x in conflicts[sym])), file=sys.stderr)
    print('# symbol\tcrc  (from %d vendor .ko files: %s)'
          % (len(kos), ' '.join(os.path.basename(k) for k in kos)))
    for sym in sorted(want):
        print('%s\t0x%08x' % (sym, want[sym]))


if __name__ == '__main__':
    main()
