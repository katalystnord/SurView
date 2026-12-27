#pragma once

#include "core/Correlation.h"
#include "core/PoiGrid.h"
#include "core/StereoMatch.h"

// What was measured in space, as the result every map, curve, window and file here reads. One place
// for it, because two cameras and one carried around must not come to mean different things.

// All that is the same in every frame, and the search's own settings to go with it.
CorrelationResult spaceBase(const CorrelationSettings &from, const RegionOfInterest &roi, const PoiGrid &grid,
                            StereoMatchSettings &settings);
QVector<QPoint> pointsOf(const PoiGrid &grid);

CorrelationResult spaceResult(const CorrelationResult &base, const PoiGrid &grid, const QVector<StereoMatch> &reference,
                              const SpecimenAxes &axes, const StereoFrame &seen);
