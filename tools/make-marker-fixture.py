#!/usr/bin/env python3
"""Render tests/fixtures/marker_reference.tif, marker_target.tif and
marker_tilted_target.tif.

The scene of make-session-fixture.py, seen by the same cameras, with its rig
replaced: a PLAIN bench with no pattern on it, and four code markers (ArUco,
4 x 4 cells, numbers 3, 7, 11 and 19) printed 30 px wide on white. The
specimen, how it deformed and how the camera moved are that script's, so the
answers are too.

Needs OpenCV's Python module for the markers themselves.

Usage:
    tools/make-marker-fixture.py [output-directory]
"""

import importlib.util
import sys
from pathlib import Path

import cv2
import numpy as np

spec = importlib.util.spec_from_file_location(
    "session", Path(__file__).resolve().parent / "make-session-fixture.py")
s = importlib.util.module_from_spec(spec)
spec.loader.exec_module(s)

BENCH, PAPER, INK = 150.0, 235.0, 25.0
SIDE = 30.0                      # the black square, px
CELL = SIDE / 6                  # 4 cells and a black border of one all round
# number: center, turned by degrees
MARKERS = {3: (28, 27, 0), 7: (212, 30, 90), 11: (27, 172, 12), 19: (211, 170, -20)}


def bench(wx, wy):
    out = np.full_like(wx, BENCH)
    dictionary = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_4X4_250)
    for number, (cx, cy, degrees) in MARKERS.items():
        cells = cv2.aruco.generateImageMarker(dictionary, number, 6)
        a = np.radians(degrees)
        x = (np.cos(a) * (wx - cx) + np.sin(a) * (wy - cy)) + SIDE / 2
        y = (-np.sin(a) * (wx - cx) + np.cos(a) * (wy - cy)) + SIDE / 2
        paper = (x >= -CELL) & (x < SIDE + CELL) & (y >= -CELL) & (y < SIDE + CELL)
        out[paper] = PAPER
        inside = (x >= 0) & (x < SIDE) & (y >= 0) & (y < SIDE)
        col = (x[inside] / CELL).astype(int)
        row = (y[inside] / CELL).astype(int)
        out[inside] = np.where(cells[row, col] > 0, PAPER, INK)
    return out


def scene(wx, wy, mx, my, specimen, rng):
    on_disc = (mx - s.CX) ** 2 + (my - s.CY) ** 2 <= s.DISC ** 2
    out = bench(wx, wy)
    out[on_disc] = s.speckle(mx[on_disc], my[on_disc], specimen, 240.0, 200.0)
    # a camera's noise: without it a plain bench is one number everywhere
    noise = rng.normal(0.0, 1.0, out.shape[:2])[:, :, None, None]
    return s.to_image(out + noise)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "tests" / "fixtures"
    rng = np.random.default_rng(20261224)
    specimen = s.dots(rng, 650, s.CX - s.DISC - 10, s.CX + s.DISC + 10,
                      s.CY - s.DISC - 10, s.CY + s.DISC + 10)
    px, py = s.samples(s.REF_W, s.REF_H)
    scene(px, py, px, py, specimen, rng).save(out / "marker_reference.tif")
    px, py = s.samples(s.TAR_W, s.TAR_H)
    for name, unmap in (("marker_target.tif", s.unmap), ("marker_tilted_target.tif", s.unmap_tilted)):
        wx, wy = unmap(px, py)
        mx, my = s.undeform(wx, wy)
        scene(wx, wy, mx, my, specimen, rng).save(out / name)


if __name__ == "__main__":
    main()
