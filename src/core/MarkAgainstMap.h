#pragma once

#include "core/MarkStrain.h"

struct CorrelationResult;

// The strain between separate marks against the full map of the same photograph, one checking the other.
//
// ⚑ The map is read at the marks themselves and the strain of each triangle told in the same way from it. So
// both say the same thing about the same three places, however the strain varies in between, and what they
// differ by is an error of one of them. The map's own strain, fitted over a radius, is another quantity.
//
// ⚑ Both come from the same photographs: what a lens did, or a camera nobody took out, is in both.

// Where the map has each mark, as if it had been followed; one the map did not measure is not found. The
// camera's movement is left in or out as it is in `frame`. `problem` where the two cannot be compared.
MarkFrame marksOnMap(const QVector<Mark> &marks, const MarkFrame &frame, const CorrelationResult &map);

// Of each photograph, of each triangle; empty for a photograph without a map.
struct MapStrains
{
    QVector<QVector<MarkStrain>> frames;
    QVector<QString> problems;      // for each photograph: why there is none

    bool any() const;
};

// Whether a triangle's two strains differ by more than what both state explains.
bool strainsApart(const MarkStrain &marks, const MarkStrain &map);
// The marks' less the map's, component by component; `noise` is of both.
MarkStrain strainDifference(const MarkStrain &marks, const MarkStrain &map);
QVector<QVector<MarkStrain>> strainDifferences(const QVector<QVector<MarkStrain>> &marks, const MapStrains &map);

// For the last photograph that has both; empty without a map.
QString markAgainstMapReport(const QVector<Mark> &marks, const MarkTriangles &triangles, const QVector<QVector<MarkStrain>> &strains,
                             const MapStrains &map);
