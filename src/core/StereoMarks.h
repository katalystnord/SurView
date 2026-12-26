#pragma once

#include "core/Marks.h"
#include "core/StereoCalibration.h"

// Following separate marks with two cameras: where each is in millimeters, and how it
// moved, toward the cameras too.
//
// Each camera's photographs are followed against its own reference, as with one
// camera (core/Marks.h), and only the two references are matched with each other.
//
// ⚑ PLAIN DOTS LOOK ALIKE, and two cameras alone cannot say which is which: a dot's
// neighbor along the line between the cameras fits just as exactly, at another
// distance. All the dots must make one surface together, code markers and patches
// say how far away it is, and where two ways fit equally well nothing is measured.
struct MarkPairs
{
    QString problem;                // nothing can be measured, and why
    QVector<Mark> right;            // each as it is in the right reference photograph
    QVector<QString> why;           // for each: why it was not found there; empty when it was
    QVector<SpacePoint> place;      // on the reference, in the left camera's frame, mm
    double mismatch = SpacePoint::kNone;    // px, the middle one

    // x along the marks, z toward the cameras. Of the marks that do not stand still.
    SpecimenAxes axes;
    QString axesNote;

    int found() const;
};

MarkPairs pairMarks(const MarkPhoto &left, const MarkPhoto &right, const QVector<Mark> &marks,
                    const StereoCalibration &calibration);

// One later pair of photographs. Three marks or more that stand still, not in one
// line, take out how the two cameras moved together. ⚑ Not how one moved against the
// other: that is the calibration gone, and shows in the mismatch.
MarkFrame followMarks(const MarkPhoto &leftReference, const MarkPhoto &rightReference, const QVector<Mark> &marks,
                      const MarkPairs &pairs, const StereoCalibration &calibration, const MarkPhoto &left,
                      const MarkPhoto &right, const MarkFrame *before = nullptr);

// marksReport() and marksCsv() for such a run.
QString stereoMarksReport(const QVector<Mark> &marks, const MarkPairs &pairs, const QVector<MarkFrame> &frames);
QString stereoMarksCsv(const QVector<Mark> &marks, const MarkPairs &pairs, const QVector<MarkFrame> &frames,
                       const FrameTimes &times, const FrameForces &forces);
