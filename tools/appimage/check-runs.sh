#!/usr/bin/env bash
# Does the packaged SurView work on somebody else's computer?
#
#   tools/appimage/check-runs.sh dist/SurView-0.1.0-x86_64.AppImage [folder for screenshots]
#
# Starts it on bare systems with nothing but a screen and the system's own graphics,
# opens the example "Tension", measures it, and looks at the picture.
#
# ⚑ "--version" is not enough. The first package made in the container answered
# that and opened a black window: only the pixels tell.
set -euo pipefail
image="$(realpath "$1")"
[ -x "$image" ] || { echo "$image is not executable; a downloaded one has to be made so: chmod +x" >&2; exit 1; }
out="$(mkdir -p "${2:-$(dirname "$image")/check}" && realpath "${2:-$(dirname "$image")/check}")"

inside='
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq >/dev/null
apt-get install -y -qq --no-install-recommends xvfb xdotool imagemagick openbox libgl1 libegl1 \
    libgl1-mesa-dri libfontconfig1 fonts-dejavu-core >/dev/null 2>&1
export HOME=/tmp/home APPIMAGE_EXTRACT_AND_RUN=1 DISPLAY=:9 LIBGL_ALWAYS_SOFTWARE=1
mkdir -p "$HOME"
Xvfb :9 -screen 0 1600x1000x24 >/dev/null 2>&1 &
# openbox gives up where the screen is not there yet, and without it no window is given a key.
for i in $(seq 60); do xdotool getdisplaygeometry >/dev/null 2>&1 && break; sleep 0.5; done
openbox >/dev/null 2>&1 &
(cd /tmp && /SurView.AppImage --appimage-extract "usr/share/surview/examples/synthetic/tension_*" >/dev/null)
/SurView.AppImage /tmp/squashfs-root/usr/share/surview/examples/synthetic/tension_0[01].tif > /tmp/log 2>&1 &
for i in $(seq 40); do xdotool search --name "SurView DIC" >/dev/null 2>&1 && break; sleep 0.5; done
sleep 4
import -window root /tmp/start.png
# By its key and not by a place on the screen, which changes whenever the toolbars do.
xdotool key F5; sleep 14
import -window root /tmp/measured.png
# The middle of the picture: a gray photograph before, and the colors of a map after.
hues() { convert "$1" -crop 420x260+520+190 +repage -colorspace HSB -channel G -separate -threshold 15% -format "%[fx:round(100*mean)]" info:; }
echo "$(hues /tmp/start.png) $(hues /tmp/measured.png) $(identify -format %k /tmp/start.png) $(grep -c "Unrecognized OpenGL" /tmp/log)" > /tmp/seen
cat /tmp/log >&2
cat /tmp/seen
base64 -w0 /tmp/measured.png
'
check() {
    local name="${1/:/-}" text
    text="$(docker run --rm --shm-size=1g -v "$image:/SurView.AppImage:ro" "$1" bash -c "$inside" 2> "$out/$name.log")" \
        || { echo "$1: did not run, see $out/$name.log"; return 1; }
    echo "$text" | tail -1 | base64 -d > "$out/$name.png"
    read -r before after colors refused <<< "$(echo "$text" | head -1)"
    if [ "$colors" -lt 1000 ] || [ "$refused" -gt 0 ] || [ "$after" -lt $((before + 10)) ]; then
        echo "$1: NOT WORKING ($colors colors at the start, map over $after% of the picture)"; return 1
    fi
    echo "$1: opens and measures"
}
failed=0; jobs=()
for system in ubuntu:22.04 debian:12 ubuntu:24.04; do check "$system" & jobs+=($!); done
for job in "${jobs[@]}"; do wait "$job" || failed=1; done
exit $failed
