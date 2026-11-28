#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
verify.py — 验证 PG3Fix 产物 + 在磁盘 exe 上模拟插件的特征码扫描逻辑
"""
import struct, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(r"I:/LocalGames/PGIII Scorched Earth")

# ini 里的默认配置（与 PG3Fix.ini 保持一致）
PATTERN = bytes.fromhex("E8 00 00 00 00 84 C0 00 00 6A 01 56 57 53")
MASK    = bytes.fromhex("FF 00 00 00 00 FF FF 00 00 FF FF FF FF FF FF")
PATCH_INDEX = 7
EXPECTED = 0x75
PATCH_TO = 0xEB

def check_pe(path):
    d = path.read_bytes()
    if d[:2] != b'MZ':
        return None, "not MZ"
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    if d[pe:pe+4] != b'PE\0\0':
        return None, "not PE"
    machine = struct.unpack_from('<H', d, pe+4)[0]
    magic = struct.unpack_from('<H', d, pe+4+20)[0]
    return (machine, magic), None

def scan_file(path):
    """在磁盘文件的 .text 段上模拟插件扫描（文件偏移≈RVA，此 exe 段 VA=Raw=0x1000）"""
    d = path.read_bytes()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    coff = pe + 4
    nsec = struct.unpack_from('<H', d, coff+2)[0]
    optsz = struct.unpack_from('<H', d, coff+16)[0]
    opt = coff + 20
    magic = struct.unpack_from('<H', d, opt)[0]
    dd = opt + (96 if magic == 0x10b else 112)
    secs = []
    so = opt + optsz
    for _ in range(nsec):
        vs, va, rs, rp = struct.unpack_from('<IIII', d, so+8)
        chars = struct.unpack_from('<I', d, so+36)[0]
        secs.append((va, vs, rp, rs, chars))
        so += 40
    hits = []
    for va, vs, rp, rs, chars in secs:
        if not (chars & 0x20000000):   # IMAGE_SCN_MEM_EXECUTE
            continue
        # 文件内可执行段范围
        seg = d[rp:rp+rs]
        for off in range(0, len(seg) - len(PATTERN) + 1):
            if all((seg[off+j] & MASK[j]) == (PATTERN[j] & MASK[j])
                   for j in range(len(PATTERN))):
                target = rp + off + PATCH_INDEX
                hits.append((target, d[target]))
    return hits

print("========== 1) 产物位数 ==========")
asi = ROOT / "PG3Fix_DLL" / "build" / "PG3Fix.asi"
info, err = check_pe(asi)
if err:
    print("FAIL", asi, err); sys.exit(1)
print(f"  {asi.name}: machine=0x{info[0]:04x} magic=0x{info[1]:04x} "
      f"→ {'32-bit PE ✓' if info[0] == 0x14c and info[1] == 0x10b else 'UNEXPECTED'}")

print("\n========== 2) 特征码扫描模拟（4 个 exe）==========")
all_ok = True
for name in ['PG3-1.exe', 'PG3-1.1-crack.exe', 'PG3-1-test-patched.exe', 'PG3-1-t1.exe']:
    p = GAME / name
    if not p.exists():
        print(f"  {name}: 不存在，跳过"); continue
    hits = scan_file(p)
    if not hits:
        print(f"  {name}: ✗ 未命中"); all_ok = False; continue
    for off, cur in hits:
        action = "patch" if cur == EXPECTED else ("already" if cur == PATCH_TO else "SKIP(!)")
        print(f"  {name}: 命中 1 处 @文件偏移 0x{off:X} 当前={cur:02X} → {action}")
        if action == "SKIP(!)":
            all_ok = False
print(f"\n  结论: {'全部命中且 patch 决策正确 ✓' if all_ok else '存在异常，需检查 ✗'}")

print("\n========== 3) AIGC 指纹注入检查 ==========")
files = [
    ROOT / "PG3Fix_DLL" / "dllmain.cpp",
    ROOT / "PG3Fix_DLL" / "PG3Fix_DLL.vcxproj",
    ROOT / "Tools" / "build" / "build_dll.py",
    ROOT / "Tools" / "build" / "verify.py",
    ROOT / "dist" / "common" / "PG3Fix.ini",
    GAME / "update" / "PG3Fix.asi",
    GAME / "update" / "PG3Fix.ini",
]
bad = False
for f in files:
    if not f.exists():
        continue
    d = f.read_bytes()
    zwsp = d.count(b'\xe2\x80\x8b')   # U+200B
    zwj  = d.count(b'\xe2\x80\x8d')   # U+200D
    bom  = d.startswith(b'\xef\xbb\xbf')
    yaml = d[:80].startswith(b'---\nAIGC:') or b'\nAIGC:' in d[:400]
    flag = "OK" if (zwsp == 0 and zwj == 0 and not yaml) else "!!"
    if flag == "!!": bad = True
    print(f"  {flag} {f.name:20s} size={len(d):7d} ZWSP={zwsp} ZWJ={zwj} BOM={bom} aigcYAML={yaml}")
print(f"\n  结论: {'未发现 AIGC 指纹注入 ✓' if not bad else '发现疑似注入，需清理 ✗'}")
