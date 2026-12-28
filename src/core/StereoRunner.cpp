#include "core/StereoRunner.h"

#include "core/PoiGrid.h"
#include "core/RoiDetect.h"
#include "core/SpaceResult.h"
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

    StereoMatchSettings settings;
    CorrelationResult base = spaceBase(m_settings, m_roi, grid, settings);
    settings.ground = m_roi;
    settings.lattice = {grid.columns, grid.rows, grid.step, double(grid.originX), double(grid.originY)};
    base.picture = m_calibration.leftSize;
    const QVector<QPoint> points = pointsOf(grid);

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

        CorrelationResult result = spaceResult(base, grid, reference.points, measurer.axes(), seen);
        result.recoveryRounds = std::max(reference.rounds, seen.rounds);
        result.secondsElapsed = double(clock.restart()) / 1000.0;
        measured++;
        emit frameFinished(frame, result);
    }
    emit finished(measured, m_cancelled.load());
}
