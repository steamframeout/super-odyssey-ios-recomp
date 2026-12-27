"""lz4.block.decompress for the NSO segments: the app's own decoder (_odyssey, runtime/ios/builder.cpp) where there is
one, else plain Python (tests on a PC)."""
try:
    from _odyssey import lz4_decompress as _native
except ImportError:
    _native = None


def _plain(src, size):
    out, i, n = bytearray(), 0, len(src)
    while i < n:
        tok = src[i]
        i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out += src[i:i + lit]
        i += lit
        if i >= n:
            break
        off = src[i] | src[i + 1] << 8
        i += 2
        ml = tok & 15
        if ml == 15:
            while True:
                b = src[i]
                i += 1
                ml += b
                if b != 255:
                    break
        ml += 4
        p = len(out) - off
        if off == 0 or p < 0:
            raise ValueError('corrupt LZ4 block')
        if off >= ml:
            out += out[p:p + ml]
        else:
            out += (out[p:] * (ml // off + 1))[:ml]
    if len(out) != size:
        raise ValueError('corrupt LZ4 block')
    return bytes(out)


def decompress(src, uncompressed_size):
    return _native(bytes(src), uncompressed_size) if _native else _plain(bytes(src), uncompressed_size)
