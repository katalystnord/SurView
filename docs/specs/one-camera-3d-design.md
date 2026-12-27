# 3D from one camera: design

Written 2026-12-26. For tests that stand still while they are photographed: creep under a weight
above all. One camera is carried to eight or ten places around the specimen and takes a
photograph from each; that set is one **state**. Hours or months later the next state is
taken the same way. The places need not be the same ones.

## What the user does

1. Stands a calibration board from PatternFab beside the specimen, fixed to the frame and not to the
   specimen. It gives the scale, and what everything is measured against.
2. Sets focus and zoom once and leaves them alone. Photographs from places spread around the
   specimen, with the board and the speckle both in every picture, and ends each
   state with the first place once more.
3. Puts each state in a folder, opens the folders, marks the region on one photograph of the
   first state, and measures.

There is no calibration to do first: the board, seen from every place, calibrates the camera.

## How it is measured

1. The board is found in every photograph (`CameraCalibrator`, as for two cameras).
2. **Where the camera stood** for every photograph, and its lens, in one solution over all
   states (`core/ViewNetwork.h`): from the board's dots, and from points of the specimen, whose
   places are solved for with them. The dots give the frame and the scale; the specimen's points
   tie the photographs of a state together where the specimen is.
3. The region is drawn on the **reference photograph**, one of the first state. Its points are found in
   every other photograph of every state from there, never from another in between, so
   nothing adds up. The guess comes from where the cameras stand (`core/StereoMatch.h` does this
   for a pair).
4. Each point is placed from every photograph of its state that shows it. Movement is the difference
   between two states of the same point of the material, along the specimen's axes; strain is that of
   the surface, as with two cameras. The result is a `CorrelationResult` with `space` filled in,
   so maps, curves, the 3D window and both files need nothing new.

## Rules

- ⚑ **States are never laid over each other on the specimen.** That takes up the very movement
  that is asked for, and leaves a clean, plausible field of nothing. Only the board ties them.
- ⚑ **A board that was moved between states cannot be told from a specimen that moved**, with one
  board. Said on screen. With a second one, or a code marker beside it, the distance and the
  turn between the two are compared from state to state, and a difference is named.
- ⚑ **That the specimen stood still is checked, not assumed.** The first place is photographed again at the
  end of a state: what moved between the two against the board happened while photographing, and
  is reported beside the movement measured.
- ⚑ **The camera must be the same, with the same focus, in all states.** One solution holds them to
  it, and a state photographed with another focus shows as an error of its own.
- A point needs three photographs. Two place it, and nothing then tells a wrong match: along the
  epipolar line it costs nothing.
- A photograph that shows the specimen elsewhere than the others of its state do is set aside, and named.
  Its matches are perfect, so it would draw every point along. Never more than a minority of a state.
- What a point may be off by holds the matching and where the cameras stood. The board's own
  size is not in it: that is the check length's.

## Order of work

1. **Done 2026-12-26.** `core/ViewNetwork.h`: places of the camera, and of a point from many photographs, on
   made-up numbers with a known answer.
2. **Done 2026-12-27.** Points found in every photograph of a state, movement and strain
   (`core/OneCamera.h`), on simulated photographs with a board in them (`tests/view_photos.h`). From eight
   places each time, at 430 mm: 0.001 mm along the surface and 0.002 mm toward the camera.
3. **Done 2026-12-27.** The check that the specimen stood still (`driftOver()`): a steady movement through a state is
   solved for with where the camera stood by the board alone, 0.100 mm found as 0.100. ⚑ The first place taken again helps
   (a third surer sideways) but is not needed, so nothing asks for it. That the *board* stood still is
   told by code markers beside it (`core/BoardStill.h`): seen from the board, they lie where they lay or they do not. A
   board knocked by 0.100 mm was found as 0.101, on simulated photographs. ⚑ Told, never corrected for. ⚑ A marker on the board or
   within the region says the wrong thing and is left out.
4. **Done 2026-12-27.** The project (version 9), the screen, the files and manual chapter 22 (`core/CarriedCamera.h`).
5. A specimen seen from all round, below.

## All round a specimen

A column, a can, a tooth: no photograph shows every point, and from behind the board is out of sight.

- **Where the camera stood** is then told by code markers fixed all round, to what the board is fixed to. Nobody measures
  where they are: a photograph that shows the board and some of them places those, and from them the next photograph is
  placed. All in one solution, so that nothing adds up unseen: how unsure the far side is comes out of it.
- **A marker stays where it is from state to state**, like the board. ⚑ One that did not would bend everything seen
  with its help, so each state places them for itself first, and one that lies elsewhere is left out and named.
- **A side** is a reference photograph with a region of its own, measured as one is now. ⚑ Sides are never laid over each
  other on the specimen: they are in one frame already, because the camera's places are. Where two show the same
  spot, how far they disagree is a check that costs nothing, and is reported.
- One set of axes for all sides, from the first: x along the length, laid down on the surface wherever a point lies. A side that
  looks along x has an x of its own; its report says so, and the file of all sides leaves its strain out.
- On screen, the map shows one side at a time over its own photograph, and the 3D window shows all of them.

Order: (a) places of the camera from markers, on made-up numbers; (b) several sides on simulated photographs of a
cylinder (done: four sides from 16 places, moved to 0.003 mm of the truth on each, neighbors 0.006 mm apart); (c) the project (version 10), the screen and the files
(done 2026-12-27).

## Left open for David

- Whether the specimen's points may take part in finding the camera's places. They do for now: on made-up numbers
  points are then a quarter less wrong, and they can never carry one state onto another, since every state has points of its own.
- Whether folders are the right way to say which photographs belong together. The alternative is the time
  each was taken.
