#!/usr/bin/env python3
"""对比厂商 .ko 与某个内核树的 Module.symvers：vermagic / UND 符号 / __versions CRC。
用法: verify_vendor_ko.py <Module.symvers> <modules_dir> [--json out.json]"""
import sys, os, re, json, subprocess, glob

READELF = "aarch64-linux-gnu-readelf"

def parse_symvers(path):
    """返回 {symbol: (crc, module)}"""
    syms = {}
    for line in open(path, errors='replace'):
        f = line.split()
        if len(f) >= 4:
            try: crc = int(f[0], 16)
            except ValueError: continue
            syms[f[1]] = (crc, f[2])
    return syms

def modinfo(ko):
    out = subprocess.run([READELF, "-p", ".modinfo", ko], capture_output=True, text=True).stdout
    d = {}
    for line in out.splitlines():
        m = re.search(r'\]\s+(\w+)=(.*)$', line)
        if m: d[m.group(1)] = m.group(2)
    return d

def versions(ko):
    """解析 __versions 段: 每条 64 字节 = u64 crc + char[56] name"""
    out = subprocess.run([READELF, "-x", "__versions", ko], capture_output=True, text=True).stdout
    hexstr = ""
    for line in out.splitlines():
        m = re.match(r'\s+0x[0-9a-f]+((?:\s[0-9a-f]{8}){1,4})', line)
        if m: hexstr += "".join(m.group(1).split())
    raw = bytes.fromhex(hexstr)
    res = []
    for i in range(0, len(raw) - 63, 64):
        crc = int.from_bytes(raw[i:i+8], "little")
        name = raw[i+8:i+64].split(b"\0")[0].decode(errors="replace")
        if name: res.append((name, crc))
    return res

def undefs(ko):
    out = subprocess.run([READELF, "-sW", ko], capture_output=True, text=True).stdout
    names = []
    for line in out.splitlines():
        f = line.split()
        if len(f) >= 8 and f[6] == "UND":
            names.append(f[7].split('@')[0])
    return names

def main():
    symvers_path, moddir = sys.argv[1], sys.argv[2]
    js = None
    if "--json" in sys.argv:
        js = sys.argv[sys.argv.index("--json")+1]
    ksym = parse_symvers(symvers_path)
    mods = sorted(glob.glob(os.path.join(moddir, "*.ko")))
    # 模块导出符号（用于解析跨模块引用）
    mexport = {}
    for m in mods:
        for s in undefs(m):
            pass
    report = {"symvers": symvers_path, "kernel_exported": len(ksym), "modules": {}}
    print(f"内核导出符号数: {len(ksym)}")
    print(f"{'module':22} {'vermagic':52} {'ver_ent':>7} {'crcX':>5} {'undef':>6} {'unknown':>8} {'layout_crc':>12} {'layout_ok':>9}")
    for m in mods:
        name = os.path.basename(m)
        mi = modinfo(m)
        vm = mi.get("vermagic", "?")
        vs = versions(m)
        us = undefs(m)
        crcx, unk = [], []
        for n, c in vs:
            if n in ksym:
                if ksym[n][0] != c: crcx.append((n, c, ksym[n][0]))
            else:
                # 可能是别的模块导出，未知留给下面判断
                crcx_unknown = None
        # 未定义符号：内核没有就看其它模块是否导出
        other_exports = set()
        for mm in mods:
            if mm == m: continue
            out = subprocess.run([READELF, "-sW", mm], capture_output=True, text=True).stdout
            for line in out.splitlines():
                f = line.split()
                if len(f) >= 8 and f[6] != "UND" and f[4] != "LOCAL":
                    other_exports.add(f[7].split('@')[0])
        for u in us:
            if u not in ksym and u not in other_exports:
                unk.append(u)
        layout = next((c for n, c in vs if n == "module_layout"), None)
        klay = ksym.get("module_layout", (None, ""))[0]
        print(f"{name:22} {vm:52} {len(vs):>7} {len(crcx):>5} {len(us):>6} {len(unk):>8} {(hex(layout) if layout else '-'):>12} {str(layout==klay):>9}")
        report["modules"][name] = {
            "vermagic": vm, "versions": len(vs), "crc_mismatch": [{"sym": n, "vendor": hex(c), "kernel": hex(k)} for n, c, k in crcx],
            "undef": len(us), "unknown": unk, "module_layout": hex(layout) if layout else None,
            "module_layout_match": layout == klay,
        }
    if js:
        json.dump(report, open(js, "w"), indent=2, ensure_ascii=False)
        print("\nJSON →", js)

main()
