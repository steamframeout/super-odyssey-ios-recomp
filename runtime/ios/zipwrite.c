// (zipwrite.h) Each entry's sizes are written after its data is, so its local header is patched: the file is a real one, seekable.
#include "zipwrite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

typedef struct { char *name; uint64_t off, csize, size; uint32_t crc, mode; uint16_t method; } Entry;
struct ZipOut { FILE *f; char *path; Entry *e; int n, cap; bool bad; };

static void le(uint8_t *p, uint64_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put(ZipOut *z, const void *p, size_t n) { if (n && fwrite(p, 1, n, z->f) != n) z->bad = true; }

ZipOut *zip_create(const char *path) {
    ZipOut *z = calloc(1, sizeof *z);
    if (!z) return NULL;
    z->f = fopen(path, "wb");
    if (!z->f) { free(z); return NULL; }
    z->path = strdup(path);
    return z;
}

// Every local header has its ZIP64 field: its size is known before the entry's is
static void local_header(ZipOut *z, const Entry *e) {
    uint8_t h[30 + 20] = {0};
    size_t n = strlen(e->name);
    le(h, 0x04034b50, 4), le(h + 4, 45, 2), le(h + 6, 0x800, 2), le(h + 8, e->method, 2), le(h + 10, 0, 2), le(h + 12, 0x5b9b, 2);
    le(h + 14, e->crc, 4), le(h + 18, 0xffffffff, 4), le(h + 22, 0xffffffff, 4), le(h + 26, n, 2), le(h + 28, 20, 2);
    put(z, h, 30);
    put(z, e->name, n);
    le(h, 1, 2), le(h + 2, 16, 2), le(h + 4, e->size, 8), le(h + 12, e->csize, 8);
    put(z, h, 20);
}

static Entry *entry(ZipOut *z, const char *name, uint32_t mode, uint16_t method) {
    if (z->n == z->cap) {
        z->cap = z->cap ? z->cap * 2 : 64;
        Entry *e = realloc(z->e, sizeof *e * (size_t)z->cap);
        if (!e) { z->bad = true; return NULL; }
        z->e = e;
    }
    Entry *e = &z->e[z->n++];
    *e = (Entry){.name = strdup(name), .off = (uint64_t)ftello(z->f), .mode = mode, .method = method};
    local_header(z, e);
    return e;
}
static void patch(ZipOut *z, const Entry *e) {
    off_t end = ftello(z->f);
    if (fseeko(z->f, (off_t)e->off, SEEK_SET)) z->bad = true;
    local_header(z, e);
    if (fseeko(z->f, end, SEEK_SET)) z->bad = true;
}

bool zip_add(ZipOut *z, const char *name, const char *src, unsigned mode, bool store, void (*progress)(uint64_t)) {
    FILE *in = fopen(src, "rb");
    if (!in) { z->bad = true; return false; }
    Entry *e = entry(z, name, 0100000u | (mode & 0777), store ? 0 : 8);
    enum { N = 1 << 18 };
    uint8_t *buf = malloc(N), *out = malloc(N);
    z_stream s = {0};
    bool ok = e && buf && out && (store || deflateInit2(&s, 3, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) == Z_OK);
    size_t n = 0;
    uLong crc = crc32(0, NULL, 0);
    for (bool last = false; ok && !last;) {
        n = fread(buf, 1, N, in);
        last = n < N;
        if (last && ferror(in)) ok = false;
        crc = crc32(crc, buf, (uInt)n);
        e->size += n;
        if (store) { put(z, buf, n); e->csize += n; }
        else {
            s.next_in = buf, s.avail_in = (uInt)n;
            do {
                s.next_out = out, s.avail_out = N;
                if (deflate(&s, last ? Z_FINISH : Z_NO_FLUSH) == Z_STREAM_ERROR) { ok = false; break; }
                put(z, out, N - s.avail_out);
                e->csize += N - s.avail_out;
            } while (!s.avail_out);
        }
        if (progress) progress(n);
        ok = ok && !z->bad;
    }
    if (!store) deflateEnd(&s);
    fclose(in);
    free(buf), free(out);
    if (!ok) { z->bad = true; return false; }
    e->crc = (uint32_t)crc;
    patch(z, e);
    return !z->bad;
}

bool zip_add_link(ZipOut *z, const char *name, const char *target) {
    Entry *e = entry(z, name, 0120777u, 0);
    if (!e) return false;
    e->size = e->csize = strlen(target);
    e->crc = (uint32_t)crc32(crc32(0, NULL, 0), (const Bytef *)target, (uInt)e->size);
    put(z, target, e->size);
    patch(z, e);
    return !z->bad;
}

bool zip_finish(ZipOut *z) {
    uint64_t start = (uint64_t)ftello(z->f);
    for (int i = 0; i < z->n; i++) {
        Entry *e = &z->e[i];
        uint8_t h[46 + 28] = {0};
        size_t n = strlen(e->name);
        le(h, 0x02014b50, 4), le(h + 4, 3 << 8 | 45, 2), le(h + 6, 45, 2), le(h + 8, 0x800, 2), le(h + 10, e->method, 2), le(h + 14, 0x5b9b, 2);
        le(h + 16, e->crc, 4), le(h + 20, 0xffffffff, 4), le(h + 24, 0xffffffff, 4), le(h + 28, n, 2), le(h + 30, 28, 2);
        le(h + 38, (uint64_t)e->mode << 16, 4), le(h + 42, 0xffffffff, 4);
        put(z, h, 46);
        put(z, e->name, n);
        le(h, 1, 2), le(h + 2, 24, 2), le(h + 4, e->size, 8), le(h + 12, e->csize, 8), le(h + 20, e->off, 8);
        put(z, h, 28);
    }
    uint64_t end = (uint64_t)ftello(z->f), size = end - start, n = (uint64_t)z->n;
    uint8_t h[56 + 20 + 22] = {0};
    le(h, 0x06064b50, 4), le(h + 4, 44, 8), le(h + 12, 45, 2), le(h + 14, 45, 2), le(h + 24, n, 8), le(h + 32, n, 8), le(h + 40, size, 8), le(h + 48, start, 8);
    le(h + 56, 0x07064b50, 4), le(h + 64, end, 8), le(h + 72, 1, 4);
    bool big = start > 0xfffffffe || size > 0xfffffffe || n > 0xfffe;
    uint8_t *t = h + 76;
    le(t, 0x06054b50, 4), le(t + 8, big ? 0xffff : n, 2), le(t + 10, big ? 0xffff : n, 2), le(t + 12, big ? 0xffffffff : size, 4), le(t + 16, big ? 0xffffffff : start, 4);
    put(z, big ? h : t, big ? sizeof h : 22);
    if (fflush(z->f)) z->bad = true;
    fclose(z->f);
    bool ok = !z->bad;
    if (!ok) unlink(z->path);
    for (int i = 0; i < z->n; i++) free(z->e[i].name);
    free(z->e), free(z->path), free(z);
    return ok;
}
