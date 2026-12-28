#pragma once

#include "core/StereoCalibration.h"

#include <QPointF>
#include <QVector>

#include <cmath>
#include <limits>
#include <memory>

// From where two cameras see a point to where it is, in millimeters.

// In the left camera's frame unless said otherwise: x right, y down, z away.
// Not-a-number where it was not measured, never zero.
struct SpacePoint
{
    static constexpr double kNone = std::numeric_limits<double>::quiet_NaN();

    double x = kNone, y = kNone, z = kNone;

    // How far, in px (rms over both pictures), the point lies from where the
    // two pictures had it. ⚑ Says a match is wrong only across the epipolar
    // line. One slid ALONG it gives another depth and a mismatch of zero.
    double mismatch = kNone;

    // How uncertain, in mm squared (xx, xy, xz, yy, yz, zz), from the matching
    // alone: an error of the calibration or a wrong check length is not in it.
    double covariance[6] = {kNone, kNone, kNone, kNone, kNone, kNone};

    // One standard deviation along each axis, mm.
    double sigmaX() const { return std::sqrt(covariance[0]); }
    double sigmaY() const { return std::sqrt(covariance[3]); }
    double sigmaZ() const { return std::sqrt(covariance[5]); }

    bool isMeasured() const { return z == z; }
};

// Where a camera stands: a point p of the frame places are given in is at R(turn) * p + shift of
// the camera's own. Radians and mm.
struct CameraPlace
{
    double turn[3] = {0, 0, 0}, shift[3] = {0, 0, 0};
};
CameraPlace rightPlace(const StereoCalibration &calibration);

class StereoSurface
{
public:
    explicit StereoSurface(const StereoCalibration &calibration);
    // Of cameras that stand elsewhere than they did (core/CamerasMoved.h). Places stay in the frame
    // of the left camera where it stood first.
    StereoSurface(const StereoCalibration &calibration, const CameraPlace &left, const CameraPlace &right);
    ~StereoSurface();
    StereoSurface(StereoSurface &&) noexcept;
    StereoSurface &operator=(StereoSurface &&) noexcept;

    // The place that fits both pictures best, given how sure each match is
    // (px, one standard deviation in x and in y).
    SpacePoint locate(QPointF left, QPointF right, double leftSigma = 1.0, double rightSigma = 1.0) const;

    // How a place located with both matches held equally sure moves, mm, with each of the four
    // numbers it came from: left x and y, right x and y, px.
    void slopes(const SpacePoint &place, double (&by)[3][4]) const;

    // Where the right camera sees what the left one has at this pixel, if it
    // lies this deep (1/z, in 1/mm). Not-a-number if it could not see it.
    QPointF across(QPointF left, double inverseDepth) const;
    // How deep a place lies before the left camera, so said.
    double inverseDepth(const SpacePoint &place) const;

private:
    struct Private;
    std::unique_ptr<Private> d;
};

// The axes results are given along (David, 2026-12-24): a flat plane fitted to
// the specimen, x along its length, z out of it toward the cameras, y the third.
// Found once, on the reference, and kept for every frame, so that a specimen
// that turns is seen to turn.
struct SpecimenAxes
{
    double origin[3] = {0, 0, 0};   // the middle of the specimen
    double x[3] = {0, 0, 0};
    double y[3] = {0, 0, 0};
    double z[3] = {0, 0, 0};

    // Whether the region measured was clearly longer one way. If not, x follows
    // the picture's horizontal.
    bool lengthDecides = false;
    double lean = 0.0;      // degrees x points up from the picture's horizontal
    double flatness = 0.0;  // mm, rms distance of the points from the plane

    bool isValid() const { return x[0] != 0 || x[1] != 0 || x[2] != 0; }

    // Along these axes, with the uncertainty turned the same way. That of a
    // movement holds both ends': they are matched independently.
    SpacePoint place(const SpacePoint &point) const;
    SpacePoint movement(const SpacePoint &from, const SpacePoint &to) const;
};

SpecimenAxes specimenAxes(const QVector<SpacePoint> &points);
