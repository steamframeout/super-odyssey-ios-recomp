// The game code library, loaded into JIT pages (machojit.h). It is one the phone's own lld made (ios/builder/builder.cpp):
// arm64, one code segment, classic rebase / bind opcodes (-no_fixup_chains), no thread-locals, no initialisers. Every
// offset read from the file is checked against it: a file cut short is refused, not run.
#include "machojit.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE 0x4000ull
#define MAX_SEG 8

// (mach-o/loader.h's, spelled out: this file also builds where there is none)
typedef struct { uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved; } MachHeader;
typedef struct { uint32_t cmd, size; } LoadCmd;
typedef struct {
    uint32_t cmd, size;
    char name[16];
    uint64_t vmaddr, vmsize, fileoff, filesize;
    uint32_t maxprot, initprot, nsects, flags;
} Segment;
typedef struct {
    char sect[16], seg[16];
    uint64_t addr, size;
    uint32_t offset, align, reloff, nreloc, flags, r1, r2, r3;
} Section;
typedef struct { uint32_t cmd, size, symoff, nsyms, stroff, strsize; } SymtabCmd;
typedef struct {
    uint32_t cmd, size, rebase_off, rebase_size, bind_off, bind_size, weak_off, weak_size, lazy_off, lazy_size, export_off, export_size;
} DyldInfo;
typedef struct { uint32_t strx; uint8_t type, sect; uint16_t desc; uint64_t value; } Nlist;
enum { CMD_SEGMENT = 0x19, CMD_SYMTAB = 2, CMD_DYLD_INFO = 0x80000022, CMD_CHAINED = 0x80000034 };

struct MachoJit {
    uint8_t *base;  // where the image's address 0 is
    uint64_t span;
    int nseg;
    struct { uint64_t vm, vmsize, off, filesize; bool code; } seg[MAX_SEG];
    Nlist *syms;    // copies: the file isn't kept
    uint32_t nsyms;
    char *strs;
    uint32_t strsize;
};

typedef struct {
    MachoJit *m;
    const MachoJitOps *ops;
    char *why;
    size_t why_size;
} Ctx;
#define FAIL(...) (snprintf(x->why, x->why_size, __VA_ARGS__), false)

static bool uleb(const uint8_t **p, const uint8_t *end, uint64_t *v) {
    *v = 0;
    for (int shift = 0; shift < 64 && *p < end; shift += 7) {
        uint8_t b = *(*p)++;
        *v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}
static bool sleb(const uint8_t **p, const uint8_t *end, int64_t *v) {
    uint64_t u = 0;
    int shift = 0;
    while (*p < end && shift < 64) {
        uint8_t b = *(*p)++;
        u |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            if (shift < 64 && (b & 0x40)) u |= ~0ull << shift;
            *v = (int64_t)u;
            return true;
        }
    }
    return false;
}

// The pointer at `off` of a data segment (never the code: dyld would refuse that too)
static uint64_t *slot(Ctx *x, int seg, uint64_t off) {
    if (seg < 0 || seg >= x->m->nseg || x->m->seg[seg].code || off > x->m->seg[seg].vmsize || x->m->seg[seg].vmsize - off < 8 || off & 7) {
        FAIL("a fixup outside the library's data");
        return NULL;
    }
    return (uint64_t *)(x->m->base + x->m->seg[seg].vm + off);
}

static bool rebase(Ctx *x, const uint8_t *p, const uint8_t *end) {
    int seg = -1;
    uint64_t off = 0, n = 0, skip = 0;
    while (p < end) {
        uint8_t op = *p & 0xf0, imm = *p & 0x0f;
        p++;
        skip = 0;
        switch (op) {
        case 0x00: return true;  // DONE
        case 0x10: if (imm != 1) return FAIL("an unknown kind of fixup"); continue;  // SET_TYPE: pointer
        case 0x20: seg = imm; if (!uleb(&p, end, &off)) goto cut; continue;
        case 0x30: if (!uleb(&p, end, &n)) goto cut; off += n; continue;
        case 0x40: off += imm * 8ull; continue;
        case 0x50: n = imm; break;
        case 0x60: if (!uleb(&p, end, &n)) goto cut; break;
        case 0x70: n = 1; if (!uleb(&p, end, &skip)) goto cut; break;
        case 0x80: if (!uleb(&p, end, &n) || !uleb(&p, end, &skip)) goto cut; break;
        default: return FAIL("an unknown rebase opcode");
        }
        for (; n; n--, off += 8 + skip) {
            uint64_t *s = slot(x, seg, off);
            if (!s) return false;
            *s += (uint64_t)(uintptr_t)x->m->base;
        }
    }
    return true;
cut:
    return FAIL("the library's rebase table is cut short");
}

static bool bind(Ctx *x, const uint8_t *p, const uint8_t *end, bool lazy) {
    int seg = -1;
    uint64_t off = 0, n, skip;
    int64_t addend = 0;
    const char *name = NULL;
    void *value = NULL;
    while (p < end) {
        uint8_t op = *p & 0xf0, imm = *p & 0x0f;
        p++;
        n = 1, skip = 0;
        switch (op) {
        case 0x00: if (lazy) continue; return true;  // DONE (a lazy table has one after each symbol)
        case 0x10: case 0x30: continue;              // which library: looked up by name anywhere
        case 0x20: if (!uleb(&p, end, &n)) goto cut; continue;
        case 0x40:
            name = (const char *)p;
            while (p < end && *p) p++;
            if (p++ >= end) goto cut;
            value = x->ops->symbol(name[0] == '_' ? name + 1 : name);
            if (!value && !(imm & 1) && strcmp(name, "dyld_stub_binder"))  // (imm 1: may be missing)
                return FAIL("the app has no %s", name);
            continue;
        case 0x50: if (imm != 1) return FAIL("an unknown kind of bind"); continue;
        case 0x60: if (!sleb(&p, end, &addend)) goto cut; continue;
        case 0x70: seg = imm; if (!uleb(&p, end, &off)) goto cut; continue;
        case 0x80: if (!uleb(&p, end, &n)) goto cut; off += n; continue;
        case 0x90: break;
        case 0xa0: if (!uleb(&p, end, &skip)) goto cut; break;
        case 0xb0: skip = imm * 8ull; break;
        case 0xc0: if (!uleb(&p, end, &n) || !uleb(&p, end, &skip)) goto cut; break;
        default: return FAIL("an unknown bind opcode");
        }
        if (!name) return FAIL("a bind without a name");
        for (; n; n--, off += 8 + skip) {
            uint64_t *s = slot(x, seg, off);
            if (!s) return false;
            *s = (uint64_t)(uintptr_t)value + (uint64_t)addend;
        }
    }
    return true;
cut:
    return FAIL("the library's bind table is cut short");
}

static bool load(Ctx *x, const uint8_t *f, uint64_t size) {
    MachoJit *m = x->m;
    const MachHeader *h = (const MachHeader *)f;
    if (size < sizeof *h || h->magic != 0xfeedfacf || h->cputype != 0x0100000c || h->filetype != 6 || h->sizeofcmds > size - sizeof *h)
        return FAIL("not an arm64 library");
    const SymtabCmd *st = NULL;
    const DyldInfo *di = NULL;
    const uint8_t *c = f + sizeof *h, *cend = c + h->sizeofcmds;
    for (uint32_t i = 0; i < h->ncmds; i++) {
        const LoadCmd *lc = (const LoadCmd *)c;
        if (cend - c < (long)sizeof *lc || lc->size < sizeof *lc || lc->size > (uint64_t)(cend - c) || lc->size & 7) return FAIL("its header is damaged");
        if (lc->cmd == CMD_SEGMENT) {
            const Segment *s = (const Segment *)c;
            if (lc->size < sizeof *s || m->nseg == MAX_SEG || s->vmaddr & (PAGE - 1) || s->filesize > s->vmsize || s->vmsize > 1ull << 32 ||
                s->vmaddr > 1ull << 32 || s->fileoff > size || s->filesize > size - s->fileoff)
                return FAIL("its segments are damaged");
            if (s->nsects > (lc->size - sizeof *s) / sizeof(Section)) return FAIL("its sections are damaged");
            const Section *sec = (const Section *)(s + 1);
            for (uint32_t k = 0; k < s->nsects; k++) {
                uint32_t t = sec[k].flags & 0xff;
                if (t == 9 || t == 0x16 || (t >= 0x11 && t <= 0x15)) return FAIL("it has initialisers or thread-locals");
            }
            bool code = s->initprot & 4;
            m->seg[m->nseg].vm = s->vmaddr, m->seg[m->nseg].vmsize = (s->vmsize + PAGE - 1) & ~(PAGE - 1);
            m->seg[m->nseg].off = s->fileoff, m->seg[m->nseg].filesize = s->filesize, m->seg[m->nseg++].code = code;
            if (s->vmaddr + m->seg[m->nseg - 1].vmsize > m->span) m->span = s->vmaddr + m->seg[m->nseg - 1].vmsize;
        } else if (lc->cmd == CMD_SYMTAB && lc->size >= sizeof *st) st = (const SymtabCmd *)c;
        else if (lc->cmd == CMD_DYLD_INFO && lc->size >= sizeof *di) di = (const DyldInfo *)c;
        else if (lc->cmd == CMD_CHAINED) return FAIL("it was linked with chained fixups");
        c += lc->size;
    }
#define IN_FILE(o, n) ((uint64_t)(o) <= size && (uint64_t)(n) <= size - (o))
    if (!di || !st || !IN_FILE(di->rebase_off, di->rebase_size) || !IN_FILE(di->bind_off, di->bind_size) || !IN_FILE(di->lazy_off, di->lazy_size) ||
        !IN_FILE(st->symoff, st->nsyms * (uint64_t)sizeof(Nlist)) || !IN_FILE(st->stroff, st->strsize) || !st->strsize || !m->span)
        return FAIL("its tables are missing or cut short");
    if (di->weak_size) return FAIL("it has weak symbols");
    m->base = x->ops->reserve(m->span);
    if (!m->base) return FAIL("no address space for it (%llu MB)", (unsigned long long)(m->span >> 20));
    // the data first: a debugger's help for the code pages may take a while, and everything else that can fail has by then
    for (int i = 0; i < m->nseg; i++)
        if (!m->seg[i].code) memcpy(m->base + m->seg[i].vm, f + m->seg[i].off, m->seg[i].filesize);
    if (!rebase(x, f + di->rebase_off, f + di->rebase_off + di->rebase_size) || !bind(x, f + di->bind_off, f + di->bind_off + di->bind_size, false) ||
        !bind(x, f + di->lazy_off, f + di->lazy_off + di->lazy_size, true))
        return false;
    for (int i = 0; i < m->nseg; i++) {
        if (!m->seg[i].code) continue;
        uint8_t *code = m->base + m->seg[i].vm, *view = x->ops->code_begin(code, m->seg[i].vmsize);
        if (!view) return FAIL("iOS refused the code pages: JIT isn't on");
        memcpy(view, f + m->seg[i].off, m->seg[i].filesize);
        if (!x->ops->code_end(code, view, m->seg[i].vmsize)) return FAIL("iOS refused to run the code pages");
    }
    m->nsyms = st->nsyms, m->strsize = st->strsize;
    m->syms = malloc(m->nsyms * sizeof *m->syms + 1), m->strs = malloc(m->strsize + 1ull);
    if (!m->syms || !m->strs) return FAIL("out of memory");
    memcpy(m->syms, f + st->symoff, m->nsyms * sizeof *m->syms);
    memcpy(m->strs, f + st->stroff, m->strsize);
    m->strs[m->strsize] = 0;
    return true;
}

MachoJit *machojit_load(const char *path, const MachoJitOps *ops, char *why, size_t why_size) {
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size <= 0) {
        if (fd >= 0) close(fd);
        snprintf(why, why_size, "can't read %s", path);
        return NULL;
    }
    void *f = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (f == MAP_FAILED) { snprintf(why, why_size, "can't map %s", path); return NULL; }
    MachoJit *m = calloc(1, sizeof *m);
    Ctx x = {m, ops, why, why_size};
    bool ok = m && load(&x, f, (uint64_t)st.st_size);
    munmap(f, (size_t)st.st_size);
    if (ok) return m;
    if (m) { free(m->syms); free(m->strs); free(m); }  // (its address space stays: the app stops or restarts now)
    return NULL;
}

static bool defined(const MachoJit *m, const Nlist *s) { return (s->type & 0xe0) == 0 && (s->type & 0x0e) == 0x0e && s->strx < m->strsize; }

void *machojit_symbol(const MachoJit *m, const char *name) {
    for (uint32_t i = 0; m && i < m->nsyms; i++)
        if (defined(m, &m->syms[i]) && m->strs[m->syms[i].strx] == '_' && !strcmp(m->strs + m->syms[i].strx + 1, name)) return m->base + m->syms[i].value;
    return NULL;
}

const char *machojit_symbol_at(const MachoJit *m, uint64_t pc, uint64_t *offset) {
    uint64_t b = m ? (uint64_t)(uintptr_t)m->base : 0;
    if (!m || pc < b || pc >= b + m->span) return NULL;
    const Nlist *best = NULL;
    for (uint32_t i = 0; i < m->nsyms; i++)
        if (defined(m, &m->syms[i]) && m->syms[i].value <= pc - b && (!best || m->syms[i].value > best->value)) best = &m->syms[i];
    if (!best) return NULL;
    if (offset) *offset = pc - b - best->value;
    return m->strs + best->strx + (m->strs[best->strx] == '_');
}
