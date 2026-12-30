#!/usr/bin/env bash
#
# Render the tools' icons from resources/icons/*/*.svg, and list them for Qt.
#
# PNG for the reason src/surview.qrc gives: Qt reads SVG only where its SVG plugin
# is installed. Committed, so that a build needs no renderer. Run after adding or
# changing an SVG, and commit the lot. Needs rsvg-convert (librsvg2-bin).
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/../resources/icons"
command -v rsvg-convert >/dev/null || { echo "make-tool-icons: rsvg-convert is not installed" >&2; exit 3; }

rm -f png/*.png
{
    echo '<!-- Written by tools/make-tool-icons.sh. -->'
    echo '<RCC>'
    echo '  <qresource prefix="/icons">'
    for svg in */*.svg; do
        name=$(basename "$svg" .svg)
        for size in 16 24 48 96; do
            rsvg-convert -w "$size" -h "$size" "$svg" -o "png/$name-$size.png"
            echo "    <file alias=\"$name-$size.png\">png/$name-$size.png</file>"
        done
    done
    echo '  </qresource>'
    echo '</RCC>'
} > icons.qrc
echo "make-tool-icons: $(ls */*.svg | wc -l) icons"
