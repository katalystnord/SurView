#!/usr/bin/env python3
"""tools/macos/library-notices.py against made-up apps: what it must refuse, and what it must let through.

⚑ The first Mac package carried x264: "GPL-2.0-or-later" was read as a choice, for the "or" in it.
"""
import json
import os
import pathlib
import subprocess
import sys
import tempfile

TOOL = pathlib.Path(__file__).resolve().parent.parent / "tools/macos/library-notices.py"


def says(license_, owned=True):
    with tempfile.TemporaryDirectory() as folder:
        root = pathlib.Path(folder)
        (root / "app/Frameworks").mkdir(parents=True)
        (root / "app/Frameworks/libthing.1.dylib").write_text("")
        (root / "conda/conda-meta").mkdir(parents=True)
        (root / "conda/conda-meta/thing.json").write_text(json.dumps(
            {"name": "thing", "version": "1", "license": license_, "files": ["lib/libthing.1.dylib"] if owned else []}))
        done = subprocess.run([sys.executable, TOOL, root / "app"], capture_output=True, text=True,
                              env={**os.environ, "CONDA_PREFIX": str(root / "conda")})
        return done.returncode == 0


wrong = []
for text in ("GPL-2.0-or-later", "GPL-3.0-only", "GPL-2.0-only AND MIT", "AGPL-3.0-or-later", "LGPL-2.1-or-later AND GPL-2.0-or-later"):
    if says(text):
        wrong.append(f"let through: {text}")
for text in ("MIT", "LGPL-2.1-or-later", "LGPL-2.1-only or MPL-1.1", "GPL-2.0-only OR FTL", "GPL-3.0-only WITH GCC-exception-3.1"):
    if not says(text):
        wrong.append(f"refused: {text}")
if says("MIT", owned=False):
    wrong.append("let through: a library of no package")
print("\n".join(wrong) or "a library under the GPL alone is refused, and no other")
sys.exit(bool(wrong))
