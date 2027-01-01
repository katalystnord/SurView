# SurView DIC - Context File

---

# ⚑⚑⚑ THE TEN TENETS - the premise, above everything else in this file

**Stated by David, 2026-07-21.** Everything else in this file is subordinate
to these. Where the rest of the file disagrees with a tenet, **the tenet wins
and the rest is wrong.**

1. **Speckle images and video in → trustworthy displacement/strain fields
   out.** This is the whole product. It stands on two co-equal pillars:
   1) faithfully record the pixel evidence, and 2) correlate them into
   fields. Everything else may only *augment or add to* it, without getting
   in the way of it.

2. **There was no technically all-encompassing, cross-platform,
   ecosystem-native DIC GUI a working scientist could adopt.** There are
   several good engines, but only rudimentary GUIs. This is why SurView
   exists.

3. **We chose the best open-source engine available as the starting point for
   our own development. A starting point. Not a parent.**

4. **We will incorporate vetted good solutions into our own DIC stack** -
   from wherever they come, bound to no single line of heritage.

5. **We hold no allegiance to any upstream at the code level** - licensing
   and attribution only.

6. **All interoperability with other tools happens at the file level** -
   never at the model or code level.

7. **The GUI is also the product: UX has the same parity as measurement
   capability.** Not a hierarchy. A UX defect is a defect.

8. **We will introduce alternative designs and break with inherited
   approaches** whenever that is required to achieve the solution we want.

9. **We quantify and report the reliability of both what we record and what
   we interpret from it** - with a clear account of the known accuracy. We
   never present a number as more trustworthy than we can substantiate.

10. **We keep the record pristine with retained provenance** - no silent
    loss, conversion, or resampling; the record is the foundation everything
    stands on. We seek the simplest, most robust solution for reliable and
    trustworthy results, never over-interpreting where a simpler approach
    will do.

### Mechanism that lives outside the tenets

The tenets stay pure principle; three operating mechanisms that came up while
sharpening them live in their natural sections below, not in a tenet:

- **Upstreaming policy** (from tenet 5) and **fork-idiom conformance** (from
  tenet 8) - see *Engine capability roadmap (OpenCorr fork)*.
- **CPU-first, heavier-machinery-on-need sequencing** (from tenet 10) - see
  *Cross-vendor GPU acceleration*.

---

## What this is

The open-source DIC (Digital Image Correlation) world has good engines and
poor GUIs. The missing piece is not another correlation kernel - it is a
well-engineered, cross-platform, license-clean, ecosystem-native GUI that a
working scientist can adopt and hand to a colleague. SurView DIC fills that
space.

The DIC teaching in this file - what strain fitting means, why an unmeasured
point must never look like a zero, what reliability actually reports - is
written for whoever is next changing the code. The same ideas, written for
whoever is next using the tool, are in `docs/manual/`
(https://katalystnord.github.io/SurView/manual/), started 2026-09-03. The two
overlap in substance and diverge in audience on purpose: this file explains
why the code is shaped the way it is, the manual explains what a result on
screen means. Keep both in mind before changing a rule either one states -
a fix that only lands in one of them will drift from the other silently.

## Engine: OpenCorr

SurView DIC wraps **OpenCorr** (Jiang, `vincentjzy/OpenCorr`, MPL-2.0) as its
correlation engine, chosen for its maturity and technical capability:

- 2D DIC, stereo/3D DIC, and volumetric DVC in one library.
- CPU-path solvers (ICGN, NR, IC-LM), self-adaptive subsets,
  SIFT-feature-guided and epipolar-constrained stereo matching - open,
  buildable, MPL-2.0.
- MPL-2.0 license (file-level copyleft, linkable into a larger work) does
  not constrain SurView DIC's own license - see License below.
- Actively maintained and citable (Jiang, *Optics and Lasers in
  Engineering*, 2023).

OpenCorr also ships a GPU-accelerated ICGN path, but it is closed-source
(no CUDA source in the repo), Windows/NVIDIA-only, has an open unresolved
crash bug, and its binaries carry no verifiable license. SurView DIC treats
it as unavailable - not something we can build, fix, or ship. See
*Cross-vendor GPU acceleration* for what is used instead.

The upstream engine stays a dependency; this repo is the GUI/packaging
layer. Do not merge OpenCorr into this repo.

## Why Qt + VTK

SurView DIC is built in Qt and VTK to be a native complement to the
open-source technical-computing ecosystem it sits alongside (FreeCAD,
ParaView, and similar Kitware/VTK-stack tools), not just for the GUI toolkit
itself.

VTK specifically is a design decision, not an incidental library choice:

- DIC/DVC output is a displacement/strain field on a mesh - exactly what VTK
  represents and renders.
- Native `.vtu`/`.vtk` output means ParaView opens it directly and FreeCAD's
  FEM workbench consumes it, with no conversion step.
- This closes a real loop: DIC-measured fields validating FEA predictions,
  both in the same pipeline.
- It makes SurView DIC a citizen of the VTK/Kitware ecosystem (ParaView,
  3D Slicer), not merely a standalone Qt app.

**Build constraint:** Qt's GPL-3.0-only add-on modules (Qt Charts, Qt Quick
3D) are off-limits - using either would force SurView DIC's own license to
GPL. All charting and 3D rendering goes through VTK (`vtkChart`, `vtkPlot`,
etc.), which is BSD-3-Clause and imposes no such constraint. Qt itself stays
scoped to the application shell (windows, menus, dialogs, docking) under its
LGPLv3 essential modules.

### One coordinate frame: world = image = engine (2026-08-18)

VTK world coordinates **are** image pixels: x right, y **down**, origin at the top-left pixel, which is
also the file's row order and the engine's `Point2D`. Nothing converts between conventions.

- ⚑ VTK's readers disagree about row order: `vtkTIFFReader` follows the file's tag, PNG, JPEG and BMP come
  bottom-up. `decodeImage()` puts every image in the file's own order and records whether it had to turn it
  (`ImageRecord::rowsReversedByDecoder`).
- ⚑ The camera looks from **-z** with view-up **-y**. Inverting the up vector alone would mirror x too. So
  what is drawn in front of the photograph sits at **negative** z.

### Strain is fitted, not measured (2026-08-19)

Correlation measures displacement at a point; strain is a plane fitted through the displacements around it.

- ⚑ **A strain the fit declined is not zero.** `POI2D::clear()` leaves zeros, so `Correlation.cpp` writes
  not-a-number before the fit and reads `strainFitted` from whether the engine overwrote it.
- **The engine does not refuse a subregion that is too small**; it takes the nearest points however far.
  `core/StrainFit.h` counts what a subregion holds and the panel says so live; each point carries how far
  its fit reached (`strainReach`, exported as `strain_fit_reach_px`).
- ⚑ **A point exactly ON the subregion radius is not used** (`distance < radius`). `usedByStrainFit()` is the
  one rule, held to the reach the engine reports.
- ⚑ **A fit stays on its own side of a crack** (`core/SameGround.h`): only points connected over the region
  within the subregion's square. Subsets do the same (`ValidPixelMask2D`). ⚑ What is left out because the
  pattern changed divides nothing (`leaveOut()`).
- **Where the fit flattened the strain is said**, on a map and in the report, in photographs and scans
  (`strainBend()`, `volumeStrainBend()`): a cubic through the same points against the plane, counted where
  it is 3 of its own errors. ⚑ Not a quadratic: with points all round, its slope is the plane's. It states
  about 0.6 to 0.7 of what was lost (0.4 to 0.5 in scans), and what it could not have seen.
- **Points correlating below 0.9 are left out of every fit** (the engine's default), stated and counted.
- ⚑ **Strain is reported only where the displacement was measured.** The engine fits at rejected points too,
  from their neighbors; that is an extrapolation and is dropped here.

Two display rules (`core/FieldLayout.h`): a strain scale is centered on zero and a displacement scale is
not; labels are sized in SIGNIFICANT digits.

### Sequences: one reference, many frames (2026-08-19)

- ⚑ **Frame order is a correctness problem.** `core/Sequence.h` compares digit runs as numbers, so
  `frame_10` comes after `frame_2`, and the project tree is sorted ON IMPORT: what is listed is what is measured.
- **Every frame is measured against the original reference** by default, never the frame before it.
- `SequenceRunner` owns only the loop; `CorrelationRunner` stays the single-pair engine. The price is
  preparing the reference again for each frame.
- ⚑ Whether a run was cancelled is asked of the flag once, after the loops: a cancel during the last chunk
  otherwise reads as a clean finish. MainWindow's destructor stops its worker.
- Export writes one zero-padded file per frame, the order ParaView needs.

### Reference updating, and why it is orchestrated here (2026-08-19)

Once too little of the field still correlates against the reference, later frames are measured against the
current one and each point's displacement is banked. Off by default: it abandons any point not measured on
the frame it happens.

- ⚑ **The decision counts losses.** A point lost to decorrelation is the strongest evidence that the reference
  is stale; counting only solved points made the feature inert.
- ⚑ **A frame where NOTHING correlated must not re-anchor**: it would mark every point lost.
- The default share is **0.90** of the whole field still tracking (measured on the tension set), not ncorr's
  0.75, whose denominator is another.
- **What is reported stays on the ORIGINAL grid, relative to the ORIGINAL reference.** A point with no
  increment on a re-anchor frame is LOST, never frozen.
- ⚑ **Re-anchoring must not change the answer where the original reference still correlates**; a case
  measures one sequence both ways.
- ⚑ **Orchestrated in SurView, not by the fork's `SequenceTracker2D`**: that takes the whole sequence at once
  and gives back only the end, with no fields, progress or cancel. Progress and cancel are an application's
  concern and stay out of the numerical library. The banking is engine-free (`core/ReferenceUpdate.h`).

### Reliability: two questions, never one score (2026-08-19)

Every run reports how far each point can be trusted, with no setting to forget. The two metrics answer
DIFFERENT questions and are never one "quality" score. Both are larger-is-worse, and the screen says so.

- **Noise floor (sigma, px)**: image noise over the subset's gradient energy. ⚑ It never looks at the target,
  so it is a lower bound: how well the measurement could have gone here, never a total error bar.
- **Match conditioning (beta)**: how sharp the match found is. Comparable within a run, not across runs.
- ⚑ **Strictly positive, not merely non-negative.** `POI2D::clear()` leaves both at 0, the FLATTERING reading.
- ⚑ **A `-1` conditioning at a converged point is a WARNING**: the cost was too flat to probe. Counted and stated.
- The names on screen are "Noise floor, sigma" and "Match conditioning, beta"; "uncertainty" appears only in
  the caption, where it is qualified. Every channel carries a `fieldChannelNote()` saying what it is NOT.
- The floor is put against the movement it qualifies (`noiseFloorAgainstMovement()`), not against an invented threshold.

⚑ **The floor is blind to a pattern that changed; the expected error is not** (`core/MatchError.h`). The subset
is cut in blocks (4 by 4, 5 by 5 for second order), and what is left in each says how hard it pulls at the
answer. On ordinary photographs it agrees with the floor (1 times, 2 for second order), so 4 times is what
the report remarks on. Banked errors add over re-anchors.

- **Where the pattern changed is left out** (`core/ChangedPattern.h`), one camera or two fixed ones: found by
  laying the target back over the reference, and the subsets that reach it solved again without it. ⚑ Whether
  a second answer is better cannot be told by the correlation, which always rises when pixels are left out.
  `tools/measure/surview_creep*.cpp` are creep tests of half a year with a known answer: one camera, two, scans.
- **Light that changed within a subset is followed** (`core/ChangedLight.h`, 2026-12-30): told around every pixel, and given
  to the reference, never the target. ⚑ A point that matches far worse than its
  neighbor is not asked: it would make its wrong answer look right. ⚑ Steep strain and cracks look like a change of light
  unless looked at 6 px wide: followed, they made a crack out of none.
- ⚑ **A point is not given up before that** (two cameras, `GivenUp`): one that matched too poorly or never
  settled is tried again without what changed, by the word of its nearest found neighbor and never its own.
- **Strain has one too** (`core/StrainError.h`), for photographs, two cameras and scans. ⚑ Points whose subsets
  overlap err together; taken as separate, strain looks several times too sure.
- ⚑ **Two cameras' errors are not separate either**: a worn pattern pulls both the same way. `matchPulls()`
  keeps the blocks, so what is shared cancels; adding variances was three times too large.

### Measured to a goal (2027-01-01)

`core/MeasurementGoal.h` reads what a pattern was planned to let a camera see, out of PatternFab's file
(its `docs/specs/measurement-goal-v1.md`), sets the subset radius, and says after a run whether it was met.

- ⚑ **Judged by the expected error, never the noise floor**, which takes some of a fine pattern for noise and reads
  half as much again as the true scatter: a goal that was met would be called missed.
- ⚑ **Of all points asked**, not of those found: where nothing was found, nothing is seen.
- With no scale marked the planned one is used, and the report says so.

### Cracks found by themselves (2026-12-28)

`core/CrackSearch.h`, after every run on photographs, on frames measured against the original reference. Said
and drawn, never acted on: *Cut Along the Cracks Found* is the user's to choose.

- ⚑ **The points say where to look, the photographs decide.** From the points alone a crack is as wide as a subset,
  just like steep strain. The target is laid back with steps 0 to 26 px wide, and a crack is where a narrow one
  leaves clearly less.
- ⚑ **Strain that goes on rising beyond the window is fitted by no step, and best by a narrow one beside it**: a
  crack must also beat a movement that bends evenly from one side to the other.
- ⚑ **A place needs pattern along the line, onward and back**, or the line runs off along bare ground.
- ⚑ Two lines whose ends face each other are one: a cut with a gap divides nothing.
- It cannot tell a crack from the edge between two things, and says both.
- **With one carried camera** (2026-12-30) the later photograph from nearest the reference's place is asked. ⚑ A line counts only
  where the movement in mm steps too: an edge steps in the picture merely by being seen from elsewhere.
- **Inside scans** (`core/VolumeCracks.h`): ⚑ a jump must be more than bending strain would explain, and the narrow step must
  fit nearly as well as the scans do clear of it. Told and mapped.
  - **Each side is measured by itself** (`CrackSides`, 2027-01-01): a cube uses what lies on its point's side, 2 voxels clear, and strain is
    fitted from that side. 0.10 voxels off became 0.007. ⚑ Each place is found by itself, so which side it calls the front has to be made
    to agree along the surface. ⚑ Half a cube has too few of 27 blocks to tell its error by, and is cut into 64.

### Forgiving DIC: a second pass at the points that failed (2026-09-02)

Most lost points had a poor initial guess. This pass fits an affine field to the reliable points around a
bad one (`RegionFit2D`) and solves it again.

⚑ **Forgiving (David): permissive about what is attempted and kept, strict about what is claimed.** Every
point keeps its own correlation, noise floor and the mark that it was recovered. Seeds at 0.8, retry below
0.7; all on the Analysis panel.

- **A fitted point is not a measured point**: the fit is an INITIAL GUESS that ICGN solves again.
- **A pass may never make a point worse**: kept only if it converged and correlates better.
- ⚑ **The correlation must be strictly positive.** `RegionFit2D` marks a borrowed value with ZERO. Displacement
  error cannot catch this on a smooth field; only the correlation can.
- **A recovered point is MARKED** in the readout, the report, the `.vtu` and the CSV.
- **In ROUNDS**, each seeding the next, so repair spreads inward.
- The neighborhood is derived from the grid step (four steps, at least nine points), stated, and can be changed.
- ⚑ A threshold is compared in float on both sides: `0.9f` widened to double is below `0.9`.
- ⚑ **The mouse wheel must not edit settings while the panel is scrolled.** `WheelGuard` refuses it at any
  control not clicked into.

### Reading a sequence as a curve (2026-09-02)

`core/Series.h` makes the curves and `PlotPanel` draws them, with **VTK's charting, not Qt Charts** (GPL). A
**virtual extensometer** is two points and the change in the distance between them.

- ⚑ **The change in the DISTANCE BETWEEN the anchors, never the movement of either.** A stretch test alone does
  not catch it; `a_uniform_translation_moves_an_extensometer_without_straining_it` does.
- ⚑ **An anchor reads only where all four grid points around it were measured.**
- ⚑ **A gap in a curve is drawn as a gap**, and the CSV leaves the cell EMPTY.
- **A frame that measured nothing has no reading**, and a mean is over measured points only.
- Frames are **one-based** in a Series, as in the project tree.
- **Against time or force** (`placeSeries()`, `seriesRuns()`): force stands upright. ⚑ In frame order, never
  sorted: unloading comes back along its own path. ⚑ A frame with no force breaks the curve. The note gives
  the reference image's own force.
- ⚑ A native GL widget paints over a note below it: notes go ABOVE the chart. Ticks are stated outright, on
  whole frames. `vtkPlot::SetColorF`, since `SetColor` also takes bytes.

### The repair map, and flag channels (2026-09-02)

`RecoveredOnSecondPass` shows WHERE points were repaired. ⚑ **A flag is not a measurement**
(`fieldChannelIsFlag()`): two labels, a range over both states whatever the data holds, a COUNT in the prose,
and a point never measured is blank, not zero.

### The main window is one class in nine files (2026-12-28)

`gui/MainWindow.cpp` holds the window, its menus and its docks; each subject has a file of its own:
`MainWindowProject`, `Analysis`, `Frames`, `Cameras`, `Region`, `Images`, `Run` and `Export`. What they share
about the rows of the project list is in `MainWindowRows.h`. The picture is one class in five:
`ImageViewport`, and its `Region`, `Marks`, `Field` and `Pointer`.

### The look, shared with GridForge and PatternFab (2026-12-31)

`gui/Look.*` (style, accent, graphite ground, tones, icons) and `gui/ColorMap.*` (the five maps). Each program has a
copy; ⚑ a color changed in one is changed in all, or a measured field and a predicted one cannot be laid side by side.

- **Movement and strain start in blue to red, how well they were measured in viridis.** The choice is kept per quantity.
  ⚑ Only `main()` turns remembering on: a test must not read or write the user's own.
- ⚑ **What lies beyond a set range has a color the map does not have**, and the bar says so.
- **The scale runs over this frame, all frames, or a range that was set** (`ImageViewport::mapScale()`), and the relief and
  the 3D window follow it. Beside it: its true ends and round values between (`fieldScaleValues()`).
- **The toolbars show icons alone**; every tool is also in a menu by name, and a test holds that. The icons are
  ParaView's where it has one (`resources/icons`, PNG made by `tools/make-tool-icons.sh`).
- **The status bar says the one next step** (`core/NextStep.h`), and the project list marks what is done or missing.
- **A picture for an article** (`gui/Figure.h`) is painted anew by Qt, never the screen enlarged. ⚑ Laid out in the
  device's own dots: under a scaled painter Qt rounds the widths of small letters and they run together. ⚑ Smoothing
  weighs measured points only, so it fills nothing in.
- Layout: project and settings in one column at the left, log or plot and the point under the picture. ⚑ A row
  of controls that grows with a file's name or a map's widens the whole window: give a combo box a least length.

### Folding the panels, and the rule that makes it safe (2026-09-08)

- ⚑ **A folded section is still in force**, so its header carries a one-line summary.
- ⚑ **What may be folded by default is decided by whether it acts.** Reference updating is off and may be; the
  second pass is on, and stays open.
- ⚑ **Use `NoteLabel` for any note.** A word-wrapped QLabel reports ONE line as its minimum, so a layout starves
  it. Height-for-width on the size policy is NOT enough.
- The dock separators are 6 px and tinted, or nobody knows the panels can be resized.

### Packaging: the AppImage (2026-09-08)

`tools/make-appimage.sh` builds one file that carries VTK and OpenCV, so it runs where neither is known. The
`.deb` (`tools/make-deb.sh`, `packaging/debian`) uses the system's, for Ubuntu 26.04 and newer; `tools/package-in-docker.sh`
makes it on a clean system and `tools/check-deb.sh` measures an example with it on another.

- ⚑ **It refuses to package against an engine that is not the pin**: every `.vtu` states the pin.
- ⚑ **What is handed out is built with `--release`, in a Debian 12 container** (`tools/appimage/`): an AppImage
  does not carry the C library, and Ubuntu's OpenCV brought GPL libraries, which are refused by name.
  `tools/appimage/check-runs.sh` measures an example on three bare systems and looks at the picture.
- **The Mac's disk images** come from `.github/workflows/mac.yml` (`packaging/macos`, `tools/macos`), apart from
  the release, which never waits for them. ⚑ `library-notices.py` refuses a library under the GPL.
- ⚑ SurView is linked to `libGL.so.1` in the package: a carried `libOpenGL.so.0` newer than the system's half
  gave a black window.
- ⚑ **A column of settings is a `PanelScrollArea`, never a plain QScrollArea**, which asks for no width.
- ⚑ **Every program is given `src/utf8.manifest` on Windows**: the engine, OpenCV and HDF5 are handed file
  names as UTF-8, which Windows otherwise reads as the country's own letters.
- ⚑ **`LDAI_UPDATE_INFORMATION` must be UNSET, not empty.**
- `--stage-only` stages without the packaging tools; the staged tree is checked before it is sealed.
  `exampleSearchPaths()` looks for `../share/surview/examples` beside the program.
- ⚑ **The window's icon is a PNG, the desktop entry's the SVG**: Qt needs a plugin for SVG. `tools/make-logo.py` draws it, `tools/make-icon.sh` makes the rest.
- ⚑ **The icon is a Qt RESOURCE in a static library and needs `Q_INIT_RESOURCE`**, not in an anonymous
  namespace. The test asks for its PIXELS: a QIcon that can draw nothing is not null.

### What the camera recorded, at one pixel (2026-09-08)

Hovering reads the pixel under the pointer from the moment an image is loaded; a click pins it
(`core/PixelReadout.h`, `ImageViewport::sampleImageAt()`).

- ⚑ **The number is the FILE's own, not the one on screen**, and the stretch is stated beside it.
- ⚑ **A pixel at an extreme is a WARNING**, judged against the extremes the image holds as well as the type's.
- Every channel of a color pixel and no luminance; off the picture reads as absent.
- ⚑ The PIXEL identifies a camera reading, not the point index: with no field every index is -1.
- One row, with the position in its note. The measurement leads once there is one.
- The test's expectation comes from the marker FIXTURE, never from the sampler.

### The settings drawn at the size they will be measured (2026-09-08)

Two switches draw the subset and the strain subregion over the reference (`core/SubsetOverlay.h`), IN ADDITION
to counting the neighbors; both come from one lattice walk.

- **The square is 2r + 1 px across.**
- ⚑ **Snapped to the grid the run will lay out** (`poiGridExtent()`, the one copy of that arithmetic).
- **Clamped, never refused**; settings that can place nothing give the grid's own refusal.
- **Beside an edge or a hole, only the neighbors that exist are drawn.**
- Marks are crosses sized in IMAGE pixels, drawn only while the grid is at least 5 widget px open.

### Measured against the known answer (2026-09-08)

*Analysis > Compare with the Known Answer*: measured, stated, and the difference (`core/KnownAnswer.h`,
`gui/ComparisonWindow`). ⚑ The synthetic examples are exact by construction: no pixel is resampled.

- ⚑ **ONE color scale across measured and stated** (`sharedColourRange()`); the error map is centered on zero.
- ⚑ **The answer is stated in the SAME strain measure the run used.** A rotation is zero in one and not the other.
- **The stated panel covers every point ATTEMPTED**, the difference only what was MEASURED.
- **A frame is matched to its answer by FILE NAME**, and the heading names the file.
- **Only channels the answer can speak to are offered.**

### A region is built from shapes, in order (2026-10-10)

`core/Roi.h`: a region is an ORDERED list of rectangles, ellipses and polygons,
each added or cut. The last shape containing a pixel decides, as paint does, so a
later addition can put an island back inside a cut (David chose the ordered rule
over "adds minus cuts"). The order is listed, numbered, in the project tree, so it
is never a hidden rule. The old model, one outer polygon with polygonal holes, is
the special case "+ polygon, then a cut per hole", and a version 1 project file
opens as exactly that; files are now version 2, so an older SurView refuses one
rather than silently measuring the whole image.

- ⚑ **The run asks the engine; everything else asks the mirror, and the two are
  held to each other at every pixel.** `regionInsideTest()` in `core/RoiDetect.h`
  builds the engine's shapes (Polygon2D, and the fork's Ellipse2D added for this,
  `dfccfa7`); `regionContains()` mirrors them for drawing, overlays and the
  speckle estimate. Until the pixel-by-pixel case existed the mirror was a bare
  crossing count, which drops the right and bottom edge of every polygon that the
  engine keeps, so the picture and the measurement disagreed along half of every
  boundary. The speckle estimate also ignored holes entirely. Both fixed.
- ⚑ **`QRect::normalized()` shifts an inverted rectangle by a pixel each side.**
  A box drawn from its bottom right, or a corner dragged past the opposite one,
  shrank. Boxes are built from minima and maxima.
- Box handles are the four corners, though only two are stored; dragging one
  keeps the diagonally opposite corner fixed. Polygons alone take inserted and
  removed corners.

### The Settings window holds where a project starts, never how it measures (2026-10-11)

`core/Defaults.h`, `gui/SettingsWindow`. File > Settings shows the settings a
new project starts from, each beside SurView's own, and offers two actions:
keep the Analysis panel's current settings as the defaults, or forget them.
David chose the split: a setting that changes a measurement is a RUN setting,
edited on the Analysis panel and saved with the project; the Settings window
holds only its starting value, and later application-wide preferences.

- ⚑ **An opened project keeps the settings it was saved with.** Defaults apply
  at startup and on New Project, never over a project, or one person's defaults
  would silently change another person's measurement.
- ⚑ **The window shows and does not edit.** Every setting keeps its one control
  on the Analysis panel; a second control for the same value would be two
  places to look for one number. The lines use the panel's own labels, and the
  walkthrough holds every label to a control that exists.
- ⚑ **Defaults that differ from SurView's own are never silent.** A window
  starting from a 20 px subset chosen weeks ago reads exactly like one starting
  from 16 px, so the log names each differing setting with both values, and a
  damaged or newer defaults file is reported rather than used.
- **One serialisation.** The project file and the defaults file share
  `correlationSettingsToJson()`, and a case requires one line per stored key, so
  a setting cannot be added to a project and stay invisible here.
- **Tests never touch the real file.** `setDefaultsPathForTesting()`; the
  walkthrough empties its own file before every case.

### A subset beside a cut is measured on the ground clear of it (2026-10-11)

`maskAtCuts`, on by default (David). Fork issue #19 adds `ValidPixelMask2D` and
`OrderedRegion2D` to the engine; ICGN (all four bodies), FFTCC's starting guess
and `Uncertainty2D` correlate only the pixels the mask keeps. `core/Masking.h`
holds every sentence the screen says about it.

- ⚑ **Measured first, and the reason it is on.** On a hole that moves with the
  specimen, unmasked points within 4 px of the edge were wrong by 0.6 to 0.7 px
  while correlating above 0.9 -- invisible to every caution. Masked and pulled
  back 2 px: 0.004 px, the far-field level.
- ⚑ **Pulled back `kMaskPullIn` = 2 px**, because the gradient stencil and the
  B-spline reach across an edge. Masked to the edge alone left 0.06 px. ⚑ Since the engine reads
  photographs with a quintic B-spline (2026-12-28) what is behind a cut shows through by up to
  0.0025 px, and the answer there is still four times closer.
- ⚑ **Cuts only.** The outer boundary keeps the whole subset, as it always has,
  so the mask is built from the whole image ADDED first and the region's shapes
  after it. Two edges with two rules, so the panel, the report, the files and
  the manual each say which.
- **The floor is 25 per cent, and a run setting.** Measured on 432 runs: the
  error rises steadily as the share falls, with no cliff, and the row beside an
  ordinary hole sits at 40 to 50 per cent, so 50 would refuse exactly the points
  around a stress concentration. Every point carries `validShare` to the readout
  and both files, so a stricter floor can be applied afterwards.
- ⚑ **A subset the mask does not reach is computed bit-identically**: the engine
  takes the unmasked path for it, and both test suites hold the far field to
  the bit.
- **Every solver masks** (fork `masked-solvers`, f7af6cf): IC-LM and Simplex as
  ICGN does; Newton-Raphson also drops from its Jacobian any pixel whose target
  gradient reaches masked ground, because its search direction is built from a
  B-spline of a gradient image that reaches about 4 px, past the pull-in.
- ⚑ **A re-anchored frame's cuts are CARRIED with the specimen**
  (`core/CarriedCuts.h`). Each edge is walked every 2 px, each sample moved by
  an affine fit to the banked displacement of the followed points around it
  (the recovery pass's neighbourhood: four grid steps, at least nine points,
  lost points never), and pulled back the same 2 px: an extra pixel for
  rounding the carried edge was measured and bought nothing. Always carried from the DRAWN region, never
  from the last carried one, so rounding cannot compound. A cut that cannot be
  carried leaves that frame unmasked, naming the shape. Measured on the hole
  sequence (moves AND stretches, three frames, every gradient term non-zero):
  0.003 to 0.004 px beside the hole against 0.13 to 0.19 px unmasked. ⚑ The bending-crack case exists because on an affine movement a
  straight edge stays straight, so carrying only the corners passed every other
  case.

### Two defects in re-anchoring, found by carrying the cuts (2026-10-11)

Neither had anything to do with masking; both were invisible because the only
re-anchoring fixture moved by a whole 3 px. A fixture that agrees with itself,
again.

- ⚑ **A FOLLOWED POINT WAS MEASURED AT ITS TRUNCATED POSITION.** The engine reads
  a reference subset at `(int)poi->x` and warps the target from the exact
  `poi->x`, so a point handed in at 194.6 was solved as if it sat at 194 and its
  increment was wrong by the fraction. After a re-anchor every followed point
  sits between pixels, so every later frame was off by half a pixel on average
  while correlating perfectly. Now each is measured on its nearest whole pixel
  and the answer carried back by the subset's own displacement gradient, which
  is what the engine's ICGN centre-offset path does internally and works for
  every solver. Re-anchored and fixed-reference runs now agree to 0.002 to
  0.003 px on average
  (`re_anchoring_does_not_change_the_answer_on_a_specimen_that_deforms`). The
  fork's own `SequenceTracker2D` had the same flaw, fixed there the same way
  (`484c83b`), though SurView does not use it.
- ⚑ **A RE-ANCHORED FRAME REPORTED THE STRAIN SINCE THE LAST RE-ANCHOR** under
  the original reference's name: `composeTotalField()` added the banked
  displacement but passed the increment's strain through. Strain of a followed
  point is now fitted on its TOTAL movement at its ORIGINAL position, and lost
  points fit no neighbour. Off by 1.2e-2 before, under 3e-4 after.

Found on the way, by the walkthrough written for this: **a click within reach of
a region's corner that moved nothing was announced as a region adjustment**, and
discarded the measured field as "measured over a different region". Beside a
cut, which is where a reader now clicks, a corner is always within reach. A
corner drag that ends with the region unchanged is a click and pins the reading,
as the whole-region move already did.

### A reference and a target from separate sessions (2026-10-12 to 2026-10-16)

`CorrelationSettings::separateSessions`, "Reference and target from separate
sessions", first in the Analysis panel's Reference section and saved with the
project. The fork's `SessionAlignment2D` fits the camera move as a similarity
(SIFT, RANSAC, then ICGN on subsets and a reweighted fit); `core/Correlation.cpp`
seeds every point from it and carries every answer back into reference pixels.
`core/SessionAlignment.h` holds every sentence the screen, the report and the
files say about it. Manual chapter 14.

- ⚑ **The move is applied to COORDINATES, never to pixels.** No image is
  resampled at any step (tenet 10), and the report and both files say the
  answers are in the reference's pixels with the camera move taken out.
- ⚑ **WHAT IT IS FITTED ON DECIDES WHAT CAN BE MEASURED.** A similarity fitted
  on the specimen takes up its rigid motion and its uniform dilatation, which
  to a camera is a zoom: on the session fixture both normal strains read 0.004
  short while every point correlates well. So, in order (David, 2026-10-12):
  marked GROUND, where nothing is lost; else a KNOWN LENGTH, where only the
  rigid motion is; else the specimen, with the loss stated by
  `alignmentLimitation()` in the note, the report and both files.
- **Ground is a third role of `RegionShape`** beside add and cut, so it is
  drawn, listed, adjusted and saved by the region's own means, but every
  membership, bounds, engine and carry path skips it, it does not move with
  the region, and auto-detect keeps it (`withMeasuredShapesReplaced()`).
- **Ground the fit left out is marked on the picture** (`groundMarks()`,
  2026-12-24), every patch, sized by how far off it was, full at 1 px. ⚑ Not
  relative to the farthest: still ground leaves out a few hundredths of a
  pixel of noise, and would be marked as boldly as ground that moved.
- **Code markers** (`core/CodeMarkers.h`, 2026-12-24) are tried only where the
  ground's own pattern gives no camera move, or one that misplaces half of them.
  ⚑ The feature fit can report success and be 4 px wrong on a bare bench: only
  the markers' numbers show it. They are a start; the move is refined by
  correlating them, on a subset that fits. ⚑ OpenCV reads a corner of some
  markers as a small number 190, so each one's frame is checked (`isFramed()`).
- ⚑ **A target is redrawn over the reference only to be looked at**
  (`core/PhotoLook.h`, `gui/FlipWindow`): never handed to a run, saved or
  exported.
- **The known length is a member of `RegionOfInterest`**, not a shape, for the
  same reason ground is in the region: it then reaches the run, every frame of
  a sequence, the screen and the project with no route of its own. The fork's
  `setKnownLength()` correlates both ends and FIXES the scale; only the turn
  and shift are fitted. Not used with ground marked, and said so. An end that
  does not correlate refuses the run.
- ⚑ **Ground drawn wrong is said, before and after a run** (2026-10-17). The
  tree warns, live, of ground inside the region measured, of a known length
  with an end inside it, and of ground with room for fewer than six alignment
  subsets: `groundSubsetCount()` walks the engine's own lattice (from r + 1,
  every `alignmentStep()` px) and counts subsets lying WHOLLY on the ground,
  which is what the refinement correlates. Ground narrower than one subset
  holds none, and was refused only after a run, as "0 of 0 subsets". After a
  run, the report names every ground subset the fit set aside and how far
  from the fit each was found (fork `9bbae4d` reports them all), so a reader
  can see WHERE ground moved; the range is given against the kept subsets'
  rms rather than judged against a threshold invented here.
- **A camera that also tilted** (2026-10-17): `CorrelationSettings::perspective`,
  under the sessions switch. The fork fits a homography on ground (refinement
  with SECOND-order subsets: under a tilt the camera's warp curves across a
  subset, and first-order ones moved the fit by 0.021 px against 0.0017) and the
  run seeds and carries back through it; the camera move is a `Homography2D`
  always, a similarity being one with no tilt. ⚑ On ground only, refused
  without: on the specimen a homography takes up every uniform strain. Unasked,
  every run on ground still fits one as a CHECK and the report gives how far it
  departs from the similarity over the region (0.0005 px level, about 7 px on the
  tilted fixture), which is how a reader learns of a tilt from one run. The
  switch is never greyed for want of ground, because a project's settings are
  applied before its region; its note says so instead. Project files version 5.
- ⚑ **A tilt is found by how well each fit follows the ground, never by how far
  they part** (`groundShowsTilt()`, 2026-12-24, `tiltAutomatic`, on by default).
  From a narrow strip a level camera's two fits part by 0.2 px across the
  picture, all noise. Twice as close is where correcting starts to pay. The fit
  used is made afresh, not taken from the check, which starts from the wrong
  camera. Older projects open with it off; version 7 where it can act.
- **Pair by pair.** Re-anchoring is refused across sessions, and ⚑ a sequence
  must not hand a frame the points followed from the frame before
  (`SequenceRunner`): it did, and every separate-sessions sequence of more than
  one target stopped at frame 2 telling the reader to turn off reference
  updating that was already off. Every case had used a single target, which is
  the fixture-agrees-with-itself lesson once more.
- Project files are version 3 for ground, 4 for the known length and 5 for
  perspective, each because an older SurView would open the file and measure
  something else. ⚑ A project holding only ground or a known length (no added
  shape) reopened as nothing until 2026-10-17: the open path tested `isValid()`.
- **Two walkthrough traps**: importing a target of another size raises a MODAL
  warning (`MessageReader` answers it), and a second MainWindow SHOWN beside a
  first dies with GLX BadAccess under xvfb, so save-and-reopen cases leave the
  second one unshown.

### Calibrating two cameras (2026-12-24)

*Analysis > Calibrate Two Cameras*: `core/StereoCalibration.h` over the fork's
`CameraCalibrator`, `core/ImagePairs.h`, `core/CalibrationFile.h`
(`docs/specs/camera-calibration-v1.md`), `gui/CalibrationWindow`. Manual
chapter 18. Calibrations are made here, on a board PatternFab makes; the two
programs share only the board's file (tenet 6). No measuring with two cameras
yet.

- ⚑ **THE ERROR OF THE FIT IS NOT THE QUALITY OF THE CAMERAS.** It is the same
  for a board never tilted, where the focal length is seventy times less sure.
  The screen leads with uncertainties, and with each photograph checked by
  cameras calibrated without it.
- ⚑ **OpenCV's stereo solver is not used.** It stops before it arrives, and it
  hands tiny matrices to a threaded OpenBLAS that spreads them over every core:
  a minute where ours takes seconds. Seen only because the commit hook sets no
  thread limit and my own runs did. ⚑ Time things as a user would run them.
- **The program names the odd photograph and never removes it.** Only the worst
  is named, because one bad photograph makes the good ones look bad too.
- **Anything changed takes the cameras off the screen** and out of reach of
  Save, so numbers never stand beside a list that did not make them.
- ⚑ **A list row is rewritten, never replaced, while it may be handling a
  click.** Unticking a photograph refilled the list, which deleted the row that
  was still in its own `setCheckState()`: a crash about half the time, found
  because the test was run more than once.
- What no photograph can show is said on screen: a bent board, and check
  lengths measured wrong.

### Measuring with two cameras (2026-12-24)

`core/StereoSurface.h` (pixels to millimeters, the specimen's axes),
`core/StereoMatch.h` (left photograph to right), `core/TwoCameras.h` (pairing,
settings, every sentence) and `core/StereoRunner.h`, which is a
`SequenceRunner` with the same signals and the same `CorrelationResult`, each
point carrying `space` in mm. On screen: the Cameras section of the Analysis
panel. Manual chapter 19.

`core/SurfaceShape.h` and `gui/SurfaceWindow` draw the surface in 3D. A shaded
solid, the photograph on it, perspective and axes in mm belong to a MEASURED
shape, and no other picture may have them.

- ⚑ **Strain as a relief** (`core/Relief.h`, `gui/ReliefWindow`, 2026-12-26) is a graph and has none
  of those four: a lattice on blue, in parallel projection, its scale written in the picture. Never
  call it a surface or a height.
- ⚑ **A cell is drawn only where all four corners were measured**, unlike the
  exported file: a lost corner has no place to be drawn at.
- ⚑ **Enlarging leaves the average movement as it is**, or a specimen that was
  only carried along would leave the picture; and the note then says NOT its
  true shape.
- It follows the main window's frame and map, so there is one control for each.

- ⚑ **Photographs are paired by the number in their names, never by place in a
  list.** Two of different moments give a plausible and entirely wrong shape.
- ⚑ **Everything drawn is in the LEFT reference's pixels**, so a right
  photograph on screen shows no region, field or mark, and any tool that places
  one goes back to the left first (`leaveRightImage()`).
- **A run states the settings it used, not the panel's**
  (`twoCameraSettings()`): the controls it ignores are greyed, with the reason.
- **One camera's maps and two's are different lists** (`fieldChannelApplies()`):
  two displacements side by side, px and mm, invite reading the wrong one.
- **Two cameras are the project's, not a run setting**, so the saved defaults
  never turn them on. Only such a project is written as version 6.

- **Axes (David)**: a plane fitted to the specimen, x along the length of the
  region measured, z toward the cameras. Set on the reference and kept.
- ⚑ **The mismatch sees only across the epipolar line.** A match slid along it,
  or a camera turned sideways, gives another depth and no mismatch at all.
- ⚑ **A mismatch is judged against the other points'.** Everywhere at once it is
  the calibration's fault, and refusing the points would hide that.
- ⚑ **Every frame is matched from the left reference photograph, in both
  cameras**, so nothing adds up from frame to frame.
- **Still ground puts moved cameras back** (`core/CamerasMoved.h`, 2026-12-28): places on it, known in mm
  from the reference, tell where each camera stands now. ⚑ Only where it stands, never its lens. Knocked
  3 mm and a degree: 0.014 mm off out of the specimen, 0.007 untouched. What it leaves uncertain is in
  both figures. ⚑ Without ground, the speckle tells how they point at each other (`findTurned()`, a run setting,
  off): only if they stand as far apart as before, 1 per cent more reading as 1 per cent of stretch, unless a length that did not
  change is marked (`heldToLength()`, 2027-01-01), which makes strain three times surer besides; and what the specimen did as a whole
  is not given. ⚑ Matches of overlapping subsets err together, or it looks 1.6
  times as sure. ⚑ `groundOf()` gives ground as an ordinary region; hand on the region itself.
- **Strain is of the surface where the point lies**, x being the specimen's x
  laid down on it, and there is none through the surface. Movements are along
  the specimen's own axes; places are in the left camera's frame.
- **The stated uncertainty is the matching's noise floor**, about two thirds of
  the true error on simulated photographs. Say so wherever it is shown.
- ⚑ **The feature matcher draws random numbers**; its seed is set, so the same
  photographs give the same answer to the last digit.
- **Finding features costs more than all the solving**, so each photograph is
  searched once (`SIFT2D::find()`) and used for every match it takes part in:
  1.5 s for a 1920 x 1200 frame of 1429 points, was 3.4.
- There is no stereo rig: test on `tests/stereo_photos.h` and on the engine's
  published pairs in `examples/3d_dic`.

### Measuring in 3D with one camera carried around (2026-12-27)

`core/ViewNetwork.h` (where the camera stood), `core/OneCamera.h` (the measuring), `core/CarriedCamera.h`
(states, sentences, the runner). The Cameras section of the Analysis panel; manual chapter 22; design and rules in
`docs/specs/one-camera-3d-design.md`. The result is a `CorrelationResult` with `twoCameras.carried`, filled by the same
`core/SpaceResult.h` as two cameras' is.

- ⚑ **States are tied to each other by the board alone**, never laid over each other on the specimen: that takes up
  the movement asked for.
- ⚑ **A moved board looks exactly like a moved specimen**: code markers beside it tell (`core/BoardStill.h`), except
  one on the board or on the specimen. Said, never corrected for.
- ⚑ **A photograph from the side always looks as if the pattern had changed**, so the report does not say it did.
- Each later state is a target, as its first photograph, for its time and force. No target is measured by itself.
- **All round a specimen**: several SIDES, each a reference photograph with a region and marks of its own, all in the
  board's frame. ⚑ Never laid over each other; how far two disagree where both show a spot is reported.
- ⚑ **The window works on one side at a time**: `m_referenceRecord`, `m_roi`, the marks and `m_frames` are the shown side's,
  and its entry in `m_sides` is out of date: ask `allSides()`. Enlarged in 3D, all sides go about one average movement.
- ⚑ **Photographs are read one at a time.** Nine copies of its test at once took the whole computer's memory: the camera
  tests share a lock and never run beside each other.

### Measuring inside a specimen (2026-12-24)

*Analysis > Measure Inside a Specimen*: `core/Volume.h` (reading),
`core/VolumeCorrelation.h` (everything measured, no screen), `core/VolumeExport.h`,
`gui/VolumeWindow` over `gui/SliceView`. A window of its own: nothing in the
workspace has a third direction. Manual chapter 20.

- ⚑ **A repeating material is found again in the wrong place, and correlates
  there** (up to 0.83, 17 voxels off, in a test), so correlation cannot tell. A point more
  than half a subset radius from the median movement of those right around it is tried
  again from its neighbors, and set aside and counted if it stays. ⚑ One set aside has no say about the next, and
  where fewer than five are left, those farther off are asked: wrong places come together at the rim.
- ⚑ **Air and noise converge too**, so there is a least correlation, 0.5.
- **Strain only where ten points lie within the radius.** The engine takes the
  nearest ones however far off; here that is no strain.
- **Green-Lagrange is the default here**, unlike for photographs: a specimen put
  back in a scanner is always turned.
- **The noise floor is ours, not the engine's**: from 1 - ZNCC and the gradient of
  the reference cube. 0.0113 stated against 0.0114 found.
- A second try is made only where a neighbor became reliable since the last one:
  the same field to the last digit, a fifth faster on the foam.
- ⚑ The map is drawn on the reference volume only, and half a step past the outermost
  points it ends.
- **tomviz's `.emd`** (`core/EmdFile.h`, 2026-12-25, through the HDF5 VTK carries):
  ⚑ x is its slowest index, not its fastest; ⚑ its unit `[n_m]` means "never told",
  not nanometers; a tilt series has the same layout and is refused.
- ⚑ **A TIFF is read as stored, whatever way it asks to be shown** (`asStored()`, 2026-12-30): OpenCV turns its pages even when asked
  not to, and the same scan lay mirrored out of one file and not out of a folder of slices.
- **DICOM, NIfTI and NRRD** (`core/ScanFile.h`, 2026-12-26), a small reader of our own; what it does
  not understand it refuses by name. ⚑ DICOM slices go by where they lie, never by name or number,
  and a gap is refused. A file's own scale is stated and not applied.
- **A specimen turned beyond about 15 degrees** (`core/TurnSearch.h`): a few cubes looked
  for turned every way. ⚑ It gives a start, never an answer, and is believed only if the
  neighbors agree. ⚑ A point is held against its neighbors with their slopes.
- **A series** (`core/VolumeSeries.h`; one pair is solved in `core/VolumePair.h`): every scan
  against the FIRST wherever that works, so nothing adds up; else through as few scans in
  between as will do, marked by `steps`. ⚑ Which of two answers is kept goes by the expected
  error, never the correlation: a short step always correlates better. ⚑ A curve's average is
  over the points found in every scan. One color scale for all scans. A project keeps the
  list by the hashes already made, held against the files when they are measured.
- ⚑ **The noise floor takes what is left for noise of single voxels**; where the material
  itself changed it is 4 to 22 times too small. The **expected error** (`core/VolumeError.h`)
  comes from how far 27 blocks of the cube disagree, and is right for both.
- ⚑ **What is not the specimen pulls at every cube that reaches it, air as much as a holder**
  (`core/VolumeMaterial.h`, 2026-12-26). By gray values or another program's volume; cubes use
  only its voxels, 2 clear of the edge. ⚑ A file that numbers a scan's parts numbers the holder too: `mark`. In a series it is carried to the scan stepped from
  (`carriedMaterial()`). Anything chosen anew takes the line in the slices away until it is found.
- **A scan is kept in its file's own bits, and a pair too large for memory goes block by block**
  (`core/VolumeBlocks.h`, 2026-12-26), each block with all its cubes can reach. ⚑ Ask a `Volume`
  for `floats()` of a part, never of the whole: that is what does not fit.
- **Where the material changed is left out** (`core/ChangedMaterial.h`, 2026-12-28), as in photographs: pores that
  grew made points 0.133 voxels wrong, 0.003 without them. ⚑ Only the marked specimen is judged. Costs up to
  as much time again.
- **Still ground** (`core/ScannerDrift.h`, 2026-12-28): what a scanner changed between two scans, told by
  something that did not deform and taken out as one shift, turn and scale. ⚑ No more than those: what
  else is fitted would take the specimen's strain. ⚑ Cubes lie wholly on it. Ground that did not move as
  one ends the run.
- **Landmarks** (`VolumeLandmark`, 2026-12-29) are marked where the three slices meet, in the reference only, and change
  nothing measured.
- **On the graphics card where asked** (`core/GraphicsCard.h`, `ICGN3D1Device` in the engine, 2026-12-29). ⚑ Never unasked and
  never saved: the card may be busy for days. The processor takes over whatever it cannot do, and the report says why.
  Tests run on Mesa's software driver (`setGraphicsCardForTesting()`).
- **Voxels that are not cubes**: places and movements are put on one scale, the side
  along x, before strain is fitted. Counted in voxels, a turn alone reads as strain.

### Strain from two radiographs of a visit (2026-12-30)

*Analysis > Strain from Two Radiographs*: `core/RadiographSeries.h` over `RadiographStrain`, `Shadow` and `RadiographFile`,
`gui/RadiographWindow`. Manual chapter 23; design, rules and what it is worth: `docs/specs/radiograph-strain-design.md`.
For long tests in a CT scanner: one scan, then two pictures a visit.

- ⚑ **The scan is moved until its shadows fit; no radiograph is resampled.** The scanner's axis is put right in the scan.
- ⚑ **The scan's own radiographs must read nothing.** What they read is taken off, its scatter is the uncertainty
  stated, and a large one means the voxel size is wrong.
- ⚑ **A shadow that fits proves nothing**: a smooth bar's, or wood's grain's, fits wherever along it one lays it. What changes along
  the specimen has to be found in both (`lengthwise`), or there is no reading.
- ⚑ A bent specimen has no one strain: the figure is for its middle, and the lean counts from where that has come to.

### Following separate marks (2026-12-24)

*Analysis > Follow Separate Marks*: `core/Marks.h` (everything measured, no
screen), `gui/MarksWindow` over `gui/MarkView`. On the project's photographs;
its curves are drawn by the Plot panel, against the marks' own frames' times and
forces. Marks and lengths are saved with the project. Manual chapter 21.

- ⚑ **A dot is placed by its outline, a patch by correlation, and this was
  measured.** Correlating a subset on a plain dot failed two times in three (a dot
  looks the same however it is turned); a gray-weighted centroid was 0.3 px off in
  other light, an ellipse through half-height crossings 0.013. A patch of speckle
  correlates to 0.003 px.
- ⚑ **Which dot is which is told by the pattern they make, never by nearest.**
  Every dot of the reference takes part, followed or not. Two answers that fit
  equally well mean no answer, unless one hardly moved (a seventh of the spacing):
  a row with one dot flaked off its end fits one place along just as well.
- ⚑ **A photograph with too few of the still marks gives no movement** (`cameraMissed`): the camera's would
  come back as a jump. A marker that stands still never says where the others went.
- **Marks that stand still take the camera out, in coordinates**: a similarity
  from two, a tilt only from six and only where it follows them twice as well.
- **With two cameras** (`core/StereoMarks.h`, 2026-12-26): each camera's photographs are followed
  against its own reference, and only the references are matched. ⚑ Plain dots alone fit
  one place along just as well, at another distance: code markers and patches settle it, a tie is
  refused, and the report states the distance for the user to check. Three still marks, not in a line.
- **Strain between them is in triangles** (`core/MarkStrain.h`, 2026-12-28), without smoothing or turning. ⚑ One
  across a crack reads the opening as strain.
- **Held against the full map** (`core/MarkAgainstMap.h`, 2026-12-30): ⚑ the map is read at the marks and its strain told the same
  way; its own fitted strain is another quantity. The camera is taken out of both or of neither.
- ⚑ **A change to the marks takes the result off**, and a run of photographs or
  marks that have since changed is dropped (`m_generation`).

### Several photographs of each visit (2026-12-28)

`core/Visits.h`, "Photographs of each visit" in the Reference section. Each is measured by itself, and a
frame is the later photographs' average less the reference visit's.

- ⚑ **The reference's noise is in every answer, the same each time**: ten photographs of a later visit
  alone gain a quarter, ten of both two thirds. Four of each: 0.0243 px became 0.0118.
- ⚑ **Only noise averages**; what else may be off is stated unreduced. Flattened strain is looked for in the average, where
  less hides it (`stateFlattening()`, 2027-01-01).
- Images belong to visits by their place among those imported, so one that is skipped moves no other.
- How far photographs of one moment differ is seen, not calculated, and is said when noise does not explain it; a map shows where.

### The field leaving the application (2026-08-19)

*Export Results (.vtu)*, which ParaView and FreeCAD open. The contract is `docs/specs/field-export-v1.md`.

- **A cell exists where all four corners were ATTEMPTED** (`core/FieldMesh.h`), listed round the perimeter.
- ⚑ **Nothing unmeasured is written as zero**: not-a-number, and a `solved` array. Strain arrays are ABSENT when
  strain was not asked for.
- **The file states its own frame**: reference pixels, y DOWN.
- ⚑ **Provenance is captured when the run STARTS**, never read from the panel at export.
- **Facts a comparison must reproduce are typed values as well as sentences.** Sentences may be reworded; names
  and values change only with the spec. A value the run has no answer to is absent.
- **A sequence is one file per frame and a `.pvd`.** A frame's time is a fact about the image, read from the
  panel at export. ⚑ Seconds only when every frame has a time later than the last; otherwise frame numbers,
  and the file says why. ⚑ `DateTimeOriginal` and nothing else, by our own reader (Exiv2 is GPL). An even
  spacing counts imported targets, not measured frames.
- **A scale and landmarks touch nothing in the field** (`core/Landmark.h`). ⚑ A wrong scale cannot be seen in a
  file, so a length marked anew loses the last one's millimeters, and a new reference image loses scale and
  landmarks; both are logged. ⚑ Marks are placed on the reference, never on a target. Names are unique,
  ignoring case and spacing.
- ⚑ **A marker's size is read from its edges, not its corners** (`readEdges()`): blur pulls corners inward. One
  too soft gives no scale. One scale at a time.
- **A frame's force comes from a TenSense record or the user** (`core/TestRecord.h`, `core/FrameForce.h`).
  ⚑ Never extrapolated, never across a gap; a record not matching its manifest's hash, or a commanded force,
  is refused. Typed forces belong to the image's SHA-256. ⚑ The reference has a force as well. ⚑ A pasted
  column starts at frame 1 unless a row is picked. The clocks' offset is the user's to give.
- ⚑ **The engine reads a photograph at the file's own depth and as stored** (`readStored()`): never `cv::imread`.
- The file is compressed: read it with a VTK reader, not grep.
- ⚑ **`vtkXMLUnstructuredGridWriter::Write()` returns 1 on failure.** Ask `GetErrorCode()`, and that the file exists.

## License

SurView DIC is licensed **LGPL-2.1-or-later**, matching FreeCAD's choice in
the same ecosystem. Fully open-source, no proprietary/open-core tier.

Reasons:

- Protects against the scenario this project actually cares about - someone
  taking the whole application, rebranding it, and reselling it closed-source
  - about as effectively as GPL would, since there's no "larger work" for a
  whole-app fork to hide behind: the copyleft obligation to share modified
  source applies to the rebranded fork itself.
- Stays welcoming to outside contributors, who already trust and understand
  LGPL from FreeCAD, VTK, and the rest of this ecosystem.
- Leaves a narrow, accepted gap: someone could extract a specific SurView
  DIC module (e.g. the calibration workflow) into their own separate closed
  product, keeping only that module's source open. Accepted trade-off for
  the contributor-friendliness and ecosystem fit above.
- Neither OpenCorr's MPL-2.0 nor Qt's LGPLv3 essential modules constrain this
  choice - both permit combination with a differently-licensed larger work.

## ⚑⚑ How this project is run - tests, and the order things happen in

**Stated by David, 2026-08-18**, after a piece of work was delivered, verified by
driving the GUI, and reported complete while the repository contained no test
suite at all. The regime below is PlotTracer's, carried over deliberately: same
author, same standards, same expectations. Where anything else in this file
conflicts with it, this section wins.

### The one command

```bash
tools/run-tests.sh      # SurView (unit + walkthrough) AND the pinned engine
```

That is this project's `npm test`. It runs **both halves** - SurView's own CTest
suite and the OpenCorr fork's smoke tests - because SurView builds the engine
from a pinned checkout, and a green SurView suite against a broken engine is a
green suite that tells you nothing. The engine is where the measurement happens.

```bash
cd build-ninja && ctest --output-on-failure    # SurView's half alone, ~3 s
```

⚑ **The suite is headless by construction, not by invocation.** The walkthrough
tests call `show()` on a real main window; registered plainly they inherit
whatever `DISPLAY` the developer has and throw windows onto their desktop
mid-session - which is what happened the first time this suite was run.
`tests/CMakeLists.txt` wraps them in `xvfb-run -a`, so `ctest`, the hook and CI
all behave identically. They cannot merely run offscreen:
`QT_QPA_PLATFORM=offscreen` crashes the VTK OpenGL widget outright, and mapping a
click to an image pixel goes through the renderer's real projection - the thing
those tests exist to check.

⚑ **Builds are optimized unless asked otherwise** (2026-12-23), here and in the
fork. CMake's own default is no optimization, and the solver ran about seventy
times slower that way: in every suite, in CI, and for anyone who built from
source without naming a build type. It also meant the tests ran a different
build from the one the AppImage ships. `-DCMAKE_BUILD_TYPE=Debug` for a debugger.

### The order things happen in

1. **A failing test first.** The cases become named failing tests **before the
   first line of implementation**. Named for the CASE, not the function -
   `a region touching the image edge keeps its subsets inside`, not
   `buildPoiGrid returns cells`. A design doc reads as satisfied; a red test
   does not.
2. **Then the code**, written so it CAN be covered: pure functions taking values
   and returning values, separated from widgets, threads, files and the engine.
   Where logic cannot be reached by a test, that is a structural defect to fix,
   not a fact to accept. `core/PoiGrid.h` and `core/FieldLayout.h` exist for
   exactly this reason - both were carved out of code that was untestable where
   it sat.
3. **Then the full suite** - `tools/run-tests.sh`, engine included - after every
   major piece of work.
4. **Then commit.** Not before.

### What a green test is worth

- ⚑ **A green test proves nothing until it has been shown to fail WITHOUT the
  fix.** Break the code, watch the test go red, put it back. Record what the
  negative check showed in the test file, including what it did *not* catch -
  see the header of `tests/test_image_decode.cpp`, which says plainly that one
  of its cases passes either way, and why.
- ⚑ **A comment may say WHY a mechanism is what it is. It may NOT assert what
  the design requires unless a test of that name enforces it.** A comment
  restating a design is false evidence of compliance: every later reader,
  including its author, checks the header, sees the agreement, and stops looking.
- ⚑ **A walkthrough test may only do what something on screen tells it to do.**
  If a step needs a coordinate, an order or a precondition that no visible text
  describes, that is a **UI defect found at the moment the test is written** -
  not a detail of the test. This is what turns "could Parallel Universe David do
  it?" from a judgement call into a test-authoring constraint.
- **A test must not re-derive the arithmetic it is testing.** The first
  walkthrough helper recomputed the camera's framing instead of asking the
  viewport, assumed `ResetCamera` fits exactly (it leaves a margin), and failed
  by 16 px while the application was correct. Where a test must aim through the
  code under test, prove the property that matters independently - as
  `moving_down_and_right_on_screen_moves_down_and_right_in_the_image` does for
  the coordinate frame, asserting only the direction of travel.
- ⚑ **A FIXTURE THAT AGREES WITH ITSELF CANNOT SEE THE DEFECT.** Earned four
  times over in one night of mutation testing, always the same way: a square is
  its own bounding box, so a broken point-in-polygon test still answers it; a
  circle has one radius, so a circle and an ellipse can swap formulas and only
  the ellipse notices; a displacement with one component at zero cannot tell a
  sum of squares from a difference of them; and a record with BOTH its count
  and its counted-flag cleared cannot tell an AND from an OR, because the lying
  state is the one where they disagree. Build fixtures that are lopsided in
  every axis the code could confuse - and when a case fails to catch the
  mutation it was written for, the fixture is usually the reason, not the rule.
- **Add coverage as part of the same change, never as an afterthought.**

### Layout

```
tests/                        SurView's suite. One executable per subject.
  test_*.cpp                  Qt Test; unit tests run offscreen.
  test_workspace_walkthrough  The e2e half: the real MainWindow, real clicks.
  fixtures/                   Committed inputs with independently verified
                              properties (row-order markers; a pair whose
                              target IS the reference shifted +3 px in x).
tools/run-tests.sh            The one command.
tools/git-hooks/pre-commit    Refuses a commit that does not build and pass.
```

Fixtures are **committed, not generated**: generating them needs a writer whose
own convention would then be the thing under test. Each carries a stated,
independently checked property, and the tests assert against that property rather
than against whatever the code currently happens to produce.

### No em-dashes, ever

**David, 2026-08-18.** There are to be no em-dashes in this code base, in code,
comments, documentation or user-facing text.

Enforced, not remembered: `tools/check-no-em-dashes.sh` runs in the pre-commit
hook and as the first step in CI. It is a check rather than a note because an
em-dash is invisible in review - it is near-identical to the hyphen it should
have been, in a diff, in a terminal and in a code font - so it is exactly the
kind of rule that erodes one character at a time. The 179 swept out of this
repository all arrived that way.

What to use instead depends on where it sits:

| where | substitute | why |
|---|---|---|
| C++ comment | `--` | matches the engine fork's existing convention |
| user-facing string | `-` | `--` in text a user reads looks like a typo |
| Markdown | `-` | |

### The hook

```bash
git config core.hooksPath tools/git-hooks      # once per clone
```

Refuses a commit touching C++ or CMake that does not build and pass SurView's own
tests. It deliberately does **not** run the engine suite (over a minute) - too slow to
sit in front of every commit, and it would train everyone to use `--no-verify`.
The full run stays the author's job, per step 3 above.

### What else gates a change

Once listed here as not done yet, all three now exist: `tools/mutants.py` (mutation testing, run by hand; scores in `ROADMAP.md`
under *Test and tooling debt*), `tools/coverage.sh` (gcovr), and CI in
`.github/workflows/check.yml`, which on every push to main and every pull request
runs the em-dash check, SurView's suite, SurView again under address and
undefined-behaviour sanitizers, and the pinned engine's smoke tests.

## Cross-vendor GPU acceleration

WebGPU compute shaders through **wgpu-native** (MIT or Apache-2.0), looked for at run time and never linked;
NVIDIA, AMD and Intel on Linux, Windows and macOS from one shader. Not VTK's own WebGPU, which
distributions do not build, and not OpenCorr's closed CUDA library.

- The engine holds the solver (`oc_compute_device`, `oc_icgn_device`), beside its own classes; the CPU's stays the reference it is tested against.
- ⚑ Measure a whole run first: photographs spend 5 to 20 per cent of it in the solver, scans 85. So only scans use a card.
- ⚑ Neighboring points are handed over together, and a shader is compiled once: either alone cost ten times the time.
- This is tenet 10's relocated mechanism: heavier machinery on concrete need, never speculatively.

## Engine capability roadmap (OpenCorr fork)

OpenCorr remains the correlation engine - re-validated 2026-07-18 against
the broader headless C++ DIC/DVC landscape (DICe, ncorr_2D_cpp; both read
down to actual source, not just docs). Neither is a viable alternative
*engine*: DICe is Trilinos-coupled (an HPC framework built for clusters,
wrong shape for a single-workstation desktop app); ncorr_2D_cpp is
unmaintained since 2018, with unfixed compiler-breaking issues and a
heavier dependency footprint than OpenCorr. Both are, however, sources of
small, self-contained, BSD-3-Clause capabilities worth porting.

We maintain **katalystnord/OpenCorr**, a fork for SurView-driven capability
work (new classes mirroring OpenCorr's own patterns, or changes touching
private internals) - distinct from small, generically-useful fixes, which
go upstream directly (e.g. PR #24, the missing `<random>` include on
Linux/GCC builds).

This paragraph is where two mechanisms relocated from the Ten Tenets live:
the **upstreaming policy** (tenet 5 - small generic fixes upstream, capability
work in the fork) and **fork-idiom conformance** (tenet 8 - diverge from
upstream on *direction*, but mirror OpenCorr's own patterns inside the fork so
fixes stay upstreamable and the code stays legible).

The upstreaming policy has a failure mode we actually hit: a fix authored on a
standalone branch off upstream and merged *there* does not thereby exist on
`surview-dev` - #25 and #26 were missing from the branch SurView consumes for
two weeks. **Upstreaming a fix is not finished until it is merged back down
into the fork**, and that is checked by content, never by the commit graph
(their commits are not ancestors of `surview-dev`, so `git log` looks fine
while the code is absent). Merge upstream with `-X renormalize`: the fork
normalizes to LF via `.gitattributes` and upstream is CRLF, so without it every
file conflicts end-to-end on line endings alone.

Punch list tracked in [fork issue #1](https://github.com/katalystnord/OpenCorr/issues/1)
is complete (9/9): uncertainty quantification (sigma/beta, from DICe),
calibration - checkerboard + dot-target/donut-marker detection + stereo
epipolar quality metric (from DICe), `.cine` high-speed-camera file I/O
(from DICe's `hypercine`), gradient-free simplex matching (from DICe),
phase-correlation initializer (from DICe), RG-DIC seed-propagation
flood-fill (from ncorr_2D_cpp), sequence/reference-update tracking (from
both), conformal subset shapes - data model only (from DICe). Two small,
generically-useful fixes found along the way went upstream directly instead
of staying fork-only (PRs [#25](https://github.com/vincentjzy/OpenCorr/pull/25),
[#26](https://github.com/vincentjzy/OpenCorr/pull/26)).

Explicitly rejected as not worth porting: DICe's global/regularized
(mesh/FE) DIC as literal code (Trilinos-saturated - a future clean-room
reimplementation against Eigen, not a port, and a large lift); MPI
parallelism (wrong parallelism model for a desktop app - OpenCorr's
existing per-POI OpenMP threading already covers it); DICe's Exodus/HDF5
export (Trilinos/SEACAS-locked - the existing VTK `.vtu` decision already
covers this niche).

### Build integration (settled)

Upstream OpenCorr still ships no CMake library target, so the fork provides its
own (`5d88cea`, written with SurView as the named consumer), and SurView builds
it from a pinned checkout via `add_subdirectory`. Dependencies as built today:
Eigen 3.4.0, OpenCV 4.10.0, pocketfft and nanoflann 1.7.0 (both carried in the
fork), OpenMP. Both
header-include patches Linux once needed are now upstream and carry-free -
`oc_feature_affine.cpp`'s missing `<random>` (our PR #24, merged 2026-08-01) and
the older `world.hpp` removal (upstream since 2024).

Two things worth keeping:

- ⚑ **No FFTW.** It is under the GPL, and until 2026-12-25 it put every program linked
  with the engine under it, ours included, while our license section said otherwise.
  Merging upstream will bring it back: keep `oc_fourier.h`.
- `add_subdirectory(OpenCorr)` makes `find_package(VTK)` fail on
  `JsonCpp::JsonCpp`. CMake validates imported link interfaces at *generate*
  time, so it surfaces after "Configuring done" and blames the `find_package(VTK)`
  line that already succeeded. Fixed with a `find_package(jsoncpp QUIET)` up
  front, like the existing MPI workaround.

### One solver body (2026-12-26)

ICGN and IC-LM, for photographs and volumes, are one body in the fork
(`oc_inverse_compositional_body.h`); a change goes there, once. `ROADMAP.md` has the times.

- ⚑ **`same_answers_smoke_test` compares every solver with recorded answers.** Run it after
  any change to a solver. Record anew only when an answer is meant to change.
- ⚑ **Upstream's changes to `oc_icgn.cpp` and `oc_iclm.cpp` cannot be merged**: read them and
  do them again here.
- The last digits differ between a computer with AVX2 and one without.

## Capabilities weighed and not taken (2026-07-19)

From a source-level pass over DICe and ncorr. Revisit only on concrete need.

- **Global (mesh) DIC**: 6 to 9 weeks, purely additive, for patchy speckle or thin membranes. A regular grid
  would do for a first version.
- **Inpainting at a region's edge** (ncorr): solves a problem OpenCorr does not have, and links GPL SuiteSparse.
- **No gap**: DICe has no volumes, no more than two cameras, no adaptive subsets beyond OpenCorr's.

The two audits of the whole fork (issues #17 and #18) are closed.

## Regions, detected and edited

- **Auto-detect** (`AutoROI`): one region, no holes; it declines rather than cover a picture with no background.
- **Editing**: drag a corner or the whole region, double-click an edge to add a corner, right-click to remove
  one, three at least. ⚑ Moving the region SHARES its gesture with pinning a reading, told apart by whether the
  hand moved; the case carries a click with two pixels of tremor. ⚑ All of it is LISTED IN THE PROJECT TREE,
  because nothing on the image shows it.
- **The speckle estimate is live**: `prepareSpeckleField()` once per image and radius, `speckleQualityIn()` for
  the region. ⚑ A cache buys staleness: the test compares the RESOLUTION, not the sentence that names the radius.
