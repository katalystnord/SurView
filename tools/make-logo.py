#!/usr/bin/env python3
"""Draws SurView's logo, packaging/surview.svg: a block of material whose top is the strain field.

Its colors, and the gaps between flat faces, are those of GridForge and MatterSense. Needs numpy and shapely.
Run tools/make-icon.sh afterward, which makes every other icon from it.
"""
import pathlib
import numpy as np
from shapely import affinity
from shapely.geometry import Polygon

RAMP = ["#2374b5", "#3fa0dc", "#25a598", "#5fb55c", "#9fc63d", "#f9b748", "#e46b3f", "#c94149"]
FIELDS, HILL, DEPTH, GAP, WIDTH, MARGIN = 4, 0.75, 1.0, 8, 0.5, 12


def height(x, y):
    return HILL * np.exp(-(x * x + y * y) / WIDTH)


def seen(x, y, z):
    return ((x - y) * 86.6, (x + y) * 50 - z * 100)


def color(t):
    t = min(max(t, 0), 1) * (len(RAMP) - 1)
    i = min(int(t), len(RAMP) - 2)
    a, b = (np.array([int(c[k:k + 2], 16) for k in (1, 3, 5)], float) for c in RAMP[i:i + 2])
    return "#%02x%02x%02x" % tuple(int(round(v)) for v in a + (b - a) * (t - i))


def face(points):
    return Polygon(points).buffer(-GAP / 2, join_style=2, mitre_limit=6)


shapes = []
edge = np.linspace(-1, 1, FIELDS + 1)
along = np.linspace(0, 1, 8)
for c, d in zip(edge, edge[1:]):
    for a, b in zip(edge, edge[1:]):
        ring = [(a + (b - a) * t, c) for t in along] + [(b, c + (d - c) * t) for t in along] \
            + [(b - (b - a) * t, d) for t in along] + [(a, d - (d - c) * t) for t in along]
        shape = face([seen(x, y, height(x, y)) for x, y in ring])
        if not shape.is_empty:      # the one behind the top is not seen
            shapes.append((shape, color(0.12 + 0.95 * height((a + b) / 2, (c + d) / 2) / HILL)))
side = np.linspace(-1, 1, 40)
shapes.append((face([seen(x, 1, height(x, 1)) for x in side] + [seen(1, 1, -DEPTH), seen(-1, 1, -DEPTH)]), RAMP[1]))
shapes.append((face([seen(1, y, height(1, y)) for y in side] + [seen(1, 1, -DEPTH), seen(1, -1, -DEPTH)]), RAMP[0]))

bounds = np.array([s.bounds for s, _ in shapes])
low, high = bounds[:, :2].min(0), bounds[:, 2:].max(0)
k = (256 - 2 * MARGIN) / (high - low).max()
shift = 128 - k * (low + high) / 2
out = ['<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">',
       "  <!-- SurView DIC: a block of material whose top is the strain field. tools/make-logo.py draws it. -->"]
for shape, fill in shapes:
    shape = affinity.affine_transform(shape, [k, 0, 0, k, *shift]).simplify(0.04)
    for part in getattr(shape, "geoms", [shape]):
        path = " L".join("%.1f %.1f" % p for p in list(part.exterior.coords)[:-1])
        out.append(f'  <path fill="{fill}" d="M{path} Z"/>')
target = pathlib.Path(__file__).resolve().parent.parent / "packaging" / "surview.svg"
target.write_text("\n".join(out) + "\n</svg>\n")
print("make-logo: wrote", target)
