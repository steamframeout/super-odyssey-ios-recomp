// The game code tools as functions (builder.h).
#include "builder.h"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <clang/Basic/DiagnosticOptions.h>
#include <clang/Basic/Version.h>
#include <clang/CodeGen/CodeGenAction.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <lld/Common/CommonLinkerContext.h>
#include <lld/Common/Driver.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/VirtualFileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>

#ifndef ODB_NO_PYTHON
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#endif

LLD_HAS_DRIVER(macho)

#ifndef ODB_TRIPLE
#define ODB_TRIPLE "arm64-apple-ios17.0.0"
#endif
#ifndef ODB_CPU
#define ODB_CPU "apple-a14"  // (the oldest iPhone with memory enough: 12 Pro; newer ones run the same code)
#endif

static std::string g_home;

extern "C" void odb_init(const char *home) {
    static std::once_flag once;
    g_home = home;
    std::call_once(once, [] {
        LLVMInitializeAArch64TargetInfo();
        LLVMInitializeAArch64Target();
        LLVMInitializeAArch64TargetMC();
        LLVMInitializeAArch64AsmPrinter();
        LLVMInitializeAArch64AsmParser();
    });
}

extern "C" const char *odb_version(void) { return "clang " CLANG_VERSION_STRING " " ODB_TRIPLE " " ODB_CPU; }

// ---- -mllvm options are the process's, not a compile's: the few files with a giant function are compiled with some
// (runtime/gamebuild.c compile_args), while others run beside them. Files with the same options share the compiler; a
// change of options waits until nothing is compiling.
static std::mutex g_mode_lock;
static std::condition_variable g_mode_cv;
static std::string g_mode;
static int g_mode_users, g_mode_waiting;

static bool set_llvm_option(const std::string &arg, bool on) {
    std::string name = arg.substr(arg.find_first_not_of('-')), value;
    size_t eq = name.find('=');
    if (eq != std::string::npos) value = name.substr(eq + 1), name = name.substr(0, eq);
    auto &opts = llvm::cl::getRegisteredOptions();
    auto it = opts.find(name);
    if (it == opts.end()) return false;
    it->second->setDefault();
    if (!on) return true;
    it->second->reset();
    return !it->second->addOccurrence(1, name, value);
}
static std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> v;
    for (size_t a = 0, b; a < s.size(); a = b + 1) {
        b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        v.push_back(s.substr(a, b - a));
    }
    return v;
}
static void mode_begin(const std::string &mode, llvm::raw_ostream &log) {
    std::unique_lock<std::mutex> l(g_mode_lock);
    g_mode_waiting++;
    g_mode_cv.wait(l, [&] { return !g_mode_users || g_mode == mode; });
    g_mode_waiting--;
    if (g_mode != mode) {
        for (auto &o : split(g_mode)) set_llvm_option(o, false);
        for (auto &o : split(mode))
            if (!set_llvm_option(o, true)) log << "note: no option " << o << "\n";
        g_mode = mode;
    }
    g_mode_users++;
}
static void mode_end(void) {
    std::lock_guard<std::mutex> l(g_mode_lock);
    g_mode_users--;
    g_mode_cv.notify_all();
}

extern "C" int odb_clang(int argc, const char *const *argv, const char *log) {
    std::error_code ec;
    llvm::raw_fd_ostream out(log ? log : "/dev/null", ec, llvm::sys::fs::OF_Text);
    std::string in, obj, mode, opt = "-O1";
    bool slp = true;
    std::vector<std::string> extra;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-c") in = i + 1 < argc ? argv[++i] : "";
        else if (a == "-o") obj = i + 1 < argc ? argv[++i] : "";
        else if (a == "-mllvm") mode += std::string(i + 1 < argc ? argv[++i] : "") + "\n";
        else if (a.rfind("-O", 0) == 0) opt = a;
        else if (a == "-fno-slp-vectorize") slp = false;
        else if (a.rfind("-I", 0) == 0) extra.push_back("-I"), extra.push_back(a.size() > 2 ? a.substr(2) : argv[++i]);
        else if (a.rfind("-D", 0) == 0) extra.push_back("-D"), extra.push_back(a.size() > 2 ? a.substr(2) : argv[++i]);
        // (the rest - -fno-strict-aliasing, -fvisibility=hidden, -W... - is below, as the driver writes it for cc1)
    }
    if (in.empty() || obj.empty()) { out << "usage: -c <in> -o <out>\n"; return 2; }
    std::vector<std::string> args = {
        "-triple", ODB_TRIPLE, "-emit-obj", "-disable-free", "-clear-ast-before-backend", "-disable-llvm-verifier",
        "-discard-value-names", "-mrelocation-model", "pic", "-pic-level", "2", "-mframe-pointer=non-leaf", "-relaxed-aliasing",
        "-ffp-contract=on", "-fno-rounding-math", "-target-cpu", ODB_CPU, "-target-feature", "+neon", "-target-feature", "+crc",
        "-target-feature", "+aes", "-target-feature", "+sha2", "-target-feature", "+lse", "-target-abi", "darwinpcs",
        "-nostdsysteminc", "-nobuiltininc", "-internal-isystem", g_home + "/include", "-internal-isystem", g_home + "/clang/include",
        opt, "-fvisibility=hidden", "-fgnuc-version=4.2.1", "-fmax-type-align=16", "-std=gnu17", "-w", "-ferror-limit", "19",
        "-main-file-name", in.substr(in.rfind('/') + 1), "-o", obj + ".tmp", "-x", "c"};
    if (opt == "-O2" || opt == "-O3") args.push_back("-vectorize-loops");
    if ((opt == "-O2" || opt == "-O3") && slp) args.push_back("-vectorize-slp");
    args.insert(args.end(), extra.begin(), extra.end());
    args.push_back(in);
    std::vector<const char *> cargs;
    for (auto &a : args) cargs.push_back(a.c_str());

    auto inv = std::make_shared<clang::CompilerInvocation>();
#if CLANG_VERSION_MAJOR >= 21
    clang::DiagnosticOptions diag_opts;
    auto printer = std::make_unique<clang::TextDiagnosticPrinter>(out, diag_opts);
    auto diags = clang::CompilerInstance::createDiagnostics(*llvm::vfs::getRealFileSystem(), diag_opts, printer.get(), false);
#else
    auto diag_opts = llvm::makeIntrusiveRefCnt<clang::DiagnosticOptions>();
    auto printer = std::make_unique<clang::TextDiagnosticPrinter>(out, diag_opts.get());
    auto diags = clang::CompilerInstance::createDiagnostics(diag_opts.get(), printer.get(), false);
#endif
    if (!clang::CompilerInvocation::CreateFromArgs(*inv, cargs, *diags)) return 1;
    mode_begin(mode, out);
    bool ok;
    {
#if CLANG_VERSION_MAJOR >= 21
        clang::CompilerInstance ci(inv);
#else
        clang::CompilerInstance ci;
        ci.setInvocation(inv);
#endif
#if CLANG_VERSION_MAJOR >= 22
        ci.createVirtualFileSystem(llvm::vfs::getRealFileSystem(), printer.get());
        ci.createDiagnostics(printer.get(), false);
#elif CLANG_VERSION_MAJOR >= 21
        ci.createDiagnostics(*llvm::vfs::getRealFileSystem(), printer.get(), false);
#else
        ci.createDiagnostics(printer.get(), false);
#endif
        clang::EmitObjAction act;
        ok = ci.ExecuteAction(act) && !ci.getDiagnostics().hasErrorOccurred();
    }
    mode_end();
    if (ok && std::rename((obj + ".tmp").c_str(), obj.c_str()) != 0) { out << "can't write " << obj << "\n"; ok = false; }
    if (!ok) std::remove((obj + ".tmp").c_str());
    return ok ? 0 : 1;
}

extern "C" int odb_link(int argc, const char *const *argv, const char *log) {
    static std::mutex one;  // (lld's state is global)
    std::lock_guard<std::mutex> l(one);
    std::error_code ec;
    llvm::raw_fd_ostream out(log ? log : "/dev/null", ec, llvm::sys::fs::OF_Text);
    std::string sys = g_home + "/include/libSystem.tbd";
    // -adhoc_codesign: a signature to replace, as every signing tool expects. The runtime functions the game code calls
    // are the app's own (-undefined dynamic_lookup).
    std::vector<const char *> args = {"ld64.lld", "-arch", "arm64", "-platform_version", "ios", "17.0", "27.1", "-dylib",
                                      "-undefined", "dynamic_lookup", "-no_fixup_chains", "-adhoc_codesign", "-dead_strip", "-install_name",
                                      "@rpath/odyssey_game.dylib", sys.c_str()};
    // (runtime/gamebuild.c's command line is a compiler driver's: the output, the response file and the objects are the linker's)
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) args.push_back(argv[i]), args.push_back(argv[++i]);
        else if (argv[i][0] != '-') args.push_back(argv[i]);
    }
    bool ok = lld::macho::link(args, out, out, false, false);
    lld::CommonLinkerContext::destroy();
    return ok ? 0 : 1;
}

#ifdef ODB_NO_PYTHON
extern "C" int odb_generate(int, const char *const *, const char *) { return 127; }
#else
// ---- the recompiler: tools/gen.py as it is, in this process
static PyObject *lz4_decompress(PyObject *, PyObject *a) {
    const char *src;
    Py_ssize_t n, size;
    if (!PyArg_ParseTuple(a, "y#n", &src, &n, &size)) return nullptr;
    if (size < 0) return PyErr_Format(PyExc_ValueError, "size");
    PyObject *res = PyBytes_FromStringAndSize(nullptr, size);
    if (!res) return nullptr;
    auto *s = (const unsigned char *)src, *e = s + n;
    auto *d0 = (unsigned char *)PyBytes_AS_STRING(res), *d = d0, *de = d0 + size;
    bool ok = false;
    while (s < e) {
        unsigned tok = *s++;
        size_t lit = tok >> 4, ml = tok & 15;
        if (lit == 15) { unsigned b; do { if (s >= e) goto done; lit += b = *s++; } while (b == 255); }
        if (lit > (size_t)(e - s) || lit > (size_t)(de - d)) goto done;
        memcpy(d, s, lit);
        s += lit, d += lit;
        if (s == e) { ok = d == de; goto done; }
        if (e - s < 2) goto done;
        size_t off = s[0] | s[1] << 8;
        s += 2;
        if (ml == 15) { unsigned b; do { if (s >= e) goto done; ml += b = *s++; } while (b == 255); }
        ml += 4;
        if (!off || off > (size_t)(d - d0) || ml > (size_t)(de - d)) goto done;
        for (const unsigned char *m = d - off; ml--;) *d++ = *m++;
    }
    ok = d == de;
done:
    if (ok) return res;
    Py_DECREF(res);
    return PyErr_Format(PyExc_ValueError, "corrupt LZ4 block");
}
static PyMethodDef g_methods[] = {{"lz4_decompress", lz4_decompress, METH_VARARGS, nullptr}, {nullptr, nullptr, 0, nullptr}};
static PyModuleDef g_module = {PyModuleDef_HEAD_INIT, "_odyssey", nullptr, -1, g_methods, nullptr, nullptr, nullptr, nullptr};
static PyObject *module_init(void) { return PyModule_Create(&g_module); }

extern "C" int odb_generate(int argc, const char *const *argv, const char *log) {
    static std::mutex one;  // (one interpreter: main, sdk and subsdk0 take turns)
    std::lock_guard<std::mutex> l(one);
    static bool added;
    if (!added) added = true, PyImport_AppendInittab("_odyssey", module_init);
    PyPreConfig pre;
    PyPreConfig_InitIsolatedConfig(&pre);
    pre.utf8_mode = 1;
    if (PyStatus_Exception(Py_PreInitialize(&pre))) return 3;
    PyConfig c;
    PyConfig_InitIsolatedConfig(&c);
    c.write_bytecode = 0;
    c.site_import = 0;
    c.install_signal_handlers = 0;
    c.module_search_paths_set = 1;
    std::string script = g_home + "/tools/ios_gen.py";
    std::string paths[] = {g_home + "/python314.zip", g_home + "/tools", g_home + "/pyshim"};
    for (auto &p : paths) {
        wchar_t *w = Py_DecodeLocale(p.c_str(), nullptr);
        PyWideStringList_Append(&c.module_search_paths, w);
        PyMem_RawFree(w);
    }
    PyConfig_SetBytesString(&c, &c.prefix, g_home.c_str());
    PyConfig_SetBytesString(&c, &c.exec_prefix, g_home.c_str());
    PyConfig_SetBytesString(&c, &c.executable, (g_home + "/python").c_str());
    PyConfig_SetBytesString(&c, &c.run_filename, script.c_str());
    std::vector<char *> a = {(char *)"gen.py", (char *)(log ? log : "/dev/null")};
    for (int i = 1; i < argc; i++) a.push_back((char *)argv[i]);
    c.parse_argv = 0;
    PyConfig_SetBytesArgv(&c, (Py_ssize_t)a.size(), a.data());
    PyStatus st = Py_InitializeFromConfig(&c);
    PyConfig_Clear(&c);
    if (PyStatus_Exception(st)) {
        if (FILE *f = fopen(log ? log : "/dev/null", "w")) fprintf(f, "python: %s\n", st.err_msg ? st.err_msg : "?"), fclose(f);
        return 3;
    }
    return Py_RunMain();  // (ends the interpreter: what it used is given back)
}
#endif
