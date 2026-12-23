#pragma once

#include "core/CalibrationBoard.h"

#include <QPointF>
#include <QSize>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

// Two cameras, found from photographs of a calibration board taken by both at
// once. Made here and not imported (David, 2026-12-23): a calibration from
// somewhere else is a number nobody can vouch for.
//
// Three things it says about itself, each answering another question:
//
// - The ERROR of a photograph: how well it fits the cameras. Small in a good
//   calibration, and small in a bad one, so it is not offered as quality.
// - The UNCERTAINTY of every number: how well these photographs determine it.
//   This is what tells a board that was hardly tilted from one that was.
// - The CHECK: each photograph measured by cameras calibrated without it, and
//   its board compared with the real one in millimeters. What neither of the
//   other two sees, a photograph taken while the board moved, shows here.

// One camera, in the convention of the engine and of OpenCV: pixels, the lens
// as k1 k2 p1 p2 k3.
struct CameraNumbers
{
    double fx = 0.0, fy = 0.0, cx = 0.0, cy = 0.0;
    double k1 = 0.0, k2 = 0.0, p1 = 0.0, p2 = 0.0, k3 = 0.0;
};

// The board in one picture of each camera at the same moment.
struct StereoPhoto
{
    QString left;           // paths
    QString right;
    QString leftSha256;
    QString rightSha256;

    QVector<int> dots;      // which, = row * columns + column
    QVector<QPointF> leftDots;    // where, in the same order
    QVector<QPointF> rightDots;
    QString problem;        // why the board was not found; empty when it was

    bool use = true;        // the user's to say

    // After solve(), for a photograph with a board in it:
    double leftError = 0.0;      // px, rms
    double rightError = 0.0;
    double tilt = 0.0;           // degrees, of the board against the left camera's picture
    // Measured by cameras that were calibrated without this photograph.
    bool checked = false;
    double checkError = 0.0;     // px, rms over both pictures
    double checkSize = 0.0;      // measured size of the board over its true size, minus 1
    double checkShape = 0.0;     // mm, rms distance of a dot from its place
    // Its check is far from the others'; of those in use, only the worst says
    // so at a time. For the user to look at: nothing is left out without them.
    bool standsOut = false;

    bool found() const { return problem.isEmpty() && !dots.isEmpty(); }
};

struct StereoCalibration
{
    QString problem;        // why there is none; empty when there is
    QString note;           // what stands in the way of a better one, or empty

    CalibrationBoard board;
    double lengthX = 0.0;   // mm, the check lengths as measured on the real board
    double lengthY = 0.0;
    QSize leftSize;
    QSize rightSize;

    CameraNumbers left, right;
    CameraNumbers leftUncertainty, rightUncertainty;     // one standard deviation
    // The right camera against the left: a point x of the left camera is at
    // R(turn) * x + shift in the right one. Radians (Rodrigues) and mm.
    double turn[3] = {0.0, 0.0, 0.0};
    double shift[3] = {0.0, 0.0, 0.0};
    double turnUncertainty[3] = {0.0, 0.0, 0.0};
    double shiftUncertainty[3] = {0.0, 0.0, 0.0};

    double error = 0.0;     // px, rms over every dot used
    QVector<StereoPhoto> photos;

    bool isValid() const { return problem.isEmpty() && error > 0.0; }
    double distance() const;    // mm between the cameras
    double angle() const;       // degrees between where they look
    double largestTilt() const; // degrees, over the photographs used
    int used() const;
};

// Reads the photographs once and calibrates as often as asked, so that leaving
// a photograph out costs a calculation and not a search.
class StereoCalibrator
{
public:
    explicit StereoCalibrator(const CalibrationBoard &board);
    ~StereoCalibrator();

    // The two check lengths as measured on the finished board. Every length
    // measured later is as right as these are.
    void setLengths(double x, double y);

    // Looks for the board in both pictures. Slow: some tens of milliseconds.
    void addPhoto(const QString &left, const QString &right);
    // One whose dots were found before, as a saved calibration holds them.
    void addFound(const StereoPhoto &photo, QSize leftSize, QSize rightSize);

    void setUse(int photo, bool use);
    const QVector<StereoPhoto> &photos() const;
    // Of each camera; empty before the first photograph.
    void pictureSizes(QSize &left, QSize &right) const;

    // `goOn` is asked between steps, with how far it is from 0 to 1.
    StereoCalibration solve(const std::function<bool(double)> &goOn = {});

private:
    struct Private;
    std::unique_ptr<Private> d;
};
