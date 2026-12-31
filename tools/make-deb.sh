#!/bin/sh
# make-deb.sh -- SurView's .deb and its source package, from the commit checked
# out (packaging/debian), for Ubuntu 26.04 and newer: the first whose VTK is built
# with Qt 6. Qt, VTK and OpenCV come from the system; the engine is taken at its pin
# from the OpenCorr checkout beside this one, or from GitHub, and goes into the source package.
#
# Usage: tools/make-deb.sh [output-dir]     (tools/package-in-docker.sh for a clean system)
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out=${1:-"$here/dist/deb"}
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)
version=$(sed -n 's/^project(SurView VERSION \([0-9.]*\).*/\1/p' "$here/CMakeLists.txt")
build="$here/build-deb"
src="$build/surview-$version"

grep -q "^surview ($version-" "$here/packaging/debian/changelog" || {
    echo "make-deb: packaging/debian/changelog has no entry for $version" >&2
    exit 1
}
if [ -n "$(git -C "$here" status --porcelain --untracked-files=no)" ]; then
    echo "make-deb: the tree has uncommitted changes; the package is made from HEAD only" >&2
fi

rm -rf "$build"
mkdir -p "$build"
git -C "$here" archive --format=tar --prefix="surview-$version/" HEAD | tar xf - -C "$build"
. "$here/cmake/opencorr.pin"
engine=${SURVIEW_OPENCORR:-"$here/../OpenCorr"}
if ! git -C "$engine" cat-file -e "$SURVIEW_OPENCORR_PIN^{commit}" 2>/dev/null; then
    engine="$build/engine"
    git clone -q --filter=blob:none "$SURVIEW_OPENCORR_REMOTE" "$engine"
fi
# What the build and its license texts need, and none of the engine's photographs and manuals.
git -C "$engine" archive --format=tar --prefix="surview-$version/OpenCorr/" "$SURVIEW_OPENCORR_PIN" \
    CMakeLists.txt LICENSE THIRD-PARTY-LICENSES.md src deps tools | tar xf - -C "$build"
"$src/OpenCorr/tools/fetch-wgpu-native.sh" linux-x86_64 "$src/wgpu-native"
tar cJf "$build/surview_$version.orig.tar.xz" -C "$build" "surview-$version"
cp -a "$here/packaging/debian" "$src/debian"

(cd "$src" && dpkg-buildpackage --no-sign >"$build/build.log" 2>&1) || {
    tail -40 "$build/build.log" >&2
    echo "make-deb: dpkg-buildpackage failed; all of it in $build/build.log" >&2
    exit 1
}
if command -v lintian >/dev/null; then
    lintian --info "$build"/surview_"$version"-*.changes >"$build/lintian.log" 2>&1 || true
    echo "lintian: $(grep -c '^E:' "$build/lintian.log") errors, $(grep -c '^W:' "$build/lintian.log") warnings ($build/lintian.log)"
fi
cp "$build"/*.deb "$build"/*.dsc "$build"/*.tar.* "$out/"
ls -l "$out"
