"""A small Switch module (NSO) of our own, to test the game code tools with: no game involved.

    make_test_nso.py <out> [--clang clang]      (needs clang and ld.lld)

Its functions (exported by name; tests call them through the generated library): integer, float and vector code, a
switch, a pointer table with relocations, recursion and a call through memory.
"""
import argparse
import os
import struct
import subprocess
import tempfile

import lz4.block

C = r'''
typedef unsigned long u64; typedef unsigned u32; typedef unsigned char u8;
#define NI __attribute__((noinline, visibility("default")))
NI u64 t_fib(u64 n) { return n < 2 ? n : t_fib(n - 1) + t_fib(n - 2); }
NI u64 t_switch(u64 x, u64 a) {
    switch (x) {
    case 0: return a + 1; case 1: return a * 3; case 2: return a ^ 0x55; case 3: return t_fib(a & 15);
    case 4: return a >> 3; case 5: return ~a; case 6: return a * a; case 7: return a - 77; default: return 0xdead;
    }
}
NI float t_float(float a, float b) { return __builtin_sqrtf(a * a + b * b) + __builtin_floorf(b); }
NI void t_mat(float *o, const float *a, const float *b) {
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; o[i * 4 + j] = s; }
}
NI u32 t_hash(const u8 *p, u64 n) { u32 h = 2166136261u; for (u64 i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; return h; }
static u64 f0(u64 a) { return a + 10; } static u64 f1(u64 a) { return a * 7; } static u64 f2(u64 a) { return a ^ 0xff00; }
u64 (*volatile t_table[3])(u64) = {f0, f1, f2};
NI u64 t_ptrs(u64 a) { u64 r = a; for (int i = 0; i < 3; i++) r = t_table[i](r); return r; }
u64 t_counter;
NI u64 t_atomic(u64 n) { for (u64 i = 0; i < n; i++) __atomic_add_fetch(&t_counter, i, __ATOMIC_SEQ_CST); return t_counter; }
'''
ASM = '''
.section .text.start,"ax"
b _entry
_word1: .word __mod0 - _word1 + 4
_entry: ret
.section .rodata.mod0,"a"
.balign 4
__mod0: .ascii "MOD0"
.word _DYNAMIC - __mod0, __bss_start - __mod0, __bss_end - __mod0, __eh_start - __mod0, __eh_end - __mod0, 0
.hidden _DYNAMIC, __bss_start, __bss_end, __eh_start, __eh_end
'''
LD = '''
SECTIONS {
  . = 0; .text : { *(.text.start) *(.text*) *(.plt) }
  . = ALIGN(0x1000); .rodata : { *(.rodata.mod0) *(.rodata*) }
  .hash : { *(.hash) } .dynsym : { *(.dynsym) } .dynstr : { *(.dynstr) } .rela.dyn : { *(.rela*) }
  .eh_frame_hdr : { __eh_start = .; *(.eh_frame_hdr) __eh_end = .; } .eh_frame : { KEEP(*(.eh_frame)) }
  . = ALIGN(0x1000); .data : { *(.data*) *(.got*) } .dynamic : { *(.dynamic) } __data_end = .;
  . = ALIGN(16); __bss_start = .; .bss : { *(.bss*) *(COMMON) } __bss_end = .;
}
'''


def build(out, clang='clang', build_id=b'ODYSSEY-TEST'):
    with tempfile.TemporaryDirectory() as d:
        p = lambda n: os.path.join(d, n)
        for n, t in (('t.c', C), ('s.s', ASM), ('l.ld', LD)):
            open(p(n), 'w').write(t)
        subprocess.check_call([clang, '--target=aarch64-linux-gnu', '-O2', '-fPIC', '-ffreestanding', '-fno-stack-protector', '-fno-math-errno',
                               '-funwind-tables', '-mno-outline-atomics', '-shared', '-nostdlib', '-fuse-ld=lld', '-Wl,-T,' + p('l.ld'),
                               '-Wl,--hash-style=sysv,--eh-frame-hdr,-z,notext,-Bsymbolic,--build-id=none', p('s.s'), p('t.c'), '-o', p('t.elf')])
        elf = open(p('t.elf'), 'rb').read()
    shoff, = struct.unpack_from('<Q', elf, 0x28)
    entsize, num, stridx = struct.unpack_from('<HHH', elf, 0x3A)
    secs = [struct.unpack_from('<IIQQQQIIQQ', elf, shoff + i * entsize) for i in range(num)]
    names = secs[stridx][4]
    sec = {elf[names + s[0]:elf.index(b'\0', names + s[0])].decode(): s for s in secs}
    hi = max(s[3] + s[5] for s in secs if s[2] & 2 and s[1] != 8)
    img = bytearray(hi)
    for s in secs:
        if s[2] & 2 and s[1] != 8:
            img[s[3]:s[3] + s[5]] = elf[s[4]:s[4] + s[5]]
    text, ro, data = 0, sec['.rodata'][3], sec['.data'][3]
    bss = sec['.bss'][3] + sec['.bss'][5] - hi
    segs = [(text, bytes(img[text:sec['.text'][5]])), (ro, bytes(img[ro:data])), (data, bytes(img[data:hi]))]
    comp = [lz4.block.compress(b, store_size=False) for _, b in segs]
    h = bytearray(0x100)
    h[:4] = b'NSO0'
    struct.pack_into('<I', h, 0xC, 7)
    off = 0x100
    for i, (mem, b) in enumerate(segs):
        struct.pack_into('<III', h, 0x10 + i * 0x10, off, mem, len(b))
        struct.pack_into('<I', h, 0x60 + i * 4, len(comp[i]))
        off += len(comp[i])
    struct.pack_into('<I', h, 0x3C, (bss + 0xFFF) & ~0xFFF)
    h[0x40:0x60] = build_id.ljust(32, b'\0')
    open(out, 'wb').write(bytes(h) + b''.join(comp))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--clang', default='clang')
    a = ap.parse_args()
    build(a.out, a.clang)
