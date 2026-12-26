#pragma once

#include "core/Volume.h"

namespace opencorr
{
class POI3D;
class TricubicBspline;
class ValidVoxelMask3D;
}

// How far off a point may be, in voxels along its worst direction, from how far the parts
// of its cube disagree about where it went (one standard deviation).
//
// volumeNoise() takes what is left between the two cubes for noise of single voxels, which
// averages out over thousands. Where the material itself became something else, what is left
// is as coarse as the structure and hardly averages at all: on simulated material the
// true error was 4 to 22 times that floor. Here the cube is cut in 27 blocks and each says
// how hard what is left in it pulls at the answer. Under noise the pulls cancel, under a
// change in the material they do not, and this tells the two apart without being told.
//
// ⚑ It sees what differs from block to block. Structure larger than a block pulls them all
// alike, and there it is too small still, by up to a half as measured.
//
// `valid`: only over the voxels it keeps. Of a cube cut down by it, fewer blocks are left to
// disagree, and fewer than 14 say nothing.
//
// `second` may be the spline of a part of the second volume, whose first voxel is `from`.
//
// -1 where the cube does not lie in the first volume with a voxel to spare, or holds nothing.
double volumeError(const Volume &first, opencorr::TricubicBspline &second, const opencorr::POI3D &poi, int radius,
                   const opencorr::ValidVoxelMask3D *valid = nullptr, std::array<int, 3> from = {0, 0, 0});
