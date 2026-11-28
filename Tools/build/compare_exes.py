#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
对比两个 PE exe 的差异：PE 头、节表、导入表、逐字节 diff（带 RVA 映射）。
用途：PG3 多版本 exe 差异分析，找崩溃原因 / 提取通用特征码。

用法：
    python compare_exes.py <A.exe> <B.exe>
"""
import sys
import struct
from pathlib import Path


def parse_pe(path):
    d = Path(path).read_bytes()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    assert d[pe:pe + 4] == b'PE\0\0', 'not PE'
    coff = pe + 4
    machine, nsec, timestamp, psym, nsym, optsz, chars = struct.unpack_from('<HHIIIHH', d, coff)
    opt = coff + 20
    magic = struct.unpack_from('<H', d, opt)[0]
    pe32 = magic == 0x10b
    imagebase = struct.unpack_from('<I' if pe32 else '<Q', d, opt + 28)[0]
    entry = struct.unpack_from('<I', d, opt + 16)[0]
    secalign, filealign = struct.unpack_from('<II', d, opt + 32)
    sizeimg, sizeofheaders = struct.unpack_from('<II', d, opt + 56)
    checksum = struct.unpack_from('<I', d, opt + 64)[0]
    subsystem, dllchars = struct.unpack_from('<HH', d, opt + 68)
    nrva = struct.unpack_from('<I', d, opt + (92 if pe32 else 108))[0]
    ddoff = opt + (96 if pe32 else 112)

    secs = []
    so = opt + optsz
    for i in range(nsec):
        name = d[so:so + 8].rstrip(b'\0').decode('ascii', 'replace')
        vsize, vaddr, rsize, rptr = struct.unpack_from('<IIII', d, so + 8)
        schars = struct.unpack_from('<I', d, so + 36)[0]
        secs.append(dict(name=name, vsize=vsize, vaddr=vaddr, rsize=rsize,
                         rptr=rptr, chars=schars))
        so += 40

    def off2rva(off):
        for s in secs:
            if s['rptr'] <= off < s['rptr'] + s['rsize']:
                return s['vaddr'] + (off - s['rptr']), s['name']
        if off < sizeofheaders:
            return off, '<header>'
        return None, None

    def rva2off(rva):
        for s in secs:
            if s['vaddr'] <= rva < s['vaddr'] + max(s['vsize'], s['rsize']):
                return s['rptr'] + (rva - s['vaddr'])
        if rva < sizeofheaders:
            return rva
        return None

    # 导入表
    imports = []
    imp_rva, imp_sz = struct.unpack_from('<II', d, ddoff + 8)
    o = rva2off(imp_rva)
    while o is not None and o + 20 <= len(d):
        olt, ts, fc, nm, nft = struct.unpack_from('<IIIII', d, o)
        if not (olt or nm or nft or ts or fc):
            break
        no = rva2off(nm)
        if no is None:
            break
        dll = d[no:d.find(b'\0', no)].decode('ascii', 'replace')
        fo = rva2off(nft or olt)
        funcs = []
        while fo is not None and fo + 4 <= len(d):
            v = struct.unpack_from('<I', d, fo)[0]
            if v == 0:
                break
            if v & 0x80000000:
                funcs.append('ord%d' % (v & 0xffff))
            else:
                q = rva2off(v)
                if q is None:
                    funcs.append('?@%08X' % v)
                else:
                    q += 2  # IMAGE_IMPORT_BY_NAME.Hint (2 bytes), 后面才是函数名
                    funcs.append(d[q:d.find(b'\0', q)].decode('ascii', 'replace'))
            fo += 4
        imports.append((dll, funcs))
        o += 20

    return dict(path=str(path), data=d, size=len(d), machine=machine,
                timestamp=timestamp, chars=chars, magic=magic,
                imagebase=imagebase, entry=entry, secalign=secalign,
                filealign=filealign, sizeimg=sizeimg, sizeofheaders=sizeofheaders,
                checksum=checksum, subsystem=subsystem, dllchars=dllchars,
                nrva=nrva, secs=secs, imports=imports,
                off2rva=off2rva, rva2off=rva2off)


def hx(b):
    return b.hex().upper()


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    a, b = parse_pe(sys.argv[1]), parse_pe(sys.argv[2])

    print('=' * 78)
    print('A:', a['path'], a['size'], 'bytes')
    print('B:', b['path'], b['size'], 'bytes')
    print('=' * 78)

    print('\n--- PE 头字段 ---')
    fields = [('machine', lambda x: hex(x['machine'])),
              ('timestamp', lambda x: '%d (0x%X)' % (x['timestamp'], x['timestamp'])),
              ('characteristics', lambda x: hex(x['chars'])),
              ('magic', lambda x: hex(x['magic'])),
              ('imagebase', lambda x: hex(x['imagebase'])),
              ('entrypoint', lambda x: hex(x['entry'])),
              ('sectionAlign', lambda x: hex(x['secalign'])),
              ('fileAlign', lambda x: hex(x['filealign'])),
              ('sizeOfImage', lambda x: hex(x['sizeimg'])),
              ('sizeOfHeaders', lambda x: hex(x['sizeofheaders'])),
              ('checksum', lambda x: hex(x['checksum'])),
              ('subsystem', lambda x: str(x['subsystem'])),
              ('dllCharacteristics', lambda x: hex(x['dllchars'])),
              ('numberOfRvaAndSizes', lambda x: str(x['nrva']))]
    for name, f in fields:
        va, vb = f(a), f(b)
        print('  %-20s A=%-24s B=%-24s %s' % (name, va, vb, '' if va == vb else '<<< 不同'))

    print('\n--- 节表详情 ---')
    for label, x in [('A', a), ('B', b)]:
        print('  %s: %s' % (label, ' '.join(
            '%s(RVA=%X,VS=%X,raw=%X,RS=%X)' %
            (s['name'], s['vaddr'], s['vsize'], s['rptr'], s['rsize'])
            for s in x['secs'])))

    print('\n--- 节表差异 ---')
    for i in range(max(len(a['secs']), len(b['secs']))):
        sa = a['secs'][i] if i < len(a['secs']) else None
        sb = b['secs'][i] if i < len(b['secs']) else None
        for sa, sb in [(sa, sb)]:
            for key, label in [('name', 'name'), ('vaddr', 'RVA'), ('vsize', 'VS'),
                               ('rptr', 'raw'), ('rsize', 'RS'), ('chars', 'flags')]:
                va = sa[key] if sa else None
                vb = sb[key] if sb else None
                if va == vb:
                    continue
                if isinstance(va, int):
                    va, vb = hex(va), hex(vb)
                print('  #%d %-6s A=%-16s B=%-16s <<< 不同' % (i, label, va, vb))
    if all(a['secs'][i] == b['secs'][i] for i in range(min(len(a['secs']), len(b['secs'])))) \
            and len(a['secs']) == len(b['secs']):
        print('  （完全一致）')

    print('\n--- 导入表 ---')
    imps_a = {dll.lower(): set(fs) for dll, fs in a['imports']}
    imps_b = {dll.lower(): set(fs) for dll, fs in b['imports']}
    for dll in sorted(set(imps_a) | set(imps_b)):
        fa, fb = imps_a.get(dll, set()), imps_b.get(dll, set())
        if fa == fb:
            print('  %-18s 相同 (%d 个函数)' % (dll, len(fa)))
        else:
            print('  %-18s 不同！' % dll)
            print('    A only:', sorted(fa - fb))
            print('    B only:', sorted(fb - fa))

    # ---- 逐字节 diff ----
    print('\n--- 逐字节差异（按节对齐）---')
    da, db = a['data'], b['data']
    regions = []
    # 头部
    hn = min(a['sizeofheaders'], b['sizeofheaders'], len(da), len(db))
    regions.append(('header', 0, 0, hn))
    for sa, sb in zip(a['secs'], b['secs']):
        if sa['name'] != sb['name']:
            continue
        n = min(sa['rsize'], sb['rsize'])
        n = min(n, len(da) - sa['rptr'], len(db) - sb['rptr'])
        if n > 0:
            regions.append((sa['name'], sa['rptr'], sb['rptr'], n))

    clusters = []
    total = 0
    for name, oa, ob, n in regions:
        i = 0
        while i < n:
            if da[oa + i] == db[ob + i]:
                i += 1
                continue
            j = i
            while j < n and da[oa + j] != db[ob + j]:
                j += 1
            total += j - i
            clusters.append((name, oa + i, ob + i, j - i,
                             da[oa + i:oa + j], db[ob + i:ob + j]))
            i = j

    print('  差异字节总数: %d，连续差异块: %d' % (total, len(clusters)))
    for idx, (name, oa, ob, ln, ba, bb) in enumerate(clusters[:120]):
        rva_a, _ = a['off2rva'](oa)
        rva_b, _ = b['off2rva'](ob)
        ctx_a = da[max(0, oa - 8):oa]
        ctx_b = db[max(0, ob - 8):ob]
        after_a = da[oa + ln:oa + ln + 8]
        after_b = db[ob + ln:ob + ln + 8]
        print('  #%03d [%s] fileA=%06X fileB=%06X RVA=%s/%s len=%d' %
              (idx, name, oa, ob,
               hex(rva_a) if rva_a is not None else '-',
               hex(rva_b) if rva_b is not None else '-', ln))
        print('       A: ...%s |%s| %s...' % (hx(ctx_a), hx(ba), hx(after_a)))
        print('       B: ...%s |%s| %s...' % (hx(ctx_b), hx(bb), hx(after_b)))
    if len(clusters) > 120:
        print('  ... 还有 %d 块未显示' % (len(clusters) - 120))

    # 入口点附近
    print('\n--- 入口点前 32 字节 ---')
    oa = a['rva2off'](a['entry'])
    ob = b['rva2off'](b['entry'])
    if oa is not None and ob is not None:
        print('  A @%06X: %s' % (oa, hx(da[oa:oa + 32])))
        print('  B @%06X: %s' % (ob, hx(db[ob:ob + 32])))


if __name__ == '__main__':
    main()
