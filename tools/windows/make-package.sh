#!/usr/bin/env bash
#
# SurView for Windows, as a folder in a zip file: unpack it anywhere, start bin\SurView.exe.
#
#   tools/windows/make-package.sh --opencorr <path>      in an MSYS2 UCRT64 shell
#
# ⚑ MSYS2'S LIBTIFF READS JBIG, AND JBIG-KIT IS UNDER THE GPL, which would put the whole package under it. So
# libtiff is built here without, from the same release, and takes the place of that one. Of everything else
# SurView loads there (2026-12-27: no FFmpeg, no GDAL) nothing is under the GPL alone.
#
# Output: dist/SurView-<version>-windows-x86_64.zip, and an installer of the same folder, .exe
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
opencorr="$repo/../OpenCorr"
while [ $# -gt 0 ]; do
    case "$1" in
        --opencorr) opencorr="$2"; shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done
[ "${MSYSTEM:-}" = UCRT64 ] || { echo "make-package: run it in an MSYS2 UCRT64 shell" >&2; exit 3; }

# Every exported file names the pin as the engine that measured it.
. "$repo/cmake/opencorr.pin"
head="$(git -C "$opencorr" rev-parse HEAD)"
[ "$head" = "$SURVIEW_OPENCORR_PIN" ] || { echo "make-package: the engine is at $head, not at the pin" >&2; exit 4; }

version="$(sed -n 's/^project(SurView VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")"
build="$repo/build-windows"
name="SurView-$version-windows-x86_64"
stage="$build/$name"
mkdir -p "$build" "$repo/dist"

# --- libtiff without JBIG ---------------------------------------------------
tiff=4.7.2
if [ ! -e "$build/tiff/bin/libtiff-6.dll" ]; then
    curl -sSfL -o "$build/tiff.tar.gz" "https://download.osgeo.org/libtiff/tiff-$tiff.tar.gz"
    echo "672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a  $build/tiff.tar.gz" | sha256sum -c -
    tar xzf "$build/tiff.tar.gz" -C "$build"
    (cd "$build/tiff-$tiff" \
        && ./configure --quiet --prefix="$build/tiff" --disable-jbig --disable-static --enable-shared \
            --disable-docs --disable-tests --disable-contrib --disable-tools \
        && make -s -j"$(nproc)" && make -s install)
fi

# --- SurView ----------------------------------------------------------------
cmake -S "$repo" -B "$build/surview" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSURVIEW_OPENCORR_DIR="$opencorr" -DSURVIEW_BUILD_TESTS=OFF
cmake --build "$build/surview"
rm -rf "$stage"
cmake --install "$build/surview" --prefix "$stage"
strip "$stage/bin/SurView.exe"
for required in bin/SurView.exe share/surview/examples/synthetic/ground_truth.json share/surview/examples/real; do
    [ -e "$stage/$required" ] || { echo "make-package: $required is missing" >&2; exit 5; }
done

# Looked for beside the program when a run asks for the graphics card, and never linked.
"$opencorr/tools/fetch-wgpu-native.sh" windows-x86_64-gnu "$build/wgpu-native"
cp "$build/wgpu-native/wgpu_native.dll" "$stage/bin/"

# --- what it loads ----------------------------------------------------------
# Qt's own parts that are looked for when it runs, then every library any of them names.
plugins="$(qmake6 -query QT_INSTALL_PLUGINS | tr -d '\r')"
for part in platforms/qwindows.dll styles/qmodernwindowsstyle.dll imageformats/qjpeg.dll; do
    if [ -e "$plugins/$part" ]; then
        mkdir -p "$stage/bin/$(dirname "$part")"
        cp "$plugins/$part" "$stage/bin/$part"
    fi
done
[ -e "$stage/bin/platforms/qwindows.dll" ] || { echo "make-package: Qt's window part is missing" >&2; exit 5; }
cp "$build/tiff/bin/libtiff-6.dll" "$stage/bin/"
: > "$build/packages.txt"
while :; do
    added=0
    for file in $(find "$stage/bin" -name '*.dll' -o -name '*.exe'); do
        for needed in $(objdump -p "$file" | sed -n 's/^\s*DLL Name: //p' | tr -d '\r'); do
            # ⚑ Graphics are the computer's own. Where Mesa is installed it lies here under the same name, and
            # SurView would draw everything without the graphics card.
            case "${needed,,}" in opengl32.dll) continue ;; esac
            if [ ! -e "$stage/bin/$needed" ] && [ -e "/ucrt64/bin/$needed" ]; then
                cp "/ucrt64/bin/$needed" "$stage/bin/"
                pacman -Qqo "/ucrt64/bin/$needed" >> "$build/packages.txt"
                added=1
            fi
        done
    done
    [ "$added" -eq 1 ] || break
done
sort -u -o "$build/packages.txt" "$build/packages.txt"

if ls "$stage/bin" | grep -iE '^lib(jbig|fftw|poppler|mysqlclient|mariadb|spatialite|x264|x265|postproc)|^(av|sw)[a-z]+-[0-9]+\.dll|Qt6Charts'; then
    echo "make-package: NOT FOR HANDING OUT, those are under the GPL" >&2
    exit 6
fi

# --- their notices ----------------------------------------------------------
notices="$stage/share/doc/libraries"
mkdir -p "$notices/libtiff"
cp "$build/tiff-$tiff/LICENSE.md" "$notices/libtiff/"
mkdir -p "$notices/wgpu-native"
cp "$build"/wgpu-native/LICENSE.* "$notices/wgpu-native/"
without=""
while read -r package; do
    short="${package#mingw-w64-ucrt-x86_64-}"
    files="$(pacman -Qlq "$package" | grep -E '/share/licenses/.*[^/]$' || true)"
    mkdir -p "$notices/$short"
    pacman -Qi "$package" | grep -E '^(Name|Version|URL|Licenses)' > "$notices/$short/package.txt"
    if [ -n "$files" ]; then
        echo "$files" | while read -r file; do cp "$file" "$notices/$short/"; done
    else
        without="$without $short"
    fi
done < "$build/packages.txt"
echo "make-package: $(wc -l < "$build/packages.txt") packages; no license text of their own in:${without:- none}"

(cd "$build" && rm -f "$repo/dist/$name.zip" && zip -qr "$repo/dist/$name.zip" "$name")

rm -rf "$build/installer"
cmake -S "$repo/packaging/windows" -B "$build/installer" -G Ninja \
    -DSTAGE="$(cygpath -m "$stage")" -DVERSION="$version"
(cd "$build/installer" && cpack -G NSIS) || { cat "$build"/installer/_CPack_Packages/*/NSIS/NSISOutput.log; exit 7; }
mv "$build/installer/$name.exe" "$repo/dist/"
ls -la "$repo/dist/"
