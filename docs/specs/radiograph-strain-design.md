# Strain from two radiographs of a visit: design

Written 2026-12-29. For long tests in a CT scanner, creep above all: one full scan at the start, then
two radiographs at each visit instead of a scan. The method is tried on a real bar in
`tools/measure/radiograph_strain_real.py`; what it gave is in `ROADMAP.md`.

## What the user does

1. **First visit:** one scan, and two radiographs about 90 degrees apart, away from the directions in
   which the specimen is thickest.
2. **Every later visit:** two radiographs in the same two directions, with the same voltage and lens.
3. In *Strain from Two Radiographs*: opens the scan, the scan's own radiographs (the file it was made from), and
   adds the visits.

What comes out is one curve of strain against time, with its uncertainty, and how the specimen
stretched along its length at each visit. ⚑ Not a map of the inside: two shadows do not hold one,
and the screen says so.

## How it is measured

1. **Where the scanner's axis stood**, once: shadows of the reference scan, calculated, are laid on some
   twenty of its own radiographs. No other file is asked for this, and what is left over is reported.
2. **A rough place at each height**: strips of the visit's radiographs are looked for in the calculated shadow.
3. **The movement**: the scan is moved, and its two shadows calculated anew, until they fit both
   radiographs. Along the specimen, across it both ways, and the change of width, at some nine heights. More are
   noisier and fewer cut the corners of an uneven stretch, so it is a setting. How it bends follows from
   its movement across: no more unknowns.
4. **The scan's own radiographs in the same directions are measured the same way, and their reading taken off** every
   visit's. On the real bar that leaves about 0.01 per cent of strain, where it was up to 0.015.
5. Strain is the slope of the movement along the specimen, over a stretch the user chooses.

## Rules

- ⚑ **The axis is put right in the scan, never in the shadow alone.** Ten voxels nearer the source read as
  0.1 per cent of stretch.
- ⚑ **The scan is matched to radiographs, never the other way round**: no radiograph is resampled.
- ⚑ **A specimen nearer the source looks larger, just like one that stretched.** Two directions tell them
  apart, one does not, so a visit with one radiograph, or two within 30 degrees, is refused.
- ⚑ **A change in distances or lens between visits is a change of scale.** The files state both; a
  difference refuses the visit by name. What the files cannot tell, a source spot that wandered, is
  only seen on something that did not deform: still ground, as for scans.
- ⚑ **A bent specimen has no one strain.** The second bar stretched 3.28 per cent on one side and 2.96 on the other:
  the figure is for the middle, and the difference across is stated beside it.
- ⚑ **A shadow that fits is no proof.** A smooth bar's fits perfectly wherever along the bar it is laid: one read 17 per
  cent at rest. So what looks the same a little further along is taken from both, and the rest compared by how it changes
  along the specimen, in twenty short pieces; the worst quarter's average must be 0.75. Uncertainty worked out from
  the fit does not tell (0.03 per cent for that bar), nor whether the fit has settled.
- A height where the shadow is not found has no reading, and a stretch over too few heights has no strain.
- The uncertainty stated is how far the reading at rest repeats, not the fit's own error, which is
  many times smaller. ⚑ Where the scan has none in a visit's directions there is none to state, and that is said.

## Files

Zeiss first (`.txrm`, `.xrm`), since that is the only make tried. They are compound files; a small reader of
our own, which refuses what it does not understand.

- `ImageInfo/`: width, height, number, `Angles`, `StoRADistance`, `DtoRADistance`, `PixelSize`. ⚑ The distances
  are in millimeters in a radiograph's file, that of the source negative, and in micrometers in a reconstructed scan's.
- `ImagesTaken` is less than `NoOfImages` where a run was stopped. Dates are of the scanner's clock, the month first, the year in two
  or four figures, and may have places left for pictures that were never taken.
- `ImageDataN/ImageM`: a hundred to a folder. Type 5 is 16-bit, type 10 is 32-bit floating point.
- `ReferenceData/Image` is the picture without a specimen, of a type of its own. A single `.xrm` may have none, and is
  then not usable by itself.
- `Alignment/X-Shifts`, `Y-Shifts`: how far the scanner moved each picture on purpose.

Other makes come as pictures with a table of angles and distances, once somebody has some to try.

## Order of work

Each step is of use by itself, and is stopped at if the one after it does not hold.

1. **Done 2026-12-29. The second NIST bar** through the existing tool: 3.16 to 3.17 per cent where the scans say 3.12.
   ⚑ The 0.04 is no difference that can be told: height by height the two are 0.26 voxels apart, up and down
   along the bar, and the trend in that is 0.025 +- 0.026 per cent.
2. **Done 2026-12-29. The reader** (`core/RadiographFile.h`, `core/CompoundFile.h`), against files written by the test and,
   by hand, against olefile on eight real ones from two scanners, one of them stopped after 4 of 300 pictures: size, angles, distances, shifts, times and
   pictures all the same. The first, a middle and the last picture of each, 3.3 GB for the largest, took two seconds in all.
3. **Done 2026-12-29. The shadow and the axis** (`core/Shadow.h`), against a made-up specimen whose shadow is known by formula:
   the axis within 0.002 voxels, whichever way the scan is numbered and the angles go. On the two real bars within 0.07
   of the tool's, in 4 seconds; the other bar's radiographs are refused, their shadows lying 100 pixels astray.
   ⚑ On the processor first. It is the slow part, and suits a graphics card later, or the software one.
4. **Done 2026-12-30. The movement and the strain** (`core/RadiographStrain.h`). A made-up specimen, photographed by formula with
   noise: 0.0006 per cent at rest, 0.001 put back elsewhere, an uneven stretch to 0.03 voxels. The real bars, nine pairs: within
   0.012 per cent at rest, and within 0.02 of the tool's under load, in 15 to 25 seconds where it takes five minutes.
   ⚑ The made-up one, bent, showed what the real ones hid: the lean of a cross-section counts from where its middle has come to. From
   where it was, bending read as 0.03 per cent of stretch.
5. **Done 2026-12-30. From files to a curve** (`core/RadiographSeries.h`): the axis once, each visit's two pictures chosen, the scan's own
   radiographs measured in the same directions and taken off, a report and a table. NIST's files as they are, first bar:
   3.015 per cent, scans 3.04; at rest 0.0045, scattering by 0.006.
   ⚑ A wrong voxel size gives a strain that looks right. The scan's own radiographs then read one where there was none: refused.
   ⚑ A scan may be a mirror image of the specimen. It fits in the middle and not toward the ends, and read 0.9 per cent at rest.
   Both ways are followed to the end, for before the axis is found they are too alike to choose by.
6. **Done 2026-12-30. On screen** (`gui/RadiographWindow.h`), in a window of its own, for none of the volume window's settings
   apply; with the curve on the Plot panel, the saved table, the project and the manual (chapter 23).

## Not known

- **Taking the specimen out and back weeks later.** All that was tried lies within one session of one scanner,
  so 0.01 per cent is the best there is, not what a visit will give.
- Real wood and plastic. Made-up ones (`tools/measure/surview_radiograph_materials.cpp`): wood's grain and plain plastic have nothing to
  follow and are refused; with metal powder both read to 0.03 per cent. The real bars had powder too.
- Twist: the movement above does not describe it. Stretches of ten per cent and more: mostly refused.
