#!/bin/bash
# build/SuperOdyssey-iOS.ipa from `make IOS=1` and `make IOS=1 ios-builder` (docs/ios.md). Unsigned but for an ad-hoc
# signature that carries the entitlements a signing app copies. No game file and no game code goes in: checked below.
#   package.sh [sim]      sim: build/ios-sim/SuperOdyssey.app for the simulator (without the builder if there is none)
set -euo pipefail
cd "$(dirname "$0")/../.."
SIM=${1:-}
D=build/ios${SIM:+-sim}
APP=$D/SuperOdyssey.app
VERSION=$(sed -n 's/^#define APP_VERSION "\(.*\)"/\1/p' runtime/version.h)
rm -rf "$APP" && mkdir -p "$APP/Frameworks" "$APP/gamelib-src" "$APP/lang" "$APP/licenses"
BUILD=${GITHUB_RUN_NUMBER:-$(git rev-list --count HEAD)}  # (tells two builds of one version apart: Display > iPhone screen)
sed -e "s/@VERSION@/$VERSION/g" -e "s/@BUILD@/$BUILD/" -e "s/@PLATFORM@/$([ "$SIM" ] && echo iPhoneSimulator || echo iPhoneOS)/" ios/Info.plist > "$APP/Info.plist"
# what the SDK writes for Xcode's apps: iOS decides by it how much of iPhone Duo's displays the app gets
SDK=$([ "$SIM" ] && echo iphonesimulator || echo iphoneos)
SDKV=$(xcrun --sdk $SDK --show-sdk-version)
for kv in "DTSDKName=$SDK$SDKV" "DTPlatformVersion=$SDKV" "DTPlatformName=$SDK" "DTXcode=$(xcodebuild -version | sed -n 's/Xcode \([0-9]*\)\.\([0-9]*\).*/\1\20/p')"; do
    plutil -insert "${kv%%=*}" -string "${kv#*=}" "$APP/Info.plist"
done
awk -v v="$SDKV" 'BEGIN { split(v, a, "."); exit !(a[1] > 27 || (a[1] == 27 && a[2] >= 1)) }' || { echo "iOS SDK $SDKV: iPhone Duo needs an app built with 27.1 or later"; exit 1; }
cp "$D/app/SuperOdysseyRecomp" "$APP/SuperOdyssey"
strip -S "$APP/SuperOdyssey"  # (the names stay: the game code finds the runtime by them)
if nm "$APP/SuperOdyssey" | grep ' _f_70' >/dev/null; then echo "game code is linked in"; exit 1; fi
cp runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/gamelib.h tools/gamelib_entry.c runtime/hle/hle_symbols.txt runtime/hle/hot_functions.txt "$APP/gamelib-src/"
python3 tools/hle_funcs.py runtime "$APP/gamelib-src/hle_funcs.txt"
cp third_party/imgui/misc/fonts/Roboto-Medium.ttf runtime/nvn/vulkan/known_programs.txt "$APP/"
cp runtime/ui/lang/*.txt "$APP/lang/"
cp docs/icon/icon_512.png "$APP/icon.png"
sips -z 120 120 docs/icon/icon_512.png --out "$APP/AppIcon60x60@2x.png" >/dev/null
sips -z 180 180 docs/icon/icon_512.png --out "$APP/AppIcon60x60@3x.png" >/dev/null
sips -z 152 152 docs/icon/icon_512.png --out "$APP/AppIcon76x76@2x~ipad.png" >/dev/null
L=$APP/licenses
cp LICENSE "$L/SuperOdysseyRecomp-MIT.txt"; cp third_party/imgui/LICENSE.txt "$L/Dear-ImGui-MIT.txt"; cp third_party/smaa/LICENSE.txt "$L/SMAA-MIT.txt"
cp third_party/ryujinx/LICENSE.txt "$L/Ryujinx-MIT.txt"; cp third_party/imgui/misc/fonts/Roboto-LICENSE.txt "$L/Roboto-Apache-2.0.txt"
cp ios/licenses/*.txt "$L/"
if [ -d "$D/OdysseyBuilder.framework" ]; then
    cp -R "$D/OdysseyBuilder.framework" "$APP/Frameworks/"
    tools/ios/builder_home.sh "$APP/builder" "$D/llvm/resource/include" "$D/python/python314.zip"
elif [ -z "$SIM" ]; then echo "no OdysseyBuilder.framework: make IOS=1 ios-builder"; exit 1; fi
xattr -cr "$APP"
[ ! -d "$APP/Frameworks/OdysseyBuilder.framework" ] || codesign --force --sign - "$APP/Frameworks/OdysseyBuilder.framework"
# (the simulator's Mac refuses to start an ad-hoc signed app that asks for these; it doesn't need them)
if [ "$SIM" ]; then codesign --force --sign - "$APP"; else codesign --force --sign - --entitlements ios/Entitlements.plist "$APP"; fi
codesign -d --entitlements - "$APP" 2>/dev/null | grep -c kernel || true
[ -z "$SIM" ] || { echo "$APP"; exit 0; }
rm -rf "$D/ipa" && mkdir -p "$D/ipa/Payload" && cp -R "$APP" "$D/ipa/Payload/"
rm -f build/SuperOdyssey-iOS.ipa && (cd "$D/ipa" && zip -qr9 ../../SuperOdyssey-iOS.ipa Payload)
# nothing of the game's
if unzip -l build/SuperOdyssey-iOS.ipa | grep -iE 'romfs|exefs|\.nso|\.nca|\.nsp|\.xci|prod\.keys|odyssey_game\.dylib'; then echo "a game file is in the IPA"; exit 1; fi
ls -lh build/SuperOdyssey-iOS.ipa
