#include "core/SpaceResult.h"

#include "core/Clipping.h"
#include "core/Masking.h"

#include <QObject>

#include <algorithm>
#include <cmath>

CorrelationResult spaceBase(const CorrelationSettings &from, const RegionOfInterest &roi, const PoiGrid &grid,
                            StereoMatchSettings &settings)
{
    CorrelationResult base;
    base.gridColumns = grid.columns;
    base.gridRows = grid.rows;
    base.originX = float(grid.originX);
    base.originY = float(grid.originY);
    base.step = grid.step;
    base.restrictedToRoi = grid.restricted;
    if (grid.restricted)
        base.roi = roi;
    base.recoveryRequested = true;
    base.strainRequested = from.strainEnabled;
    base.strainMeasure = from.strainMeasure;
    base.strainRadius = from.strainRadius;
    base.twoCameras.used = true;

    settings.subsetRadius = from.subsetRadius;
    settings.maxIterations = from.maxIterations;
    settings.convergence = from.convergence;
    settings.strain = from.strainEnabled;
    settings.strainRadius = from.strainRadius;
    settings.strainMinPoints = from.strainMinPoints;
    settings.strainMeasure = from.strainMeasure;
    settings.minValidShare = from.minValidShare;
    settings.region = roi;
    settings.leaveOutChanged = from.leaveOutChanged;
    settings.followLight = from.followLight;
    settings.camerasTurned = from.camerasTurned;
    settings.length = roi.knownLength;
    base.changeLookedFor = from.leaveOutChanged;
    base.lightLookedFor = from.followLight;
    if (roi.isValid() && roi.hasCuts()) {
        if (from.maskAtCuts) {
            settings.cuts = roi;
            base.maskingApplied = true;
            base.maskPullIn = kMaskPullIn;
            base.minValidShare = from.minValidShare;
        }
        for (const PoiGridCell &cell : grid.cells)
            base.subsetsReachingAHole += subsetReachesACut(roi, cell.x, cell.y, from.subsetRadius);
    }
    return base;
}

QVector<QPoint> pointsOf(const PoiGrid &grid)
{
    QVector<QPoint> points;
    for (const PoiGridCell &cell : grid.cells)
        points.append(QPoint(cell.x, cell.y));
    return points;
}

CorrelationResult spaceResult(const CorrelationResult &base, const PoiGrid &grid, const QVector<StereoMatch> &reference,
                              const SpecimenAxes &axes, const StereoFrame &seen)
{
    CorrelationResult result = base;
    result.twoCameras.mismatch = std::isfinite(seen.mismatch) ? seen.mismatch : 0.0;
    result.twoCameras.cameras = seen.cameras;
    result.twoCameras.camerasAlong = seen.camerasAlong;
    result.twoCameras.camerasOut = seen.camerasOut;
    result.twoCameras.stretchUncertain = seen.stretchUncertain;
    result.leastFlatteningSeen = seen.leastFlatteningSeen;
    result.changedPattern = seen.changedPattern;
    result.changedLight = seen.changedLight;
    result.cracksLookedFor = seen.cracksLookedFor;
    result.cracks = seen.cracks;
    result.changedPoints = seen.changedPoints;
    result.changedTooMuch = seen.changedTooMuch;
    for (int i = 0; i < grid.cells.size(); i++) {
        const StereoMatch &first = reference.at(i);
        CorrelationPoint point;
        point.gridIndex = grid.cells.at(i).gridIndex;
        point.x = float(grid.cells.at(i).x);
        point.y = float(grid.cells.at(i).y);
        point.clippedShareMeasured = first.clippedShare >= 0.f;
        point.clippedShare = std::max(0.f, first.clippedShare);
        point.validShare = first.validShare;
        point.masked = first.validShare < 1.f;

        SpaceReading &space = point.space;
        if (first.isMatched()) {
            const SpacePoint from = axes.place(first.place);
            space.located = true;
            space.x = float(from.x);
            space.y = float(from.y);
            space.z = float(from.z);
        }

        // A frame in which nothing at all was found has no points of its own.
        const StereoMovement now = i < seen.points.size() ? seen.points.at(i) : StereoMovement();
        point.converged = seen.problem.isEmpty() && now.isMeasured();
        if (!point.converged) {
            point.failureReason = !first.isMatched() ? QObject::tr("on the reference images, %1").arg(first.problem)
                                  : !now.problem.isEmpty() ? now.problem
                                                           : seen.problem;
            result.failuresByReason[point.failureReason]++;
            result.stillUnrecovered++;
            result.points.append(point);
            continue;
        }
        result.converged++;
        point.u = float(now.left.x() - point.x);
        point.v = float(now.left.y() - point.y);
        // The least of the three matches it rests on.
        point.zncc = std::min({first.zncc, now.leftZncc, now.rightZncc});
        point.recovered = first.secondPass || now.secondPass;
        result.recoveredPoints += point.recovered;
        result.maskedPoints += point.masked;
        result.mostlyClipped += point.clippedShareMeasured && double(point.clippedShare) > kMostlyClipped;
        result.belowStrainFloor += point.zncc < kStrainFitCorrelationFloor;
        point.validShare = std::min(point.validShare, now.validShare);
        point.changedShare = now.changedShare;
        if (first.sigma > 0.f) {
            point.noiseFloor = std::max(first.sigma, now.sigma);
            point.noiseFloorMeasured = true;
            result.noiseFloorMeasured++;
        }
        if (now.conditioning > 0.f) {
            point.conditioning = now.conditioning;
            point.conditioningMeasured = true;
        } else {
            result.conditioningUnusable++;
        }
        if (now.hasStrain()) {
            point.strainFitted = true;
            point.exx = float(now.exx);
            point.eyy = float(now.eyy);
            point.exy = float(now.exy);
            point.strainReach = float(now.strainReach);
            point.strainError = now.strainError;
            point.strainFlattened = now.strainFlattened;
            result.strainFitted++;
        }
        space.measured = true;
        space.dx = float(now.movement.x);
        space.dy = float(now.movement.y);
        space.dz = float(now.movement.z);
        space.sigmaX = float(now.movement.sigmaX());
        space.sigmaY = float(now.movement.sigmaY());
        space.sigmaZ = float(now.movement.sigmaZ());
        if (now.error >= 0.f) {
            point.expectedError = now.error;
            space.errorX = float(std::sqrt(now.errors[0]));
            space.errorY = float(std::sqrt(now.errors[3]));
            space.errorZ = float(std::sqrt(now.errors[5]));
        }
        space.mismatch = float(now.place.mismatch);
        result.points.append(point);
    }
    return result;
}
