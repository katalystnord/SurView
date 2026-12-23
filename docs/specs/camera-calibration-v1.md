# Camera calibration files, version 1

**Status: written 2026-12-24 for David to look at; built in SurView
(`core/CalibrationFile.h`).**

What a pair of cameras was found to be, from which photographs, and how
sure that is. SurView writes it from *Calibrate Two Cameras* and reads it
back. JSON, UTF-8, named `*.calibration.json`.

It holds what the calibration was made from as well as what came out, so
that opening one can calculate it again, with a photograph left out or
taken back in, without the photographs themselves.

| name | what |
|---|---|
| `format` | `"camera-calibration"` |
| `format_version` | `1`. A reader refuses any other. |
| `made` | when, ISO 8601 with the offset from UTC |
| `engine` | the OpenCorr commit that calculated it |
| `board` | the whole board file, as in PatternFab's `calibration-board-v1.md` |
| `lengths_mm` | the two check lengths as measured on the real board, x and y |
| `error_px` | rms distance of the dots used from where the cameras put them. Small in a bad calibration too: read the uncertainties |
| `cameras` | a list, one for each camera, the first being the one the others are placed against |
| `photos` | a list, one for each moment the board was photographed |

Version 1 is written with two cameras. The lists are lists so that a
third camera needs no new format.

**A camera**: `name`; `image_size_px`; `fx`, `fy`, `cx`, `cy` in pixels,
the center of the top left pixel being (0, 0); `k1`, `k2`, `p1`, `p2`,
`k3`, the lens in OpenCV's order and meaning; `turn_rad` and `shift_mm`,
a point *x* of the first camera being at *R(turn) x + shift* in this one
(a Rodrigues vector; zeros for the first camera); and `uncertainty`, one
standard deviation of each of these under the same names. `null` where
the photographs do not determine a number.

**A photograph**: `files` and `sha256`, one for each camera; `use`,
whether the calibration used it; `problem`, why the board was not found,
or empty; `dots`, which dots were found in every picture, a dot's number
being row x columns + column; and `places_px`, for each camera the list
of x, y in the order of `dots`.
