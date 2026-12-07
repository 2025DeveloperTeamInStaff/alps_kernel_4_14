#!/usr/bin/env python3
"""verify_crc_in_image.py -- 校验 boot.img 内内核载荷的 15 个 CRC 槽位确实是厂商值

Image 是 `objcopy -O binary -S vmlinux` 的产物，与 vmlinux 之间只差一个常量位移
（本树为 0x10000，因为 ELF 头部不进入 binary）。这里不硬编码，而是用
__kcrctab 段起始的 128 字节做锚点，在 Image 里搜出来求位移，再逐槽位比对。

用法:
  verify_crc_in_image.py --vmlinux alps_prod/vmlinux \
      --image output/boot.img --report crc_patch_report.json
  (--image 也可以直接给解压后的 Image)
"""
import argparse, gzip, json, struct, sys

KCRCTAB_HINT = b""   # 由报告里的 section 名定位，锚点长度 128 字节

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--vmlinux", required=True)
    ap.add_argument("--image", required=True, help="boot.img 或 解压后的 Image")
    ap.add_argument("--report", required=True)
    ap.add_argument("--anchor-section-offset", default="0x128fc88",
                    help="vmlinux 里 __kcrctab 段的文件偏移（默认本树的 0x128fc88）")
    a = ap.parse_args()

    rep = json.load(open(a.report))
    if not rep.get("patched"):
        raise SystemExit("report has no patched entries")

    if a.image.endswith(".img"):
        raw = open(a.image, "rb").read()
        ksize = struct.unpack("<I", raw[8:12])[0]
        img = gzip.decompress(raw[2048:2048 + ksize])
        src = "boot.img kernel payload"
    else:
        img = open(a.image, "rb").read()
        src = a.image

    vd = open(a.vmlinux, "rb").read()
    aoff = int(a.anchor_section_offset, 0)
    anchor = vd[aoff:aoff + 128]
    pos = img.find(anchor)
    if pos < 0:
        raise SystemExit("anchor (__kcrctab start) not found in image -- wrong --image?")
    delta = aoff - pos
    print("anchor: vmlinux %#x -> image %#x, delta = %#x" % (aoff, pos, delta))
    print("source: %s, %d bytes decompressed" % (src, len(img)))

    ok = bad = 0
    for p in rep["patched"]:
        io = p["file_offset"] - delta
        got = struct.unpack("<I", img[io:io + 4])[0]
        good = got == p["new"]
        ok += good
        bad += not good
        print("  %s %-24s image+%#010x = %#010x (want %#010x)" %
              ("OK " if good else "BAD", p["symbol"], io, got, p["new"]))
    print("RESULT: %s  (ok=%d bad=%d)" % ("PASS" if bad == 0 else "FAIL", ok, bad))
    return 0 if bad == 0 else 1

sys.exit(main())
