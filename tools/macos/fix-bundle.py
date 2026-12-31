#!/usr/bin/env python3
# fix-bundle.py -- makes SurView.app load only what it carries, then signs
# it ad hoc (packaging/macos/bundle.cmake runs it). GridForge's, unchanged but for names.
#
#   python3 tools/macos/fix-bundle.py SurView.app
#   python3 tools/macos/fix-bundle.py FOLDER LIBDIR
#
# The second form is for a folder that is not an app: LIBDIR stands for
# Frameworks, and only the files are signed.
#
# CMake's install copies every library the programs load into
# Contents/Frameworks, but on macOS it finds them through the programs' own
# rpaths, which name the build machine's folders (conda-forge's lib). So, for every Mach-O file in the app, as FreeCAD's
# package/bundle/osx/fix_macos_lib_paths.py and ParaView's bundle fixup do:
# the build machine's rpaths go, one @loader_path rpath to Frameworks comes,
# a library named by an absolute path outside the system is named @rpath/
# instead, and each library's own name becomes @rpath/<file>. Then every
# load must resolve inside the app or to macOS's own (/usr/lib, /System),
# or it fails, naming them. Last, every file and then the app are signed ad
# hoc: Apple silicon runs nothing unsigned, and changing a file's load
# commands breaks the signature its linker gave it (macOS 11 release notes,
# 63733266). Unsigned for distribution, as David decided (2026-12-14).

import os
import plistlib
import re
import subprocess
import sys

# A universal file holds the program once for each processor
UNIVERSAL = {bytes.fromhex(m) for m in ("cafebabe", "cafebabf")}
MACHO = {bytes.fromhex(m) for m in ("feedface", "cefaedfe", "feedfacf", "cffaedfe")} | UNIVERSAL
SYSTEM = ("/usr/lib/", "/System/")
RPATH = re.compile(r"cmd LC_RPATH\n\s+cmdsize \d+\n\s+path (.+?) \(offset \d+\)")
ID = re.compile(r"cmd LC_ID_DYLIB\n\s+cmdsize \d+\n\s+name (.+?) \(offset \d+\)")
LOAD = re.compile(r"cmd LC_(?:LOAD|LOAD_WEAK|REEXPORT|LAZY_LOAD)_DYLIB\n\s+cmdsize \d+\n\s+name (.+?) \(offset \d+\)")


def magic(path):
    with open(path, "rb") as f:
        return f.read(4)


def is_macho(path):
    return magic(path) in MACHO


def run(*args):
    done = subprocess.run(args, capture_output=True, text=True)
    if done.returncode:
        sys.exit(f"fix-bundle.py: {' '.join(args)} failed ({done.returncode}):\n{done.stdout}{done.stderr}")
    return done.stdout


def load_commands(path):
    out = run("otool", "-l", path)
    found = RPATH.findall(out), ID.findall(out), LOAD.findall(out)
    # Listed once for each processor, changed for all of them at once
    return tuple(list(dict.fromkeys(f)) for f in found) if magic(path) in UNIVERSAL else found


def tool(path, *args):
    # install_name_tool warns that it breaks the signature: it is signed after
    subprocess.run(["install_name_tool", *args, path], capture_output=True, text=True, check=True)


def resolve(dep, path, rpaths):
    """Where dep, loaded by path, is found, or None."""
    here = os.path.dirname(path)
    if dep.startswith("@loader_path/"):
        return os.path.normpath(os.path.join(here, dep[len("@loader_path/"):]))
    if dep.startswith("@rpath/"):
        for r in rpaths:
            base = here + r[len("@loader_path"):] if r.startswith("@loader_path") else r
            candidate = os.path.normpath(os.path.join(base, dep[len("@rpath/"):]))
            if os.path.exists(candidate):
                return candidate
        return None
    return dep if os.path.exists(dep) else None


def main():
    if len(sys.argv) not in (2, 3):
        print("usage: fix-bundle.py SurView.app | fix-bundle.py FOLDER LIBDIR", file=sys.stderr)
        return 2
    app = os.path.abspath(sys.argv[1])
    if len(sys.argv) == 3:
        frameworks = os.path.abspath(sys.argv[2])
    else:
        frameworks = os.path.join(app, "Contents", "Frameworks")
    carried = set(os.listdir(frameworks)) if os.path.isdir(frameworks) else set()
    files = [os.path.join(root, f) for root, _, names in os.walk(app) for f in names]
    files = [f for f in files if not os.path.islink(f) and is_macho(f)]

    for path in files:
        rpaths, ids, loads = load_commands(path)
        wanted = "@loader_path/" + os.path.relpath(frameworks, os.path.dirname(path))
        kept = set()
        for r in rpaths:
            key = r.rstrip("/")
            if (os.path.isabs(r) and not r.startswith(SYSTEM)) or key in kept:
                tool(path, "-delete_rpath", r)
            else:
                kept.add(key)
        if wanted not in kept:
            tool(path, "-add_rpath", wanted)
        if ids and os.path.dirname(path) == frameworks:
            tool(path, "-id", "@rpath/" + os.path.basename(path))
        for dep in loads:
            if os.path.isabs(dep) and not dep.startswith(SYSTEM) and os.path.basename(dep) in carried:
                tool(path, "-change", dep, "@rpath/" + os.path.basename(dep))

    outside = []
    for path in files:
        rpaths, ids, loads = load_commands(path)
        for dep in loads:
            if dep.startswith(SYSTEM) or (ids and dep == ids[0]):
                continue
            found = resolve(dep, path, rpaths)
            if found is None or not found.startswith(app + os.sep):
                outside.append(f"{os.path.relpath(path, app)} loads {dep}")
    if outside:
        print("fix-bundle.py: these loads are not found in the app:\n  " + "\n  ".join(outside), file=sys.stderr)
        return 1

    # Signing the app's main program signs the app, which codesign refuses
    # while another program in it is unsigned, as they all are on an Intel
    # Mac (on Apple silicon the linker signs). So it is signed with the app,
    # last.
    main_program = None
    if len(sys.argv) == 2:
        with open(os.path.join(app, "Contents", "Info.plist"), "rb") as f:
            main_program = os.path.join(app, "Contents", "MacOS", plistlib.load(f)["CFBundleExecutable"])
    for path in files:
        if path != main_program:
            run("codesign", "--force", "--sign", "-", path)
    if len(sys.argv) == 2:
        run("codesign", "--force", "--sign", "-", app)
        run("codesign", "--verify", "--strict", app)
    print(f"fix-bundle.py: {len(files)} Mach-O files load only the folder's own and macOS's, signed ad hoc")
    return 0


if __name__ == "__main__":
    sys.exit(main())
