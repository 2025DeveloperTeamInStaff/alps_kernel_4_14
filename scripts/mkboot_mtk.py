#!/usr/bin/env python3
"""Assemble the MTK Android bootimg v2 from the pieces shipped in this repo.

Instead of carrying the original 32 MiB `boot_a.bin` around (or any other
binary partition dump), the header is described by `data/boot_header.json`:
page size, addresses, cmdline and the handful of MTK extension fields.  The
two binary payloads that cannot be regenerated are kept next to it:

    data/stock_ramdisk.cpio.gz   8603819 bytes  (the vendor ramdisk, untouched)
    data/stock_dtb.bin           111814 bytes   (64-byte DTBO container + FDT)

Usage:
    mkboot_mtk.py --kernel arch/arm64/boot/Image.gz \
                  --ramdisk data/stock_ramdisk.cpio.gz \
                  --dtb data/stock_dtb.bin \
                  --header-json data/boot_header.json \
                  --out ../boot.img
"""
import argparse
import hashlib
import json
import struct


def align(x, page):
    return (x + page - 1) // page * page


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kernel', required=True)
    ap.add_argument('--ramdisk', required=True)
    ap.add_argument('--dtb', required=True)
    ap.add_argument('--header-json', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--second', default=None)
    args = ap.parse_args()

    cfg = json.load(open(args.header_json))
    ps = cfg['page_size']
    k = open(args.kernel, 'rb').read()
    r = open(args.ramdisk, 'rb').read()
    dtb = open(args.dtb, 'rb').read()
    sec = open(args.second, 'rb').read() if args.second else b''

    if dtb[:4] != b'\xd7\xb7\xab\x1e':
        raise SystemExit('--dtb is not a DTBO container (magic 0xd7b7ab1e)')
    if struct.unpack_from('>I', dtb, 4)[0] != len(dtb):
        raise SystemExit('DTBO container total_size != file size')

    hdr = bytearray(ps)
    hdr[:8] = b'ANDROID!'
    struct.pack_into('<8I', hdr, 8,
                     len(k), cfg['kernel_addr'],
                     len(r), cfg['ramdisk_addr'],
                     len(sec), cfg['second_addr'],
                     cfg['tags_addr'], ps)
    struct.pack_into('<2I', hdr, 40, cfg['header_version'], cfg['os_version'])
    name = cfg.get('name', '').encode()
    hdr[48:64] = name + b'\0' * (16 - len(name))
    cmd = cfg['cmdline'].encode() + b'\0'
    if len(cmd) > 512:
        raise SystemExit('cmdline too long')
    hdr[64:576] = cmd + b'\0' * (512 - len(cmd))
    # BOOT_ID is 32 bytes: SHA1(20) + 12 zero bytes (padding it is essential,
    # writing 20 bytes into the slice would shrink the header and shift the image)
    hdr[576:608] = hashlib.sha1(k + r + sec).digest() + b'\0' * 12

    extra = bytearray(1280)           # header bytes 608..1888
    for idx, val in cfg['extra_fixed'].items():
        extra[int(idx)] = val
    off = int(cfg['extra_dtb_size_at'])
    struct.pack_into('<I', extra, off, len(dtb))
    hdr[608:1888] = extra

    out = bytearray(hdr)
    for blob in (k, r, sec, dtb):
        if not blob:
            continue
        out += blob
        out += b'\0' * (align(len(out), ps) - len(out))
    if len(out) > cfg['partition_size']:
        raise SystemExit('image %d exceeds partition size %d'
                         % (len(out), cfg['partition_size']))
    out += b'\0' * (cfg['partition_size'] - len(out))

    with open(args.out, 'wb') as f:
        f.write(out)
    print('wrote %s size=%d kernel=%d ramdisk=%d dtb=%d page=%d id=%s'
          % (args.out, len(out), len(k), len(r), len(dtb), ps,
             hashlib.sha1(k + r + sec).hexdigest()))


if __name__ == '__main__':
    main()
