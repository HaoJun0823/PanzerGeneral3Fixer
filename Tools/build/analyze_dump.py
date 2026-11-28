#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Read a Windows minidump without WinDbg.

Prints the exception record, the crashing thread's x86 registers, the module
list and a best-effort stack trace (EBP chain + raw stack scan).

Usage: python analyze_dump.py <dumpfile> [max_stack_scan_bytes]
"""
import os
import struct
import sys

STACK_SCAN_DEFAULT = 0x4000


def u32(d, o):
    return struct.unpack_from('<I', d, o)[0]


def u64(d, o):
    return struct.unpack_from('<Q', d, o)[0]


class Dump:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        d = self.d
        assert d[:4] == b'MDMP', 'not a minidump'
        n, rva = u32(d, 8), u32(d, 12)
        self.streams = {}
        for i in range(n):
            t, sz, off = struct.unpack_from('<III', d, rva + i * 12)
            self.streams.setdefault(t, (sz, off))
        self.modules = []
        self.ranges = []
        self.threads = []
        self._parse_modules()
        self._parse_memory()
        self._parse_threads()

    def _parse_modules(self):
        sz, off = self.streams[4]
        n = u32(self.d, off)
        for i in range(n):
            o = off + 4 + i * 108
            base, size = u64(self.d, o), u32(self.d, o + 8)
            name_rva = u32(self.d, o + 20)
            # MINIDUMP_STRING: ULONG32 byte-length, then UTF-16LE chars
            name_len = u32(self.d, name_rva)
            name = self.d[name_rva + 4:name_rva + 4 + name_len].decode(
                'utf-16-le', 'replace')
            self.modules.append((base, size, name))
        self.modules.sort()

    def _parse_memory(self):
        sz, off = self.streams[5]
        n = u32(self.d, off)
        for i in range(n):
            o = off + 4 + i * 16
            start = u64(self.d, o)
            data_size, data_rva = u32(self.d, o + 8), u32(self.d, o + 12)
            self.ranges.append((start, data_size, data_rva))
        self.ranges.sort()

    def _parse_threads(self):
        sz, off = self.streams[3]
        n = u32(self.d, off)
        for i in range(n):
            o = off + 4 + i * 48
            tid = u32(self.d, o)
            stack_start = u64(self.d, o + 24)
            stack_size, stack_rva = u32(self.d, o + 32), u32(self.d, o + 36)
            ctx_size, ctx_rva = u32(self.d, o + 40), u32(self.d, o + 44)
            self.threads.append(dict(tid=tid, stack_start=stack_start,
                                     stack_size=stack_size, stack_rva=stack_rva,
                                     ctx_size=ctx_size, ctx_rva=ctx_rva))

    def read(self, addr, size):
        for start, n, rva in self.ranges:
            if start <= addr and addr + size <= start + n:
                return self.d[rva + (addr - start):rva + (addr - start) + size]
        return None

    def read_u32(self, addr):
        b = self.read(addr, 4)
        return u32(b, 0) if b and len(b) == 4 else None

    def module_of(self, addr):
        for base, size, name in self.modules:
            if base <= addr < base + size:
                return base, size, name, addr - base
        return None

    def fmt(self, addr):
        m = self.module_of(addr)
        if m:
            return '%s+0x%X (0x%X)' % (os.path.basename(m[2]), m[3], addr)
        return '0x%X (no module)' % addr

    def exception(self):
        sz, off = self.streams[6]
        tid = u32(self.d, off)
        e = off + 8
        code, flags, rec, addr, np, _ = struct.unpack_from('<IIQQII', self.d, e)
        # e = stream+8; ExceptionInformation starts at e+32
        info = [u64(self.d, e + 32 + i * 8) for i in range(np)]
        # ThreadContext descriptor is at stream+160/+164 (i.e. e+152/+156)
        ctx_size, ctx_rva = u32(self.d, e + 152), u32(self.d, e + 156)
        return tid, code, flags, addr, info, ctx_size, ctx_rva

    def context_regs(self, ctx_rva):
        d = self.d
        # x86 CONTEXT (716 bytes): FloatSave is 0x6C here, so GP regs start
        # at 0x9C and Eip sits at 0xB8 (verified against the exception address).
        return dict(
            edi=u32(d, ctx_rva + 0x9C), esi=u32(d, ctx_rva + 0xA0),
            ebx=u32(d, ctx_rva + 0xA4), edx=u32(d, ctx_rva + 0xA8),
            ecx=u32(d, ctx_rva + 0xAC), eax=u32(d, ctx_rva + 0xB0),
            ebp=u32(d, ctx_rva + 0xB4), eip=u32(d, ctx_rva + 0xB8),
            cs=u32(d, ctx_rva + 0xBC), eflags=u32(d, ctx_rva + 0xC0),
            esp=u32(d, ctx_rva + 0xC4), ss=u32(d, ctx_rva + 0xC8),
            ctx_size=u32(d, ctx_rva),
        )


def main():
    path = sys.argv[1]
    scan = int(sys.argv[2], 0) if len(sys.argv) > 2 else STACK_SCAN_DEFAULT
    d = Dump(path)
    tid, code, flags, addr, info, exc_ctx_size, exc_ctx_rva = d.exception()
    print('=== EXCEPTION ===')
    print('  thread id : %d' % tid)
    print('  code      : 0x%08X' % code)
    print('  address   : %s' % d.fmt(addr))
    print('  flags     : 0x%X' % flags)
    print('  params    : %s' % ' '.join('0x%X' % x for x in info))

    th = next((t for t in d.threads if t['tid'] == tid), None)
    print('\n=== THREAD %d ===' % tid)
    print('  exception context: size=%d rva=0x%X' % (exc_ctx_size, exc_ctx_rva))
    if th:
        print('  thread list stack: 0x%X..0x%X (0x%X bytes)' %
              (th['stack_start'], th['stack_start'] + th['stack_size'], th['stack_size']))
    r = d.context_regs(exc_ctx_rva)
    print('=== CRASHING THREAD REGISTERS ===')
    for k in ('eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp', 'esp', 'eip', 'cs', 'eflags', 'ss'):
        print('  %-7s = 0x%08X   %s' % (k, r[k], d.fmt(r[k]) if k in ('eip', 'ebp', 'esp') else ''))

    print('\n=== EBP CHAIN (up to 40 frames) ===')
    ebp = r['ebp']
    seen = set()
    for i in range(40):
        if not ebp or ebp in seen:
            break
        seen.add(ebp)
        ret = d.read_u32(ebp + 4)
        prev = d.read_u32(ebp)
        if ret is None:
            print('  [%02d] ebp=0x%08X  <stack not captured>' % (i, ebp))
            break
        print('  [%02d] ebp=0x%08X  ret=%s' % (i, ebp, d.fmt(ret)))
        if not prev or prev <= ebp:
            break
        ebp = prev

    print('\n=== RAW STACK SCAN (esp .. esp+0x%X, module-backed values only) ===' % scan)
    hits = []
    for off in range(0, scan, 4):
        v = d.read_u32(r['esp'] + off)
        if v is None:
            break
        m = d.module_of(v)
        if m:
            hits.append((off, v, m))
    for off, v, m in hits[:160]:
        print('  esp+0x%05X : 0x%08X  %s+0x%X' % (off, v, os.path.basename(m[2]), v - m[0]))
    if not hits:
        print('  (none)')

    print('\n=== LOADED MODULES (%d) ===' % len(d.modules))
    for base, size, name in d.modules:
        tag = ''
        if 'PG3' in name or 'd3d' in name.lower() or 'ddraw' in name.lower():
            tag = '  <=='
        print('  %08X  %8d  %s%s' % (base, size, os.path.basename(name), tag))


if __name__ == '__main__':
    main()
