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
  *Roadmap: cross-vendor GPU acceleration*.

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
it as unavailable - not something we can build, fix, or ship. See GPU
acceleration under Roadmap for the actual plan.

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

The viewport's VTK world coordinates **are** image pixel coordinates - x right,
y **down**, origin at the top-left pixel - which is also the file's own row
order and the engine's `Point2D` convention. A click, a region's corners, a
measured point and a rendered field are all in that one frame, and nothing
converts between conventions.

This had to be established before the ROI work, because it was not true before:

- VTK's image readers disagree about row order. `vtkTIFFReader` honours the
  file's orientation tag (top-down by default); the PNG, JPEG and BMP readers
  all emit bottom-up. Verified by reading a known image through each.
- VTK renders y up, so TIFFs - the usual speckle format - were displayed
  **vertically mirrored**, and PNG/JPEG/BMP were not.
- `showField()` placed the field using engine coordinates straight into world y,
  so the field agreed with the photograph only for TIFF, by accident.

Fixed in two places: `decodeImage()` normalises every decoded image to the
file's own row order (TIFF pinned to `ORIENTATION_TOPLEFT`, everything else
flipped once with `vtkImageFlip`, recorded in `ImageRecord::rowsReversedByDecoder`
and reported in the Record panel), and the camera views the image plane from
**-z** with view-up **-y**. Turning the camera around rather than only inverting
the up vector matters: inverting up alone rotates the view 180° and mirrors x
too. Consequence to remember: overlays drawn in front of the photograph sit at
**negative** z.

### Strain is fitted, not measured (2026-08-19)

Correlation measures displacement at a point. Strain is its gradient, so it has
no value at a single point at all: the engine fits a plane through the
displacements of the neighbours inside a subregion. Three consequences that are
invisible unless deliberately surfaced, and that this codebase now handles:

- **A strain the fit declined is not a strain of zero.** `POI2D::clear()` zeroes
  the strain members, and `Strain::compute()` leaves them untouched when it
  gives up, so "no fit here" and "unstrained here" are the same three zeros.
  `Correlation.cpp` writes a not-a-number sentinel into all three before the
  fit and reads back `strainFitted` from whether the engine overwrote it. The
  same rule as the existing "a rejected point is not a displacement of zero",
  and equally load-bearing: the negative check in `tests/test_strain_measure.cpp`
  records the sentinel being removed and the test going red.
- **The engine does not refuse a subregion that is too small.** When the radius
  search returns fewer than the minimum, `Strain::compute()` silently falls back
  to a KNN search for the nearest N points, however far outside the subregion
  they lie, and returns a field that looks exactly as complete as a good one.
  `core/StrainFit.h` counts the lattice points a subregion actually holds and
  the Analysis panel says so live, while the numbers are being chosen. After a
  run, each point carries how far its fit really reached (`strainReach`, from
  the fork's `POI2D::strain_reach`), exported as `strain_fit_reach_px`.
- ⚑ **A point exactly ON the subregion radius is not used.** The engine keeps
  `distance < radius`, and until 2026-12-23 our count said `<=` with a comment
  crediting nanoflann for it: at the defaults the panel, the drawing and the
  gauge length stated 81 points and 83 px where the fit used 69 and 73.
  `usedByStrainFit()` is the one rule now, and a case holds it to the reach the
  engine reports rather than to a comment.
- ⚑ **A fit stays on its own side of a crack** (`core/SameGround.h`, 2026-12-28): only points connected
  over the region within the subregion's square. Subsets do the same (`ValidPixelMask2D`). ⚑ What is
  left out because the pattern changed divides nothing (`leaveOut()`).
- **Where the fit flattened the strain is said**, on a map and in the report, in photographs and scans (`strainBend()`, `volumeStrainBend()`): a cubic through
  the same points against the plane, counted where it is 3 of its own errors. ⚑ Not a quadratic: with points
  all round its slope is the plane's. It states about 0.6 to 0.7 of what was lost (0.4 to 0.5 in scans), and what it could not have seen.
- **Points correlating below 0.9 are excluded from every fit** (the engine's own
  default). Stated in the panel and counted in the run report, because a sparse
  strain map over a dense displacement map otherwise reads as a fault.
- **Strain is reported only where the displacement it describes was measured.**
  This one is ours, not the engine's: `Strain::compute()` fits at every point it
  is given, and a point whose own displacement was rejected merely excludes
  itself from its own regression and still receives a value from its neighbours.
  That value is an extrapolation into a place the instrument measured nothing,
  and it is indistinguishable downstream from a measured one. Found by exporting
  and reading the file back: a run reported "strain fitted at 1092 of the 1025
  solved points" and the file carried confident strain at 67 points whose
  displacement was not-a-number.

Two display rules follow from the same place, both in `core/FieldLayout.h`:
a strain scale is centred on zero and a displacement scale is not (strain's zero
is a physical state; displacement's is wherever the reference frame happens to
sit, so a specimen that merely translated would spend half the colours on values
that cannot occur), and scale labels are sized in SIGNIFICANT digits rather than
decimal places, since the two quantities sit at opposite ends of the number line
and any fixed decimal count fails at one end or the other.

### Sequences: one reference, many frames (2026-08-19)

A DIC test is a loading series, not a pair of photographs. The interface had
accepted several targets since the first window and measured exactly one, which
is the one place it over-promised outright.

⚑ **Frame order is a correctness problem, not a presentation one.** Sorted the
way a computer sorts strings, `frame_10.tif` comes before `frame_2.tif`, so a
twelve-frame test is measured 1, 10, 11, 12, 2, 3 ... and every individual field
is perfect while the series they form is nonsense. Nothing downstream can detect
it: each frame solves, the displacements are real, and the specimen simply
appears to jump about. `core/Sequence.h` compares digit runs as numbers, and the
project tree is sorted into that order ON IMPORT, so what is listed is what will
be measured and the two cannot disagree unnoticed.

**By default every frame is measured against the original reference**, never
against the frame before it. That is the ordinary meaning of a DIC sequence and
it keeps the displacements directly comparable, but correlation degrades as the
specimen moves away from where it started. Reference updating handles that, and
is off by default (see below).

`SequenceRunner` owns only the loop; `CorrelationRunner` stays the single-pair
engine it already was, with its tests intact. The cost of that separation is
re-reading the reference and rebuilding the solver's preparation per frame,
which is a fraction of a frame's solve and buys leaving the engine containment
boundary alone.

Two defects found while building it, both by tests that were sharpened after
first passing for the wrong reason:

- ⚑ **`CorrelationResult::cancelled` was never set when the cancel arrived
  during the last chunk of a stage** -- the outer loop's own `!m_cancelled`
  condition ended the run without passing through the break that recorded it.
  On any grid small enough to be a single chunk that was EVERY cancel, so a
  stopped run reported a clean finish over a solve it had abandoned. Now asked
  of the flag once, after the loops.
- **Closing the window mid-run aborted the process** with "QThread: Destroyed
  while thread is still running". MainWindow had no destructor stopping its
  worker.

Both were found because a test that passed was not believed: the Stop case
passed with the reach-into-the-frame removed, so it was rewritten to ask the
interrupted frame whether it knew it had been interrupted, and that is what
exposed the sentinel bug underneath.

Export writes one file per frame, numbered and zero-padded, which is how
ParaView groups a series into a time series -- unpadded, `frame_10` sorts before
`frame_2` and the animation plays out of order, which is the same trap as the
frame ordering itself, one layer out.

### Reference updating, and why it is orchestrated here (2026-08-19)

Once too little of the field still correlates against the original reference,
the run re-anchors: later frames are measured against the current frame instead,
each point's displacement is banked, and what is REPORTED stays relative to the
original reference and on the original grid. Off by default, and explained where
it is switched on, because it abandons any point it could not measure on the
frame it happens.

⚑ **THE DECISION RULE COUNTS LOSSES, and getting that backwards made the whole
feature inert.** The first version counted only points that SOLVED, reasoning
that a rejected point holds a status code rather than a poor correlation and so
has nothing to say about the reference. A test asserted exactly that, in those
words, and passed. Then the synthetic tension sequence was run through the
application: solved points fell from 97% of the field to 47% across five load
steps and the reference never re-anchored once, because the surviving half was
still correlating beautifully and was the only half allowed to vote. A point
lost to decorrelation is the strongest evidence there is that the reference has
gone stale. It votes.

One exception, and it is the opposite mistake: a frame where NOTHING correlated
must not re-anchor. Re-anchoring banks the increment just measured; with no
increment it banks nothing, marks every point lost, and the rest of the sequence
measures nothing at all. A stale reference that still fails is recoverable on a
later frame; a field with no tracked points is not. That guard was itself nearly
lost by writing the test assertion to match the implementation instead of
thinking about it.

The default share is **0.90, not ncorr's 0.75**, because the denominator is no
longer ncorr's: theirs is a percentile over the points it could measure, ours is
the share of the whole field still tracking, so the same figure does not mean
the same thing. Set by measurement -- at 0.75 the tension sequence sat at 75.3%
on the fourth step, a hair above, held the reference, and arrived at the fifth
with 47% of points solved. At 0.90 it re-anchors a step earlier and the last
frame keeps 8270 points instead of 5117.

⚑ **THE DECISION THAT SHAPED THIS: it is orchestrated in SurView, not delegated
to the fork's `SequenceTracker2D`.** That class exists, is audited, and does the
same job -- but its API takes the whole sequence at once, loops with all state in
locals, and hands back only the FINAL cumulative displacement plus a bool per
frame. Using it would cost per-frame fields, progress, and cancellation, which
are three things the application already has.

David's question settled the direction, and it splits the two changes the fork
would have needed:

- Per-frame output is a genuine LIBRARY gap. Any consumer of a sequence tracker
  wants the fields, not just the endpoint. Worth fixing in the fork one day, and
  possibly upstreaming. Not needed for this.
- Progress and cancellation are an APPLICATION concern. They exist because a GUI
  has a Stop button, and putting them in a numerical library is SurView leaking
  into the engine -- the half that would make OpenCorr less self-contained, not
  more.

Four things follow, and they are the reasons to prefer composing here:

1. **We already made this decision once and it held.** `CorrelationRunner`
   chunks the POI queue precisely because the engine's `compute()` blocks with
   no progress and no cancel. We composed around it rather than asking the
   engine to grow a callback, and that trick has since survived strain,
   reliability and sequences without the engine knowing it exists.
2. **Testability.** The banking step is pure arithmetic on positions and
   displacements. In `core/ReferenceUpdate.h` it is engine-free, and its whole
   test suite runs in a millisecond with no image and no solver. Inside the
   engine's loop the same logic can only be exercised through a real
   correlation. The trickiest bookkeeping in the project became the most
   cheaply tested code in it.
3. **The engine's API shape is wrong for its own roadmap.** `compute()` takes
   `std::vector<Image2D>` -- every frame resident. The fork has already ported
   `.cine` high-speed-camera I/O, and those sequences run to thousands of
   frames. We stream one pair at a time.
4. **Rebase cost.** Upstream is mid-rewrite; every line added to the fork's API
   is a line to re-port. This adds none.

The honest cost is that the same bookkeeping now exists in two places and a fix
to one will not reach the other. What blunts it is a property test rather than
an argument: **re-anchoring must not change the answer where the original
reference still correlates.** `re_anchoring_does_not_change_the_answer_when_it_
did_not_need_to` measures one sequence both ways and requires them to agree, with
re-anchoring forced on every frame by an unreachable threshold so no
decorrelating fixture is needed. Negative-checked: dropping the banked
displacement reads 0 px where it should read 3, and banking without moving the
reference reads 6 -- the two ways this can go wrong, each caught with a legible
message.

Two rules the bookkeeping enforces, both tested:

- A frame is reported on the ORIGINAL grid in displacement relative to the
  ORIGINAL reference, whatever it was measured against. Otherwise the field
  drifts across the picture as the specimen does, and no two frames can be laid
  over one another or over the reference photograph.
- A point with no increment on a re-anchor frame is LOST, not frozen. Its
  position in the new reference is unknown, so measuring it from then on reads
  the wrong pixels, and a frozen point reports its last displacement forever --
  a region that appears to have stopped moving, which is a measurement rather
  than an absence.

Found while building it: the Analysis panel had outgrown its dock. Mounted
directly, Qt shrank its word-wrapped notes below the height their text needs and
the widgets below drew over them -- the Reference group's own explanation was cut
off mid-sentence with a checkbox on top of it. A wrapped QLabel reports one line
as its minimum, so nothing is loud about it; the panel simply looks broken, and
only at the sizes where it is. It lives in a QScrollArea now.

### Reliability: two questions, never one score (2026-08-19)

Every run now reports how far each point can be trusted, always, with no
setting to forget: tenet 9 makes this the measurement's own account of itself,
and it costs about as much as the solve does (measured 2026-12-23, optimized).
The engine's `Uncertainty2D` provides both metrics; what matters is that they
answer DIFFERENT questions and must never be collapsed into one "quality" score.

- **Noise floor (the engine's sigma, px)** = `sqrt(2*noise^2 / min(sum gx^2, sum
  gy^2))`. Image noise, estimated once globally by Immerkaer, divided by this
  subset's gradient energy. ⚑ **It never examines the target image**, so it says
  how well the measurement could ever have gone here, not how well it did: it
  cannot see decorrelation, out-of-plane motion, interpolation bias or a shape
  function too poor for the deformation. A lower bound, never a total error bar.
  In practice the map is a speckle-quality map in displacement units. Measured:
  0.0031 to 0.0040 px on the shift fixture, 0.0095 px mean on OHT-CFRP.
- **Match conditioning (the engine's beta)** probes the ZNSSD cost around the
  solution actually found, so it does judge this particular match. Dimensionless,
  with an arbitrary scale (it carries DICe's per-axis factors and depends on the
  perturbation size): comparable between points in one run, meaningless across
  runs. Measured 0.18 to 0.41 here.

Both are larger-is-worse, which is the opposite reading from every other
channel, so the screen says so.

⚑ **Strictly positive, not merely non-negative.** The engine writes -1 when it
cannot produce a value, but `POI2D::clear()` leaves both at 0, and zero is the
FLATTERING reading for each: a zero noise floor claims a perfect measurement, a
zero conditioning a perfectly sharp cost. Neither is reachable as a real result,
so anything not above zero was never written. Found by negative check, where a
`>= 0` test happily reported a noise floor of exactly zero at every point.

⚑ **A `-1` conditioning at a converged point is a WARNING, not an absence.** The
engine uses the same sentinel for "not computed" and "the cost was too flat to
probe", which looks like a conflation, but "not computed" fires only for a
failed or out-of-bounds point and neither is ever reported. So among converged
points it can only mean the probe found the cost unusable. Counted and stated,
not left blank. No engine change needed.

Naming is deliberate, to reach all three audiences at once: **"Noise floor,
sigma"** and **"Match conditioning, beta"**. The plain term says what it is, the
symbol is what a DIC-fluent reader recognises, and the word "uncertainty"
appears only in the caption beside it, where it can be qualified rather than
asserted -- a bare "uncertainty" on a colour scale is read as a total error bar
by everyone. Every channel now carries a one-sentence `fieldChannelNote()`
saying what it is NOT, shown next to the number rather than in documentation
nobody has open, and a walkthrough test fails if the noise floor reaches the
screen without it.

The noise floor is also put against the movement it qualifies
(`noiseFloorAgainstMovement()`): "at worst one part in 756 of the largest
displacement measured". A floor of 0.004 px is unreadable alone -- whether it is
excellent or useless depends on how much movement it qualifies -- and the
alternative, colouring the map against some absolute idea of a good noise floor,
would mean inventing a threshold that depends on the measurement being
attempted. This invents nothing: it is the run's own two numbers.

Noise is reported with the RESULT rather than in the image Record panel, even
though it is a property of the reference image, because estimating it needs the
engine and `core/Correlation.cpp` is one of only two files allowed to know the
engine exists.

⚑ **The floor is blind to a pattern that changed; the expected error is not**
(2026-12-26, `core/MatchError.h`). With one speckle in twenty replaced, points were 0.085 px
off over a floor of 0.005. The subset is cut in blocks (4 by 4, 5 by 5 for second order) and what
is left in each, laid over the target, says how hard it pulls at the answer. On ordinary
photographs it agrees with the floor (1 times, 2 for second order), so 4 times is what the
report remarks on. Banked errors add over re-anchors.

- **Where the pattern changed is left out** (`core/ChangedPattern.h`, 2026-12-28), one camera or two fixed ones: found by laying
  the target back over the reference, and the subsets that reach it solved again without it. ⚑ Whether a
  second answer is better cannot be told by the correlation, which always rises when pixels are left out.
  `tools/measure/surview_creep.cpp` is a creep test of half a year with a known answer, `surview_creep_two.cpp` with
  two cameras, `surview_creep_scan.cpp` in scans.
- ⚑ **A point is not given up before that** (two cameras, `GivenUp`): one that matched too poorly or never settled
  is tried again without what changed, by the word of its nearest found neighbor and never its own, since
  whatever is left always matches.
- **Strain has one too** (`core/StrainError.h`), for photographs, two cameras and scans. ⚑ Points
  whose subsets overlap err together; taken as separate, strain looks several times too sure.
- ⚑ **Two cameras' errors are not separate either**: a worn pattern pulls both the same way,
  which moves the point along the surface and hardly toward them. `matchPulls()` keeps the
  blocks, so what is shared cancels; adding variances was three times too large.

### Forgiving DIC: a second pass at the points that failed (2026-09-02)

Most points a solve loses are not unmeasurable places on the specimen; they are
places where the initial guess was poor. Reliability-guided DIC -- the whole
algorithm in Ncorr and VIC-2D -- exploits that from the very first point: one
seed gets a global initial guess, every other subset is initialised from a
converged neighbour. Our first pass initialises each point independently and
throws the signal away. This pass picks it back up, using the engine's
`RegionFit2D` to fit an affine displacement field to the reliable points around
a bad one.

⚑ **THE POSTURE IS FORGIVING (David's call): permissive about what is attempted
and what is kept, strict about what is claimed.** Those are not in tension --
the second is what pays for the first. A pass may re-attempt almost anything and
keep almost anything it improves, because every point it hands back still
carries its own correlation, its own noise floor and the mark saying it was
recovered. Strictness in reporting is what funds generosity in measuring; a
permissive pass without it would just be a field that lies more confidently.
The defaults are therefore wider than the engine's own worked example (seed at
0.8 rather than 0.9, retry below 0.7 rather than 0.5), and all of them are on
the Analysis panel.

What it buys, measured on the examples that ship, with **no point made worse in
any run**:

| pair | solved before | after | rounds |
|---|---|---|---|
| synthetic large_strain 00-05 | 167 | 8099 | 2 |
| synthetic rotation 00-03 | 2574 | 10170 | 2 |
| real tension without holes 00-04 | 5401 | 8455 | 16 |
| real tension with holes 00-01 | 6513 | 9044 | 8 |

On a run that already measured 90 per cent of the field it costs 40 per cent
more time and changes almost nothing; the effort scales to how much is broken.

Five decisions, all settled deliberately rather than in code:

- **A FITTED POINT IS NOT A MEASURED POINT.** The fit borrows an answer from the
  neighbours, so it is an INITIAL GUESS that ICGN re-solves, and what is
  reported is a real correlation measured at that point. Using the fitted value
  directly would put an interpolation into the field wearing the same colour as
  a measurement -- the trap already ruled out for unmeasured points at export
  and for strain fitted onto rejected points.
- **A RECOVERY PASS MAY NEVER MAKE A POINT WORSE.** The one rule the forgiving
  posture does not relax. An answer is kept only if it converged and correlates
  better than the one it replaces, so the pass is safe to run by default: it
  only ever adds. This is what makes permissiveness everywhere else free.
- ⚑ **AND THE CORRELATION MUST BE STRICTLY POSITIVE.** `RegionFit2D` marks a
  point whose displacement it fitted by resetting that point's correlation to
  ZERO -- the engine's own way of saying "borrowed, not measured". A zero is
  therefore the absence of a correlation, not a poor one, and a rule that merely
  asked "did it converge" let every fitted value through as a measurement. Same
  reasoning as "strictly positive, not merely non-negative" for sigma and beta,
  and found the same way. ⚑ **The accuracy suite could not catch it**: on a
  smoothly rotating synthetic field the affine fit is itself accurate to a tenth
  of a pixel, so displacement error cannot tell an interpolation from a
  measurement. Only the correlation can.
- **A recovered point is MARKED**, in the readout, the run report, the `.vtu`
  and the CSV, beside `solved`. It is a real measurement needing no apology; it
  is marked because it reached its answer by a different route, and because
  marking is what lets us keep more.
- **The pass runs in ROUNDS**, each round's recoveries seeding the next, so
  repair spreads inward from good ground. The interior of a large failed patch
  has no reliable neighbour at all on the first round, so a single pass cannot
  reach it however good the fit is. Upstream's own demo does the same, and
  arrives at reliability-guided propagation from the other end.

The neighbourhood is **derived from the grid step and stated on screen** --
four grid steps, a floor of nine neighbours, both from the engine's own worked
example rather than invented -- and overridable, since a derived number a user
cannot see the basis of is a magic number with extra steps.

Two defects found while building it, neither by the thing that should have
caught it:

- ⚑ **A threshold compared in double excluded the point sitting exactly on it.**
  A correlation is a float and a spin box gives a double; widened, `0.9f` is
  `0.899999976`, which is below `0.9`. Invisible, and only at the boundary.
  Both sides are narrowed to float once now.
- ⚑ **THE MOUSE WHEEL WAS EDITING SETTINGS WHILE THE PANEL WAS SCROLLED.** Found
  by screenshot, and the worst shape of defect this application can have: not a
  wrong answer, but a run quietly conducted under settings nobody chose. The
  Analysis panel is taller than its dock, so reaching the lower groups means
  scrolling, and a wheel event over a Qt spin box adjusts the spin box --
  scrolling down to READ the panel moved the strain subregion from 25.0 px to
  11.0 px and the subset radius from 16 px to 11 px, with nothing on screen to
  say so. `WheelGuard` in `MainWindow.cpp` refuses the wheel at any control the
  user has not clicked into and passes it to the scroll area instead. It gets
  worse with every group added to the panel, which is why it surfaced now.

### Reading a sequence as a curve (2026-09-02)

A DIC test is a loading series, and what an experimentalist wants out of one is
a CURVE. Every frame's field could already be looked at one at a time; nothing
put them on the same axes, which was the single largest thing every commercial
tool had that we did not. `core/Series.h` produces the curves and `PlotPanel`
draws them, with **VTK's own charting, not Qt Charts** -- Qt Charts is
GPL-3.0-only and using it would force SurView's licence to GPL, per the build
constraint above.

A **virtual extensometer** is the digital form of the clip gauge it is named
after: two points placed on the specimen with two clicks, and the change in the
distance between them. Verified against the answer the examples ship with: on
the synthetic tension set the gauge reads 0.005, 0.010, 0.020 and 0.036 against
stated strains of 0.005, 0.010, 0.020 and 0.035, pinned by
`a_virtual_extensometer_reads_the_strain_the_sequence_was_given`.

Four rules, each with its own case and negative check:

- ⚑ **It measures the change in the DISTANCE BETWEEN the anchors, never the
  movement of either.** A specimen carried bodily across the frame has strained
  by nothing at all, and reading one anchor's displacement turns a rigid-body
  motion into a large and entirely plausible strain. The case that names this is
  `a_uniform_translation_moves_an_extensometer_without_straining_it`, and it
  exists because a stretch test alone would NOT catch it: under a pure stretch
  about the origin the two happen to agree.
- ⚑ **An anchor reads only where all four grid points around it were measured.**
  An anchor sits between grid points, so its value is always borrowed, and when
  one neighbour is a hole every obvious repair is a lie: three corners quietly
  changes what is averaged, reaching further out reports a displacement from
  somewhere the anchor is not, and a zero drags the reading toward no movement.
  So the reading is refused and the anchor can be moved.
- ⚑ **A gap in a curve is drawn as a gap.** Dropping an unreadable frame joins
  the frames either side into a straight segment through territory nobody
  measured, and that segment is indistinguishable from data. One line plot per
  unbroken run, and the panel says in words that the breaks are missing frames
  rather than smoothing. The CSV export leaves the value cell EMPTY for the same
  reason.
- **A frame that measured nothing has no reading**, not a zero, and a whole-field
  mean averages only measured points -- a rejected point holds the solver's
  leftover guess.

Frames are numbered **one-based** in a Series, because that is what the project
tree and the run log call the same frame; left as the zero-based index a chart
would put the first target at "frame 0" while the rest of the window called it
Frame 1.

**Against time or force** (2026-12-24; `placeSeries()`, `seriesRuns()`), from
what the Analysis panel says now, like the exported files:

- Force stands upright and the quantity runs along the bottom, as a testing
  machine draws it.
- ⚑ **In frame order, never sorted**: unloading comes back along its own path.
- ⚑ **A frame with no force breaks the curve**, like one with no reading.
- The note gives the reference image's own force, since every movement is
  counted from there, and the saved table has both columns with their sources.

Four defects found by looking at the screen, none of them by a test:

- **The explanation was drawn underneath the chart.** `QVTKOpenGLNativeWidget`
  is a native window, and below a stretching one it painted straight over the
  word-wrapped note: a wrapped QLabel reports one line as its minimum, so the
  layout gave the chart the space. The note goes ABOVE the chart now. Same fault
  as the Analysis panel's, one panel along.
- **The field's own explanation bar covered the specimen.** Beside the channel
  selector the note had about 130 px of a 455 px viewport, so it wrapped to
  eight lines and the bar grew over the picture it was explaining. It has its
  own row now. The region bar already carried this exact lesson in a comment;
  the field bar had not learned it.
- **An axis invented readings the data cannot produce**, labelling a four-frame
  series 0, 0.2, 0.4 ... 3 -- a frame 0 that does not exist and no frame 1. Tick
  positions are stated outright now, thinned by a whole number of frames so
  every tick still lands on one. The same fault as a five-tick colour scale over
  a two-state flag, which was fixed in the same session.
- **The curve was drawn black on a dark chart.** `vtkPlot::SetColor` also takes
  unsigned chars, and 0.36 chosen against that overload is 0. `SetColorF` is the
  one that means what it says.

### The repair map, and flag channels (2026-09-02)

`RecoveredOnSecondPass` puts the second pass's work on the colour map. The run
report says HOW MANY points were repaired; a reader's next question is WHERE,
because repaired points clustered along one edge mean a specimen problem and
repaired points scattered evenly mean a settings one.

⚑ **A flag is not a measurement, and every rule written for a continuous
quantity is wrong for it.** Five evenly spaced ticks over a 0-to-1 channel read
0, 0.25, 0.5, 0.75, 1, and three of those cannot occur -- the same fault as
centring a displacement scale on zero, one channel along. `fieldChannelIsFlag()`
exists so the scale bar draws two labels, the colour range spans both states
whatever the data holds (a run that repaired nothing would otherwise paint every
point in "repaired"), and the prose states a COUNT rather than a range. A point
that was never measured is blank here, not zero: drawn as a zero it would take
the same colour as a point the first solve got right, so every hole in the field
would fill in with the most reassuring reading available.

### The main window is one class in nine files (2026-12-28)

`gui/MainWindow.cpp` holds the window, its menus and its docks; each subject has a file of its own:
`MainWindowProject`, `Analysis`, `Frames`, `Cameras`, `Region`, `Images`, `Run` and `Export`. What they share
about the rows of the project list is in `MainWindowRows.h`.

### Folding the panels, and the rule that makes it safe (2026-09-08)

The Analysis panel had grown to five groups and a reader looking for one control
scrolled past four sets of settings they had already decided about. Each group is
now a `CollapsibleSection`: a header with an arrow, a rule under it, and a
one-line summary of what it holds while it is folded.

⚑ **A FOLDED SECTION IS STILL IN FORCE.** Hiding a control does not change it,
and must not: a run measured under settings that are out of sight is still
measured under those settings. That is why every header carries a summary --
folding away a 31 px subset must not make the panel read as though nothing had
been chosen. `a_folded_section_still_governs_the_run` measures a real
correlation with every section folded and requires the strain the folded section
asked for to be fitted. It is the same hazard as the mouse wheel silently
editing a spin box, from the other side: there a setting changed without being
seen, here one could be in force without being seen.

⚑ **AND WHAT MAY BE FOLDED BY DEFAULT IS DECIDED BY WHETHER IT ACTS.** Reference
updating is OFF by default and cannot do anything without being unfolded, so
folding it hides a choice nobody has made. The second pass is ON by default and
changes the field, so a reader who never unfolds it would get a fuller field
than the solver alone produced and never learn that it happened -- the hidden
behaviour this application forbids itself. It stays open. Two existing
walkthrough cases went red when both were folded together, which is how the
distinction was found rather than argued.

⚑ **`NoteLabel`, because this trap has now bitten five panels.** A word-wrapped
QLabel reports ONE line as its minimum in both directions, so any layout that
can starve it will: the Analysis panel's notes were drawn over, the plot panel's
explanation was painted under a native GL widget, the field bar grew over the
specimen, the comparison window's captions had to be given room by hand, and
folding the panel into sections clipped the speckle estimate through the middle.
`gui/NoteLabel.h` answers the layout's question honestly -- `minimumSizeHint()`
returning `heightForWidth()` -- which is what a plain QLabel does not do. Use it
for any note from now on. Setting height-for-width on the size policy is NOT
enough; that was tried first and the text stayed clipped.

**The dock separators are 7 px and tinted**, brighter under the pointer. At Qt's
default they are four pixels of nothing, so a reader has no way to know the
panels can be resized at all. Verified by measuring the pixels, not by eye:
bands of #c8cdd3 at both viewport edges.

### Packaging: the AppImage (2026-09-08)

`tools/make-appimage.sh` builds a single-file AppImage. This is the gap the
competitive review named first: every other tool a working scientist might reach
for ships something they can download and run, and we shipped a build. That is
reasonable to ask of a contributor and unreasonable to ask of the colleague they
want to hand the tool to, who is the person this project exists for.

⚑ **AppImage before .deb, deliberately.** SurView links VTK 9.5 and OpenCV
4.10. A `.deb` would name them as dependencies and install only on
distributions carrying those exact major versions, which is a small and
shrinking set; an AppImage carries them, so it runs on a machine that has never
heard of VTK. The price is a large file and a bundle that must be rebuilt to
pick up a security fix in anything inside it, and both are stated rather than
left to be discovered. The `.deb` still wants doing, and wants a survey of what
the target distributions actually ship first.

⚑ **IT REFUSES TO PACKAGE AGAINST AN ENGINE THAT IS NOT THE PIN.**
`SURVIEW_OPENCORR_PIN` is compiled in and every exported `.vtu` states it, so a
package built from a drifted checkout would hand out files attributing
measurements to an engine that never made them. The configure-time check is
advisory on purpose (see cmake/OpenCorrPin.cmake); this one is not, because a
package leaves the machine.

⚑ **What is handed out is built with `--release`, in a Debian 12 container**
(2026-12-25, `tools/appimage/`). An AppImage does not carry the C library, so one built
on this computer starts only on a system as new; it also carried GPL libraries that
came with Ubuntu's OpenCV, and `make-appimage.sh` refuses those by name now. `tools/appimage/check-runs.sh` measures an example on three
bare systems and looks at the picture: ⚑ one package answered `--version` and opened a
black window, because it carried a `libOpenGL.so.0` newer than the system's half of it.
SurView is therefore linked to `libGL.so.1` in the package.

⚑ **A column of settings is a `PanelScrollArea`, never a plain QScrollArea**
(`gui/PanelScrollArea.h`): that one asks for no width, and with a wide font the ends of
the notes were cut off without a trace. Found on the first bare system tried.

⚑ **Every program is given `src/utf8.manifest` on Windows**: the engine, OpenCV and HDF5 are handed file
names as UTF-8, which Windows otherwise reads as the country's own letters.

⚑ **`LDAI_UPDATE_INFORMATION` must be UNSET, not empty.** Exported empty it
reaches appimagetool as `-u ""`, which it rejects -- and it rejects it at the
very last instruction, after the squashfs is built, so it reads as a packaging
failure rather than as an argument nobody meant to pass.

Verified rather than assumed, 2026-09-08: the AppImage, run with
`env -i` on a virtual display, opens a shipped example, measures the
four-frame translation sequence (682 points solved, strain fitted at 651) and
plots the curve, with the Record panel naming its own mount point as the file's
location. The bundle stands on its own.

Three things worth not re-deriving:

- **A Release build, always.** The debug build is around forty times slower on a
  real correlation, which is the difference between a tool and a demo.
- **`--stage-only` exists so the half that can go wrong quietly is checkable
  without the packaging tools**: what lands in the staged tree, and whether the
  application finds its own examples from it. `exampleSearchPaths()` looks for
  `../share/surview/examples` beside the binary, which is exactly the AppDir
  layout -- verified by running the staged binary and reading the Open Example
  menu off the screen, not by assuming.
- **The staged tree is checked before it is sealed.** A missing examples folder
  is invisible until a first-time reader opens that menu and finds nothing, and
  that reader is precisely who the package is for.

⚑ **The window's icon is a PNG, and the desktop entry's is the SVG.** Decoding
SVG needs Qt's own SVG image format plugin, which is NOT part of qt6-base: on a
machine carrying only the base package the icon renders to nothing and the
window silently has none. Found by CI, which is exactly that machine, against a
developer box where the plugin happened to be installed and every test passed.
PNG is decoded by Qt itself with nothing else installed; the SVG stays the
source of the mark and the file a desktop environment renders.
`tools/make-icon.sh` renders one from the other, and the command lives there
rather than in the `.qrc` because an XML comment cannot contain two dashes in a
row and every inkscape option begins with them.

⚑ **The icon is a Qt RESOURCE, and needs `Q_INIT_RESOURCE`.** It lives in a
static library, and a linker discards any object of one that nothing references:
without that call the icon compiles, packages, and is silently absent at run
time out of an entirely ordinary-looking build. Found by
`the_window_carries_the_application_icon`, which asks for the icon's PIXELS
rather than for the QIcon being non-null -- a QIcon built from something nothing
can decode is perfectly non-null and draws nothing, which is how a missing
image-format plugin would slip through. And the macro must NOT sit in an
anonymous namespace: it declares the generated function at the enclosing
namespace scope, so there it names a symbol nothing defines and the link fails.

### What the camera recorded, at one pixel (2026-09-08)

The point panel answered what a CORRELATION found and had nothing to say until
a run had been sat through. The question that comes first is about the
photograph -- is this exposed properly, does the speckle here carry contrast --
and the Record panel answers it for the image as a whole and cannot answer it
anywhere in particular. Hovering now reads out the pixel under the pointer from
the moment an image is loaded, and a click pins it, exactly as it does for a
measured point. `core/PixelReadout.h` decides what the numbers mean;
`ImageViewport::sampleImageAt()` is the only thing holding the decoded pixels,
so the sampling lives there.

- ⚑ **THE NUMBER IS THE FILE'S OWN, NOT THE ONE ON SCREEN.** The viewport
  stretches the intensity window so a 16-bit image sitting in 0-5000 is not
  rendered nearly black; what a reader sees is a mapping and what correlation
  uses is the file's value. The stretch is stated beside the number rather than
  left to be discovered.
- ⚑ **A PIXEL AT AN EXTREME IS A WARNING, NOT A VALUE.** Every pixel that ran
  out of range holds the same number, so a subset over them has no gradient at
  all and the correlation has nothing to lock onto -- and it reads on screen as
  an ordinary bright pixel. Judged against the extremes the image ACTUALLY
  holds as well as the type's own limits, for the reason `ImageRecord` already
  gives: 12-bit data in a 16-bit file clips at 4095 while the type allows 65535.
  The share of the image at that value is stated with it, because a handful of
  pixels is ordinary and a third of the picture is a wrong exposure.
- **Every channel of a colour pixel, and no luminance**, which would be a number
  the file does not contain.
- **Off the picture reads as absent**, not as a pixel of zero.

Two things found by driving the application, neither by a test:

- ⚑ **CLICKING A SECOND PIXEL RELEASED THE PIN INSTEAD OF MOVING IT.** The
  release rule asked "is this the pinned POINT", and with no field measured
  every point index is -1, so any two pixels compared equal: clicking around
  the picture toggled one reading on and off while appearing to respond. The
  pixel is what identifies a camera reading; the point index means something
  only once there is a field to index into.
- **The camera reading is ONE row, not two.** A row of its own for the position
  put two coordinate pairs in one panel -- the pixel under the pointer and the
  GRID point the measurement below reports on -- which is the "two numbers for
  one thing" confusion in the one place a reader is comparing numbers. The
  position lives in the row's note.
- **The measurement leads once there is one.** With the camera row first, its
  three lines pushed the displacement off the bottom of a dock a few lines tall,
  so a reader who had just run a correlation had to scroll to see what it
  measured. Before a run the camera reading is the only thing there is and leads
  by default.

⚑ **And one gap a negative check exposed.** The walkthrough case compared what
the panel says against what the viewport samples, so a sampler that scaled every
value satisfied both halves and stayed green. `the_pixel_read_out_is_the_one_
the_file_holds_at_that_position` takes its expectation from the marker FIXTURE
instead -- 255 at the top-left block, 128 at the top-right -- which is also the
only case that can catch a reading taken from a flipped image.

### The settings drawn at the size they will be measured (2026-09-08)

Subset radius, grid step and strain subregion are three numbers in a panel, and
the question a person has about them is visual: is this square big enough to
hold distinct pattern, and how much of the specimen does the strain fit average
over? Two switches on the Analysis panel draw the square and the circle over the
reference image, at the nearest point the run would actually measure.
`core/SubsetOverlay.h` decides what is drawn, `ImageViewport` draws it.

⚑ **IN ADDITION to counting the neighbours, not instead of it.** The count is
the rigorous answer to "will the fit have enough points"; the drawing is the
fast answer to "is the pattern in here distinct". The panel now states that
count whether or not anything is wrong with it -- before, only the warning
spoke -- and the marks on the image are which points those are. The same fact is
therefore on screen twice, so they come from one lattice walk and
`the_points_drawn_in_the_subregion_are_the_ones_the_panel_counts` holds them to
the same number in the panel's own words.

Rules, each with a case and a negative check:

- **The square is 2r + 1 px across**, its own centre pixel included, which is
  the subset the engine correlates.
- ⚑ **Snapped to the grid the run will lay out**, not left under the pointer.
  The marks are only the points the fit would really use if the centre is one of
  them, and a box floating between grid points shows a neighbourhood that
  cannot occur. `poiGridExtent()` was split out of `buildPoiGrid()` so the two
  cannot disagree about where points can go; a second copy of that arithmetic
  would be wrong in a way that still looks like a grid.
- **Clamped, never refused**: a pointer at the border still asks a real question,
  and gets the nearest box the run could place. Settings that can place nothing
  draw nothing and give the grid's own refusal, in the same words the run will.
- **Near an edge, and beside a hole, only the neighbours that exist are drawn.**
  The fit genuinely has fewer there, and a hole is where a reader is most likely
  to be looking.

Two things found by looking at the screen, neither by a test:

- ⚑ **The subregion was a solid magenta blob.** 69 points at a 5 px step drawn
  as screen-sized dots merged into a disc that hid both the speckle underneath
  and the circle around it -- a correct drawing, unreadable. Marks are now
  crosses sized in IMAGE pixels, so they cannot touch at any zoom, and they are
  drawn only while the grid is at least 5 widget px open. At a view fitted to
  the window a whole neighbourhood is 43 px wide, and 69 marks in 43 px is
  unreadable however they are drawn; they appear as the view is zoomed in, and
  the panel's count is exact either way. The gate measures the spacing through
  the renderer's own projection, never through a second copy of the camera
  arithmetic.
- **A one-off walkthrough failure on a loaded machine** turned out to be a real
  race in an older case: it waited for the frame counter to reach two and then
  asserted on the project line, which is written when the SEQUENCE ends. It now
  waits for the run to be finished. The same lesson `waitForEnabled()` was
  written for, in a case that had not learned it.

### Measured against the known answer (2026-09-08)

The synthetic examples state the exact deformation of every frame they ship,
and until now only the test suite ever read it. `Analysis > Compare with the
Known Answer` puts three panels side by side: what SurView measured, what the
example states, and the difference. `core/KnownAnswer.h` produces all three and
`gui/ComparisonWindow` draws them, over the same `FieldView` and the same colour
ramp (`gui/FieldColours.h`, factored out of the viewport for exactly this
reason: a second ramp beside the first would eventually differ from it and show
two correct fields as two different instruments).

⚑ **The answer is exact by construction, not accurate to within a warp** --
each frame is rendered afresh from an analytic pattern under a uniform
deformation gradient, so no pixel is ever resampled. That is what makes the
third panel an ERROR map rather than a disagreement between two estimates, and
the screen quotes the file's own sentence saying so rather than asserting it in
our words.

Five rules, each with its own case and negative check:

- ⚑ **ONE colour scale across measured and stated.** Ranged separately, two
  fields look alike however far apart they are: a measurement wrong by half is
  painted in exactly the colours of the answer it missed. `sharedColourRange()`.
  The error map is centred on zero in EVERY channel, displacement included,
  because zero error is the answer being right -- ranged over the errors
  themselves, a field uniformly wrong by 0.4 to 0.5 px spends the whole scale on
  that tenth of a pixel and reads as a field with a hole in it.
- ⚑ **The stated answer is evaluated in the SAME strain measure the run used.**
  The two measures genuinely disagree about the same deformation: a rigid
  rotation of three degrees is exactly zero Green-Lagrange strain and
  cos(3 deg) - 1 in the linear form. That is the linear form's own well-known
  error, and evaluating truth in one measure and the run in the other would show
  a difference of convention as an error of the instrument. Verified on screen:
  on a seven-degree rotation the panel states -0.00745 and the run measures
  -0.00745, mean error 7.3e-05.
- **The stated panel covers every point the run ATTEMPTED, its failures
  included**, while the difference covers only what was MEASURED. The answer is
  known wherever the instrument was pointed; holding the two panels to the same
  shape would hide the thing a reader is looking at the pair to see. And a
  rejected point has no error of zero, the standing rule one map further out.
- **A frame is matched to its answer by FILE NAME, never by position.** The set's
  frames and the application's target list are two orderings of the same images
  maintained in different places. Negative-checked by comparing against the
  reference frame's answer instead: the same screen then reports a 2.5 px error
  on a correct run.
- **Only channels the answer can speak to are offered.** It states a
  deformation, so it says nothing about a noise floor, a conditioning number or
  a repair flag; setting one of those against it would be comparing two kinds of
  thing and calling the difference an error.

Two things found by looking at the screen, neither by a test:

- **The heading said "frame 3" while the log said "frame 2", for the same
  picture.** The stated answer counts frames from the set's own reference and
  the project tree counts them from the first target. Two numbers for one thing
  on one screen is worse than none: the heading names the FILE, which both agree
  on.
- **The scale bar title drew over its own topmost label**, and the widest error
  label ran off the panel edge and lost a digit. A bar in a third of a window is
  not the field bar in a whole viewport: it carries the unit only, since the
  Quantity selector above names the channel for all three panels at once.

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
  both figures. ⚑ `groundOf()` gives ground as an ordinary region; hand on the region itself.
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
- **Voxels that are not cubes**: places and movements are put on one scale, the side
  along x, before strain is fitted. Counted in voxels, a turn alone reads as strain.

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
- ⚑ **A change to the marks takes the result off**, and a run of photographs or
  marks that have since changed is dropped (`m_generation`).

### Several photographs of each visit (2026-12-28)

`core/Visits.h`, "Photographs of each visit" in the Reference section. Each is measured by itself, and a
frame is the later photographs' average less the reference visit's.

- ⚑ **The reference's noise is in every answer, the same each time**: ten photographs of a later visit
  alone gain a quarter, ten of both two thirds. Four of each: 0.0243 px became 0.0118.
- ⚑ **Only noise averages**; what else may be off is stated unreduced.
- Images belong to visits by their place among those imported, so one that is skipped moves no other.
- How far photographs of one moment differ is seen, not calculated, and is said when noise does not explain it; a map shows where.

### The field leaving the application (2026-08-19)

`Export Results (.vtu)` writes the measured field as a VTK unstructured grid,
which ParaView and FreeCAD's FEM workbench open directly. Three decisions worth
not re-deriving, plus one trap:

- **A cell exists where all four of its corners were ATTEMPTED**, not where they
  succeeded (`core/FieldMesh.h`). Geometry then says where the instrument was
  pointed and the data arrays say what came back, so a difficult specimen does
  not quietly export as a smaller one. Cell corners walk the perimeter; listed
  diagonally they make a cell every reader opens, as a bow tie.
- **Nothing unmeasured is written as zero.** In any viewer a field of zeros is a
  perfectly good blue region, indistinguishable from a real measurement of no
  movement. Rejected points and unfitted strains are not-a-number, and a
  `solved` array states the rejection outright rather than leaving it to be
  inferred from the holes. Strain arrays are ABSENT, not present-and-empty, when
  strain was never asked for: an all-not-a-number strain array reads as a
  measurement that failed everywhere.
- **The file states its own coordinate frame**, because no mesh viewer assumes
  ours. Coordinates are reference-image pixels with y DOWN, unaltered, so the
  field lays straight back over the photograph; a reader that assumes y up draws
  it mirrored and cannot tell, since the picture is plausible either way. The
  same trap as the viewport's, one file format further out. Provenance travels
  with it (tenet 10): both images with their SHA-256, the solver and its
  settings, the region, the strain fit, and the engine commit the build is
  pinned to, compiled in as `SURVIEW_OPENCORR_PIN`. Captured when the run
  STARTS, not read back from the panel at export time: the panel keeps taking
  input after a run finishes, and reading it later writes a file stating, with
  a SHA-256 beside it, a configuration that never measured anything.

**The facts a comparison must reproduce are values as well as sentences**
(2026-12-23): `format_version`, the subset radius, grid step, frame and the
whole strain fit, as typed field data named in `docs/specs/field-export-v1.md`,
section 2. The sentences are for people and may be reworded or translated; the
names and values are a contract with other programs, so change them only with
the spec. A value the run has no answer to is absent, never a placeholder.

**A sequence exports one file per frame and a `.pvd`, and a frame's time is the
user's to say** (2026-12-23; `core/FrameTime.h`, `core/CaptureTime.h`, spec
section 4). Not a run setting: it is read from the panel at export, because it
is a fact about the image and not about how it was measured, the opposite of
the provenance rule above.

- ⚑ **Seconds on the `.pvd` axis only when every frame has a time and each is
  later than the last**; otherwise frame numbers, and the log and the file say
  why. Two frames sharing a whole-second EXIF time is the ordinary case, and a
  viewer draws them on top of each other.
- ⚑ **`DateTimeOriginal` and nothing else.** The file's modification time and
  TIFF's `DateTime` move when a file is copied or saved again.
- **Our own three-tag EXIF reader**, because Exiv2 is GPL-2.0-or-later. Its
  fixtures are Pillow's, so it is checked against another program's writer.
- **An even spacing counts imported targets, not measured frames**: a target
  that could not be read still took up its interval.

**A scale and named landmarks tie the field to the part, and touch nothing in
it** (2026-12-23; `core/Landmark.h`, spec section 3). Read at export, like the
frame times. The known length has two uses, and only alignment between separate
sessions makes it part of a run; as a scale, marking it leaves the field alone.

- ⚑ **A wrong scale cannot be seen in a file**, so what could make one is taken
  away: a length marked anew loses the millimeters typed for the last, and a
  different reference image loses the scale and every landmark. Each is logged.
- ⚑ **Marks are placed on the reference, never on a target**: a click is read in
  reference pixels whatever is on screen, so on a target it would be off by the
  displacement itself. The two mark tools show the reference first.
- ⚑ **A marker's size is read from its edges, not its corners**
  (`core/MarkerScale.h`, `readEdges()`). Blur pulls corners inward, so every
  marker read 0.4 to 2.5 per cent small, all sides alike, and their spread said
  ten times less. Edges stay put: 0.06 per cent. One too soft for that gives no
  scale, and neither does one on ground. One scale at a time: typing either takes
  the other off, and says so.
- **Landmark names are unique, ignoring case and spacing**, because the other
  program finds them by name.

**A frame's force comes from a TenSense test record or the user** (2026-12-23;
`core/TestRecord.h`, `core/FrameForce.h`, spec section 5), read at export like
the times.

- ⚑ **Never extrapolated and never read across a gap.** A frame outside the
  record gets no force, which a reader can see; a force held at the last sample
  would look like a measurement.
- ⚑ **A record file that no longer matches its manifest's hash is refused**, and
  so is a commanded force.
- **Typed forces belong to the image's SHA-256, not its row**, so they survive
  targets being added or removed.
- ⚑ **The reference image has a force as well**, by every route: displacement
  is counted from there, so a preloaded specimen compared from zero is compared
  wrongly. Not known is said, never taken as zero.
- ⚑ **A pasted column starts at frame 1 unless a row is picked.** The list's
  first row is the reference, and a force a frame begun there is off by one all
  the way down.
- **The two clocks' offset is the user's to give**, as what the record's clock
  read at frame time 0; it goes in the file.

⚑ **The engine reads a photograph at the file's own depth and as stored**
(`readStored()` in the fork's `oc_image.h`, 2026-12-24). Until then OpenCV cut
every file to 8 bits, so 12-bit camera data in a 16-bit file kept 14 gray levels
while our log said "no conversion", and an orientation tag turned the picture
measured but not the one on screen. Anything here that needs a photograph's
pixels beside the viewport's reads them through `readStored()`, never `cv::imread`.

Provenance is not greppable, and that is a property of the format rather than
an oversight: the file is written in binary mode, so field data is base64 and
compressed on disk. Read it with ParaView's Information panel, or any VTK
reader. A walkthrough test that searched the raw bytes failed against correct
code before this was understood.

⚑ **`vtkXMLUnstructuredGridWriter::Write()` returns 1 on failure.** Verified
against VTK 9.5 in a standalone program, not inferred: given a path in a
directory that does not exist it returns 1 (success) while `GetErrorCode()`
reports `CannotOpenFileError` and no file appears. A writer trusted on its
return value tells a user their measurement is saved when it is not. The error
code is the signal, with the file's existence checked behind it.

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

## Roadmap: cross-vendor GPU acceleration

SurView DIC will target GPU-accelerated solvers via VTK's own WebGPU compute
pipeline (built on Dawn) instead of OpenCorr's existing GPU path. Dawn
targets Vulkan (Linux/Android), Metal (macOS), and DX12 (Windows) under one
API, covering NVIDIA/AMD/Intel and the existing Android target from a single
implementation, and reuses the VTK dependency instead of adding a second
graphics/compute API.

- This is new engineering, not a port: OpenCorr's own CUDA kernels aren't
  open-sourced, so there's nothing to adapt - the published ICGN algorithm
  would be reimplemented as compute shaders from scratch.
- Architecturally a sibling solver module alongside OpenCorr's own classes
  (mirroring their `ICGN2D1`/`ICGN2D1GPU` pattern), not a modification of
  OpenCorr - consistent with "do not merge OpenCorr into this repo."
- Open question, not yet decided: does this module live in this repo or as
  a separate library, mirroring the OpenCorr-stays-a-dependency pattern.
- VTK's WebGPU compute path is new (still landing per VTK's own 2026
  roadmap) and unproven for a workload this numerically heavy - needs its
  own prototype spike before it's a real commitment.
- Sequencing: after a working CPU-path GUI exists, not before. This is
  tenet 10's relocated mechanism - prefer the validated CPU path; add heavier
  machinery (GPU, global/regularized DIC) only on concrete need, never
  speculatively.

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

## Second-pass capability candidates (DICe/ncorr deep dive, 2026-07-19)

With the original 9/9 punch list closed, a deeper pass over DICe and
ncorr_2D_cpp source (not just docs) surfaced further candidates, this time
including higher-effort ones previously passed over as "too big." Not yet
turned into fork issues - listed here for scoping, ordered by suggested
priority.

**Done:**

- Per-point failure-reason taxonomy - done, fork issue
  [#13](https://github.com/katalystnord/OpenCorr/issues/13). Named
  `StatusFlag` enum + `statusDescription()` (was DICe's `Status_Flag`),
  wired through every solver's existing bail-out points. Also added
  Hessian-invertibility rejection to ICGN (not ICLM, whose
  Levenberg-Marquardt damping already handles ill-conditioning).
- Dynamic obstruction/occlusion masking - done, fork issue
  [#14](https://github.com/katalystnord/OpenCorr/issues/14), but re-scoped
  to phase 1 (data model only) on `Subset2D`: making it actually affect
  correlation results turned out to need the same cross-cutting
  correlation-kernel integration as conformal shapes' own deferred phase 2
  below, not a small self-contained addition.

**Large, scoped and deferred - not currently planned, revisit on concrete need:**

- Topology-aware ROI - scoped, then split. Phase 1a (multiply-connected
  regions: an outer shape minus holes, point-membership only) shipped as
  `RegionWithHoles2D`, fork issue
  [#15](https://github.com/katalystnord/OpenCorr/issues/15). The rest
  (ncorr's connectivity-aware `contig_subregion_generator`, clipping a
  subset's own interior to the ROI's real connected-component topology
  right up to a hole/crack edge, plus discontinuity-aware strain fitting
  as a direct follow-on) is **not currently planned**: its value is real
  but concentrated in near-discontinuity precision (fracture-mechanics
  crack-tip fields), not the common case phase 1a already covers, and its
  cost (~6-9 weeks) is risk-concentrated in modifying OpenCorr's
  already-validated ICGN/ICLM hot loops. Revisit if a concrete need for
  precise near-discontinuity measurement comes up.
- Global/regularized (mesh/FE) DIC - scoped in depth (~6-9 weeks, same
  order as topology-aware ROI above), and **not currently planned**, but
  for a different reason than topology-aware ROI: this one is purely
  additive (a new `GlobalDIC2D` solver alongside ICGN/ICLM, touching none
  of their already-validated code) with real, if narrower-than-universal,
  value - specimens with patchy/low-texture speckle or thin membranes,
  where local subset solving simply diverges and a whole-ROI regularized
  solve borrows information from well-textured neighbors. Third solver
  family alongside local (current) and topology-aware, selected per
  correlation run, not simultaneously. Meshing doesn't need
  `artem-ogre/CDT`/Delaunay at all for a v1: OpenCorr's ROI model has no
  hole concept today, so a simple regular-grid mesh (DICe's own fallback
  for hole-free rectangular ROIs) covers the realistic case - CDT only
  becomes relevant if/when ROI holes reach meshing. Revisit if a specimen
  class needing this shows up.

**Scoped and not worth building - revisit only on concrete need:**

- Harmonic/Laplacian inpainting for ROI-edge extrapolation (ncorr's
  `Data2D::inpaint_nlinfo`). Reality-checked, not just license-checked:
  the problem it solves in ncorr (a global FFTW-deconvolution biquintic
  interpolator that's fragile to garbage pixels near a cropped ROI edge)
  doesn't exist in OpenCorr - `BicubicBspline` weighs
  a small local stencil over the whole dense image, never a
  cropped/masked region. The one real present-day use case (failed POIs
  leaking unfiltered into exported raster maps) is cosmetic/export-only,
  already mostly covered by `Strain`'s existing neighbor-regression
  output, and SurView has no GUI export consumer yet to even show the
  artifact. (License note for if this ever gets revisited: ncorr's own
  implementation links SuiteSparseQR/CHOLMOD, GPL-2.0-or-later -
  disqualifying under SurView's LGPL posture; would need a clean-room
  Eigen-sparse reimplementation, never a code lift.)

**Done:**

- Crack/discontinuity full-field diagnostic - done, fork issue
  [#16](https://github.com/katalystnord/OpenCorr/issues/16), as
  `CrackResidual2D`. Backward-warps the reference image through a
  densely re-evaluated local displacement fit and diffs against the
  real target image. Verified empirically, not just argued: the smoke
  test's synthetic two-rigid-piece image gives every placed POI
  zncc>0.9 (56/56, individually perfect correlations) while the
  residual is ~26x higher right at the known discontinuity - confirming
  it catches exactly what pointwise metrics (`StatusFlag`, sigma/beta,
  `SpeckleQualityMap`) can't. Bonus fix landed alongside: `oc_strain.cpp`
  had no degenerate-fit guard and redundantly decomposed the same
  matrix twice - fixed, plus `Strain` got its first test coverage in
  this fork.
- Virtual-extensometer/line-probe UX (DICe's `Live_Plot_Post_Processor`):
  not a port target itself (trivial/file-driven in DICe), but a roadmap
  idea - point/line probes interpolated from the same strain-fit
  machinery the item above already needs.

**Confirmed no gap, nothing to port:** DICe has no DVC/volumetric support,
no true >2-camera triangulation (hard-coded to a stereo pair), and no
adaptive subset sizing beyond OpenCorr's own; its VSG strain is already
matched by `oc_strain.cpp`. Ncorr's `std::thread` domain-decomposition
parallelism is superseded by OpenCorr's existing per-POI OpenMP threading
- confirmed by reading the code, not assumed.

## Full-branch code audit (2026-07-19)

A 3-chunk, 12-agent code review across all 8 established angles, covering
~11K lines of fork content (calibration/cine I/O, matching strategies/
diagnostics, core taxonomy/hot-path) - not scoped to a single feature's
diff, looking for cross-module issues a per-feature review wouldn't catch.

Five confirmed, unambiguous bugs (mechanical fixes, no design judgment
needed) are fixed and committed to `surview-dev`: `FeatureAffine3D`'s
wy/wz copy-paste bug, `CameraCalibrator`'s missing `Calibration::prepare()`
call and an epipolar-residual distortion-domain mismatch, `CrackResidual2D`
missing its `zncc<0` gate, `SimplexMatch2D` discarding its own convergence
flag, and an `oc_io.cpp` cluster (sentinel values leaking into exported
heat-maps, a binary/text file-mode mismatch, missing CSV bounds-checking,
a save function with no load counterpart).

Remaining findings - items needing real design judgment before fixing,
plus a longer tail of smaller/structural findings - are tracked in
[fork issue #17](https://github.com/katalystnord/OpenCorr/issues/17)
(closed 2026-07-19: all of Wave 2 and the Tier 2/3 backlog fixed or
explicitly resolved as "not pursued, with reasoning recorded"), not
itemized here.

A second full-branch audit, same methodology, run against the fork state
after #17 closed (to check whether that round's own fixes introduced
anything new and catch what the first pass missed), is tracked and closed
in [fork issue #18](https://github.com/katalystnord/OpenCorr/issues/18):
three hypercine `read_header()` crash bugs (div-by-zero, an out-of-bounds
read, a 32-bit-overflowing truncation check), a missing `num_threads()`
guard on `CrackResidual2D`, a `stereoCalibrate()` call missing
`CALIB_USE_INTRINSIC_GUESS` (silently discarding the previous round's own
per-camera intrinsics fix - confirmed empirically against OpenCV
directly), a genuine coordinate-frame mismatch in `SequenceTracker2D`'s
reference-update bank step, a `Uncertainty2D` beta-sentinel inconsistency
plus a matching out-of-bounds probe gap, a `Polygon2D::contains()`
degenerate-edge bug, missing validation in `loadTable2D`'s legacy-format
inference, a real (if modest) perf regression in `ransacAffineFit`'s
per-trial hot loop, and one more upstream PR
([vincentjzy/OpenCorr#27](https://github.com/vincentjzy/OpenCorr/pull/27)),
merged 2026-08-01 along with #24-#26.

## Not yet decided - pending from 2026-07-17 research

Two research passes (competitive review of 11 open/commercial DIC GUIs;
deep OpenCorr source review) surfaced findings not yet turned into scope
decisions:

- **Calibration module**: **built 2026-12-24** (see *Calibrating two cameras*
  above). Of the review's ideas, live pose coaching is not there: it needs a
  live camera.
- **Uncertainty quantification module**: **done 2026-08-19** (see *Reliability:
  two questions, never one score* above). Both metrics run on every
  correlation, are selectable as field channels, are qualified on screen, and
  travel in the `.vtu`. Still to be designed: a per-POI readout on hover, and
  whether to flag points whose displacement is smaller than their own noise
  floor.
- **ROI tooling**: auto-detect/threshold-based segmentation was unclaimed by
  every tool reviewed (open or commercial) - engine-side implementation done
  (`AutoROI`/`SpeckleQualityMap`, fork issues #11/#12 - an MIG quality
  map feeding an Otsu-threshold segmentation into the existing `Polygon2D`
  ROI model; SSSIG and SIFT-density/evenness are separate whole-image
  quality scalars `SpeckleQualityMap` also computes, not inputs to
  `AutoROI`'s own segmentation). Known limitation: single-region-only, no
  hole support. **The GUI is now built too** (2026-08-18): click-to-place
  polygon drawing in the viewport with an on-screen mode bar carrying its own
  Undo/Close/Cancel, an Auto-detect button over the same `AutoROI`, and the
  region restricting the POI grid via the engine's own `Polygon2D::contains()`.
  **Editing a committed boundary is built** (2026-09-11): drag a corner to move
  it, drag inside it to move the whole region, double-click an edge to add a
  corner there, right-click a corner to take it out, with three corners as the
  floor and the refusal said rather than done silently. ⚑ Moving the region
  SHARES its gesture with pinning a point reading, and the two are told apart by
  whether the hand actually moved: without that threshold every attempt to pin a
  reading inside the region would nudge the boundary by a pixel or two, which is
  the sort of damage nobody notices until a run reports a different field. A
  synthetic click cannot see that - it sends press and release at one position
  and never consults the threshold - so the case carries a click with two pixels
  of tremor in it, which is the only kind a hand makes. ⚑ All three are LISTED IN THE PROJECT TREE, because none of them is
  visible on the image: the handles only announce themselves once the pointer is
  already over one, and a capability nobody has a reason to look for is one this
  project treats as absent. That listing is itself a fix - written as one line
  the sentence was the half the dock elided, while a case asserting "the screen
  says dragging is possible" passed on the strength of a string nobody could
  read. **The speckle estimate is live** (2026-09-11): it follows the region and the
  subset radius, and says which of the two it is describing. ⚑ What made it
  affordable was splitting it in half. The cost is a windowed gradient pass over
  the WHOLE image, which depends on the image and the radius and not at all on
  the boundary - so `prepareSpeckleField()` does that once and
  `speckleQualityIn(field, roi)` walks the region's own bounding box. Measured
  before the split: about a second per call on the images that ship, recomputed
  on every change to the region, which with four editing gestures is a frozen
  window a reader meets constantly.
  ⚑ A cache buys staleness, and a stale estimate is worse than a slow one: a
  figure computed for a 16 px subset printed beside the words "32 px subset"
  reads exactly like a true one. The field is rebuilt when the image or the
  radius changes, and the case pinning that compares the RESOLUTION rather than
  the sentence, because the sentence names the radius from the control and
  changes whether or not the estimate behind it did.
- **VTK `.vtu` export**: confirmed a real differentiator empirically - only
  1 of 11 tools reviewed has any VTK-family export. **Built 2026-08-19** (see
  *The field leaving the application* above): points and quad cells, every
  channel the run measured, and full provenance in the file's own field data.
  Still to be designed: exporting a sequence rather than one field, and whether
  a plain CSV alongside it is worth having for spreadsheet users.
