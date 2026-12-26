#pragma once

#include <Eigen/Core>

namespace opencorr
{
class BicubicBspline;
class POI2D;
class ValidPixelMask2D;
}

// How far off a point may be, in px along its worse direction (one standard deviation), from
// how far the parts of its subset disagree about where it went.
//
// The noise floor never looks at the target. Where the pattern itself changed, by paint that
// came off, a stain, corrosion, a month of light, it says what it said on the first day: with
// one speckle in twenty replaced, points were 0.09 to 0.15 px off over a floor of 0.005 to 0.008.
// Here the subset is cut in blocks, and each says how hard what is left in it, once the two
// pictures are laid over each other, pulls at the answer. Under noise the pulls cancel, under a
// changed pattern they do not. core/VolumeError.h is the same for scans.
//
// ⚑ It sees what differs from block to block. A pattern as coarse as the blocks (a speckle of
// a third of the subset radius and more) leaves it too small, by up to a half as measured.
//
// `shapeOrder` 1 or 2, as solved. Pixels `valid` rules out take no part; it may be null. -1
// where nothing can be said.
// The same before it is summed: how far each block, a column, pulls the answer along x and
// along y, px, made larger by what the fit hides. The errors are the lengths of the rows, and
// two matches from the same reference subset have in common what their columns have. No
// columns where nothing can be said.
using MatchPulls = Eigen::Matrix<double, 2, Eigen::Dynamic>;
MatchPulls matchPulls(const Eigen::MatrixXf &reference, opencorr::BicubicBspline &target, const opencorr::POI2D &poi,
                      int radius, int shapeOrder, const opencorr::ValidPixelMask2D *valid);

double matchError(const Eigen::MatrixXf &reference, opencorr::BicubicBspline &target, const opencorr::POI2D &poi,
                  int radius, int shapeOrder, const opencorr::ValidPixelMask2D *valid);
