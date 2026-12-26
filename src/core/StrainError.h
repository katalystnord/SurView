#pragma once

#include <QPoint>
#include <QVector>

#include <vector>

struct CorrelationResult;

// How far off a fitted strain may be (one standard deviation), from how far off the
// movements it was fitted to may be (core/MatchError.h, core/VolumeError.h).
//
// ⚑ Points closer together than a subset is wide were measured on much the same pattern,
// so their errors go together and average out less than those of as many points apart.
// Taken as separate, the strain would look several times surer than it is.
//
// ⚑ It is about the movements alone. Where the strain itself changes within the radius it
// was fitted over, the fit flattens it, and nothing here says so.

// How alike the errors of two subsets are, `dx` and `dy` px apart: 1 at 0, and 0 from
// where they share no pixel. A second-order subset rests more on its middle, which makes
// the errors of two part sooner.
class SharedPattern
{
public:
    SharedPattern(int subsetRadius, int shapeOrder);
    double operator()(int dx, int dy) const;

private:
    int m_side = 0;
    std::vector<double> m_table;
};

// One movement a strain was fitted to: where its subset is in the photograph, where it lies
// in the plane of the fit, and the variance of its error along that plane's x and y.
struct StrainSupport
{
    QPoint pixel;
    double x = 0, y = 0;
    double varianceX = 0, varianceY = 0;
};

// The largest of what exx, eyy and exy may be off by; -1 where the points define no plane,
// or the error of one of them is not known (a variance below 0).
double strainError(const QVector<StrainSupport> &points, const SharedPattern &shared);

// Gives every fitted strain of a finished field its error. The field is the one reported:
// each point where it started, with its whole movement and that movement's error.
void stateStrainErrors(CorrelationResult &result, int subsetRadius, int shapeOrder);

// The same inside a specimen. `errors` is a box of (2 * reach + 1) points a side, the point
// itself in the middle, x fastest: one standard deviation of each in voxels, or below 0 for a
// point the fit did not use. `step` is their distance in voxels and `side` the voxel's sides
// against the one along x, which places and movements are counted in.
double volumeStrainError(const std::vector<double> &errors, const int (&reach)[3], int step, const double (&side)[3],
                         int subsetRadius);
