#pragma once

#include "core/StereoSurface.h"

#include <QString>
#include <QVector>

#include <array>

// Two cameras that no longer stand where they were calibrated: knocked, or set up again for the
// next visit. Ground that stood still, seen by both on the reference, tells where each of them
// stands now, and the specimen is measured from there. No engine and no window: places go in.
//
// ⚑ Only where they stand. Their lenses are taken as they were calibrated: a new focus or another
// aperture is a new calibration.

struct GroundSight
{
    SpacePoint place;           // on the reference
    QPointF left{SpacePoint::kNone, SpacePoint::kNone}, right = left;   // px, now; not a number where unseen
};

struct CamerasMoved
{
    QString problem;            // why it cannot be told; empty when it can
    CameraPlace left, right;    // now, in the left camera's frame as it stood on the reference
    int tried = 0, used = 0;
    QVector<int> leftOut;       // of those asked: seen, but not going with the rest
    double off = 0.0;           // px, rms, how far the used ones lie from where they are expected
    // How far from where each stood, mm and degrees.
    double leftBy = 0.0, leftTurned = 0.0, rightBy = 0.0, rightTurned = 0.0;
    // How uncertain, turn then shift, of the left and of the right camera.
    std::array<double, 36> leftSpread{}, rightSpread{};

    bool isValid() const { return problem.isEmpty() && used > 0; }
};

// `rough`: from features, to find the places by; not to measure with. Those need not be seen by both.
CamerasMoved findCameras(const StereoCalibration &calibration, const QVector<GroundSight> &ground, bool rough = false);

// What a place may be off by for that: xx, xy, xz, yy, yz, zz, mm squared.
std::array<double, 6> spreadFrom(const StereoCalibration &calibration, const CamerasMoved &cameras, const SpacePoint &place);
