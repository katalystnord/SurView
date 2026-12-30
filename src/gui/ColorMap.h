#pragma once

#include <QPixmap>
#include <QString>

#include <array>
#include <vector>

class vtkColorTransferFunction;

// The color maps a measured field can be drawn in. GridForge has the same five, with the
// same names and to the last digit the same colors: a measured strain laid beside a
// predicted one has to be read off one scale.

using Rgb = std::array<double, 3>;

struct ColorMap
{
    const char *key;            // as a choice is stored
    const char *name;           // as the menu names it
    std::vector<Rgb> colors;    // evenly spaced, from the low end
    bool diverging;             // two colors, either side of a neutral middle
    // What lies beyond the scale: colors the map does not have.
    Rgb above, below;
    const char *aboveName, *belowName;
};

const std::vector<ColorMap> &colorMaps();       // the default first
const ColorMap *colorMap(const QString &key);   // null when there is none of that name

// The map over lo to hi. `zeroNeutral`: the middle lies at zero, and a color as strong is a
// value as large, however lopsided the range. Only for a diverging map over zero.
void fillColors(vtkColorTransferFunction *to, const ColorMap &map, double lo, double hi, bool zeroNeutral);

// A strip of it, low end left, for a button or a menu.
QPixmap colorStrip(const ColorMap &map, const QSize &size);

// Which map a quantity is drawn in. `measurement`: a movement or a strain, blue to red as
// GridForge draws them; how sure one is of them starts in another, so the two are told
// apart at a glance. The choice made for a quantity stays with its name.
const ColorMap &usualColorMap(bool measurement);
const ColorMap &colorMapOf(const QString &quantity, bool measurement);
void chooseColorMap(const QString &quantity, const QString &key, bool measurement);

// Off until the application says so: a test must not read or write the user's own choices.
void rememberColorMaps();
