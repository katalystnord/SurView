#pragma once

#include "gui/ColorMap.h"

class vtkLookupTable;
class vtkScalarBarActor;

// The colours a measured field is drawn in, in one place.
//
// ⚑ SHARED, not copied. Every panel that draws a field has to use the same colors:
// the comparison screen puts a measured field beside the answer it should have
// been, and a second set built beside this one would eventually differ from it
// and show two correct fields as two different instruments.
//
// `zeroNeutral`: zero is a physical state of this quantity, so a map with a neutral middle
// has it there. `flag` overrides the map with two flat colours, because a channel that takes
// two values and no others must not be drawn as a ramp through 254 it can never take.
void buildFieldColourTable(vtkLookupTable *table, const ColorMap &map, bool zeroNeutral, bool flag,
                           double lowest, double highest);
// For a scale that is narrower than what was measured, `least` to `most`: what lies beyond
// an end gets the map's own color for that, never the color of the end.
void markBeyondTheScale(vtkLookupTable *table, const ColorMap &map, double least, double most);

// What the map in the main window is drawn on, for another picture of the same map: whose
// colors, and the scale if it is not simply what this frame holds.
struct MapScale
{
    QString map;
    bool given = false;
    double lowest = 0.0, highest = 0.0;
    bool operator==(const MapScale &) const = default;
};

// The scale beside a picture: upright letters, its true ends, and round values between.
void styleScale(vtkScalarBarActor *scale, int letters);
void labelScale(vtkScalarBarActor *scale, double lowest, double highest, bool flag);
