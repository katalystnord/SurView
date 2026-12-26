#include "core/SequenceRunner.h"

#include "core/StrainError.h"

#include <QMutexLocker>

SequenceRunner::SequenceRunner(CorrelationSettings settings, RegionOfInterest roi,
                               QString referencePath, QStringList targetPaths,
                               ReferenceUpdatePolicy policy, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_roi(std::move(roi))
    , m_referencePath(std::move(referencePath))
    , m_targetPaths(std::move(targetPaths))
    , m_policy(policy)
{
}

void SequenceRunner::cancel()
{
    m_cancelled = true;

    // Reach into the frame that is running now. Without this the loop stops
    // only once the current frame finishes on its own.
    QMutexLocker locked(&m_currentGuard);
    if (m_current)
        m_current->cancel();
}

void SequenceRunner::run()
{
    const int frameCount = int(m_targetPaths.size());
    if (frameCount == 0) {
        emit failed(tr("There is no target image to measure."));
        return;
    }
    // Refused before anything is measured: re-anchoring would follow points into
    // a later frame's camera, which no alignment describes, and the single-pair
    // refusal would otherwise surface only at whichever frame first re-anchored.
    if (m_settings.separateSessions && m_policy.enabled) {
        emit failed(tr("\"%1\" measures each target against the reference one pair "
                       "at a time, so it cannot be combined with \"Re-anchor the "
                       "reference when tracking degrades\". Turn one of them off.")
                        .arg(separateSessionsLabel()));
        return;
    }

    int measured = 0;

    // What the run is currently comparing against, and where each point has been
    // followed to in it. Both stay put unless the policy re-anchors.
    QString currentReference = m_referencePath;
    QVector<TrackedPoint> tracked;

    // The cuts as they sit in the current reference, carried there on each
    // re-anchor by what was banked. Unused until the first re-anchor.
    CarriedCuts carried;

    for (int frame = 0; frame < frameCount; frame++) {
        if (m_cancelled)
            break;

        // One single-pair run per frame, driven directly rather than through a
        // thread of its own: this already IS the worker thread.
        CorrelationRunner runner(m_settings, m_roi, currentReference,
                                 m_targetPaths.at(frame));
        // The cuts were drawn on the original reference; after a re-anchor
        // they are where the specimen took them.
        runner.setReferenceIsTheOriginal(currentReference == m_referencePath);
        runner.setCarriedCuts(carried);

        // ⚑ Never across separate sessions: a followed point sits in an earlier
        // frame's camera, which the run refuses, and with the reference never
        // re-anchored there it is only the grid again. Each frame is measured
        // from the grid instead.
        if (!tracked.isEmpty() && !m_settings.separateSessions) {
            // Measured where the points have been followed TO. Identical to the
            // grid until the first re-anchor, and taking the same path either
            // way means the seeded path is the one every sequence exercises
            // rather than a branch only long runs reach.
            PoiSeeding seeding;
            seeding.gridColumns = m_gridColumns;
            seeding.gridRows = m_gridRows;
            seeding.originX = m_originX;
            seeding.originY = m_originY;
            seeding.step = m_step;
            seeding.restrictedToRoi = m_restrictedToRoi;
            seeding.points.reserve(tracked.size());
            for (const TrackedPoint &point : tracked) {
                // Lost points stay in the queue at their stale position and are
                // discarded when the field is composed. Dropping them here
                // would shift every later index and silently re-pair each
                // remaining point with another point's history.
                PoiSeeding::Seed seed;
                seed.gridIndex = point.gridIndex;
                seed.x = trackedX(point);
                seed.y = trackedY(point);
                seed.x0 = point.x0;
                seed.y0 = point.y0;
                seed.bankedU = point.bankedU;
                seed.bankedV = point.bankedV;
                seed.lost = point.lost;
                seeding.points.append(seed);
            }
            runner.setSeeding(seeding);
        }

        {
            QMutexLocker locked(&m_currentGuard);
            m_current = &runner;
        }

        bool frameFailed = false;
        QString failure;
        connect(&runner, &CorrelationRunner::progress, this,
                [this, frame, frameCount](int done, int total, const QString &stage) {
                    emit frameProgress(frame, frameCount, done, total, stage);
                });
        connect(&runner, &CorrelationRunner::finished, this,
                [&](const CorrelationResult &increment) {
                    measured++;

                    // Followed from the first measured frame onward, so the
                    // grid the whole sequence reports on is the one that frame
                    // laid out.
                    if (tracked.isEmpty()) {
                        tracked = startTracking(increment);
                        m_gridColumns = increment.gridColumns;
                        m_gridRows = increment.gridRows;
                        m_originX = increment.originX;
                        m_originY = increment.originY;
                        m_step = increment.step;
                        m_restrictedToRoi = increment.restrictedToRoi;
                    }

                    // What is reported is always relative to the ORIGINAL
                    // reference, whatever this frame was measured against.
                    CorrelationResult total = composeTotalField(tracked, increment);
                    stateStrainErrors(total, m_settings.subsetRadius, m_settings.shapeOrder);
                    emit frameFinished(frame, total);

                    // Decided on the increment, not the total: the question is
                    // how well this frame correlated against what it was
                    // compared to, which is exactly what the increment holds.
                    if (fieldNeedsReanchor(increment, m_policy)) {
                        const int lostBefore = lostCount(tracked);
                        bankIncrement(tracked, increment);
                        currentReference = m_targetPaths.at(frame);
                        // Carried from the drawn region every time, never from
                        // the last carried one: the banked displacement is
                        // already relative to the original reference, and
                        // carrying a carried boundary would compound its
                        // rounding at every re-anchor.
                        if (m_settings.maskAtCuts && m_roi.hasCuts())
                            carried = carryCuts(m_roi, tracked, m_step);
                        emit referenceReanchored(frame,
                                                 lostCount(tracked) - lostBefore);
                    }
                });
        connect(&runner, &CorrelationRunner::failed, this,
                [&frameFailed, &failure](const QString &reason) {
                    frameFailed = true;
                    failure = reason;
                });

        runner.run();

        {
            QMutexLocker locked(&m_currentGuard);
            m_current = nullptr;
        }

        if (frameFailed) {
            // A frame that cannot run at all stops the sequence rather than
            // being skipped: the same settings apply to every frame, so what
            // broke here will break on the rest, and eleven identical
            // complaints help nobody.
            emit failed(tr("Frame %1 of %2 could not be measured: %3")
                            .arg(frame + 1)
                            .arg(frameCount)
                            .arg(failure));
            return;
        }
    }

    emit finished(measured, m_cancelled.load());
}
