// Loads the game code library without dyld (runtime/ios/machojit.c): iOS runs a library only if it was signed when the app
// was installed. With JIT on (a debugger attached: StikDebug) the app may make code pages itself, and this puts the
// library the phone just built into them: segments, fixups, symbols. tests/machojit_test.c runs it on a PC (qemu-aarch64).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // Address space for the whole image, readable and writable; 16 KB aligned. NULL: none.
    void *(*reserve)(size_t size);
    // [code, code+size) inside it becomes code pages. Returns where to write their contents: the same address, or a writable
    // view of the same pages. NULL: refused.
    void *(*code_begin)(void *code, size_t size);
    // The contents are written: code pages ready to run (writable view gone, instruction cache flushed).
    bool (*code_end)(void *code, void *view, size_t size);
    void *(*symbol)(const char *name);  // a function / variable of the app or the system, by its C name
} MachoJitOps;

typedef struct MachoJit MachoJit;
MachoJit *machojit_load(const char *path, const MachoJitOps *ops, char *why, size_t why_size);
void *machojit_symbol(const MachoJit *m, const char *name);
// The library's function at pc (crash reports), NULL: not in it
const char *machojit_symbol_at(const MachoJit *m, uint64_t pc, uint64_t *offset);

#ifdef __APPLE__
extern const MachoJitOps machojit_ios;  // (runtime/ios/jit.c)
#endif
#ifdef __cplusplus
}
#endif
