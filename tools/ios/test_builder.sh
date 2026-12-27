#!/bin/bash
# The phone's game code tools on a Linux PC, end to end with a module of our own (no game files): recompiled by gen.py in an
# embedded Python, compiled by clang and linked by lld as library calls, loaded by machojit.c, run under qemu-aarch64.
# Needs: clang, lld, libclang-18-dev, liblld-18-dev, llvm-18-dev, python3.12-dev, gcc-aarch64-linux-gnu, qemu-user-static,
# pip's lz4.
set -euo pipefail
cd "$(dirname "$0")/../.."
L=${LLVM:-/usr/lib/llvm-18} T=$(mktemp -d) R=$PWD PYC=${PYC:-python3.12-config}
trap 'rm -rf "$T"' EXIT
H=$T/home
tools/ios/builder_home.sh "$H" "$L/lib/clang/18/include"
(cd "$($PYC --prefix)/lib/python3.12" && zip -q -0 -r "$H/python314.zip" . -x 'test/*' '*/__pycache__/*' 'config-*' 'lib-dynload/*')
g++ -O1 -fPIC -std=c++17 -fno-rtti -I"$L/include" $($PYC --includes) -Iios/builder tools/ios/test_builder.cpp ios/builder/builder.cpp -o "$T/drv" \
    "$L/lib/liblldMachO.a" "$L/lib/liblldCommon.a" "$L"/lib/libclang-cpp.so.18.1 -L"$L/lib" -lLLVM-18 -Wl,-rpath,"$L/lib" \
    -L"$($PYC --configdir)" $($PYC --ldflags --embed)
python3 tools/ios/make_test_nso.py "$T/test.nso" 2>/dev/null
"$T/drv" "$H" gen "$T/gen.log" main "$T/test.nso" 0x7000000000 "$T/gen/main" --hle runtime/hle/hle_symbols.txt --simd asm
"$T/drv" "$H" gen "$T/gen2.log" main "$T/test.nso" 0x7000000000 "$T/gen/again" --hle runtime/hle/hle_symbols.txt --simd asm  # (a second interpreter)
cmp "$T/gen/main/main_000.c" "$T/gen/again/main_000.c"
cp tools/gamelib_entry.c "$T/gen/"
for i in 1 2 3 4 5 6 7 8; do cp "$T/gen/main/main_000.c" "$T/gen/copy$i.c"; done
"$T/drv" "$H" cc runtime "$T/gen/main/main_000.c" "$T/gen/main/main_table.c" "$T/gen/gamelib_entry.c" "$T"/gen/copy*.c || { cat "$T"/gen/*.log "$T"/gen/main/*.log; exit 1; }
printf '"%s"\n' "$T/gen/main/main_000.c.o" "$T/gen/main/main_table.c.o" "$T/gen/gamelib_entry.c.o" > "$T/l.rsp"
"$T/drv" "$H" link "$T/link.log" -o "$T/odyssey_game.dylib" "@$T/l.rsp" || { cat "$T/link.log"; exit 1; }
aarch64-linux-gnu-gcc -O1 -static -Wno-implicit-function-declaration -Iruntime -Wno-unused tests/machojit_test.c runtime/ios/machojit.c -o "$T/run" -lm
python3 - "$T" <<'PY' > "$T/args"
import sys
sys.path.insert(0, 'tools')
from nso import Nso
n = Nso(sys.argv[1] + '/test.nso')
import struct
img = bytearray(n.image)
for off, typ, sym, add in n.relocs:
    struct.pack_into('<Q', img, off, 0x7000000000 + add + (n.syms[sym][3] if typ != 1027 else 0))
open(sys.argv[1] + '/image', 'wb').write(img)
print(' '.join(f'{s[0]}={0x7000000000 + s[3]:#x}' for s in n.syms if s[0].startswith('t_')))
PY
qemu-aarch64-static "$T/run" "$T/odyssey_game.dylib" "$T/image" 0x7000000000 $(cat "$T/args")
