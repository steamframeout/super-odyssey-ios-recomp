// OdysseyBuilder.framework: the recompiler (Python), the C compiler (clang) and the linker (lld) as functions, for a phone,
// where an app can't start other programs. runtime/ios/toolproc.c runs them on threads as the "processes" that
// runtime/gamebuild.c starts. Loaded only while the game code is being built.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#define ODB_EXPORT __attribute__((visibility("default")))

// `home`: the app's builder/ folder - include/ (ios/builder/include), clang/include (clang's own headers),
// python314.zip, tools/ (gen.py and what it imports), pyshim/.
ODB_EXPORT void odb_init(const char *home);
ODB_EXPORT const char *odb_version(void);  // the compiler's (part of what a kept object depends on)
// argv as for the programs (argv[0]: the name); stdout + stderr into `log`. The exit code.
ODB_EXPORT int odb_clang(int argc, const char *const *argv, const char *log);    // -O<n> -I -D -mllvm -c <in> -o <out>
ODB_EXPORT int odb_link(int argc, const char *const *argv, const char *log);     // -o <out> @<file of objects>
ODB_EXPORT int odb_generate(int argc, const char *const *argv, const char *log);  // gen.py's arguments
#ifdef __cplusplus
}
#endif
