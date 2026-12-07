#!/usr/bin/env python3
"""Verify a built boot.img against the shipped pieces, without any stock dump.

It rebuilds the image in memory from data/boot_header.json + the payloads and
compares it byte for byte with the file under test, then prints the header
fields and checks the kernel gzip stream.

    verify_boot_img.py --img ../boot.img \
        --kernel arch/arm64/boot/Image.gz \
        --ramdisk data/stock_ramdisk.cpio.gz \
        --dtb data/stock_dtb.bin \
        --header-json data/boot_header.json
"""
import argparse
import gzip
import hashlib
import json
import os
import struct
import subprocess
import sys


def align(x, page):
    return (x + page - 1) // page * page


def build(cfg, k, r, dtb, sec=b''):
    ps = cfg['page_size']
    hdr = bytearray(ps)
    hdr[:8] = b'ANDROID!'
    struct.pack_into('<8I', hdr, 8, len(k), cfg['kernel_addr'], len(r),
                     cfg['ramdisk_addr'], len(sec), cfg['second_addr'],
                     cfg['tags_addr'], ps)
    struct.pack_into('<2I', hdr, 40, cfg['header_version'], cfg['os_version'])
    name = cfg.get('name', '').encode()
    hdr[48:64] = name + b'\0' * (16 - len(name))
    cmd = cfg['cmdline'].encode() + b'\0'
    hdr[64:576] = cmd + b'\0' * (512 - len(cmd))
    hdr[576:608] = hashlib.sha1(k + r + sec).digest() + b'\0' * 12
    extra = bytearray(1280)
    for idx, val in cfg['extra_fixed'].items():
        extra[int(idx)] = val
    struct.pack_into('<I', extra, int(cfg['extra_dtb_size_at']), len(dtb))
    hdr[608:1888] = extra
    out = bytearray(hdr)
    for blob in (k, r, sec, dtb):
        if not blob:
            continue
        out += blob
        out += b'\0' * (align(len(out), ps) - len(out))
    out += b'\0' * (cfg['partition_size'] - len(out))
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--img', required=True)
    ap.add_argument('--kernel', required=True)
    ap.add_argument('--ramdisk', required=True)
    ap.add_argument('--dtb', required=True)
    ap.add_argument('--header-json', required=True)
    args = ap.parse_args()

    cfg = json.load(open(args.header_json))
    img = open(args.img, 'rb').read()
    k = open(args.kernel, 'rb').read()
    r = open(args.ramdisk, 'rb').read()
    dtb = open(args.dtb, 'rb').read()
    exp = build(cfg, k, r, dtb)

    fails = []
    ps = cfg['page_size']
    fields = struct.unpack_from('<8I', img, 8)
    hv, osv = struct.unpack_from('<2I', img, 40)
    dtb_off = align(align(ps + len(k), ps) + len(r), ps)
    checks = [
        ('magic ANDROID!', img[:8] == b'ANDROID!'),
        ('file size == partition size',
         len(img) == cfg['partition_size']),
        ('kernel_size field', fields[0] == len(k)),
        ('kernel_addr', fields[1] == cfg['kernel_addr']),
        ('ramdisk_size field', fields[2] == len(r)),
        ('ramdisk_addr', fields[3] == cfg['ramdisk_addr']),
        ('second_size', fields[4] == 0),
        ('tags_addr', fields[6] == cfg['tags_addr']),
        ('page_size', fields[7] == ps),
        ('header_version', hv == cfg['header_version']),
        ('os_version', osv == cfg['os_version']),
        ('cmdline', img[64:576].rstrip(b'\0').decode() == cfg['cmdline']),
        ('kernel payload byte-identical', img[ps:ps + len(k)] == k),
        ('gzip magic at page offset', img[ps:ps + 2] == b'\x1f\x8b'),
        ('dtb container byte-identical', img[dtb_off:dtb_off + len(dtb)] == dtb),
        ('zero padding after dtb', not any(img[dtb_off + len(dtb):])),
        ('image reproduces bit for bit', img == exp),
    ]
    for name, ok in checks:
        print(('  OK   ' if ok else '  FAIL ') + name)
        if not ok:
            fails.append(name)

    try:
        dec = gzip.decompress(k)
        print('  OK   kernel gzip decompresses to %d bytes' % len(dec))
        for want in (b'Linux version 4.14.186', b'MTK-KO-RELAX'):
            hit = want in dec
            print(('  OK   image contains %s' if hit else '  FAIL missing %s')
                  % want.decode())
            if not hit:
                fails.append('missing ' + want.decode())
    except OSError as e:
        print('  FAIL kernel gzip: %s' % e)
        fails.append('gzip')

    print('sha256 = %s' % hashlib.sha256(img).hexdigest())
    print('RESULT: %s' % ('PASS' if not fails else 'FAIL (' + ', '.join(fails) + ')'))
    return 0 if not fails else 1


if __name__ == '__main__':
    sys.exit(main())
