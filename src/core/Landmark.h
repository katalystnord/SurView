#pragma once

#include "core/Roi.h"

#include <QSize>
#include <QString>
#include <QVector>

#include <array>

// What ties a measured field to the physical part, for a program that sets it
// beside something else: how long a pixel is, and where named places are.
//
// ⚑ NOT PART OF THE MEASUREMENT. Coordinates and displacements stay in pixels
// (tenet 10), and neither of these changes them. So both can be given after a
// run, and both are written beside the field rather than applied to it.

// A place that can be found both on the photograph and on the part: a hole's
// center, a corner, a scribed mark. In reference pixels, fractions allowed,
// since a hole's center is worked out rather than clicked.
struct Landmark
{
    QString name;
    double x = 0.0;
    double y = 0.0;
};

// "L1", "L2", ...: the first not already taken, so removing one and marking
// another never makes two of the same name.
QString nextLandmarkName(const QVector<Landmark> &landmarks);

// Why `candidate` cannot stand at `index` of the list (or be added, for an
// index of -1), or empty. Another program finds a landmark by its NAME, so two
// of the same name, told apart only by a space or a capital, are refused.
QString landmarkProblem(const QVector<Landmark> &landmarks, int index,
                        const Landmark &candidate, const QSize &image);

// The same inside a scan: in voxels of the reference volume, the first one's middle at 0, 0, 0.
struct VolumeLandmark
{
    QString name;
    std::array<double, 3> at{};
};
QString nextLandmarkName(const QVector<VolumeLandmark> &landmarks);
QString landmarkProblem(const QVector<VolumeLandmark> &landmarks, int index, const VolumeLandmark &candidate,
                        const std::array<int, 3> &size);

// What the panel says about the landmarks marked.
QString landmarksNote(int marked);

// Millimeters to one pixel, from a known length with a real length given; 0
// when there is no scale.
double mmPerPixel(const KnownLength &known);

// How the scale was found, where, and what limits it, as one sentence for the
// file. Empty when there is no scale.
QString scaleStatement(const KnownLength &known);

// What the panel says about it, following it live.
QString scaleNote(const KnownLength &known);
