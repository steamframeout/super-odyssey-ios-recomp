"""The few instructions tools/gen.py runs to read a jump table, in plain Python.

On a PC gen.py uses the Unicorn emulator, a JIT compiler, which an iPhone app can't be. gen.py only steps through the
short run of integer instructions before a `br` (compare, load from the table, add) to see where it goes. This does those,
with the same interface. Anything it doesn't know raises UcError, and gen.py then treats the jump as unresolved: every
instruction of the function becomes a possible target, slower but right.

tools/ios/test_pyshim.py compares it with the real Unicorn.
"""
import struct

UC_ARCH_ARM64 = UC_MODE_ARM = 0
M64 = (1 << 64) - 1
M32 = (1 << 32) - 1


class UcError(Exception):
    pass


def _sx(v, n):
    return v - (1 << n) if v >> (n - 1) & 1 else v


def _ror(v, r, n):
    r %= n
    return ((v >> r) | (v << (n - r))) & ((1 << n) - 1) if r else v


def bitmask(n, immr, imms, width):
    """DecodeBitMasks: (wmask, tmask), or None."""
    ln = (n << 6 | (~imms & 63)).bit_length() - 1
    if ln < 1 or (width == 32 and n):
        return None
    es = 1 << ln
    lv = es - 1
    s, r = imms & lv, immr & lv
    d = (s - r) & lv
    w = _ror((1 << (s + 1)) - 1, r, es)
    t = (1 << (d + 1)) - 1
    wm = tm = 0
    for i in range(0, width, es):
        wm |= w << i
        tm |= t << i
    return wm, tm, s == lv


class Uc:
    def __init__(self, arch, mode):
        self.maps = []  # (lo, hi, bytearray)
        self.r = [0] * 34  # x0-x30, sp, pc, cpacr
        self.n = self.z = self.c = self.v = 0

    def mem_map(self, base, size):
        self.maps.append((base, base + size, bytearray(size)))

    def mem_write(self, addr, data):
        m, o = self._at(addr, len(data))
        m[o:o + len(data)] = data

    def reg_write(self, reg, v):
        self.r[reg] = v & M64

    def reg_read(self, reg):
        return self.r[reg]

    def _at(self, a, n):
        for lo, hi, m in self.maps:
            if lo <= a and a + n <= hi:
                return m, a - lo
        raise UcError('unmapped')

    def _load(self, a, n):
        m, o = self._at(a & M64, n)
        return int.from_bytes(m[o:o + n], 'little')

    def _store(self, a, n, v):
        m, o = self._at(a & M64, n)
        m[o:o + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, 'little')

    def emu_start(self, begin, until, timeout=0, count=0):
        pc = begin
        for _ in range(count or 1):
            pc = self.step(pc)
        self.r[32] = pc

    # ---- one instruction; returns the next pc
    def _x(self, i):
        return 0 if i == 31 else self.r[i]

    def _set(self, rd, v, sf):
        if rd != 31:
            self.r[rd] = v & (M64 if sf else M32)

    def _addsub(self, a, b, carry, bits, flags):
        mask = (1 << bits) - 1
        t = a + b + carry
        res = t & mask
        if flags:
            self.n, self.z, self.c = res >> (bits - 1), int(res == 0), int(t > mask)
            self.v = ((~(a ^ b) & (a ^ res)) >> (bits - 1)) & 1
        return res

    def _cond(self, c):
        n, z, cf, v = self.n, self.z, self.c, self.v
        r = (z, cf, n, v, cf and not z, n == v, n == v and not z, True)[c >> 1]
        return bool(r) ^ bool(c & 1 and c != 15)

    def _extend(self, v, opt, shift):
        n = 8 << (opt & 3)
        v &= (1 << n) - 1
        if opt & 4:
            v = _sx(v, n)
        return (v << shift) & M64

    def step(self, pc):
        w = self._load(pc, 4)
        nxt = pc + 4
        sf = w >> 31
        bits = 64 if sf else 32
        mask = M64 if sf else M32
        rd, rn, rm = w & 31, w >> 5 & 31, w >> 16 & 31
        r = self.r

        if w == 0xD503201F:
            return nxt
        if (w & 0x1F000000) == 0x10000000:  # ADR / ADRP
            imm = _sx((w >> 5 & 0x7FFFF) << 2 | (w >> 29 & 3), 21)
            self._set(rd, (pc & ~0xFFF) + (imm << 12) if sf else pc + imm, 1)
            return nxt
        if (w & 0x1F800000) == 0x11000000:  # ADD / SUB (immediate)
            imm = (w >> 10 & 0xFFF) << (12 if w >> 22 & 1 else 0)
            sub, s = w >> 30 & 1, w >> 29 & 1
            a = r[rn] & mask
            v = self._addsub(a, ~imm & mask if sub else imm, sub, bits, s)
            if s:
                self._set(rd, v, sf)
            else:
                r[rd] = v
            return nxt
        if (w & 0x1F800000) == 0x12000000:  # logical (immediate)
            bm = bitmask(w >> 22 & 1, w >> 16 & 63, w >> 10 & 63, bits)
            if not bm or (bm[2]):
                raise UcError('undefined')
            opc, a, b = w >> 29 & 3, self._x(rn) & mask, bm[0]
            v = a & b if opc in (0, 3) else a | b if opc == 1 else a ^ b
            if opc == 3:
                self.n, self.z, self.c, self.v = v >> (bits - 1), int(v == 0), 0, 0
                self._set(rd, v, sf)
            else:
                r[rd] = v
            return nxt
        if (w & 0x1F800000) == 0x12800000:  # MOVN / MOVZ / MOVK
            opc, hw = w >> 29 & 3, (w >> 21 & 3) * 16
            if opc == 1 or hw >= bits:
                raise UcError('undefined')
            imm = (w >> 5 & 0xFFFF) << hw
            self._set(rd, ~imm if opc == 0 else imm if opc == 2 else (self._x(rd) & ~(0xFFFF << hw)) | imm, sf)
            return nxt
        if (w & 0x1F800000) == 0x13000000:  # SBFM / BFM / UBFM
            opc, immr, imms = w >> 29 & 3, w >> 16 & 63, w >> 10 & 63
            if opc == 3 or (w >> 22 & 1) != sf or (not sf and (immr | imms) & 32):
                raise UcError('undefined')
            wm, tm, _ = bitmask(sf, immr, imms, bits)
            src = self._x(rn) & mask
            dst = self._x(rd) & mask if opc == 1 else 0
            bot = (dst & ~wm) | (_ror(src, immr, bits) & wm)
            top = mask if opc == 0 and src >> imms & 1 else 0
            if opc == 1:
                top = dst
            self._set(rd, (top & ~tm) | (bot & tm), sf)
            return nxt
        if (w & 0x1F800000) == 0x13800000:  # EXTR
            ls = w >> 10 & 63
            if w >> 29 & 3 or w >> 21 & 1 or (w >> 22 & 1) != sf or (not sf and ls & 32):
                raise UcError('undefined')
            self._set(rd, ((self._x(rn) & mask) << bits | (self._x(rm) & mask)) >> ls, sf)
            return nxt
        if (w & 0x1F000000) == 0x0A000000 or (w & 0x1F200000) == 0x0B000000:  # logical, ADD / SUB (shifted register)
            sh, amt = w >> 22 & 3, w >> 10 & 63
            logical = (w & 0x1F000000) == 0x0A000000
            if (not sf and amt & 32) or (not logical and sh == 3):
                raise UcError('undefined')
            b = self._x(rm) & mask
            b = (b << amt if sh == 0 else b >> amt if sh == 1 else _sx(b, bits) >> amt if sh == 2 else _ror(b, amt, bits)) & mask
            a, opc = self._x(rn) & mask, w >> 29 & 3
            if logical:
                if w >> 21 & 1:
                    b = ~b & mask
                v = a & b if opc in (0, 3) else a | b if opc == 1 else a ^ b
                if opc == 3:
                    self.n, self.z, self.c, self.v = v >> (bits - 1), int(v == 0), 0, 0
            else:
                sub = opc >> 1
                v = self._addsub(a, ~b & mask if sub else b, sub, bits, opc & 1)
            self._set(rd, v, sf)
            return nxt
        if (w & 0x1FE00000) == 0x0B200000:  # ADD / SUB (extended register)
            amt = w >> 10 & 7
            if amt > 4:
                raise UcError('undefined')
            b = self._extend(self._x(rm), w >> 13 & 7, amt) & mask
            sub, s = w >> 30 & 1, w >> 29 & 1
            v = self._addsub(r[rn] & mask, ~b & mask if sub else b, sub, bits, s)
            if s:
                self._set(rd, v, sf)
            else:
                r[rd] = v
            return nxt
        if (w & 0x1FE0FC00) == 0x1A000000:  # ADC / SBC
            b = self._x(rm) & mask
            v = self._addsub(self._x(rn) & mask, ~b & mask if w >> 30 & 1 else b, self.c, bits, w >> 29 & 1)
            self._set(rd, v, sf)
            return nxt
        if (w & 0x3FE00000) == 0x3A400000:  # CCMN / CCMP
            if w & 0x410:
                raise UcError('undefined')
            if self._cond(w >> 12 & 15):
                b = rm if w >> 11 & 1 else self._x(rm) & mask
                sub = w >> 30 & 1
                self._addsub(self._x(rn) & mask, ~b & mask if sub else b, sub, bits, 1)
            else:
                self.n, self.z, self.c, self.v = w >> 3 & 1, w >> 2 & 1, w >> 1 & 1, w & 1
            return nxt
        if (w & 0x3FE00800) == 0x1A800000:  # CSEL / CSINC / CSINV / CSNEG
            if self._cond(w >> 12 & 15):
                v = self._x(rn)
            else:
                v = self._x(rm)
                op, o2 = w >> 30 & 1, w >> 10 & 1
                v = (~v if op else v) + (o2 if not op or o2 else 0)
            self._set(rd, v, sf)
            return nxt
        if (w & 0x7FE00000) == 0x1AC00000:  # two sources
            op = w >> 10 & 63
            a, b = self._x(rn) & mask, self._x(rm) & mask
            if op == 2:
                v = a // b if b else 0
            elif op == 3:
                a, b = _sx(a, bits), _sx(b, bits)
                v = (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1) if b else 0
            elif op in (8, 9, 10, 11):
                s = b % bits
                v = a << s if op == 8 else a >> s if op == 9 else _sx(a, bits) >> s if op == 10 else _ror(a, s, bits)
            else:
                raise UcError('unknown')
            self._set(rd, v, sf)
            return nxt
        if (w & 0x7FFFF800) == 0x5AC01000:  # CLZ / CLS
            a = self._x(rn) & mask
            if w >> 10 & 1:
                a = (a ^ (a >> 1)) & (mask >> 1)
                v = bits - a.bit_length() - 1
            else:
                v = bits - a.bit_length()
            self._set(rd, v, sf)
            return nxt
        if (w & 0x7FFFF000) == 0x5AC00000:  # RBIT / REV16 / REV32 / REV
            a, op = self._x(rn) & mask, w >> 10 & 3
            if op == 0:
                v = int(f'{a:0{bits}b}'[::-1], 2)
            else:
                k = 1 << op
                if k * 8 > bits:
                    raise UcError('undefined')
                d = a.to_bytes(bits // 8, 'little')
                v = int.from_bytes(b''.join(d[i:i + k][::-1] for i in range(0, len(d), k)), 'little')
            self._set(rd, v, sf)
            return nxt
        if (w & 0x7F000000) == 0x1B000000:  # MADD / MSUB, long and high forms
            op, o0, a = w >> 21 & 7, w >> 15 & 1, self._x(w >> 10 & 31)
            x, y = self._x(rn), self._x(rm)
            if op == 0:
                p = x * y
            elif not sf:
                raise UcError('undefined')
            elif op in (1, 5):
                x, y = x & M32, y & M32
                p = _sx(x, 32) * _sx(y, 32) if op == 1 else x * y
            elif op in (2, 6) and not o0:
                self._set(rd, (_sx(x, 64) * _sx(y, 64) if op == 2 else x * y) >> 64, 1)
                return nxt
            else:
                raise UcError('undefined')
            self._set(rd, a - p if o0 else a + p, sf)
            return nxt
        if (w & 0xFF000010) == 0x54000000:  # B.cond
            return pc + _sx(w >> 5 & 0x7FFFF, 19) * 4 if self._cond(w & 15) else nxt
        if (w & 0x7E000000) == 0x34000000:  # CBZ / CBNZ
            return pc + _sx(w >> 5 & 0x7FFFF, 19) * 4 if ((self._x(rd) & mask) == 0) ^ (w >> 24 & 1) else nxt
        if (w & 0x7E000000) == 0x36000000:  # TBZ / TBNZ
            bit = self._x(rd) >> (sf << 5 | (w >> 19 & 31)) & 1
            return pc + _sx(w >> 5 & 0x3FFF, 14) * 4 if bit == (w >> 24 & 1) else nxt
        if (w & 0xFC000000) == 0x14000000:  # B
            return pc + _sx(w & 0x3FFFFFF, 26) * 4
        if (w & 0x0A000000) == 0x08000000:
            return self._loadstore(w, pc, nxt)
        raise UcError(f'unknown instruction {w:#010x}')

    def _loadstore(self, w, pc, nxt):
        r, rt, rn = self.r, w & 31, w >> 5 & 31
        size, fp, opc = w >> 30, w >> 26 & 1, w >> 22 & 3
        if (w & 0x3B000000) == 0x18000000:  # literal
            if size == 3 and not fp:
                return nxt  # (PRFM)
            if size == 3:
                raise UcError('undefined')
            a = pc + _sx(w >> 5 & 0x7FFFF, 19) * 4
            if fp:
                self._load(a, 4 << size)
                return nxt
            v = self._load(a, 8 if size == 1 else 4)
            self._set(rt, _sx(v, 32) if size == 2 else v, 1)
            return nxt
        if (w & 0x38000000) == 0x28000000:  # pairs
            load, mode, rt2 = w >> 22 & 1, w >> 23 & 3, w >> 10 & 31
            if size == 3 or (size == 1 and not fp and (not load or mode == 0)):
                raise UcError('undefined')
            n = 4 << size if fp else 8 if size == 2 else 4
            off = _sx(w >> 15 & 127, 7) * n
            wb = mode in (1, 3)
            if wb and not fp and rn in (rt, rt2) and rn != 31 or (load and not fp and rt == rt2):
                raise UcError('unpredictable')
            a = r[rn] if mode == 1 else (r[rn] + off) & M64
            for k, t in enumerate((rt, rt2)):
                if fp:
                    self._load(a + k * n, n)
                    if not load:
                        raise UcError('vector store')
                elif not load:
                    self._store(a + k * n, n, self._x(t))
            if load and not fp:
                v = [self._load(a + k * n, n) for k in (0, 1)]
                for t, x in zip((rt, rt2), v):
                    self._set(t, _sx(x, 32) if size == 1 else x, 1)
            if wb:
                r[rn] = (r[rn] + off) & M64
            return nxt
        if (w & 0x38000000) != 0x38000000:
            raise UcError('unknown load / store')
        if fp:
            n = 16 if opc >> 1 else 1 << size
            if opc >> 1 and size:
                raise UcError('undefined')
        else:
            n = 1 << size
        wb = None
        if w >> 24 & 1:  # unsigned offset
            a = r[rn] + (w >> 10 & 0xFFF) * n
        elif w >> 21 & 1:
            opt = w >> 13 & 7
            if (w >> 10 & 3) != 2 or not opt & 2:
                raise UcError('unknown load / store')
            a = r[rn] + self._extend(self._x(w >> 16 & 31), opt, n.bit_length() - 1 if w >> 12 & 1 else 0)
        else:
            imm, mode = _sx(w >> 12 & 0x1FF, 9), w >> 10 & 3
            if mode == 2:
                raise UcError('unprivileged')
            a = r[rn] if mode == 1 else r[rn] + imm
            if mode & 1:
                if not fp and rn == rt and rn != 31:
                    raise UcError('unpredictable')
                wb = (r[rn] + imm) & M64
        a &= M64
        if fp:
            if not opc & 1:
                raise UcError('vector store')
            self._load(a, n)
        elif size == 3 and opc >= 2:
            if opc == 3 or wb is not None:
                raise UcError('undefined')
            return nxt  # (PRFM)
        elif opc == 0:
            self._store(a, n, self._x(rt))
        else:
            if size == 2 and opc == 3:
                raise UcError('undefined')
            v = self._load(a, n)
            self._set(rt, v if opc == 1 else _sx(v, 8 * n), opc != 3)
        if wb is not None:
            r[rn] = wb
        return nxt
