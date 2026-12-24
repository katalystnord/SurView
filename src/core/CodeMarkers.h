#pragma once

#include "core/Roi.h"

#include <QPointF>
#include <QString>
#include <QVector>

// Code markers: printed black squares that each carry a number (ArUco and
// AprilTag), read from a photograph. PatternFab prints them; any others of the
// families read here do as well.
//
// They answer what speckle cannot: WHICH place this is. So a target can be
// aligned on a bench that carries no pattern, and a photograph of the wrong
// specimen can be told from the right one.
//
// ⚑ For the camera move A MARKER IS A START, NOT A MEASUREMENT: the move is
// refined by correlating the markers themselves, and is only as good as that
// (core/Correlation.cpp).

struct CodeMarker
{
    int number = 0;
    QPointF corner[4];   // the black square's, clockwise from its own top left

    // Its corners are where its four edges cross, to a few hundredths of a pixel.
    // False where the picture is too soft for that beside the marker's cells:
    // the number is still right, and a corner is read to about half a pixel.
    bool sharp = true;

    double side() const;     // px, the shortest of the four
    QPointF center() const;
};

struct CodeMarkers
{
    QString family;               // "ArUco 4 x 4", or empty
    QVector<CodeMarker> found;    // by number, each number once
    // ⚑ Numbers seen more than once. Which of two is meant cannot be told, so
    // neither is used, and it is said.
    QVector<int> repeated;
};

// Reads the photograph's own file. The family with the most markers in it is
// taken: one print holds one family, and the others are only ever misread.
CodeMarkers readCodeMarkers(const QString &path);

// The marker with the white border it is printed with, as ground: that border
// is one of the marker's six cells wide. Moves nothing outside `image`.
RegionShape groundOfMarker(const CodeMarker &marker, const QSize &image);

// Markers in both photographs, all four corners on the ground marked in the
// reference. Same order in both.
struct SharedMarkers
{
    QVector<CodeMarker> reference;
    QVector<CodeMarker> target;
};
SharedMarkers markersOnGround(const CodeMarkers &reference, const CodeMarkers &target,
                              const RegionOfInterest &ground);

// The largest subset radius that lies wholly on the smallest of them however
// it is turned, and no larger than `radius`.
int markerSubsetRadius(const QVector<CodeMarker> &markers, int radius);

// The markers a target can be aligned on: at least two of them, and none too
// small to correlate. What the run asks, and what the project list says.
bool markersCanAlign(const QVector<CodeMarker> &markers);

// Markers NOT on ground belong to what is measured. Empty unless the two
// photographs show different ones, which is how the wrong specimen looks.
QString differentMarkersNote(const CodeMarkers &reference, const CodeMarkers &target,
                             const RegionOfInterest &ground);

// "3, 7 and 11".
QString markerNumbers(const QVector<CodeMarker> &markers);

// A marker this far, px, from where a camera move puts it was not read wrong:
// on the test pair the four read 0.4 to 0.6 px off under the right camera move,
// and 0.9 to 8.2 under one that went wrong.
constexpr double kMarkerMisplaced = 1.5;

QString markCodeMarkersLabel();
