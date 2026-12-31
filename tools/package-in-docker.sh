#!/bin/sh
# package-in-docker.sh -- tools/make-deb.sh on a clean Ubuntu 26.04, so that nothing of this
# computer's gets into the package. The result is in dist/deb.
set -eu
# The engine is the checkout beside this one.
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
docker build -q -t surview-deb:26.04 - >/dev/null <<'D'
FROM ubuntu:26.04
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
    git xz-utils unzip curl ca-certificates dpkg-dev debhelper lintian build-essential cmake ninja-build qt6-base-dev \
    libvtk9-dev libvtk9-qt-dev libgl-dev libopencv-dev libeigen3-dev libnanoflann-dev >/dev/null
D
cores=$(nproc); [ "$cores" -le 8 ] || cores=8   # Docker refuses more than there are
docker run --rm --memory 10g --cpus "$cores" --user "$(id -u):$(id -g)" -e HOME=/tmp -e DEB_BUILD_OPTIONS=parallel="$cores" \
    -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0='*' \
    -v "$here:$here" -v "$here/../OpenCorr:$(realpath "$here/../OpenCorr"):ro" -w "$here" surview-deb:26.04 tools/make-deb.sh
