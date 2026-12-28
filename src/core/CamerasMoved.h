#pragma once

#include "core/StereoSurface.h"
#include "core/StrainError.h"

#include <QString>
#include <QVector>

#include <array>
#include <vector>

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
    // Told by the speckle on the specimen (findTurned()) and not by ground.
    bool bySpeckle = false;
    // How uncertain, turn then shift, of the left and of the right camera.
    std::array<double, 36> leftSpread{}, rightSpread{};

    bool isValid() const { return problem.isEmpty() && used > 0; }
};

// `rough`: from features, to find the places by; not to measure with. Those need not be seen by both.
CamerasMoved findCameras(const StereoCalibration &calibration, const QVector<GroundSight> &ground, bool rough = false);

// Without any still ground: how the right camera points now against the left one, from what both see of
// the specimen at one moment, since the two sights of a point must meet. `sights` give left and right.
//
// ⚑ How far apart they stand cannot be told: a pair twice as far apart sees a specimen twice as large
// just alike. It is taken as it was calibrated, and 1 per cent more reads as 1 per cent of stretch.
// ⚑ Nor can what the pair did together be told from what the specimen did. The left camera is given as
// it stood; heldStill() then takes out what all the points did as one.
// `shared` says how alike the errors of two sights are: taken as separate, those of subsets that
// overlap made the cameras look 1.6 times as sure as they were.
CamerasMoved findTurned(const StereoCalibration &calibration, const QVector<GroundSight> &sights, bool rough = false,
                        const SharedPattern *shared = nullptr);

// The same cameras, placed so that the points as a whole neither moved nor turned. `now` as measured by `cameras`.
void heldStill(const StereoCalibration &calibration, CamerasMoved &cameras, const QVector<SpacePoint> &before, const QVector<SpacePoint> &now);

// What that leaves uncertain, one standard deviation: an even stretch of all the points, in the worse
// direction; and the place of each (xx, xy, xz, yy, yz, zz, mm squared) against all of them as one.
struct TurnUncertain
{
    double stretch = SpacePoint::kNone;
    std::vector<std::array<double, 6>> places;
};
TurnUncertain turnUncertain(const StereoCalibration &calibration, const CamerasMoved &cameras, const QVector<GroundSight> &sights);

// What a place may be off by for that: xx, xy, xz, yy, yz, zz, mm squared.
std::array<double, 6> spreadFrom(const StereoCalibration &calibration, const CamerasMoved &cameras, const SpacePoint &place);
