#pragma once

#include "core/CalibrationBoard.h"
#include "core/StereoMatch.h"
#include "core/ViewNetwork.h"

#include <QStringList>

// 3D from one camera, carried around something that stands still
// (docs/specs/one-camera-3d-design.md). Measuring only: no window.
//
// A STATE is the photographs taken of the specimen at one time, from different places and all with
// the calibration board in them. The first is the reference; movements are counted from it.
//
// ⚑ EVERY POINT IS LOOKED FOR FROM ONE REFERENCE PHOTOGRAPH, in every photograph of every state,
// so nothing adds up from state to state.
//
// ⚑ STATES ARE TIED TO EACH OTHER BY THE BOARD ALONE. Laying them over each other on the specimen
// would take up the movement that is asked for.

struct OneCameraJob
{
    CalibrationBoard board;
    // As measured on the board that was printed, mm; the design's where 0.
    double checkLengthX = 0.0, checkLengthY = 0.0;
    QVector<QStringList> states;
    int referencePhoto = 0;     // of the first state; `points` are its pixels
    QVector<QPoint> points;
    StereoMatchSettings settings;
};

struct OneCameraPhoto
{
    int state = 0;
    QString path;
    QString problem;            // why it was left out; empty when used
    int dots = 0;               // of the board, found in it
    int points = 0;             // of the specimen, located with its help
    double boardError = 0.0;    // px, rms
    double pointError = 0.0;    // px, rms
};

struct OneCameraResult
{
    QString problem;            // why nothing was measured; empty otherwise
    QVector<OneCameraPhoto> photos;
    ViewNetwork network;        // a view for each photograph used, in that order; the board's frame

    // All below in the reference photograph's own frame (x right, y down, z away, mm), as with two
    // cameras; movements along `axes`.
    SpecimenAxes axes;
    QVector<StereoMatch> reference;     // `right` is not used
    QVector<StereoFrame> states;        // from the second one on. `right` and `rightZncc` are not used
    double noise = 0.0;                 // gray levels, of the reference photograph
    double mismatch = SpacePoint::kNone;    // px, the middle one, on the reference state
};

// The fewest photographs a point is placed from: with two, nothing tells a wrong match.
inline constexpr int kLeastViews = 3;

OneCameraResult measureOneCamera(const OneCameraJob &job, const std::function<bool(double)> &goOn = {});
