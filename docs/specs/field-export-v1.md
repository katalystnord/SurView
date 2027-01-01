# SurView field exports, version 1

**Status: approved by David, 2026-12-23.** Built in SurView: sections
2 to 5, with one route of section 5 left open (finding the clocks' offset
from an event both saw). Section 6, GridForge's half, is not built yet.

A measured field leaves SurView as a file and nothing else (tenet 6).
Version 1 makes that file complete enough for GridForge to set a
CalculiX prediction beside it, point for point, on like terms: the
comparison GridForge's survey calls the reason it was first thought of
(GridForge `docs/survey/README.md`, item 10; its ROADMAP Phase 5).
ParaView, FreeCAD FEM and anything else that reads VTK gain the same.

**Aim (David, 2026-12-16):** MatterSense, SurView and GridForge are to be
flexible, adaptable and robust, and work in many different set-ups:
different cameras, testing machines, DIC tools and ways of working. For
this file that means three rules, applied throughout:

- **Open to any producer.** GridForge reads what a file declares
  (`format_version` and the values of section 2), never whether SurView
  wrote it. Any DIC tool, or a script converting another tool's output,
  that writes these values gets the same comparison.
- **Every addition optional, every absence handled.** A file missing a
  value still compares as far as it can, and says what it could not do
  and why. No value is required unless the comparison is meaningless
  without it.
- **More than one way in.** Where a fact can come from several places
  (a force, a time, a landmark's position), each route is offered and
  the file records which one was taken.

Everything here is **additive** to what SurView writes today: no array is
renamed, removed or changed in meaning. A reader of today's files keeps
working.

## 1. What is written today (call it version 0, at `ee69db0`)

`Export Results (.vtu)`, `core/FieldExport.cpp`: one image pair as a VTK
unstructured grid.

- **Points** at the measured points, in reference-image pixels: x right,
  y DOWN, origin at the top-left pixel centre, z = 0. **Quad cells**
  where all four corners were attempted (`core/FieldMesh.h`).
- **Point arrays**: `displacement` (u, v, w; px, same frame, w always 0),
  `displacement_magnitude`, `zncc`, `solved` (0/1),
  `recovered_on_second_pass`, `displacement_noise_floor` (sigma, px),
  `displacement_expected_error` (px, one standard deviation along the worse
  direction, from how far the parts of a subset disagree; since 2026-12-26,
  and with two cameras in mm, section 2.1),
  `match_conditioning` (beta), `subset_clipped_share`, `measured_share`,
  `changed_share` (the share of the subset left out because the pattern there had
  changed; only where that was looked for, since 2026-12-28),
  and, only when strain was fitted, `strain_exx`, `strain_eyy`,
  `strain_exy` and `strain_expected_error` (one standard deviation of the
  least certain of the three, from the expected error of the movements the fit
  used; since 2026-12-26), and `strain_flattened` (about how much the fit lost at least
  where strain changes within its radius, of the component that lost most, and 0 where none stands out of the
  noise; since 2026-12-28; in the table always, empty where it was not looked for). Anything not measured is not-a-number, never zero.
- **Field data**: one string array per statement (`producer`, `engine`,
  `coordinate_frame`, `reference_image` and its `_sha256`, the same for
  the target, `correlation`, `region_of_interest`, `strain`,
  `spatial_resolution`, `reliability`, `masking`, `changed_pattern`, `changed_light` (since 2026-12-30) and `movement_jumps` (where looked for), `session_alignment`,
  `result`). Each is a sentence for a person.

Three gaps stop a program from comparing against it: the settings a
comparison must reproduce exist only inside sentences; nothing gives a
physical length; and only one frame can be exported, with no load or
time on it.

## 2. Values a program can read

Beside each sentence, the same facts as typed field-data arrays, one
value each. The sentences stay: they are for people, these are for
programs, and a test checks that the two agree.

| Field-data array | Type | Value |
|---|---|---|
| `format_version` | int | `1` |
| `coordinates` | string | `reference_px_y_down`: the frame of section 1, unchanged; or `specimen_mm`, a surface measured by two cameras (section 2.1) |
| `subset_radius_px` | int | the correlation subset's half-width |
| `grid_step_px` | int | spacing of the measured points |
| `strain_measure` | string | `cauchy` or `green_lagrange` (absent when strain was not fitted) |
| `strain_shear` | string | `tensor`: `strain_exy` = ½(∂u/∂y + ∂v/∂x), plus the quadratic terms under `green_lagrange` |
| `strain_fit` | string | `plane` for SurView: see below. Another producer names its own method (e.g. `quadratic`, `gaussian_weighted`) |
| `strain_fit_radius_px` | float | the subregion radius; a point exactly on it is NOT used |
| `strain_fit_min_points` | int | fewest neighbours a fit accepts |
| `strain_fit_zncc_floor` | float | neighbours correlating below this are left out (0.9 today) |
| `mm_per_px` | float | **only when a scale was given** (section 3) |
| `scale_source` | string | how `mm_per_px` was found, and where on the image |
| `frame` | int | one-based, as the project tree numbers it |
| `frame_time_s` | double | only when a time is known for the frame; `frame_time_source` says from where (section 4) |
| `frame_force_N` | float | only when a force is known for the frame (section 5) |
| `frame_force_source` | string | `test_record` or `typed`, with `frame_force_N`; and for `test_record`, `frame_force_join` (`sha256` or `time`) and `frame_force_record` (the record and its SHA-256) |
| `reference_force_N` | float | only when the force in the reference image is known; with `reference_force_source`, `_join` and `_record` as for the frame (section 5) |

**The strain fit, stated exactly**, so a reader can reproduce it (it is
the engine's `Strain`, `oc_strain.cpp`, read 2026-12-16): at each point,
take the measured points strictly closer than `strain_fit_radius_px`,
the point itself included, and of those the ones whose zncc is at least
the floor; fit u and v separately as planes, a + b(x - x0) + c(y - y0),
by unweighted least squares; the gradients are the planes' slopes. Fewer
than `strain_fit_min_points` left after the floor, or a neighbourhood of
rank below 3, gives no strain, and a point whose own displacement was not
measured is given none either.

⚑ **Strictly closer, and it matters at the defaults.** The engine keeps
`distance < radius`, and a radius that is a whole number of grid steps
puts points exactly on it: 25 px on a 5 px step fits 69 points, where
counting the boundary in gives 81. Found 2026-12-23 while building this;
SurView's own panel had been stating 81. A reader reproducing the fit
with `<=` fits a different field.

⚑ When fewer than `strain_fit_min_points` lie inside the radius, counted
BEFORE the zncc floor is applied, the engine quietly takes that many
nearest points instead, however far away they are, so that point's strain
is averaged over more ground than the stated radius. Version 1 therefore
adds a point array `strain_fit_reach_px`: the distance to the farthest
neighbour the fit actually used, not-a-number where there was no fit
(the fork's `POI2D::strain_reach`). The CSV carries it as a column of the
same name.

### 2.1 A surface measured by two cameras

Added 2026-12-24. A reader tells the two kinds apart by `coordinates` alone.
With `specimen_mm`:

- **Points** are places on the reference surface, in millimeters along the
  specimen: origin at its middle, x along its length (or the left picture's
  horizontal), z out of it toward the cameras, y square to both. A point never
  located on the reference has no place and is not in the file; `result` says
  how many.
- `displacement` (x, y, z) and `displacement_magnitude` are in mm, in the same
  axes, which are kept for every frame. No `mm_per_px` is written.
- Strain is of the surface where the point lies, `strain_exx` along the
  specimen's x laid down on it. There is none through the thickness.
- `displacement_sigma` (x, y, z; mm): one standard deviation from image noise
  alone. A lower bound.
- `displacement_expected_error` (x, y, z; mm): one standard deviation from how far
  the parts of the subsets disagree in both cameras, so it also sees a pattern that
  changed. Nothing of the calibration's error is in it.
- `camera_mismatch_px`: how far the two sights miss each other, rms over both
  photographs.
- `reference_px` (x, y): the point in the left reference photograph, in the
  frame of section 1.
- `match_noise_floor_px` takes the place of `displacement_noise_floor`, which
  would no longer be of the displacement.

Field data: `right_reference_image`, `right_target_image` and
`camera_calibration`, each with its `_sha256`; `two_cameras`, a sentence;
`specimen_origin_mm`, `specimen_x`, `specimen_y` and `specimen_z`, where the
axes lie in the left camera's frame (x right, y down, z away from it); and
`landmark_mm` beside `landmark_px`, not-a-number where the ground around the
landmark was not measured.

### 2.2 A surface measured by one camera carried around

Added 2026-12-27. As section 2.1, `coordinates` included, with the reference photograph's camera in place
of the left one, and with where the camera stood in both stated errors. In place of the right images and the camera
calibration, field data: `reference_state_images` and `state_images`, a value for each photograph of the first
state and of this one, each with its `_sha256`; `calibration_board` with its `_sha256`, and
`calibration_board_check_lengths_mm`, a sentence; `one_camera`, a sentence. `target_image` is the first photograph of
this state, whose time and force are the frame's.

A specimen measured from several sides has a file for each, `NAME_side1_0001.vtu` and so on, in that side's own axes. x is
the same direction on all, but on a side that looks along it, which has an x of its own; y and z are not. Field data: `side`, `sides`, and `side_to_first_side`, twelve
numbers that take a place to the first side's axes: a turn, row by row, and a shift in mm.

`NAME_0001.vtu` then holds all sides together and is for looking at. Its `coordinates` is `first_side_mm`: places and
`displacement` along the first side's axes, with `side` at every point, and none of the errors, which are in each side's file.
A side with an x of its own has no strain here: `strain_exx` and the others are not-a-number on it.

## 3. A physical scale, when there is one

Coordinates and displacements stay in pixels in every version: the
record is kept as it was measured (tenet 10), and the conversion is the
reader's, with its factor stated. What is new is that factor.

The known length SurView already marks (`core/Roi.h`, `KnownLength`,
also used for aligning a separate session) has an optional real
length in mm, typed by the user. When given, the file carries
`mm_per_px` = mm / px and a `scale_source` naming the two ends and how
finely they were marked. Neither is present otherwise. It can be given
after the run, since nothing measured depends on it.

Or the scale comes from printed code markers on the specimen, whose
size the user gives: `mm_per_px` is that side over the mean of all
their sides, and `scale_source` names the markers and how far the sides
differ. The two arrays are the same either way, and there is one scale
in a file, never two.

⚑ With one camera, a scale holds only in the plane where the length was
marked. A length on a ruler held in front of the specimen scales the
ruler. `scale_source` says this in its sentence; GridForge reports the
disagreement when its own placement (section 6) measures a different
scale.

### 3.1 Landmarks

A landmark is a place the user can find both on the photograph and on
the part: a hole's centre, a corner, a scribed mark. SurView lets the
user mark them on the reference image, each with a name ("left hole
centre"), the way it marks a known length. The file carries them as
field data: `landmark_names` (strings) and `landmark_px` (x, y in the
frame of section 1), one entry each, in the same order. Like ground and
the known length, they are no part of the region measured. Both arrays
are absent when there are none. Names are unique within a file, ignoring
case and spacing, and a position may be a fraction of a pixel, since a
hole's centre is worked out rather than clicked. The point on
the part that each name stands for is GridForge's half (section 6).

## 4. Sequences

Exporting a measured sequence writes `<name>.pvd` and `<name>_0001.vtu`
onward, one complete version 1 file per frame, the same reference in
each. ParaView opens the `.pvd` as an animation. A frame where nothing
was measured is still written, every point `solved` = 0: a dropped frame
would join its neighbours into a curve nobody measured.

A frame's time, in seconds, comes from the source the user chooses, and
`frame_time_source` names it:

| `frame_time_source` | Where the time comes from | Zero is |
|---|---|---|
| `image_metadata` | EXIF `DateTimeOriginal` with its sub-seconds, in a TIFF, JPEG or PNG | the moment the load was applied, where the user gives it (added 2026-12-24); otherwise the reference image, or the first frame with a time when the reference records none |
| `file_name` | numbers read out of each file name by a pattern | whatever the names count from |
| `frame_rate` | so many frames a second, typed | the reference image |
| `frame_interval` | so many seconds between frames, typed | the reference image |
| `camera_record` | the camera's own timestamps (`.cine`) | not written by SurView yet: it cannot import a `.cine` |

The sentence `frame_time` says the same for a person: the time, its
source, what zero is, and whether the source was good only to the whole
second. A producer with another source names its own; a reader treats
one it does not know as a time all the same.

- **A frame the source gives no time for has none**: `frame_time_s` and
  `frame_time_source` are absent from its file, never zero.
- **The `.pvd` timestep is `frame_time_s` where every frame has one and
  each is later than the one before, otherwise the frame number**, and a
  comment at the top of the `.pvd` says which, and why. A time may be
  negative: the image was taken before the load went on. Each file's own
  `frame` and `frame_time_s` are unaffected by that choice.
- **EXIF `DateTimeOriginal` only.** A file's modification time and TIFF's
  own `DateTime` both change when a file is copied or saved again, and
  look exactly like a capture time when they have.
- **The offset from UTC is used only when every image records one.**
  Applied to some and not others it moves those frames by whole hours.
- **Evenly spaced frames are counted among the imported target images**,
  so one that could not be measured still takes up its interval.

## 5. A force for each frame

The comparison needs to know where along the test each frame was taken,
and force is the quantity both sides share. The user chooses, per
project, where SurView gets it from (David, 2026-12-16):

**A. From the testing machine's record: MatterSense first.** SurView opens
the test record and takes each frame's force from it.

- **By image, when MatterSense captured the frames itself.** The record's
  `frames.csv` (MatterSense test record, section 6) lists each frame's
  SHA-256 and `force_at_capture_N`. SurView already hashes every image it
  loads, so a frame is joined to its row by hash: exact, no clocks
  involved, and a frame with no matching row is said, never guessed.
  `frame_force_join` = `sha256`.
- **By time, when another camera took the images.** Each frame's time
  (from the image source; `.cine` records one) is set against the
  record's force channel, interpolated linearly between the two nearest
  samples as MatterSense itself does. This needs the two clocks on one
  time base: the offset between them is given by the user, or found from
  one event visible to both (the first frame of movement against the
  start of the force rise), and written into the file with how it was
  found. Built: given by the user, as what the record's clock read at
  frame time 0. Not built: finding it from an event. A frame outside the
  record, or beside a sample with no force, gets none; nothing is
  extrapolated. `frame_force_join` = `time`. Not offered when the record keeps no
  time at all (a machine export with no time column, or a record from
  before MatterSense kept one): the choice is shown, disabled, with that
  reason.

Other testing machines are reached two ways: through MatterSense, which
already imports machine exports into a test record, and later by
readers of their own export files beside MatterSense's. The file SurView
writes does not change either way.

For an imported machine export, the machine's own time column is carried
in the record as `t_source_s` beside every channel (MatterSense test record
spec, section 12, added 2026-12-16 for exactly this join), so joining by
time works for those tests too. It is the machine's clock, never one
MatterSense vouches for, and its zero is the machine's: the offset to the
camera's clock is found as above.

**B. Typed in SurView.** A force per frame, entered by the user or
pasted as a column from a spreadsheet, for a test with no record SurView
can read. `frame_force_source` = `typed`.

**One hung weight** (added 2026-12-24), for a creep test under a constant
mass: the mass in kg, given once, at standard gravity (9.80665 m/s2).
`frame_force_source` = `hung_mass`. Where the frame times count from when
the load was applied, an image from before that has a force of zero, which
is known and not missing; an image with no time then has none.

`frame_force_N`, `frame_force_source`, `frame_force_join` and
`frame_force_record` are absent from a frame with no known force. The
sentence `frame_force` is always there, and says "Not known." when it is
not. SurView refuses a record whose force channel or frame list no longer
matches the SHA-256 in its manifest, or whose force was commanded rather
than measured.

**The reference image has a force too** (added 2026-12-23). Displacements
are counted from the reference image, and a specimen is often preloaded
before that image is taken. `reference_force_N` says at what force, from
the same source as the frames', with `reference_force_source`,
`reference_force_join` and `reference_force_record`. By image, the record
lists the reference like any frame; by time, the reference's own time is
used, where the time source gives it one; typed, it is the first row of
the list. The sentence `reference_force` is always there.

What a comparison does with it: the measured field is the movement
between `reference_force_N` and `frame_force_N`, so the simulated field
to set beside it is the difference between those two loads, not the one
from zero. Where `reference_force_N` is absent the starting load is
unknown, and the comparison says it took it as zero if it does.

**C. Neither: GridForge's frame-to-time table.** When a frame carries no
`frame_force_N`, GridForge's compare step uses an explicit table mapping
frames to solve times. This is the fallback, and it is per frame: a
sequence where A matched most frames but not all still compares the
rest by the table, and the comparison says which frames came by which
route.

## 6. What GridForge does with it

GridForge's `compare` step (its study spec, section 2.5) gains a second
measured kind. Its exact JSON is GridForge's to settle; the method is
agreed here, because the comparison is only fair if both sides do the
same thing.

1. **Placing the image on the part.** The study names the face the
   camera saw (a group) and, for at least two of the file's landmarks
   (section 3.1), by name, the point on the part it stands for. Each
   point is one coordinate field, x, y, z, that can be typed or filled
   by clicking on the part, and a click fills the field rather than
   bypassing it, so what was picked is seen and can be corrected. One
   control, two ways in: typed for a position known from a drawing,
   picked for one found by eye. Two give a
   similarity (scale, rotation, shift, and the y-flip SurView's frame
   needs); three or more are fitted by least squares and their residual
   reported. If the file has `mm_per_px`, the two scales are compared
   and the difference reported. Lengths come out in the study's own
   units (mm-N-s or m-N-s, GridForge study spec 4.1).
2. **Working in SurView's frame.** The predicted displacement is taken
   at each measured point (on the face, interpolated from the mesh, its
   in-plane part carried into the image frame and into px). Everything
   after this is done in SurView's frame, so the measured tensor is
   never rotated or flipped.
3. **The same strain, by the same fit.** Predicted strain is NOT read
   from CalculiX's own `E` output. It is fitted from the predicted
   displacements with the plane fit of section 2, the same radius,
   minimum and measure, **using only the neighbours the measurement
   used** (`solved` and zncc at or above the floor). The prediction is
   then averaged over the same ground and sees the same holes. Without
   this, every peak of the model reads as a disagreement with a
   measurement that could never have seen it. A file whose `strain_fit`
   GridForge does not know, or that does not state one, is still
   compared: displacement in full, and strain against the model's own
   fitted with the stated radius if there is one, with the output saying
   the averaging may not match and why.
4. **Which solve time for which frame.** By force where the frame has
   `frame_force_N` (section 5, A or B): the time at which the predicted
   force on the compare step's group equals it. Otherwise the step's
   frame-to-time table (section 5, C).
5. **Rigid motion.** The specimen moves in its grips and the model's
   supports do not. Strain is compared as it is; displacement is
   compared after removing the best rigid fit between the two, and the
   file says it was removed.
6. **Out.** A `.vtu` on SurView's points with measured, predicted and
   difference for each quantity, and for displacement the difference
   divided by `displacement_noise_floor`: how many times the
   measurement's own resolution the disagreement is. Provenance of both
   sides carried across, as GridForge already does for MatterSense.

Checked for step 3, so it does not rest on assumption (CalculiX 2.23
source, `calctotstrain.f`): CalculiX's `E` is Green-Lagrange strain
under `*STEP, NLGEOM` and small strain otherwise, with tensor shear. It
matches SurView's two measures one for one, so `E` can serve as a sanity
check on step 3, but step 3 does not use it.

### 6.1 Volumes (SurView, 2026-12-24; not reviewed by David yet)

A measurement inside a specimen (`core/VolumeExport.cpp`) is a file of its own
kind: points in voxels of the reference volume, hexahedra, and
`volume_format_version` = 1 in place of `format_version`, so that no reader takes
it for a photograph's. `coordinates` = `reference_voxels`. Beside the point arrays
that keep their names (`displacement`, `displacement_magnitude`, `zncc`, `solved`,
`recovered_on_second_pass`, `displacement_noise_floor`, `strain_exx`, `strain_eyy`,
`strain_exy`) there are `strain_ezz`, `strain_eyz` and `strain_ezx`. Values:
`subset_radius_voxels`, `grid_step_voxels`, `volume_size_voxels` (three),
`strain_measure`, `strain_shear`, `strain_fit`, `strain_fit_radius_voxels`, and
`mm_per_voxel` where the user or the scan's file gave it, along x. Where a voxel is
not a cube there is also `voxel_shape` (three): its sides along x, y and z against
the one along x. Places and `displacement` stay in voxels of their own direction;
`displacement_magnitude`, `strain_fit_radius_voxels` and the strains count in the side along x.

`displacement_expected_error` is one standard deviation in voxels, along the worst direction,
from how far the parts of a cube disagree. `displacement_noise_floor` counts noise alone.
`strain_expected_error` is that of the least certain of the six strains, and `strain_flattened` is as with photographs.

Where the user said what the specimen is, the file has `specimen` (the sentence of the
report), `specimen_rule` = `gray_values` or `file`, and `specimen_gray_values` (two) with
`specimen_gaps_voxels`, or `specimen_file` with `specimen_file_sha256`, and
`specimen_mark` where only one of its values is the specimen; and the point arrays `in_specimen` (0: outside it, so never tried) and `cube_share`, the part of the point's cube
that was used.

Where several photographs of each visit were combined, `visit` is the sentence of the report;
`visit_images` and `reference_visit_images`, with `_sha256`, are all of them (and `right_visit_images`,
`right_reference_visit_images` with two cameras); and the point array `repeat_scatter` is how far
the photographs of one visit differ there, one standard deviation of a single one, in px or with
two cameras mm. `target_image` is then the first photograph of the visit, and the time and the force
are that one's.

Where still ground was marked for two cameras, `still_ground_places` is how many places on it were
used, and `cameras_now` has a row for the left and one for the right camera: a turn (radians, about
an axis) and a shift (mm), which take a place in the left camera's frame, as it stood on the
reference, to the camera's own. Without them the cameras are taken to stand where they were
calibrated.

Where instead the cameras' turn was told from the speckle, `cameras_turned_strain_uncertain` stands in
place of `still_ground_places`: one standard deviation of strain, the same for all points. `cameras_now`
is then such that the points as a whole neither moved nor turned, since that part is not known.
Where a length that did not change told how far apart the cameras stand as well, `cameras_apart` (since 2027-01-01)
is how many times as far as on the reference. Without it they were taken to stand as far apart as calibrated.

`graphics_card` names the card the cubes were matched on, where one was used (since 2026-12-29); the
answers are the processor's but for rounding.

Where material that changed was looked for, the field value `changed_material` is the share of the
voxels looked at that changed, and the point array `changed_share` the part of each point's cube
left out for it.

Where cracks were looked for (since 2026-12-30), `crack_count` says how many surfaces the movement jumps across, `cracks`
is the sentence of the report, and the point array `crack_jump` says how far one side moved from the other, in voxels
along x: 0 at a measured point that lies at none, not-a-number where nothing was measured. The point array
`own_side_of_crack` (since 2027-01-01) is 1 where a point's cube reached a crack and only what lies on the
point's own side was used, and 0 elsewhere.

Where still ground was marked, the scanner's own change is not in the movements and strains,
and the file says what it was: `scanner_drift` (the sentence of the report), `scanner_scale`
with `scanner_scale_error`, `scanner_movement` (three rows of four, x' = A x + b, in voxels
of the reference) and `still_ground_voxels`, six numbers for each box: from x, y, z, to x, y, z.
Without them nothing was taken out.

Where the user marked landmarks (section 3.1), `landmark_names` and `landmark_voxels` (x, y, z, one
row each, in the same order) are places in the reference volume, fractions allowed. Like the points they
are in voxels of their own direction: a side in millimeters is `mm_per_voxel` times `voxel_shape`. A part
is placed by three or more that are not in one line. Absent when there are none.

One scan of a series also has `scan_number` (from 1), the point array `scans_between` (how
many other scans a point was followed through; 0 is measured against the reference itself),
and, where the user gave them, `frame_time_s`, `frame_force_N` and `reference_force_N` with
their `_source` = `typed`, as in sections 4 and 5. A `.pvd` opens the series, in seconds
where every scan has a time and each is later than the last.

## 7. Not in version 1

- **Stereo and out-of-plane displacement.** `w` stays 0 until SurView
  measures it.
- **Virtual DIC by image warping**: deforming the reference image by the
  prediction and correlating it with SurView's own settings, which would
  also reproduce the subset's averaging of displacement. Version 1
  samples the predicted displacement at a point, which is close for
  fields smooth across a subset, and says so in its output.
- **Propagating the scale's uncertainty** into the difference.

## 8. Settled (David, 2026-12-16)

- **A frame's force**: the user's choice of A (the test record, MatterSense
  first) or B (typed), with C (GridForge's table) as the fallback;
  section 5.
- **Where this spec lives**: here, in SurView, as the file's producer,
  the way MatterSense keeps its own exports spec. GridForge's study spec
  refers to it.
- **Landmarks**: marked by name on the image in SurView, which writes
  them into the file; their points on the part are entered in GridForge,
  each field typed or picked on the part, one control serving both;
  sections 3.1 and 6.
