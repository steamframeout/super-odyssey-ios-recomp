#!/bin/bash
# What the phone's game code tools read (ios/builder/builder.h odb_init): builder_home.sh <folder> <clang's include folder>
# [python314.zip]. Copied into the app as builder/ (tools/ios/package.sh).
set -euo pipefail
cd "$(dirname "$0")/../.."
H=$1
rm -rf "$H" && mkdir -p "$H/tools" "$H/clang/include"
cp -R ios/builder/include "$H/include"
# clang's headers the generated code can need: not the other CPUs' intrinsics (15 MB)
for f in stddef.h stdbool.h stdarg.h limits.h float.h; do cp "$2/$f" "$H/clang/include/"; done
cp "$2"/__stddef_*.h "$2"/__stdarg_*.h "$H/clang/include/" 2>/dev/null || true
cp -R tools/ios/pyshim "$H/pyshim"
cp tools/ios/ios_gen.py tools/{gen,lifter,analyze,nso,passes,simd_c,odyssey_patches,hle_funcs}.py "$H/tools/"
find "$H" -name __pycache__ -prune -exec rm -rf {} +
[ $# -lt 3 ] || cp "$3" "$H/python314.zip"
