#pragma once

#include "core/StereoSurface.h"

#include <QPoint>
#include <QString>
#include <QVector>

#include <functional>

// Finding in the right camera's photograph what the left one shows, taken at
// the same moment.
//
// ⚑ THE CALIBRATION MAKES THE FIRST GUESS. Two cameras that look toward each
// other see a patch sheared, squeezed and in perspective, and a solver started
// from a mere shift does not find it. But where the cameras stand is known, so
// how deep the surface is around a point says exactly what its patch looks like
// from the other side. The depths come first from features found in both
// photographs, and for points that failed from their solved neighbors.
//
// What is reported is always the solver's own answer on the photographs, never
// the guess.

struct StereoMatch
{
    QPoint left;            // px, as asked
    QPointF right;          // px, where the right camera has it
    float zncc = 0.f;
    float sigma = 0.f;      // px, the noise floor of the match; 0 if unknown
    SpacePoint place;       // in the left camera's frame, mm
    QString problem;        // why there is no match; empty when there is

    bool isMatched() const { return problem.isEmpty() && place.isMeasured(); }
};

struct StereoMatching
{
    QString problem;            // why nothing was measured; empty otherwise
    QVector<StereoMatch> points;    // one for each asked, in that order
    int features = 0;           // found in both photographs and agreeing with the cameras
    int matched = 0;
    int secondPass = 0;         // of those, found from their neighbors
    // px, the middle one of all the points' mismatches. ⚑ The calibration's
    // figure more than the matches': cameras that are no longer where they
    // were raise it everywhere at once.
    double mismatch = SpacePoint::kNone;
};

struct StereoMatchSettings
{
    int subsetRadius = 16;
    int maxIterations = 20;
    double convergence = 0.001;
    // Below this a match is not one. The two photographs are of the same
    // moment, so nothing has deformed and good matches correlate well.
    double leastCorrelation = 0.8;
};

// `goOn` is asked between steps, with how far it is from 0 to 1.
StereoMatching matchStereo(const QString &leftImage, const QString &rightImage,
                           const StereoCalibration &calibration, const QVector<QPoint> &points,
                           const StereoMatchSettings &settings = {},
                           const std::function<bool(double)> &goOn = {});
