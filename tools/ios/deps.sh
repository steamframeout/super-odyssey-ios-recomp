#!/bin/bash
# The iPhone / iPad build's libraries and on-device tools, cross-compiled from pinned sources (docs/ios.md):
#   tools/ios/deps.sh libs     SDL3 and FFmpeg (LGPL parts only), static -> build/ios/deps
#   tools/ios/deps.sh python   CPython, static, for the recompiler (tools/gen.py) running on the phone -> build/ios/python
#   tools/ios/deps.sh llvm     clang + lld, static, AArch64 only: the phone compiles the player's own game -> build/ios/llvm
# IOS_SDK=iphoneos (default) or iphonesimulator. Needs Xcode, cmake, ninja; python also a python3.14 to build with.
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/fetch.sh
export IOS_MIN=${IOS_MIN:-17.0}
SDK=${IOS_SDK:-iphoneos}
OUT=$PWD/build/ios${SUFFIX:-}
[ "$SDK" = iphonesimulator ] && OUT=$PWD/build/ios-sim
SRC=$PWD/build/ios-src
mkdir -p "$OUT" "$SRC"
JOBS=$(sysctl -n hw.ncpu)
SYSROOT=$(xcrun --sdk "$SDK" --show-sdk-path)
if [ "$SDK" = iphoneos ]; then TRIPLE=arm64-apple-ios$IOS_MIN; else TRIPLE=arm64-apple-ios$IOS_MIN-simulator; fi
CMAKE_IOS=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK"
           -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="$IOS_MIN" -DCMAKE_MACOSX_BUNDLE=OFF)

SDL_TAG=release-3.4.18
FFMPEG_TAG=n9.0.2
PY_TAG=v3.14.11
LLVM_TAG=llvmorg-23.1.8

clone() {  # url tag dir
    [ -d "$SRC/$3" ] && return 0
    git clone --quiet --depth 1 --branch "$2" "$1" "$SRC/$3.part" && mv "$SRC/$3.part" "$SRC/$3"
}

libs() {
    clone https://github.com/libsdl-org/SDL.git $SDL_TAG sdl
    cmake -S "$SRC/sdl" -B "$SRC/build-sdl-$SDK" "${CMAKE_IOS[@]}" -DCMAKE_INSTALL_PREFIX="$OUT/deps" \
          -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL_DOCS=OFF
    cmake --build "$SRC/build-sdl-$SDK" -j"$JOBS" && cmake --install "$SRC/build-sdl-$SDK"
    clone https://github.com/FFmpeg/FFmpeg.git $FFMPEG_TAG ffmpeg
    rm -rf "$SRC/build-ffmpeg-$SDK" && mkdir -p "$SRC/build-ffmpeg-$SDK"
    # (the decoders the macOS app has: build_deps_macos.sh)
    (cd "$SRC/build-ffmpeg-$SDK" && "$SRC/ffmpeg/configure" --prefix="$OUT/deps" --enable-cross-compile --target-os=darwin \
        --arch=aarch64 --cc="xcrun --sdk $SDK clang" --cxx="xcrun --sdk $SDK clang++" --host-cc=clang \
        --extra-cflags="-target $TRIPLE -isysroot $SYSROOT" --extra-ldflags="-target $TRIPLE -isysroot $SYSROOT" \
        --enable-static --disable-shared --enable-pic --disable-autodetect --disable-programs --disable-doc --disable-network \
        --disable-avdevice --disable-avfilter --disable-swresample --disable-debug --disable-everything \
        --enable-protocol=file --enable-demuxer=matroska,mov --enable-decoder=vp9,vp8,vorbis,opus,h264,aac \
        --enable-parser=vp9,vp8,vorbis,opus,h264,aac || { tail -40 ffbuild/config.log; exit 1; }
     make -j"$JOBS" && make install) > "$SRC/build-ffmpeg-$SDK.log" 2>&1 || { tail -60 "$SRC/build-ffmpeg-$SDK.log"; exit 1; }
    ls -lh "$OUT"/deps/lib/*.a
}

python() {
    clone https://github.com/python/cpython.git $PY_TAG cpython
    local host_py=${BUILD_PYTHON:-$(command -v python3.14)}
    rm -rf "$SRC/cpython-$SDK" && cp -R "$SRC/cpython" "$SRC/cpython-$SDK"
    cd "$SRC/cpython-$SDK"
    # 3.14's configure only makes a framework for iOS; a static libpython with its modules inside is what 3.15 allows
    # (gh-156109), and all this app needs: the recompiler is plain Python.
    sed -i '' '/iOS) as_fn_error .*iOS builds must use --enable-framework/d' configure
    local bin=$PWD/Apple/iOS/Resources/bin
    [ -d "$bin" ] || bin=$PWD/iOS/Resources/bin
    local host=arm64-apple-ios$IOS_MIN
    [ "$SDK" = iphonesimulator ] && host=$host-simulator
    local off=() m  # (modules that need other libraries, or system parts an app hasn't: the recompiler uses none)
    for m in _ctypes _ssl _hashlib _curses _curses_panel _lzma _bz2 _zstd _dbm _gdbm _tkinter readline _uuid _sqlite3 _scproxy \
             _remote_debugging _elementtree pyexpat _decimal syslog resource grp termios fcntl _multiprocessing _posixshmem \
             _interpreters _interpchannels _interpqueues _lsprof _asyncio _socket select mmap zlib; do
        off+=("py_cv_module_$m=n/a")
    done
    export PATH="$bin:/usr/bin:/bin:/usr/sbin:/sbin:/opt/homebrew/bin"
    MODULE_BUILDTYPE=static ./configure --host="$host" --build=arm64-apple-darwin --with-build-python="$host_py" \
        --disable-test-modules --without-ensurepip --without-doc-strings --disable-shared \
        ac_cv_file__dev_ptmx=no ac_cv_file__dev_ptc=no "${off[@]}" > configure.log 2>&1 || { tail -40 configure.log; tail -80 config.log; exit 1; }
    make -j"$JOBS" libpython3.14.a > make.log 2>&1 || { tail -80 make.log; exit 1; }
    rm -rf "$OUT/python" && mkdir -p "$OUT/python/lib" "$OUT/python/include"
    cp libpython3.14.a "$OUT/python/lib/"
    find Modules -name '*.a' -exec cp {} "$OUT/python/lib/" \;  # (HACL, expat, mpdec: linked beside it)
    cp -R Include/. "$OUT/python/include/" && cp pyconfig.h "$OUT/python/include/"
    # what the static modules link with (libpython.a doesn't say)
    sed -n 's/^MODLIBS=[[:space:]]*//p;s/^LOCALMODLIBS=[[:space:]]*//p;s/^BASEMODLIBS=[[:space:]]*//p' Makefile > "$OUT/python/modlibs.txt"
    # the standard library, stored (not compressed) in one file: only what the recompiler imports needs to be there
    (cd Lib && rm -rf test idlelib tkinter turtledemo ensurepip lib2to3 pydoc_data __pycache__ && \
        zip -q -0 -r "$OUT/python/python314.zip" . -x '*/__pycache__/*' '*/test/*' '*/tests/*' '*.exe')
    ls -lh "$OUT"/python "$OUT"/python/lib
    cat "$OUT/python/modlibs.txt"
}

llvm() {
    clone https://github.com/llvm/llvm-project.git $LLVM_TAG llvm-project
    local common=(-DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_ENABLE_ZLIB=OFF
        -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_ASSERTIONS=OFF
        -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_DOCS=OFF
        -DCLANG_INCLUDE_TESTS=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DLLVM_ENABLE_BINDINGS=OFF)
    # the table generators, for this Mac
    cmake -S "$SRC/llvm-project/llvm" -B "$SRC/llvm-host" -G Ninja -DCMAKE_BUILD_TYPE=Release "${common[@]}"
    ninja -C "$SRC/llvm-host" -j"$JOBS" llvm-tblgen llvm-min-tblgen clang-tblgen
    cmake -S "$SRC/llvm-project/llvm" -B "$SRC/llvm-$SDK" "${CMAKE_IOS[@]}" "${common[@]}" \
        -DLLVM_NATIVE_TOOL_DIR="$SRC/llvm-host/bin" -DLLVM_TABLEGEN="$SRC/llvm-host/bin/llvm-tblgen" \
        -DCLANG_TABLEGEN="$SRC/llvm-host/bin/clang-tblgen" -DLLVM_HOST_TRIPLE="$TRIPLE" -DLLVM_DEFAULT_TARGET_TRIPLE="$TRIPLE" \
        -DLLVM_BUILD_TOOLS=OFF -DLLVM_BUILD_UTILS=OFF -DLLVM_INCLUDE_UTILS=OFF -DCLANG_BUILD_TOOLS=OFF -DLLD_BUILD_TOOLS=OFF \
        -DLLVM_ENABLE_PLUGINS=OFF -DCLANG_PLUGIN_SUPPORT=OFF -DLLVM_ENABLE_BACKTRACES=OFF -DLLVM_ENABLE_CRASH_OVERRIDES=OFF \
        -DLLVM_ENABLE_PIC=ON -DLLVM_BUILD_LLVM_DYLIB=OFF
    ninja -C "$SRC/llvm-$SDK" -j"$JOBS" clangFrontend clangCodeGen clangDriver lldMachO lldCommon LLVMAArch64CodeGen \
        LLVMAArch64AsmParser LLVMAArch64Desc LLVMAArch64Info clang-resource-headers
    rm -rf "$OUT/llvm" && mkdir -p "$OUT/llvm/lib" "$OUT/llvm/include" "$OUT/llvm/resource"
    # one archive: link order and the list of libraries stop mattering
    xcrun libtool -static -no_warning_for_no_symbols -o "$OUT/llvm/lib/libodyssey_llvm.a" "$SRC/llvm-$SDK"/lib/lib{LLVM,clang,lld}*.a
    for d in llvm clang lld; do
        cp -R "$SRC/llvm-project/$d/include/." "$OUT/llvm/include/"
    done
    (cd "$SRC/llvm-$SDK" && find include tools/clang/include -name '*.h' -o -name '*.inc' -o -name '*.def' | \
        while read -r f; do t=${f#tools/clang/}; t=${t#include/}; mkdir -p "$OUT/llvm/include/$(dirname "$t")"; cp "$f" "$OUT/llvm/include/$t"; done)
    # clang's own headers (stdint.h, arm_neon.h ...): the phone's compiler reads them from the app
    cp -R "$SRC/llvm-$SDK"/lib/clang/*/include "$OUT/llvm/resource/include"
    ls -lh "$OUT/llvm/lib"
}

"${1:?libs, python or llvm}"
