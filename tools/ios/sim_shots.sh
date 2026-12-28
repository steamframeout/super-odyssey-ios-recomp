#!/bin/bash
# Pictures of the app in the iPhone simulator: sim_shots.sh <SuperOdyssey.app> <folder>. The setup pages (ODYSSEY_IOS_PAGE, runtime/
# ios/wizard.m) and the touch controls (page 5) on iPhone Duo, or the newest iPhone there is. No game files needed.
set -uo pipefail
APP=$1; OUT=$2; mkdir -p "$OUT"
xcrun simctl list devicetypes | grep -i iphone | tail -12
DEV=$(xcrun simctl list devicetypes | grep -i "iPhone Duo" | tail -1 | sed 's/.*(\(com[^)]*\)).*/\1/')
[ -n "$DEV" ] || DEV=$(xcrun simctl list devicetypes | grep -i "iPhone.*Pro Max" | tail -1 | sed 's/.*(\(com[^)]*\)).*/\1/')
xcrun simctl list runtimes | grep -i '^iOS'
ID=
for RT in $(xcrun simctl list runtimes | grep -i '^iOS' | sed 's/.* - //; s/ .*//' | tail -r); do  # (the newest that has this phone)
    ID=$(xcrun simctl create odyssey "$DEV" "$RT") && break
done
echo "device $DEV, runtime $RT"
[ -n "$ID" ] || exit 1
xcrun simctl boot "$ID" && xcrun simctl bootstatus "$ID" -b | tail -2
xcrun simctl help 2>&1 | grep -iE "hinge|fold|display|orient|io " || true
xcrun simctl io "$ID" enumerate | head -60
xcrun simctl install "$ID" "$APP" || exit 1
B=$(plutil -extract CFBundleIdentifier raw "$APP/Info.plist")
DATA=$(xcrun simctl get_app_container "$ID" "$B" data)
ok=0
shot() {  # iPhone Duo has two displays (1 the outer, 3 the inner one): both, or the only one there is
    xcrun simctl io "$ID" screenshot --type=png "$OUT/$1.png" 2>/dev/null && return
    xcrun simctl io "$ID" screenshot --display=3 --type=png "$OUT/$1-inner.png" || ok=1
    xcrun simctl io "$ID" screenshot --display=1 --type=png "$OUT/$1-outer.png" || ok=1
}
for p in 0 1 2 3 5 6; do
    SIMCTL_CHILD_ODYSSEY_IOS_PAGE=$p xcrun simctl launch --terminate-running-process "$ID" "$B" || ok=1
    sleep 8
    shot "page$p"
    if [ $p -ge 5 ]; then  # leave the app and come back: the picture and the controls have to be where they were
        xcrun simctl launch "$ID" com.apple.Preferences; sleep 5
        xcrun simctl launch "$ID" "$B"; sleep 5
        shot "page$p-back"
        echo "--- page $p"; grep "test:" "$DATA/Documents/SuperOdysseyRecomp.log"
    fi
    cp "$DATA/Documents/SuperOdysseyRecomp.log" "$OUT/page$p.log" 2>/dev/null
done
cat "$OUT/page0.log" | head -40
find ~/Library/Logs/DiagnosticReports -name 'SuperOdyssey*' -exec cp {} "$OUT/" \; 2>/dev/null
ls "$OUT"
xcrun simctl delete "$ID" 2>/dev/null
exit $ok
