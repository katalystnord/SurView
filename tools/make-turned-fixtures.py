#!/usr/bin/env python3
"""The tests/fixtures/turned_* images: one picture whose files ask to be shown
turned, or not at all. Written by Pillow. Run from the repository root.
"""
from PIL import Image

ORIENTATION = 0x0112

picture = Image.open("tests/fixtures/shift_reference.tif").convert("L").crop((0, 0, 60, 40))
picture.save("tests/fixtures/turned_not.png")
for orientation, kind in ((6, "jpg"), (3, "tif"), (8, "png")):
    path = f"tests/fixtures/turned_{orientation}.{kind}"
    exif = Image.Exif()
    exif[ORIENTATION] = orientation
    if kind == "tif":
        picture.save(path, tiffinfo={ORIENTATION: orientation})
    elif kind == "jpg":
        picture.save(path, quality=100, subsampling=0, exif=exif)
    else:
        picture.save(path, exif=exif)
