#!/bin/bash
# check-deb.sh PACKAGE.deb [picture.png] -- as a user has it: installed on an Ubuntu 26.04 with
# nothing else on it, it opens an example, measures it, and goes away again.
#
# ⚑ As with the AppImage (tools/appimage/check-runs.sh), the picture is looked at: a program that
# answers --version can still open a black window.
set -euo pipefail
deb=$(realpath "$1"); shot=${2:-"$(dirname "$deb")/measured.png"}
name=surview-check-$$
docker run -d --rm --name "$name" --memory 6g --shm-size=1g ubuntu:26.04 sleep 900 >/dev/null
trap 'docker rm -f "$name" >/dev/null' EXIT
docker cp -q "$deb" "$name:/tmp/surview.deb"
docker exec -e DEBIAN_FRONTEND=noninteractive "$name" bash -euc '
    apt-get update -qq
    apt-get install -y -qq --no-install-recommends /tmp/surview.deb >/tmp/apt.log 2>&1 || { tail -20 /tmp/apt.log; exit 1; }
    SurView --version
    ! ldd /usr/bin/SurView | grep "not found"
    test -e /usr/lib/surview/libwgpu_native.so
    apt-get install -y -qq --no-install-recommends xvfb xdotool imagemagick openbox libgl1-mesa-dri fonts-dejavu-core >/dev/null 2>&1
    export HOME=/tmp/home DISPLAY=:9 LIBGL_ALWAYS_SOFTWARE=1; mkdir -p $HOME
    Xvfb :9 -screen 0 1600x1000x24 >/dev/null 2>&1 & sleep 1
    openbox >/dev/null 2>&1 &
    SurView /usr/share/surview/examples/synthetic/tension_0[01].tif >/tmp/log 2>&1 &
    for i in $(seq 40); do xdotool search --name "SurView DIC" >/dev/null 2>&1 && break; sleep 0.5; done
    sleep 4; import -window root /tmp/start.png
    # F5 by its place on the keyboard: by its name, xdotool sends Alt+F5 on 26.04
    xdotool key 71; sleep 14; import -window root /tmp/measured.png
    hues() { convert "$1" -crop 420x260+520+190 +repage -colorspace HSB -channel G -separate -threshold 15% -format "%[fx:round(100*mean)]" info:; }
    before=$(hues /tmp/start.png); after=$(hues /tmp/measured.png)
    echo "a map over $before% of the picture before, $after% after"
    [ "$after" -ge $((before + 10)) ] || { cat /tmp/log; exit 1; }
    pkill SurView || true
    apt-get remove -y -qq surview >/dev/null 2>&1; test ! -e /usr/bin/SurView' && ok=1 || ok=0
docker cp -q "$name:/tmp/measured.png" "$shot" 2>/dev/null || true
[ "$ok" = 1 ] || { echo "NOT WORKING; the window is in $shot"; exit 1; }
echo "installs, opens, measures and goes; the window is in $shot"
