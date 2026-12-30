#pragma once

#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <Eigen/Core>

#include <array>
#include <functional>
#include <vector>

namespace opencorr
{
class QuinticBspline;
class POI2D;
}

struct CorrelationResult;
struct RegionShape;
struct RegionOfInterest;

// Lines the movement jumps across: a crack that opened, or the edge between two things that
// moved apart. Looked for after every run on photographs, and said; nothing is measured differently for it.
//
// ⚑ The measured points alone cannot tell a crack from strain that rises steeply: a subset over a
// crack answers somewhere in between, and the crack comes out as wide as the subset. So the points
// only say WHERE to look, by planes fitted on either side that disagree, and the photographs are
// asked how wide the step is: the target is laid back with the step 0 to 26 px wide, and a crack
// is where a narrow one leaves clearly less over than any wide one.
struct CrackPlace
{
    QPointF at;             // reference px
    double angle = 0;       // of the line there, radians, x toward y
    double jump = 0;        // how far one side moved from the other, px; mm after thoseThatMoved()
};

struct CrackLine
{
    QVector<CrackPlace> places;     // from one end to the other
    double length() const;
    double largestJump() const;
};

struct PointLattice
{
    int columns = 0, rows = 0, step = 1;
    double originX = 0, originY = 0;
};

// `points` with the lattice index of each; only what `region` measures is looked at.
QVector<CrackLine> findCracks(const Eigen::MatrixXf &reference, opencorr::QuinticBspline &target,
                              const std::vector<opencorr::POI2D> &points, const std::vector<int> &gridIndex,
                              const PointLattice &lattice, int radius, const RegionOfInterest &region, int threads);

// Of lines found between photographs taken from different places, those the movement itself steps across, with that step
// for their jump. ⚑ An edge with something farther away behind it steps too when seen from elsewhere, and nothing moved.
// `movements`: of each point, along three axes, not-a-number where there is none.
QVector<CrackLine> thoseThatMoved(QVector<CrackLine> lines, const std::vector<std::array<float, 3>> &movements,
                                  const std::vector<int> &gridIndex, const PointLattice &lattice, int radius);

// The line as a thin cut, carried on to the region's edge where it ends just short of it.
RegionShape cutAlong(const CrackLine &line, const std::function<bool(int, int)> &inside);

// For the report, the picture and the files; empty where none was found.
QStringList crackReport(const CorrelationResult &result);
QString crackNote(const CorrelationResult &result);
QString crackStatement(const CorrelationResult &result);
QString cutAlongCracksLabel();
