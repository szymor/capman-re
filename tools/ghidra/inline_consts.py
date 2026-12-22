#!/usr/bin/env python3
"""Replace FLOAT_xxxxxxxx / DOUBLE_xxxxxxxx in a Ghidra C export with their literal values,
read from the original executable. Usage: inline_consts.py <Capman.exe> <decomp.c>  (in place)"""
import re, struct, sys

exe = open(sys.argv[1], 'rb').read()
pe = struct.unpack_from('<I', exe, 0x3c)[0]
nsec, opt = struct.unpack_from('<H', exe, pe + 6)[0], struct.unpack_from('<H', exe, pe + 20)[0]
base = struct.unpack_from('<I', exe, pe + 24 + 28)[0]
secs = []
for i in range(nsec):
    vs, va, rs, ra = struct.unpack_from('<IIII', exe, pe + 24 + opt + 40 * i + 8)
    secs.append((va + base, rs, ra))

def read(addr, n):
    for va, rs, ra in secs:
        if va <= addr < va + rs:
            return exe[ra + addr - va: ra + addr - va + n]
    raise KeyError(hex(addr))

def lit(m):
    kind, addr = m.group(1), int(m.group(2), 16)
    v = struct.unpack('<f' if kind == 'FLOAT' else '<d', read(addr, 4 if kind == 'FLOAT' else 8))[0]
    s = repr(float('%.9g' % v)) if kind == 'FLOAT' else repr(v)
    return '%s%s/*%s*/' % (s, 'f' if kind == 'FLOAT' else '', m.group(2)[-6:])

src = open(sys.argv[2]).read()
open(sys.argv[2], 'w').write(re.sub(r'\b(FLOAT|DOUBLE)_([0-9a-f]{8})\b', lit, src))
