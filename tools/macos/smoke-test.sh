#!/bin/bash
# smoke-test.sh -- SurView.app run as a user's Mac would run it: the build's libraries moved out of reach
# first, so only what the app carries can load. It says its version, opens an example and stays open, carries
# its licenses and icon, its signature holds, and no file in it asks for a newer macOS than the app says.
# It does not press Run: that the engine measures right on a Mac is held by the test suite.
#
#   tools/macos/smoke-test.sh SurView.app [HIDE_DIR]        SMOKE_PICTURE=file.png keeps the screen's picture
#
# HIDE_DIR, if given, is moved aside while the app runs and put back after.
set -euo pipefail
app="$(cd "$1" && pwd)"
hide="${2:-}"
contents="$app/Contents"

fail() { echo "FAIL: $*"; exit 1; }

if [ -n "$hide" ]; then
    mv "$hide" "$hide.away"
    trap 'mv "$hide.away" "$hide"' EXIT
fi
unset DYLD_LIBRARY_PATH DYLD_FALLBACK_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH

version="$("$contents/MacOS/SurView" --version)"
[[ "$version" =~ ^SurView ]] || fail "--version said: $version"
echo "ok: $version"

for f in Info.plist Resources/qt.conf PlugIns/platforms/libqcocoa.dylib \
         Frameworks/libwgpu_native.dylib share/surview/examples/synthetic/ground_truth.json \
         share/doc/surview/LICENSE share/doc/libraries/libopencv/package.txt; do
    [ -e "$contents/$f" ] || fail "no $f"
done
codesign --verify --strict "$app" || fail "the signature does not hold"
echo "ok: the plugins and the licenses are in place; the ad hoc signature holds"
icon="$(/usr/libexec/PlistBuddy -c "Print :CFBundleIconFile" "$contents/Info.plist")"
[ "$(head -c 4 "$contents/Resources/$icon")" = icns ] || fail "Resources/$icon is not an icon"
echo "ok: the app's icon, Resources/$icon"

# LC_BUILD_VERSION's minos, or the older LC_VERSION_MIN_MACOSX's version
says="$(/usr/libexec/PlistBuddy -c "Print :LSMinimumSystemVersion" "$contents/Info.plist")"
needs="$(find "$contents" -type f \( -name '*.dylib' -o -path '*/MacOS/*' \) -exec otool -l {} + \
    | awk '/cmd LC_VERSION_MIN_MACOSX/{v=1} /minos /{print $2} v && /version /{print $2; v=0}' | sort -V | tail -1)"
echo "the app says macOS $says; its files need $needs"
[ "$(printf '%s\n%s\n' "$says" "$needs" | sort -V | tail -1)" = "$says" ] || [ "$says.0" = "$needs" ] \
    || fail "Info.plist says macOS $says, but a file in the app needs $needs"

picture="${SMOKE_PICTURE:-$(mktemp -d)/window.png}"
examples="$contents/share/surview/examples/synthetic"
"$contents/MacOS/SurView" "$examples/tension_00.tif" "$examples/tension_01.tif" &
window=$!
sleep 15
screencapture -x "$picture" || echo "no picture could be taken"
kill -0 "$window" 2>/dev/null || { wait "$window" || true; fail "the window ended by itself"; }
kill "$window"; wait "$window" 2>/dev/null || true
echo "ok: the window opened with an example and stayed open for 15 s"
