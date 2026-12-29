#!/usr/bin/env bash
#
# Build SurView as a single-file AppImage.
#
# WHY THIS EXISTS. Every other DIC tool a working scientist might reach for
# ships something they can download and run. We shipped a build: clone two
# repositories, install Qt, VTK, OpenCV and Eigen, and configure CMake.
# That is a reasonable thing to ask of a contributor and an unreasonable thing
# to ask of the colleague they want to hand the tool to, which is the person
# this project exists for.
#
# ⚑ AN APPIMAGE BUNDLES ITS LIBRARIES, WHICH IS THE WHOLE POINT AND ALSO THE
# WHOLE COST. SurView links VTK 9.5 and OpenCV 4.10; a .deb could name them as
# dependencies and would then install only on distributions carrying those exact
# major versions, which is a small and shrinking set. The AppImage carries them,
# so it runs on a machine that has never heard of VTK. The price is a large
# file and a bundle that has to be rebuilt to pick up a security fix in any
# library inside it - both accepted deliberately, and stated in the release
# notes rather than left for someone to discover.
#
# ⚑ PROVENANCE TRAVELS WITH THE BINARY. SURVIEW_OPENCORR_PIN is compiled in and
# every exported .vtu states it, so a package built against a checkout that is
# not the pin would produce files claiming an engine that never measured them.
# This script reports the pin and the engine's actual HEAD, and refuses to
# package when they differ unless it is told to go ahead anyway.
#
# Usage:
#   tools/make-appimage.sh [--opencorr <path>] [--allow-engine-drift]
#   tools/make-appimage.sh --stage-only   # build and stage AppDir, package nothing
#   tools/make-appimage.sh --release      # in a Debian 12 container: what to hand out
#
# ⚑ ONLY --release MAKES A PACKAGE FOR OTHER PEOPLE. An AppImage does not carry the
# C library, so one built here starts only on a system as new as this one, and it
# carries whatever this distribution's OpenCV drags in, GPL libraries among them.
# See tools/appimage/Dockerfile. The first time takes about ten minutes more, for
# building VTK and OpenCV; docker keeps them.
#
# Output: dist/SurView-<version>-x86_64.AppImage
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${SURVIEW_PACKAGE_BUILD:-$repo/build-appimage}"
appdir="$build/AppDir"
dist="$repo/dist"

opencorr="$repo/../OpenCorr"
allow_drift=0
# Everything except the final packaging step. It exists so the half of this
# script that can go wrong quietly -- what ends up in the staged tree, and
# whether the application can find its own examples from there -- can be run and
# checked on a machine without the AppImage tooling installed.
stage_only=0
release=0
passed=("$@")
while [ $# -gt 0 ]; do
    case "$1" in
        --opencorr) opencorr="$2"; shift 2 ;;
        --allow-engine-drift) allow_drift=1; shift ;;
        --stage-only) stage_only=1; shift ;;
        --release) release=1; shift ;;
        -h|--help) sed -n '3,38p' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

# --- the same again, on an older system ------------------------------------
if [ "$release" -eq 1 ]; then
    command -v docker >/dev/null 2>&1 || { echo "make-appimage: --release needs docker" >&2; exit 3; }
    opencorr="$(cd "$opencorr" && pwd)"
    docker build -t surview-appimage "$repo/tools/appimage"
    rest=()
    for argument in "${passed[@]}"; do [ "$argument" = --release ] || rest+=("$argument"); done
    # Both checkouts at their own paths, and the files made ours.
    exec docker run --rm --user "$(id -u):$(id -g)" --env HOME=/tmp \
        --env SURVIEW_PACKAGE_BUILD="$repo/build-release" --env SURVIEW_RELEASE=1 \
        --volume "$repo:$repo" --volume "$opencorr:$opencorr" --workdir "$repo" \
        surview-appimage tools/make-appimage.sh "${rest[@]}"
fi

# --- the tools this needs, named outright ----------------------------------
# Named rather than worked around: an AppImage built by some other route is not
# the artefact this script claims to produce, and a silent substitution is how a
# release ends up differing from what its instructions describe.
missing=()
[ "$stage_only" -eq 1 ] || command -v linuxdeploy >/dev/null 2>&1 || missing+=("linuxdeploy (https://github.com/linuxdeploy/linuxdeploy/releases)")
[ "$stage_only" -eq 1 ] || command -v linuxdeploy-plugin-qt >/dev/null 2>&1 || missing+=("linuxdeploy-plugin-qt (https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases)")
[ "$stage_only" -eq 1 ] || command -v patchelf >/dev/null 2>&1 || missing+=("patchelf (apt install patchelf)")
if [ ${#missing[@]} -gt 0 ]; then
    echo "make-appimage: the following are needed and were not found:" >&2
    for tool in "${missing[@]}"; do echo "  - $tool" >&2; done
    echo >&2
    echo "linuxdeploy and its Qt plugin are themselves AppImages: download them," >&2
    echo "chmod +x, and put them on PATH under those names." >&2
    exit 3
fi

# --- the engine the package will claim -------------------------------------
pin="$(sed -n 's|^SURVIEW_OPENCORR_PIN=||p' "$repo/cmake/opencorr.pin")"
head="$(git -C "$opencorr" rev-parse HEAD 2>/dev/null || echo unknown)"
echo "make-appimage: engine pin  $pin"
echo "make-appimage: engine HEAD $head  ($opencorr)"
if [ "$pin" != "$head" ]; then
    if [ "$allow_drift" -eq 0 ]; then
        echo >&2
        echo "make-appimage: the engine checkout is not the commit this build is" >&2
        echo "pinned to. Every field this package exports would state a commit it" >&2
        echo "was not measured by. Check the engine out at the pin, update the pin," >&2
        echo "or pass --allow-engine-drift if you know what you are doing." >&2
        exit 4
    fi
    echo "make-appimage: WARNING packaging against an engine that is not the pin"
fi

# --- build, Release ---------------------------------------------------------
# Release rather than the default: the debug build is around forty times slower
# on a real correlation, which is the difference between a tool and a demo.
cmake -S "$repo" -B "$build" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DSURVIEW_OPENCORR_DIR="$opencorr" \
      -DSURVIEW_BUILD_TESTS=OFF
cmake --build "$build" -j"$(nproc)"

rm -rf "$appdir"
DESTDIR="$appdir" cmake --install "$build" --prefix /usr

# The library a graphics card is reached through: looked for when a run asks for one, never
# linked, so nothing here would notice if it were missing.
"$opencorr/tools/fetch-wgpu-native.sh" linux-x86_64 "$build/wgpu-native"
install -D "$build/wgpu-native/libwgpu_native.so" "$appdir/usr/lib/libwgpu_native.so"
install -D -m 644 -t "$appdir/usr/share/doc/wgpu-native" "$build"/wgpu-native/LICENSE.*

# --- what the package must contain, checked before it is sealed -------------
# ⚑ A missing example folder is invisible until a first-time reader opens the
# menu and finds nothing there, which is exactly the person this package is for.
for required in \
    "$appdir/usr/bin/SurView" \
    "$appdir/usr/share/applications/surview.desktop" \
    "$appdir/usr/share/icons/hicolor/scalable/apps/surview.svg" \
    "$appdir/usr/share/surview/examples/synthetic/ground_truth.json" \
    "$appdir/usr/share/surview/examples/real"
do
    if [ ! -e "$required" ]; then
        echo "make-appimage: the staged tree is missing $required" >&2
        exit 5
    fi
done

if [ "$stage_only" -eq 1 ]; then
    echo
    echo "make-appimage: staged $appdir"
    echo "make-appimage: run it with $appdir/usr/bin/SurView"
    exit 0
fi

version="$(sed -n 's/.*project(SurView VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")"
mkdir -p "$dist"

# The Qt plugin brings the platform, image-format and style plugins the binary
# loads at run time rather than links against -- including the SVG image format,
# without which the window icon silently draws nothing.
export QMAKE="${QMAKE:-/usr/lib/qt6/bin/qmake6}"
export EXTRA_QT_PLUGINS="${EXTRA_QT_PLUGINS:-svg;imageformats}"
export LDAI_OUTPUT="SurView-$version-x86_64.AppImage"
# ⚑ Only when there is one. Exported empty, this reaches appimagetool as -u ""
# and the whole packaging step fails at the very last instruction with "the
# provided updateinformation is not in a recognized format" -- after the
# squashfs has been built, so it looks like a packaging failure rather than an
# argument nobody meant to pass. Set it in the environment to publish an
# update channel; leave it unset and the AppImage simply carries none.
if [ -z "${LDAI_UPDATE_INFORMATION:-}" ]; then
    unset LDAI_UPDATE_INFORMATION
fi

cd "$dist"
rm -f "$LDAI_OUTPUT"
# linuxdeploy brings the notices of the distribution's libraries, and not of the
# two built from source.
if [ -d /opt/deps/share/licenses ]; then
    cp -r /opt/deps/share/licenses/* "$appdir/usr/share/doc/"
fi
linuxdeploy --appdir "$appdir" \
            --desktop-file "$appdir/usr/share/applications/surview.desktop" \
            --icon-file "$appdir/usr/share/icons/hicolor/scalable/apps/surview.svg" \
            --plugin qt

# ⚑ libOpenGL.so.0 is left out as something every desktop has, and a bare Ubuntu 22.04
# with working graphics has not: SurView did not start there. Carrying ours made
# it start with a black window, since it was newer than the system's own half of it.
# libGL.so.1 offers the same calls and is on every machine with a screen.
find "$appdir/usr" -type f \( -name '*.so*' -o -name SurView \) -print0 | while IFS= read -r -d '' file; do
    if patchelf --print-needed "$file" 2>/dev/null | grep -qx libOpenGL.so.0; then
        patchelf --replace-needed libOpenGL.so.0 libGL.so.1 "$file"
    fi
done
linuxdeploy --appdir "$appdir" --output appimage

# --- what it asks of the machine, and what it carries -----------------------
needs="$(find "$appdir/usr" -type f \( -name '*.so*' -o -name SurView \) -exec objdump -T {} + 2>/dev/null \
         | grep -o 'GLIBC_2\.[0-9]*' | sort -uV | tail -1)"
echo "make-appimage: needs $needs or newer"
# A library under the GPL puts the package as a whole under it, whatever SurView's own
# license. These arrive through a distribution's OpenCV, its GDAL and its libtiff, for
# nothing. The engine itself used FFTW until 2026-12-25.
gpl="$(find "$appdir/usr/lib" -name 'libpoppler*' -o -name 'libmysqlclient*' -o -name 'libmariadb*' \
       -o -name 'libspatialite*' -o -name 'librttopo*' -o -name 'libfyba*' -o -name 'libQt6Charts*' -o -name 'libfftw3*' -o -name 'libjbig*' | sort)"
if [ -n "$gpl" ]; then
    echo "make-appimage: NOT FOR HANDING OUT, it carries GPL libraries:" >&2
    echo "$gpl" | sed 's|.*/|  |' >&2
    if [ -n "${SURVIEW_RELEASE:-}" ]; then
        rm -f "$LDAI_OUTPUT"
        exit 6
    fi
fi

echo
echo "make-appimage: wrote $dist/$LDAI_OUTPUT"
echo "make-appimage: engine $pin"
