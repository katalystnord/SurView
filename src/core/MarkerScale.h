#pragma once

#include "core/CodeMarkers.h"

// A scale from code markers of known size, printed or stuck on the specimen: the
// other way to one beside a known length (core/Landmark.h), and with the same
// standing. It is written beside the field and changes nothing in it.
//
// ⚑ Only markers whose edges could be read, and NOT on ground, count. Ground is the bench, which may lie nearer
// the camera or farther away than the specimen, and its scale would be wrong for
// the specimen with nothing to show it.
struct MarkerScale
{
    double sideMm = 0.0;      // the black square's side, as the user gave it
    QString family;
    QVector<CodeMarker> used; // by number

    // Over every side of every marker, px.
    double meanSide = 0.0;
    double leastSide = 0.0;
    double mostSide = 0.0;

    bool isValid() const { return sideMm > 0.0 && !used.isEmpty() && meanSide > 0.0; }
};

// Invalid where no size is given or no marker can be used.
MarkerScale markerScale(const CodeMarkers &reference, const RegionOfInterest &roi, double sideMm);

// 0 when there is no scale.
double mmPerPixel(const MarkerScale &scale);

// How far the sides stray from one length, as a share of it: half their range.
// A tilted camera and markers at different distances end up in it; a size typed
// wrong does not.
double scaleUncertainty(const MarkerScale &scale);

// How the scale was found and what limits it, as one sentence for the file.
QString scaleStatement(const MarkerScale &scale);

// What the panel says about it.
QString scaleNote(const MarkerScale &scale);

// Why a size typed gives no scale: which markers there are, and where.
QString noMarkerScaleNote(const CodeMarkers &reference);
