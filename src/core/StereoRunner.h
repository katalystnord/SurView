#pragma once

#include "core/SequenceRunner.h"
#include "core/StereoCalibration.h"

// A sequence measured with two cameras. The same signals as one with one camera,
// and the same kind of result, with `space` filled in at every point.
class StereoRunner : public SequenceRunner
{
    Q_OBJECT

public:
    // `rightTargets` in the order of `leftTargets`: each the photograph of the
    // same moment (core/TwoCameras.h pairs them).
    StereoRunner(CorrelationSettings settings, RegionOfInterest roi, StereoCalibration calibration,
                 QString leftReference, QString rightReference, QStringList leftTargets,
                 QStringList rightTargets, QObject *parent = nullptr);

    void run() override;

private:
    StereoCalibration m_calibration;
    QString m_rightReference;
    QStringList m_rightTargets;
};
