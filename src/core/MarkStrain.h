#pragma once

#include "core/Marks.h"
#include "core/StereoMarks.h"

#include <array>

// Strain between separate marks: each three neighbors make a triangle, and how it changed its shape
// is the strain in it.
//
// ⚑ There is no radius and nothing is smoothed: a triangle holds what its three corners say and no more.
// Outside the marks there is none, and where a corner was not found its triangles have none.
// ⚑ It is the change in length per length, as an extensometer has it, and turning does not enter: with
// two cameras not even turning out of the plane, since each triangle is measured in its own.
// ⚑ A triangle across a crack or a gap reads the opening as strain. Nothing here can tell.
using MarkTriangle = std::array<int, 3>;    // three marks

struct MarkTriangles
{
    QVector<MarkTriangle> all;
    int tooThin = 0;    // left out: a small error of a corner is a large strain across it
};

// Between the marks that do not stand still, on the reference. With two cameras `pairs` gives those found there.
MarkTriangles markTriangles(const QVector<Mark> &marks, const MarkPairs *pairs = nullptr);

struct MarkStrain
{
    // Along x and y of the reference photograph, y down; with two cameras of the marks' own axes, laid
    // down on the triangle. exy is half the change of the angle. `largest` is the largest stretch in any direction.
    double exx = SpacePoint::kNone, eyy = SpacePoint::kNone, exy = SpacePoint::kNone, largest = SpacePoint::kNone;
    double noise = SpacePoint::kNone;       // one standard deviation of the worst of the first three, from the marks' own
    bool measured() const { return exx == exx; }
};

QVector<MarkStrain> markStrains(const QVector<Mark> &marks, const MarkTriangles &triangles, const MarkFrame &frame,
                                const MarkPairs *pairs = nullptr);

enum class MarkStrainKind { AlongX, AlongY, Shear, Largest };
QString markStrainName(MarkStrainKind kind);
double markStrainValue(const MarkStrain &strain, MarkStrainKind kind);

// As far each way from zero, over every photograph, so that one can be compared with the next.
double markStrainRange(const QVector<QVector<MarkStrain>> &frames, MarkStrainKind kind);

// What it holds, for the last photograph.
QString markStrainReport(const MarkTriangles &triangles, const QVector<QVector<MarkStrain>> &frames);
// `map` is what the full map has of the same triangles (core/MarkAgainstMap.h), in columns of its own.
QString markStrainCsv(const QVector<Mark> &marks, const MarkTriangles &triangles, const QVector<MarkFrame> &frames,
                      const QVector<QVector<MarkStrain>> &strains, const FrameTimes &times, const FrameForces &forces,
                      const MarkPairs *pairs = nullptr, const QVector<QVector<MarkStrain>> *map = nullptr);
