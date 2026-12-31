#!/bin/bash
# dmg-test.sh -- SurView's disk image as a user gets it:
# mounted, it holds SurView.app and a
# link to Applications, in a window laid out by Finder over its
# background (packaging/macos/dmg-setup.scpt); the app is copied out of it, as a user drags it,
# and that copy passes smoke-test.sh; the image is then let go.
#
#   tools/macos/dmg-test.sh PACKAGES [HIDE_DIR]
#
# PACKAGES holds cpack's SurView-*-macos-*.dmg; HIDE_DIR as for
# smoke-test.sh.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dmgs=("$1"/SurView-*-macos-*.dmg)
[ "${#dmgs[@]}" -eq 1 ] && [ -f "${dmgs[0]}" ] || { echo "FAIL: expected one .dmg in $1"; exit 1; }
dmg="${dmgs[0]}"
echo "the disk image: $(basename "$dmg") ($(du -m "$dmg" | cut -f1) MB)"

mnt="$(mktemp -d)"
hdiutil attach "$dmg" -nobrowse -readonly -mountpoint "$mnt" > /dev/null
trap 'hdiutil detach "$mnt" > /dev/null || true' EXIT
[ -d "$mnt/SurView.app" ] || { ls -la "$mnt"; echo "FAIL: no SurView.app in the image"; exit 1; }
[ "$(readlink "$mnt/Applications")" = "/Applications" ] || { ls -la "$mnt"; echo "FAIL: no link to Applications"; exit 1; }
echo "ok: the image holds SurView.app and a link to Applications"
# The window as dmg-setup.scpt laid it out: Finder's record of it, and
# the background.
[ -s "$mnt/.DS_Store" ] || { ls -la "$mnt"; echo "FAIL: no .DS_Store: the window was not laid out"; exit 1; }
[ -s "$mnt/.background/background.tiff" ] || { ls -la "$mnt" "$mnt/.background" || true; echo "FAIL: no background"; exit 1; }
echo "ok: the window is laid out: .DS_Store and .background/background.tiff"

copy="$(mktemp -d)"
ditto "$mnt/SurView.app" "$copy/SurView.app"
hdiutil detach "$mnt" > /dev/null
trap - EXIT
"$here/smoke-test.sh" "$copy/SurView.app" "${2:-}"
rm -rf "$copy"
