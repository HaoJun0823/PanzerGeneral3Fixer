#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""PG3 exe 差异深挖：overlay / IAT 重定向 / 新增代码调用者 / 保护标记。"""
import struct
import re
import sys
sys.path.insert(0, 'G:/Projects/PanzerGeneral3Fixer/Tools/build')
from compare_exes import parse_pe

A = parse_pe(r'I:/LocalGames/PGIII Scorched Earth/PG3-1.exe')
B = parse_pe(r'I:/LocalGames/PGIII Scorched Earth/PG3-1.1-crack.exe')


def dump(label, x):
    d = x['data']
    print('\n' + '=' * 70)
    print(label, x['path'])
    print('=' * 70)

    # 1. overlay
    last = x['secs'][-1]
    overlay_end = last['rptr'] + last['rsize']
    ov = d[overlay_end:]
    print('Overlay: file +%X .. +%X, %d bytes' % (overlay_end, len(d), len(ov)))
    if ov:
        print('  hex :', ov[:96].hex().upper())
        print('  ascii:', ''.join(chr(c) if 32 <= c < 127 else '.' for c in ov[:96]))

    # 2. 保护标记
    print('保护/破解标记:')
    for pat in [rb'SafeDisc', rb'safedisc', rb'BoG_', rb'secdrv', rb'clcd',
                rb'unSafeDISC', rb'cisr\.cjb\.net', rb'ASPi', rb'CloneCD',
                rb'PG3-1', rb'1\.10', rb'1\.0']:
        hits = [m.start() for m in re.finditer(pat, d)]
        if hits:
            print('  %-18s %d 处, 前几: %s' % (pat.decode(), len(hits),
                                             [hex(h) for h in hits[:8]]))

    # 3. IAT vs ILT：找被重定向的导入
    ddoff = 0x98  # PE32 import dir offset from opt start? 用解析器算
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    opt = pe + 24
    imp_rva, imp_sz = struct.unpack_from('<II', d, opt + 104)
    o = x['rva2off'](imp_rva)
    redirs = []
    while o is not None and o + 20 <= len(d):
        olt, ts, fc, nm, nft = struct.unpack_from('<IIIII', d, o)
        if not (olt or nm or nft or ts or fc):
            break
        no = x['rva2off'](nm)
        dll = d[no:d.find(b'\0', no)].decode('ascii', 'replace')
        p1, p2 = x['rva2off'](olt), x['rva2off'](nft)
        i = 0
        while p1 is not None and p2 is not None:
            v1 = struct.unpack_from('<I', d, p1 + 4 * i)[0]
            v2 = struct.unpack_from('<I', d, p2 + 4 * i)[0]
            if v1 == 0 and v2 == 0:
                break
            if v1 != v2:
                q = x['rva2off'](v1)
                name = ''
                if q is not None:
                    name = d[q + 2:d.find(b'\0', q + 2)].decode('ascii', 'replace')
                redirs.append((dll, i, name, v1, v2))
            i += 1
        o += 20
    print('IAT 与 ILT 不一致的条目（重定向/绑定）: %d' % len(redirs))
    for r in redirs[:30]:
        print('  %-14s #%d %-24s ILT=%08X IAT=%08X' %
              (r[0], r[1], r[2], r[3], r[4]))

    # 4. 谁 call 了新增函数区（RVA 5E12E，VA 45E12E）
    targets = [0x45E12E, 0x45E146, 0x45EFFD]
    print('直接 E8 call 到新增区域的指令:')
    found = 0
    for m in re.finditer(b'\xe8', d):
        off = m.start()
        if off + 5 > len(d):
            break
        rel = struct.unpack_from('<i', d, off + 1)[0]
        # 文件偏移近似 VA = 0x400000 + off (前 4 节 raw==RVA)
        va = 0x400000 + off
        dst = va + 5 + rel
        if dst in targets or any(t - 16 <= dst <= t + 16 for t in targets):
            print('  off=%06X (VA=%08X) -> %08X' % (off, va, dst))
            found += 1
    if not found:
        print('  未发现')


dump('A / PG3-1.exe (原版?)', A)
dump('B / PG3-1.1-crack.exe (破解版?)', B)

print('\n' + '=' * 70)
print('关键代码差异逐字节')
print('=' * 70)
for off in [0x4F46, 0x4FDB, 0x5096, 0x5179, 0xBCDD, 0x5E12E]:
    print('off=%06X RVA=%06X' % (off, off))
    print('  A:', A['data'][off - 8:off + 32].hex().upper())
    print('  B:', B['data'][off - 8:off + 32].hex().upper())
