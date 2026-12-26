#include "core/StereoRunner.h"

#include "core/Clipping.h"
#include "core/Masking.h"
#include "core/PoiGrid.h"
#include "core/RoiDetect.h"
#include "core/StereoMatch.h"
#include "core/TwoCameras.h"

#include <QElapsedTimer>

#include <cmath>

StereoRunner::StereoRunner(CorrelationSettings settings, RegionOfInterest roi, StereoCalibration calibration,
                           QString leftReference, QString rightReference, QStringList leftTargets,
                           QStringList rightTargets, QObject *parent)
    : SequenceRunner(twoCameraSettings(settings), std::move(roi), std::move(leftReference),
                     std::move(leftTargets), ReferenceUpdatePolicy(), parent)
    , m_calibration(std::move(calibration))
    , m_rightReference(std::move(rightReference))
    , m_rightTargets(std::move(rightTargets))
{
}

void StereoRunner::run()
{
    const int frames = int(m_targetPaths.size());
    if (frames == 0 || m_rightTargets.size() != frames) {
        emit failed(tr("There is no pair of target images to measure."));
        return;
    }
    const PoiGrid grid =
        buildPoiGrid(m_calibration.leftSize.width(), m_calibration.leftSize.height(), m_settings.subsetRadius,
                     m_settings.gridStep, m_roi, regionInsideTest(m_roi));
    if (!grid.isValid()) {
        emit failed(grid.refusal);
        return;
    }

    CorrelationResult base;
    base.gridColumns = grid.columns;
    base.gridRows = grid.rows;
    base.originX = float(grid.originX);
    base.originY = float(grid.originY);
    base.step = grid.step;
    base.restrictedToRoi = grid.restricted;
    if (grid.restricted)
        base.roi = m_roi;
    base.recoveryRequested = true;
    base.strainRequested = m_settings.strainEnabled;
    base.strainMeasure = m_settings.strainMeasure;
    base.strainRadius = m_settings.strainRadius;
    base.twoCameras.used = true;

    StereoMatchSettings settings;
    settings.subsetRadius = m_settings.subsetRadius;
    settings.maxIterations = m_settings.maxIterations;
    settings.convergence = m_settings.convergence;
    settings.strain = m_settings.strainEnabled;
    settings.strainRadius = m_settings.strainRadius;
    settings.strainMinPoints = m_settings.strainMinPoints;
    settings.strainMeasure = m_settings.strainMeasure;
    settings.minValidShare = m_settings.minValidShare;
    if (m_roi.isValid() && m_roi.hasCuts()) {
        if (m_settings.maskAtCuts) {
            settings.cuts = m_roi;
            base.maskingApplied = true;
            base.maskPullIn = kMaskPullIn;
            base.minValidShare = m_settings.minValidShare;
        }
        for (const PoiGridCell &cell : grid.cells)
            base.subsetsReachingAHole += subsetReachesACut(m_roi, cell.x, cell.y, m_settings.subsetRadius);
    }

    QVector<QPoint> points;
    for (const PoiGridCell &cell : grid.cells)
        points.append(QPoint(cell.x, cell.y));

    QElapsedTimer clock;
    clock.start();
    StereoMeasurer measurer(m_calibration, points, settings);
    // The reference is the first half of the first frame's work.
    const auto going = [&](int frame, double from, double to, const QString &stage) {
        return [=, this](double done) {
            emit frameProgress(frame, frames, int(1000 * (from + (to - from) * done)), 1000, stage);
            return !m_cancelled;
        };
    };
    const StereoMatching &reference = measurer.setReference(
        m_referencePath, m_rightReference, going(0, 0.0, 0.5, tr("locating the specimen on the reference")));
    if (m_cancelled) {
        emit finished(0, true);
        return;
    }
    if (!reference.problem.isEmpty()) {
        emit failed(tr("The specimen could not be located on the reference images: %1").arg(reference.problem));
        return;
    }
    base.referenceNoise = reference.noise;
    base.twoCameras.referenceMismatch = reference.mismatch;
    base.twoCameras.axes = measurer.axes();

    int measured = 0;
    for (int frame = 0; frame < frames && !m_cancelled; frame++) {
        const StereoFrame seen =
            measurer.measure(m_targetPaths.at(frame), m_rightTargets.at(frame),
                             going(frame, frame == 0 ? 0.5 : 0.0, 1.0, tr("following it in both cameras")));
        // A frame cut off half way has measured nothing that can be kept.
        if (m_cancelled)
            break;

        CorrelationResult result = base;
        result.twoCameras.mismatch = std::isfinite(seen.mismatch) ? seen.mismatch : 0.0;
        for (int i = 0; i < grid.cells.size(); i++) {
            const StereoMatch &first = reference.points.at(i);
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
                const SpacePoint from = measurer.axes().place(first.place);
                space.located = true;
                space.x = float(from.x);
                space.y = float(from.y);
                space.z = float(from.z);
            }

            // A frame in which nothing at all was found has no points of its own.
            const StereoMovement now = i < seen.points.size() ? seen.points.at(i) : StereoMovement();
            point.converged = seen.problem.isEmpty() && now.isMeasured();
            if (!point.converged) {
                point.failureReason = !first.isMatched() ? tr("on the reference images, %1").arg(first.problem)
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
            if (first.sigma > 0.f) {
                point.noiseFloor = first.sigma;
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
        result.recoveryRounds = std::max(reference.rounds, seen.rounds);
        result.secondsElapsed = double(clock.restart()) / 1000.0;
        measured++;
        emit frameFinished(frame, result);
    }
    emit finished(measured, m_cancelled.load());
}
