#!/usr/bin/env python3
"""
patch_vendor_crc.py -- MTK-KO-CRC-ALIGN

把 vmlinux 里 __kcrctab / __kcrctab_gpl 的 CRC 槽位改写为厂商 .ko 里 __versions
期望的值，使厂商预编译模块在我们编的内核上通过 MODVERSIONS 的 CRC 校验
（而不是靠忽略检查）。

依据：
  * include/linux/export.h:46-58  未定义 CONFIG_MODULE_REL_CRCS 时
      .section "___kcrctab"+sec+"+"sym, "a"
      .long __crc_<sym>
    即 __kcrctab 里是 32 位绝对值；
  * kernel/module.c: check_version() 在 !CONFIG_MODULE_REL_CRCS 下 crcval = *crc，
    该指针来自 __start___kcrctab / fsa->crcs，正好指向这些槽位；
  * vmlinux 里 __crc_<sym> 是 ABS 符号，其值就是当前 CRC，可用来定位槽位
    （用 4 字节小端值在 __kcrctab* 段内搜索，要求唯一命中）。

用法:
  patch_vendor_crc.py --vmlinux vmlinux --modules DIR [--json out.json] [--dry-run]
  patch_vendor_crc.py --vmlinux vmlinux --versions-tsv data/vendor_module_versions.tsv ...

--modules 需要真正的 .ko（不随仓库分发，来自 /vendor/lib/modules）；
--versions-tsv 读取从这些 .ko 里抽出的「符号<TAB>CRC」表，二选一即可。
"""
import argparse, glob, json, os, struct, subprocess, sys

READELF = "aarch64-linux-gnu-readelf"

def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("cmd failed: %s\n%s%s" % (" ".join(cmd), r.stdout, r.stderr))
    return r.stdout

def sections(path):
    """返回 [(name, addr, off, size)] 只含 __kcrctab*"""
    out = run([READELF, "-SW", path])
    res = []
    for line in out.splitlines():
        if "__kcrctab" not in line:
            continue
        parts = line.split()
        try:
            i = parts.index("PROGBITS")
        except ValueError:
            continue
        name = parts[i - 1]
        addr = int(parts[i + 1], 16)
        off = int(parts[i + 2], 16)
        size = int(parts[i + 3], 16)
        res.append((name, addr, off, size))
    return res

def crc_symbols(path):
    """返回 {sym: crc} 来自 ABS 符号 __crc_<sym>"""
    out = run([READELF, "-sW", path])
    res = {}
    for line in out.splitlines():
        if "__crc_" not in line:
            continue
        parts = line.split()
        if len(parts) < 8:
            continue
        val, typ, ndx, name = parts[1], parts[3], parts[6], parts[7]
        if not name.startswith("__crc_"):
            continue
        if ndx != "ABS":
            continue
        try:
            v = int(val, 16) & 0xFFFFFFFF
        except ValueError:
            continue
        res[name[len("__crc_"):]] = v
    return res

def ko_versions(path):
    """解析 .ko 的 __versions: 64 字节/条 = u64 crc(little) + char[56] name"""
    out = run([READELF, "-SW", path])
    off = size = None
    for line in out.splitlines():
        if " .__versions" in line or " __versions " in line:
            parts = line.split()
            try:
                i = parts.index("PROGBITS")
            except ValueError:
                continue
            off = int(parts[i + 2], 16)
            size = int(parts[i + 3], 16)
            break
    if off is None:
        return {}
    with open(path, "rb") as f:
        f.seek(off)
        data = f.read(size)
    res = {}
    for i in range(0, len(data) - 63, 64):
        crc = struct.unpack("<Q", data[i:i + 8])[0] & 0xFFFFFFFF
        raw = data[i + 8:i + 64].split(b"\0", 1)[0]
        name = raw.decode("ascii", "replace")
        if name:
            res[name] = crc
    return res

def tsv_versions(path):
    """读取 symbol<TAB>0xCRC 形式的表（由 scripts/extract_versions.py 生成）"""
    res = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            sym, crc = line.split("\t")[:2]
            res[sym] = int(crc, 16) & 0xFFFFFFFF
    return res

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--vmlinux", required=True)
    ap.add_argument("--modules", default="", help="目录或 .ko 路径（逗号分隔）")
    ap.add_argument("--versions-tsv", default="", help="预设的 符号<TAB>CRC 表")
    ap.add_argument("--json", default="")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    kfiles = []
    if args.modules:
        for item in args.modules.split(","):
            if os.path.isdir(item):
                kfiles += sorted(glob.glob(os.path.join(item, "*.ko")))
            else:
                kfiles.append(item)
    if not kfiles and not args.versions_tsv:
        raise SystemExit("give either --modules or --versions-tsv")

    secs = sections(args.vmlinux)
    if not secs:
        raise SystemExit("no __kcrctab sections in " + args.vmlinux)
    cur = crc_symbols(args.vmlinux)
    if not cur:
        raise SystemExit("no __crc_* ABS symbols in " + args.vmlinux)

    # 期望值：多个 .ko 对同一符号应一致
    want = {}
    conflict = {}
    for ko in kfiles:
        for sym, crc in ko_versions(ko).items():
            if sym in want and want[sym] != crc:
                conflict.setdefault(sym, set()).update({want[sym], crc})
            want.setdefault(sym, crc)
    if args.versions_tsv:
        for sym, crc in tsv_versions(args.versions_tsv).items():
            if sym in want and want[sym] != crc:
                conflict.setdefault(sym, set()).update({want[sym], crc})
            want.setdefault(sym, crc)
    for sym in list(conflict):
        print("[warn] %s 在多个 .ko 里期望值不同: %s" % (sym, sorted(hex(v) for v in conflict[sym])))

    data = bytearray(open(args.vmlinux, "rb").read())
    plan, skipped = [], []
    for sym, wcrc in sorted(want.items()):
        ccrc = cur.get(sym)
        if ccrc is None:
            skipped.append({"symbol": sym, "reason": "not exported by this kernel"})
            continue
        if ccrc == wcrc:
            skipped.append({"symbol": sym, "reason": "already matches", "crc": wcrc})
            continue
        needle = struct.pack("<I", ccrc)
        hits = []
        for (name, addr, off, size) in secs:
            body = data[off:off + size]
            pos = body.find(needle)
            while pos != -1:
                hits.append((name, off + pos))
                pos = body.find(needle, pos + 1)
        if len(hits) != 1:
            skipped.append({"symbol": sym, "reason": "ambiguous/no slot (hits=%d)" % len(hits)})
            continue
        secname, foff = hits[0]
        plan.append({"symbol": sym, "section": secname, "file_offset": foff,
                     "old": ccrc, "new": wcrc})

    print("kernel: %s" % args.vmlinux)
    print("sections: %s" % ", ".join("%s@%#x+%#x" % (n, o, s) for (n, a, o, s) in secs))
    print("modules: %d file(s), %d expected symbols" % (len(kfiles), len(want)))
    print("to patch: %d, skipped: %d" % (len(plan), len(skipped)))
    for p in plan:
        print("  %-28s %#010x -> %#010x  @ %s+%#x" %
              (p["symbol"], p["old"], p["new"], p["section"], p["file_offset"]))
    for s in skipped:
        if s["reason"] not in ("already matches",):
            print("  [skip] %-28s %s" % (s["symbol"], s["reason"]))

    if not args.dry_run:
        for p in plan:
            struct.pack_into("<I", data, p["file_offset"], p["new"])
        with open(args.vmlinux, "wb") as f:
            f.write(data)
        print("patched %s in place" % args.vmlinux)
    else:
        print("(dry-run; nothing written)")

    if args.json:
        with open(args.json, "w") as f:
            json.dump({"vmlinux": args.vmlinux, "patched": plan, "skipped": skipped},
                      f, indent=2)
        print("json -> %s" % args.json)
    return 0

if __name__ == "__main__":
    sys.exit(main())
