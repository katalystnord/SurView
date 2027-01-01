#pragma once

#include <QPoint>
#include <QString>
#include <QVector>

#include <array>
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
// was fitted over, the fit flattens it, and that is told apart, by strainBend().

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
    double u = 0, v = 0;        // the movement itself, for strainBend() only
};

// The largest of what exx, eyy and exy may be off by; -1 where the points define no plane,
// or the error of one of them is not known (a variance below 0).
double strainError(const QVector<StrainSupport> &points, const SharedPattern &shared);

// How much of the strain in the middle a plane loses: that of a cubic through the same points less that
// of the plane. ⚑ Not of a quadratic: with points all round, its slope in the middle is the plane's.
struct StrainBend
{
    double lost = -1;       // of the component that stands out most; -1 where there are too few points to tell
    double sure = -1;       // one standard deviation of it, from the movements' errors
};
StrainBend strainBend(const QVector<StrainSupport> &points, const SharedPattern &shared);

// A difference this many of its own standard deviations wide is not noise.
inline constexpr double kBendStandsOut = 3.0;
// What to say at a point: what it lost, 0 where that is not told from noise, -1 where it cannot be.
inline float flattened(const StrainBend &bend)
{
    return bend.lost < 0 ? -1.f : bend.lost > kBendStandsOut * bend.sure ? float(bend.lost) : 0.f;
}
// The least that could have been told, at the middle one of the points looked at; 0 for none.
double leastSeen(const std::vector<StrainBend> &bends);

// Over a whole field, for the report.
struct Flattening
{
    int looked = 0, points = 0;     // strains looked at, and those that lost something
    double middle = 0, most = 0;    // of those: the median, and the 95th percentile
};
Flattening flattening(const CorrelationResult &result);
// Of what each strain looked at lost.
Flattening flattening(std::vector<double> lost);
// The report's sentence, empty where it was not looked for. `leastSeen` as above.
QString flatteningReport(const CorrelationResult &result);
QString flatteningReport(const Flattening &found, double leastSeen);

// Gives every fitted strain of a finished field its error, and what it lost. The field is the one reported:
// each point where it started, with its whole movement and that movement's error.
void stateStrainErrors(CorrelationResult &result, int subsetRadius, int shapeOrder);
// What each lost alone, of a field already finished: photographs of a visit combined (core/Visits.h), which
// have less noise to hide it. With one camera or two.
void stateFlattening(CorrelationResult &result, int subsetRadius, int shapeOrder);

// The same inside a specimen. `errors` is a box of (2 * reach + 1) points a side, the point
// itself in the middle, x fastest: one standard deviation of each in voxels, or below 0 for a
// point the fit did not use. `step` is their distance in voxels and `side` the voxel's sides
// against the one along x, which places and movements are counted in.
double volumeStrainError(const std::vector<double> &errors, const int (&reach)[3], int step, const double (&side)[3],
                         int subsetRadius);
// And strainBend() there: `moved` is each point's movement along x, y and z, voxels, in the same box.
StrainBend volumeStrainBend(const std::vector<double> &errors, const std::vector<std::array<double, 3>> &moved, const int (&reach)[3],
                            int step, const double (&side)[3], int subsetRadius);
