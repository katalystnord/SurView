#!/usr/bin/env bash
#
# Render the application icon's PNG from its SVG.
#
# packaging/surview.svg is the source of the mark and the file INSTALLED for the
# desktop entry. packaging/surview-256.png is what the running window uses, and
# is committed rather than generated at build time: rendering it needs inkscape,
# which is a strange thing to demand of anyone building a DIC application, and
# an icon changes about once a year.
#
# Run this after changing the SVG, and commit both.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if ! command -v inkscape >/dev/null 2>&1; then
    echo "make-icon: inkscape is not installed, and it is what renders the SVG." >&2
    echo "apt install inkscape, or render packaging/surview.svg to" >&2
    echo "packaging/surview-256.png at 256 px square by any other means." >&2
    exit 3
fi

inkscape --export-type=png --export-width=256 --export-height=256 \
         --export-filename="$repo/packaging/surview-256.png" \
         "$repo/packaging/surview.svg"

echo "make-icon: wrote packaging/surview-256.png"

# The logo in the disk image's window is the same drawing.
python3 - "$repo/packaging/surview.svg" "$repo/packaging/macos/dmg-background.svg" <<'PY'
import re, sys
logo = "".join(re.findall(r"<path[^>]*/>", open(sys.argv[1]).read()))
text = open(sys.argv[2]).read()
text, found = re.subn(r"<!-- logo -->.*<!-- end -->", lambda m: "<!-- logo -->" + logo + "<!-- end -->", text)
assert found == 1
open(sys.argv[2], "w").write(text)
PY

# The Mac's icon and its disk image's window: one TIFF with a 1x and a 2x page, as ParaView's.
work="$(mktemp -d "$repo/packaging/icon.XXXXXX")"
trap 'rm -rf "$work"' EXIT
for size in 16 20 24 32 40 48 64 128 256 512 1024; do
    rsvg-convert -w "$size" -o "$work/$size.png" "$repo/packaging/surview.svg"
done
python3 - "$work" "$repo/packaging/macos/SurView.icns" <<'PY'
import sys
from PIL import Image
pictures = [Image.open(f"{sys.argv[1]}/{s}.png").convert("RGBA") for s in (16, 32, 64, 128, 256, 512, 1024)]
pictures[-1].save(sys.argv[2], format="ICNS", append_images=pictures[:-1])
PY
python3 - "$work" "$repo/packaging/windows/surview.ico" <<'PY'
import sys
from PIL import Image
sizes = (16, 20, 24, 32, 40, 48, 64, 128, 256)
pictures = [Image.open(f"{sys.argv[1]}/{s}.png").convert("RGBA") for s in sizes]
pictures[-1].save(sys.argv[2], format="ICO", sizes=[(s, s) for s in sizes], append_images=pictures[:-1])
PY
rsvg-convert -w 500 -h 365 -o "$work/1x.png" "$repo/packaging/macos/dmg-background.svg"
rsvg-convert -w 1000 -h 730 -o "$work/2x.png" "$repo/packaging/macos/dmg-background.svg"
magick \( "$work/1x.png" -set units PixelsPerInch -set density 72 \) \
       \( "$work/2x.png" -set units PixelsPerInch -set density 144 \) \
       -alpha off -compress lzw "$repo/packaging/macos/dmg-background.tiff"
echo "make-icon: wrote packaging/windows/surview.ico, packaging/macos/SurView.icns and dmg-background.tiff"
