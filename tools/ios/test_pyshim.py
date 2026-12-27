"""tools/ios/pyshim against the real thing (a PC with pip's unicorn and lz4): random instructions, random registers."""
import importlib.util
import os
import random
import struct
import sys

import lz4.block
import unicorn as real
from unicorn import arm64_const as A

here = os.path.dirname(os.path.abspath(__file__))


def shim(name, path):
    spec = importlib.util.spec_from_file_location(name, os.path.join(here, 'pyshim', path))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


uc = shim('shim_unicorn', 'unicorn/__init__.py')
lz = shim('shim_block', 'lz4/block.py')
rnd = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 1)
CODE, DATA = 0x7000000000, 0x7300000000
REGS = [A.UC_ARM64_REG_X0 + i for i in range(29)] + [A.UC_ARM64_REG_X29, A.UC_ARM64_REG_X30, A.UC_ARM64_REG_SP, A.UC_ARM64_REG_PC]
# (instruction classes: fixed bits, random mask)
CLASSES = [(0x10000000, 0xEF0000FF), (0x11000000, 0xE07FFFFF), (0x12000000, 0xE07FFFFF), (0x12800000, 0xE07FFFFF),
           (0x13000000, 0xE07FFFFF), (0x13800000, 0x805FFFFF), (0x0A000000, 0xE0FFFFFF), (0x0B000000, 0xE0DFFFFF),
           (0x0B200000, 0xE01FFFFF), (0x1A000000, 0xE01F03FF), (0x3A400000, 0xC01FFBEF), (0x1A800000, 0xC01FF7FF),
           (0x1AC00000, 0x801F3FFF), (0x5AC01000, 0x800007FF), (0x5AC00000, 0x80000FFF), (0x1B000000, 0x80FFFFFF),
           (0x54000000, 0x0000FFEF), (0x34000000, 0x8100FFFF), (0x36000000, 0x81F8FFFF), (0x18000000, 0xC40000FF),
           (0x29000000, 0xD67F7FFF), (0x39000000, 0xC4FFFFFF), (0x38000000, 0xC4DFFFFF), (0x38200800, 0xC4DFF3FF)]
mu = real.Uc(real.UC_ARCH_ARM64, real.UC_MODE_ARM)
mu.mem_map(CODE, 0x200000)
mu.mem_map(DATA, 0x100000)
mu.reg_write(A.UC_ARM64_REG_CPACR_EL1, 0x300000)
noise = bytes(rnd.getrandbits(8) for _ in range(0x10000)) * 16
ran = agree_err = shim_only = 0
for it in range(120000):
    base, m = rnd.choice(CLASSES)
    w = base | (rnd.getrandbits(32) & m)
    pc = CODE + 0x100000 + 4 * rnd.randrange(64)
    regs = [rnd.choice((rnd.getrandbits(64), rnd.getrandbits(32), rnd.randrange(64), DATA + 0x80000 + 16 * rnd.randrange(256),
                        DATA + 0x80000)) for _ in range(31)] + [DATA + 0x80000]
    nzcv = rnd.getrandbits(4)
    s = uc.Uc(0, 0)
    code = struct.pack('<I', w)
    mu.mem_write(pc, code)
    mu.ctl_remove_cache(CODE + 0x100000, CODE + 0x100000 + 0x1000)
    mu.mem_write(DATA + 0x78000, noise[:0x10000])
    for rid, v in zip(REGS, regs):
        mu.reg_write(rid, v)
    mu.reg_write(A.UC_ARM64_REG_NZCV, nzcv << 28)
    img = bytearray(mu.mem_read(CODE + 0x100000 - 0x400, 0xC00))
    s.maps = [(CODE + 0x100000 - 0x400, CODE + 0x100000 + 0x800, img),
              (DATA + 0x78000, DATA + 0x88000, bytearray(noise[:0x10000]))]
    s.r[:32] = regs
    s.n, s.z, s.c, s.v = nzcv >> 3, nzcv >> 2 & 1, nzcv >> 1 & 1, nzcv & 1
    try:
        s.emu_start(pc, 0, count=1)
        ok = True
    except uc.UcError:
        ok = False
    try:
        mu.emu_start(pc, 0, count=1)
        rok = True
    except real.UcError as e:
        rok, why = e.errno == real.UC_ERR_FETCH_UNMAPPED, e  # (a jump out of the code here: it did run)
    if not ok:  # (the safe way out: gen.py takes the jump as unresolved)
        shim_only += rok
        agree_err += not rok
        continue
    assert rok, f'{w:#010x}: the shim ran what Unicorn refuses ({why})'
    got = s.r[:33]
    want = [mu.reg_read(r) for r in REGS]
    f = mu.reg_read(A.UC_ARM64_REG_NZCV) >> 28
    assert got == want and (s.n << 3 | s.z << 2 | s.c << 1 | s.v) == f, \
        f'{w:#010x}: ' + ', '.join(f'r{i} {g:#x} / {x:#x}' for i, (g, x) in enumerate(zip(got, want)) if g != x) + f' flags {f}'
    assert bytes(s.maps[1][2]) == bytes(mu.mem_read(DATA + 0x78000, 0x10000)), f'{w:#010x}: memory'
    ran += 1
for n in (0, 1, 20, 5000, 300000):
    d = bytes(rnd.choice(b'abcab\0\0\0') for _ in range(n)) + b'\0' * n
    assert lz._plain(lz4.block.compress(d, store_size=False), len(d)) == d
print(f'pyshim: {ran} instructions the same as Unicorn, {agree_err} refused by both, {shim_only} left to the slow path; LZ4 ok')
