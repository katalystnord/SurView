<img src="packaging/surview.svg" width="112" alt="">

# SurView DIC

A cross-platform, ecosystem-native GUI for Digital Image Correlation (DIC/DVC),
built on the [OpenCorr](https://github.com/vincentjzy/OpenCorr) engine.

Built on Qt (application shell) and VTK (rendering, field data, `.vtu`/`.vtk`
export compatible with ParaView and FreeCAD's FEM workbench).

See [CLAUDE.md](CLAUDE.md) for design rationale and roadmap.

## Engine

SurView builds against [katalystnord/OpenCorr](https://github.com/katalystnord/OpenCorr)
(branch `surview-dev`), our working fork of OpenCorr - a staging area for
SurView-driven capability work and for contributions back upstream, not a
competing version. Small, generically-useful fixes go upstream directly.

The exact engine commit is recorded in [`cmake/opencorr.pin`](cmake/opencorr.pin)
and bumped as its own visible commit, so a build is always traceable to one
engine revision. CMake checks the pin at configure time and **warns without
failing** if your checkout differs - it expects the fork beside this repo, or
pass `-DSURVIEW_OPENCORR_DIR=<path>`.

To verify the whole chain (upstream → fork → pin), including whether fixes we
sent upstream are actually present in the fork's source:

```sh
tools/check-engine.sh [path-to-OpenCorr-checkout]
```

## Packaging

A single-file AppImage, which is how somebody who did not build SurView gets to
run it:

```sh
tools/make-appimage.sh --release      # dist/SurView-<version>-x86_64.AppImage
tools/appimage/check-runs.sh dist/SurView-<version>-x86_64.AppImage
tools/make-appimage.sh --stage-only   # build and stage only, no packaging tools needed
```

`--release` builds in a Debian 12 container, so it needs docker and nothing else, and
the first time it builds VTK and OpenCV, about ten minutes. The result is about 80 MB,
carries Qt, VTK and OpenCV with it, and needs glibc 2.35: Ubuntu 22.04, Debian 12, or
newer. `check-runs.sh` starts it on bare copies of three such systems, measures a
shipped example there and looks at the picture. Without `--release` it is built from
what this computer has, for this computer: `patchelf`, `linuxdeploy` and
`linuxdeploy-plugin-qt` are then needed on PATH. It refuses to
package against an OpenCorr checkout that is not the pinned commit: every field
SurView exports states that commit, and a package built against something else
would attribute measurements to an engine that did not make them.

## Status

It measures, on photographs you import:

- **With one camera**: displacement and strain over a series of photographs, in pixels.
- **With two cameras**, calibrated in SurView on a printed board: shape, movement in all three
  directions, and strain of the surface, in millimeters.
- **With one camera carried around** a specimen that stands still, such as one under a weight for
  months: the same, with a calibration board beside it, and all round it if need be.
- **Inside a specimen**, from two CT scans or a series of them: movement and strain in the volume.
- **Along a specimen in a CT scanner**, from one scan and two radiographs of each later visit: strain in long tests.
- **Separate marks**: dots, code markers and patches of pattern, with one camera or two.

Every point comes with how far off it may be. Results leave as `.vtu` for ParaView or
FreeCAD and as `.csv`, with where they came from in the file. The
[manual](https://katalystnord.github.io/SurView/manual/) says what each figure means and
what it cannot tell. Two cameras, one carried around, CT series and separate marks have been checked against
simulated and published data, not yet in a laboratory of ours.

It runs on Linux, Windows and Mac; each [release](https://github.com/katalystnord/SurView/releases) has the packages.
Building it takes Qt 6, VTK 9.5 and CMake 3.21 or newer.

Run the tests - both SurView's and the pinned engine's - with:

```sh
tools/run-tests.sh
```

## Contributing and citing

[CONTRIBUTING.md](CONTRIBUTING.md) says how to help, with or without writing code. If you use SurView in work you
publish, [CITATION.cff](CITATION.cff) says how to cite it; GitHub's "Cite this repository" button gives it ready made.
State the version you used.

## License

LGPL-2.1-or-later. See [LICENSE](LICENSE).

Most of the tools' icons are ParaView's (BSD-3-Clause), and so is the default color map, Cool to
Warm; see [resources/icons](resources/icons/README.md). The map from purple to yellow is
viridis (CC0).
