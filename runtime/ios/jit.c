// Code pages on an iPhone (machojit.h), and what this copy of the app was signed with.
//
// iOS runs only signed code, except in an app a debugger has attached to. That is what "enabling JIT" does (StikDebug,
// SideStore, a Mac). Up to iOS 18, and later on older phones, the app then makes pages, writes them and turns them executable.
// From iOS 26 on phones with the TXM chip feature (and on all from iOS 27) the debugger has to touch each page first: the
// app stops at a `brk` and StikDebug's "universal" script does it. Its calls are its documented interface: x16 says which
// (0 detach, 1 prepare x0..x0+x1), at brk #0xf00d.
#include "../platform.h"
#ifdef RT_IOS
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <os/proc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "ios_app.h"
#include "machojit.h"

int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
#define CS_OPS_STATUS 0
#define CS_OPS_ENTITLEMENTS_BLOB 7
#define CS_DEBUGGED 0x10000000u

bool ios_jit_on(void) {
    uint32_t flags = 0;
    return csops(getpid(), CS_OPS_STATUS, &flags, sizeof flags) == 0 && (flags & CS_DEBUGGED);
}
bool ios_jit_ready(void);
static bool debugger_attached(void) {
    struct kinfo_proc kp;
    size_t n = sizeof kp;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    return sysctl(mib, 4, &kp, &n, NULL, 0) == 0 && (kp.kp_proc.p_flag & P_TRACED);
}

static int ios_major(void) {
    char v[32] = "";
    size_t n = sizeof v;
    return sysctlbyname("kern.osproductversion", v, &n, NULL, 0) == 0 ? atoi(v) : 0;
}
bool ios_jit_needs_help(void) {
    int v = ios_major();
    if (v < 26) return false;
    if (v >= 27) return true;
    struct utsname u;  // (iPhone14,2 - the 13 Pro, A15 - and later; iPad14,5 - M2 - and later)
    int a = 0, b = 0;
    uname(&u);
    if (sscanf(u.machine, "iPhone%d,%d", &a, &b) == 2) return a > 14 || (a == 14 && b >= 2);
    if (sscanf(u.machine, "iPad%d,%d", &a, &b) == 2) return a > 14 || (a == 14 && b >= 5);
    return true;
}

bool ios_jit_ready(void) { return ios_jit_on() && (!ios_jit_needs_help() || debugger_attached()); }

bool ios_live_container(void) { return getenv("LC_HOME_PATH") || getenv("LP_HOME_PATH"); }

uint64_t ios_memory_limit(void) {
    uint64_t left = os_proc_available_memory();  // (0 where there is no limit to tell)
    return left ? left + plat_private_bytes() : 0;
}

bool ios_entitlement(const char *name) {
    static char *xml;
    if (!xml) {
        uint32_t head[2] = {0};  // (magic, length: big-endian)
        csops(getpid(), CS_OPS_ENTITLEMENTS_BLOB, head, sizeof head);
        uint32_t len = __builtin_bswap32(head[1]);
        if (len < 8 || len > 1u << 20) len = 8;
        xml = calloc(1, len + 1u);
        if (!xml) return false;
        if (csops(getpid(), CS_OPS_ENTITLEMENTS_BLOB, xml, len) == 0) memmove(xml, xml + 8, len - 8), xml[len - 8] = 0;
        else xml[0] = 0;
    }
    char key[160];
    snprintf(key, sizeof key, "<key>com.apple.developer.kernel.%s</key>", name);
    const char *k = strstr(xml, key);
    if (!k) return false;
    k += strlen(key);
    k += strspn(k, " \t\r\n");
    return !strncmp(k, "<true/>", 7);
}

// ---- the script's calls
__attribute__((noinline, naked)) static void *jit_prepare(void *addr, size_t len) {
    __asm__("mov x16, #1\n brk #0xf00d\n ret");
}
__attribute__((noinline, naked)) static void jit_detach(void) { __asm__("mov x16, #0\n brk #0xf00d\n ret"); }

static void *reserve(size_t size) {
    // (an alignment of its own, away from what the system hands out later: one region for the whole library)
    mach_vm_address_t a = 0;
    extern kern_return_t mach_vm_map(vm_map_t, mach_vm_address_t *, mach_vm_size_t, mach_vm_offset_t, int, mem_entry_name_port_t,
                                     memory_object_offset_t, boolean_t, vm_prot_t, vm_prot_t, vm_inherit_t);
    kern_return_t kr = mach_vm_map(mach_task_self(), &a, size, 0x3fff, VM_FLAGS_ANYWHERE, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_DEFAULT, VM_PROT_ALL,
                                   VM_INHERIT_DEFAULT);
    return kr == KERN_SUCCESS ? (void *)(uintptr_t)a : NULL;
}

static void *code_begin(void *code, size_t size) {
    if (!ios_jit_on()) return NULL;
    if (!ios_jit_needs_help()) return code;
    if (!debugger_attached()) {  // (a brk nobody waits for would end the app)
        fprintf(stderr, "[jit] this iOS wants the debugger to stay attached while the code is loaded, and it is gone\n");
        return NULL;
    }
    if (mmap(code, size, PROT_READ | PROT_EXEC, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0) == MAP_FAILED) return NULL;
    if (jit_prepare(code, size) != code) { fprintf(stderr, "[jit] the debugger's script refused the pages\n"); return NULL; }
    vm_address_t view = 0;
    vm_prot_t cur = 0, max = 0;
    if (vm_remap(mach_task_self(), &view, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (vm_address_t)code, FALSE, &cur, &max, VM_INHERIT_NONE) != KERN_SUCCESS)
        return NULL;
    if (vm_protect(mach_task_self(), view, size, FALSE, VM_PROT_READ | VM_PROT_WRITE) != KERN_SUCCESS) {
        vm_deallocate(mach_task_self(), view, size);
        return NULL;
    }
    return (void *)view;
}

static bool code_end(void *code, void *view, size_t size) {
    bool ok = true;
    if (view != code) {
        vm_deallocate(mach_task_self(), (vm_address_t)view, size);
        jit_detach();  // (the game is the only code loaded: a debugger left attached would slow every fault down)
    } else {
        ok = mprotect(code, size, PROT_READ | PROT_EXEC) == 0;
    }
    sys_icache_invalidate(code, size);
    return ok;
}

static void *symbol(const char *name) { return dlsym(RTLD_DEFAULT, name); }

const MachoJitOps machojit_ios = {reserve, code_begin, code_end, symbol};
#endif
