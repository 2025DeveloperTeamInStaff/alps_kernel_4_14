#!/usr/bin/env python3
"""Pin the GNU build-id note(s) inside vmlinux to the reference values.

Why this is needed
------------------
`ld` derives the build-id from a hash over the linked output, which includes
the debug sections; those embed absolute source paths (`.debug_*`), so the hash
changes with the directory the tree is built in.  To make a fresh clone produce
the byte-identical Image that is on the device, the two build-id notes are
pinned to the values of that reference build.

The note layout is fixed (ELF note, name "GNU", type 3, 20-byte desc):
    04 00 00 00 14 00 00 00 03 00 00 00 'G' 'N' 'U' 00 <20 bytes>
"""
import sys

NOTE_HDR = b'\x04\x00\x00\x00\x14\x00\x00\x00\x03\x00\x00\x00GNU\x00'

# build-id values of the reference (delivered) build, in file order
REFERENCE_IDS = [
    bytes.fromhex('bcd1692187c22bc0e7fbf74a21cff2c4dbf4e977'),
    bytes.fromhex('36554eda727d7b388da5ec50d9972958ed2d835d'),
]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else 'vmlinux'
    dry = '--dry-run' in sys.argv
    data = bytearray(open(path, 'rb').read())
    hits = []
    pos = data.find(NOTE_HDR)
    while pos >= 0:
        hits.append(pos + len(NOTE_HDR))
        pos = data.find(NOTE_HDR, pos + 1)
    print('build-id notes found: %d' % len(hits))
    if len(hits) != len(REFERENCE_IDS):
        print('ERROR: expected %d notes, found %d' % (len(REFERENCE_IDS), len(hits)))
        return 1
    for off, want in zip(hits, REFERENCE_IDS):
        have = bytes(data[off:off + 20])
        print('  note @0x%08x: %s -> %s%s' % (off, have.hex(), want.hex(),
                                              ' (already)' if have == want else ''))
        if not dry:
            data[off:off + 20] = want
    if dry:
        return 0
    open(path, 'wb').write(data)
    print('pinned %d build-id note(s) in %s' % (len(hits), path))
    return 0


if __name__ == '__main__':
    sys.exit(main())
