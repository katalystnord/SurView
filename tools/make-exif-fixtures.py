#!/usr/bin/env python3
"""The tests/fixtures/taken_* images: tiny pictures whose capture time is known.

Written by Pillow, so SurView's own EXIF reader is checked against another
program's writer. Each is lopsided on purpose: container, byte order, fraction
and UTC offset all differ. Run from the repository root.
"""
from PIL import Image
from PIL.TiffImagePlugin import ImageFileDirectory_v2

DATETIME, EXIF_IFD = 0x0132, 0x8769
ORIGINAL, OFFSET, SUBSEC = 0x9003, 0x9011, 0x9291

CASES = {
    # name: (byte order, DateTimeOriginal, sub-seconds, offset)
    "taken_a.jpg": ("<", "2026:03:01 23:59:58", "250", "+01:00"),
    "taken_b.png": (">", "2026:03:02 00:00:01", "05", "+01:00"),
    "taken_c.tif": ("<", "2026:03:01 19:30:04", None, "-03:30"),
    # Only TIFF's own DateTime, which any program that saves the file rewrites.
    "taken_not.tif": ("<", None, None, None),
}

for name, (order, original, sub, offset) in CASES.items():
    image = Image.new("L", (12, 9))
    image.putdata([(x * 19 + y * 23) % 256 for y in range(9) for x in range(12)])
    tags = {ORIGINAL: original, SUBSEC: sub, OFFSET: offset}
    tags = {tag: value for tag, value in tags.items() if value}
    if name.endswith(".tif"):
        # Pillow drops the EXIF block of an Exif object when saving a TIFF.
        info = ImageFileDirectory_v2()
        info[DATETIME] = "2031:01:01 01:01:01"
        if tags:
            info[EXIF_IFD] = tags
        image.save("tests/fixtures/" + name, tiffinfo=info)
    else:
        exif = Image.Exif()
        exif.endian = order
        exif[DATETIME] = "2031:01:01 01:01:01"
        exif.get_ifd(EXIF_IFD).update(tags)
        image.save("tests/fixtures/" + name, exif=exif)
    print(name, dict(Image.open("tests/fixtures/" + name).getexif().get_ifd(EXIF_IFD)))
