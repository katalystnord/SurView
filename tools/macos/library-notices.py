#!/usr/bin/env python3
"""The licenses of the libraries SurView.app carries, taken from the conda packages they came out of.

    CONDA_PREFIX=... library-notices.py SurView.app/Contents

⚑ Refuses a library under the GPL, which would put the whole package under it, and one no package owns.
"""
import json
import os
import pathlib
import re
import shutil
import sys

contents = pathlib.Path(sys.argv[1])
prefix = pathlib.Path(os.environ["CONDA_PREFIX"])
owner = {}
for meta in prefix.glob("conda-meta/*.json"):
    package = json.loads(meta.read_text())
    for file in package["files"]:
        owner.setdefault(os.path.basename(file), package)

NOT_CONDA = {"libwgpu_native.dylib"}
carried = {f.name for f in contents.rglob("*") if f.suffix in (".dylib", ".so") and not f.is_symlink()}
packages, nobody = {}, []
for name in sorted(carried - NOT_CONDA):
    if name in owner:
        packages.setdefault(owner[name]["name"], (owner[name], []))[1].append(name)
    else:
        nobody.append(name)

refused, without = [], []
for name, (package, files) in sorted(packages.items()):
    said = package.get("license") or "not stated"
    # The GPL alone; not the LGPL, not one of several to choose from, not with an exception for programs.
    if re.search(r"(?<!L)GPL", said) and not re.search(r"\bOR\b|exception|LGPL", said, re.I):
        refused.append(f"{name} ({said}): {', '.join(files)}")
    into = contents / "share/doc/libraries" / name
    into.mkdir(parents=True, exist_ok=True)
    (into / "package.txt").write_text(f"{name} {package['version']}\nLicense: {said}\nLibraries: {', '.join(files)}\n")
    texts = pathlib.Path(package.get("extracted_package_dir") or "/nowhere") / "info/licenses"
    if texts.is_dir():
        shutil.copytree(texts, into, dirs_exist_ok=True)
    else:
        without.append(name)

print(f"library-notices.py: {len(carried)} libraries of {len(packages)} packages; no license text for: "
      + (", ".join(without) or "none"))
for name, (package, _) in sorted(packages.items()):
    print(f"  {name} {package['version']}: {package.get('license')}")
if refused or nobody:
    sys.exit("library-notices.py: NOT FOR HANDING OUT\n  under the GPL: " + ("; ".join(refused) or "none")
             + "\n  from no package: " + (", ".join(nobody) or "none"))
