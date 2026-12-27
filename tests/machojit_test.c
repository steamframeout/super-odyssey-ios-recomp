// runtime/ios/machojit.c on a PC: the library made from our own test module (tools/ios/make_test_nso.py) is loaded into
// JIT pages under qemu-aarch64, and its recompiled functions run on a guest window like the game's.
// Built and run by tools/ios/test_builder.sh.
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../runtime/gamelib.h"
#include "../runtime/ios/machojit.h"

volatile int g_fnprof;
void fnprof_hit(uint64_t a, uint64_t lr, uint64_t x0) { (void)a, (void)lr, (void)x0; }
static const GameLibTables *g_t;
void rt_dispatch(Cpu *c) {
    const GameLibModule *m = &g_t->modules[0];
    for (uint64_t i = 0; i < *m->count; i++) if (m->addrs[i] == c->pc) { m->fns[i](c); return; }
    fprintf(stderr, "no function at %llx\n", (unsigned long long)c->pc);
    exit(1);
}

static bool two_views;
static void *reserve(size_t n) {
    char *p = mmap(NULL, n + 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : (void *)(((uintptr_t)p + 0x3fff) & ~0x3fffull);
}
static void *code_begin(void *code, size_t n) {
    if (!two_views) return code;
    int fd = memfd_create("code", 0);  // (as on a phone: code pages that are never writable, and another view that is)
    if (ftruncate(fd, (off_t)n) || mmap(code, n, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) return NULL;
    void *v = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    return v == MAP_FAILED ? NULL : v;
}
static bool code_end(void *code, void *view, size_t n) {
    if (view != code) munmap(view, n);
    __builtin___clear_cache(code, (char *)code + n);
    return view != code || mprotect(code, n, PROT_READ | PROT_EXEC) == 0;
}
static void *symbol(const char *n) {
#define S(f) if (!strcmp(n, #f)) return (void *)f;
    S(rt_dispatch) S(memcpy) S(fnprof_hit)
    if (!strcmp(n, "g_fnprof")) return (void *)&g_fnprof;
    return NULL;
}

static Cpu *cpu;
static uint64_t call(uint64_t a, uint64_t x0, uint64_t x1, uint64_t x2) {
    cpu->x[0] = x0, cpu->x[1] = x1, cpu->x[2] = x2;
    cpu->pc = a;
    rt_dispatch(cpu);
    return cpu->x[0];
}
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAILED: %s\n", #c); return 1; } } while (0)

int main(int argc, char **argv) {  // <library> <image> <base> <name=address>...
    char why[256] = "";
    MachoJitOps ops = {reserve, code_begin, code_end, symbol};
    for (int round = 0; round < 2; round++) {
        two_views = round;
        MachoJit *m = machojit_load(argv[1], &ops, why, sizeof why);
        if (!m) { fprintf(stderr, "load: %s\n", why); return 1; }
        GameLibEntry e = (GameLibEntry)machojit_symbol(m, GAMELIB_ENTRY);
        CHECK(e);
        g_t = e();
        CHECK(g_t->abi == GAMELIB_ABI && g_t->nmodules == 1 && !strcmp(g_t->modules[0].name, "main"));
        uint64_t off = 1;
        CHECK(!strcmp(machojit_symbol_at(m, (uint64_t)(uintptr_t)e, &off), GAMELIB_ENTRY) && off == 0);
        if (round == 0) {
            char *b = (char *)strtoull(argv[3], NULL, 0);
            CHECK(mmap(b, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == b);
            FILE *f = fopen(argv[2], "rb");
            CHECK(f && fread(b, 1, 1 << 20, f) > 0);
            cpu = aligned_alloc(16, sizeof *cpu);
            memset(cpu, 0, sizeof *cpu);
            cpu->sp = (uint64_t)(uintptr_t)b + 0xf0000;
        }
        uint64_t fib = 0, sw = 0, flt = 0, mat = 0, hash = 0, ptrs = 0, atomic = 0;
        for (int i = 4; i < argc; i++) {
            uint64_t v = strtoull(strchr(argv[i], '=') + 1, NULL, 0);
#define N(n, var) if (!strncmp(argv[i], n "=", strlen(n) + 1)) var = v;
            N("t_fib", fib) N("t_switch", sw) N("t_float", flt) N("t_mat", mat) N("t_hash", hash) N("t_ptrs", ptrs) N("t_atomic", atomic)
        }
        CHECK(call(fib, 20, 0, 0) == 6765);
        uint64_t want[10] = {101, 300, 100 ^ 0x55, 3, 12, ~100ull, 10000, 23, 0xdead, 0xdead};
        for (int i = 0; i < 10; i++) CHECK(call(sw, i, 100, 0) == want[i]);
        float fa = 3, fb = 4, r;
        cpu->v[0] = cpu->v[1] = 0;
        memcpy(&cpu->v[0], &fa, 4), memcpy(&cpu->v[1], &fb, 4);
        call(flt, 0, 0, 0);
        memcpy(&r, &cpu->v[0], 4);
        CHECK(r == 9.0f);
        float *g = (float *)(uintptr_t)(cpu->sp + 0x100);
        for (int i = 0; i < 16; i++) g[i] = i, g[16 + i] = i % 5 == 0 ? 2 : 0;
        call(mat, (uint64_t)(uintptr_t)(g + 32), (uint64_t)(uintptr_t)g, (uint64_t)(uintptr_t)(g + 16));
        for (int i = 0; i < 16; i++) CHECK(g[32 + i] == 2.0f * i);
        CHECK((uint32_t)call(hash, (uint64_t)(uintptr_t)strcpy((char *)g, "odyssey"), 7, 0) == 0x127d3641u);
        CHECK(call(ptrs, 5, 0, 0) == ((5 + 10) * 7 ^ 0xff00));
        CHECK(call(atomic, 100, 0, 0) == 4950ull * (round + 1));
    }
    // damaged files are refused (every length of a cut file, and a flipped header)
    FILE *f = fopen(argv[1], "rb");
    static char buf[1 << 22];
    size_t n = fread(buf, 1, sizeof buf, f);
    int refused = 0, tried = 0;
    for (size_t cut = 0; cut < n; cut += n / 60 + 1, tried++) {
        FILE *o = fopen("/tmp/machojit_cut", "wb");
        fwrite(buf, 1, cut, o);
        fclose(o);
        refused += machojit_load("/tmp/machojit_cut", &ops, why, sizeof why) == NULL;
    }
    CHECK(refused >= tried - 1);
    printf("machojit: ok (%d functions, both kinds of code pages, %d of %d cut files refused)\n", (int)*g_t->modules[0].count, refused, tried);
    return 0;
}
