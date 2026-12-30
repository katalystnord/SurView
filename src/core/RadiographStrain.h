#pragma once

#include "core/Shadow.h"

#include <cmath>

// Strain of a long specimen between a scan and a later visit at which only two radiographs were taken.
//
// The scan is moved until its two shadows fit both radiographs; no radiograph is resampled. What that is worth, and
// what it cannot tell: docs/specs/radiograph-strain-design.md.
struct RadiographVisit
{
    ScannerView view;
    std::array<std::vector<float>, 2> pictures;     // attenuation, whole
    std::array<ShotPlace, 2> places;
};

struct RadiographSettings
{
    int heights = 9;                    // more are noisier, fewer cut the corners of an uneven stretch
    // The piece strain is told for, in voxels of the first scan; the middle 78 per cent where not given.
    double from = 0, to = 0;
};

// All in voxels of the scan.
struct HeightReading
{
    double height = 0;                  // where the material was in the scan
    double along = 0, x = 0, y = 0;     // how far it has come
    double widerX = 0, widerY = 0;      // as a share
    double match = 0;                   // of the rough search, the worse of the two
};

struct RadiographReading
{
    QString trouble;                    // why there is no reading; empty where there is one
    std::vector<HeightReading> heights;
    int notFound = 0;                   // heights the rough search did not find; the others speak for them
    std::array<double, 2> match{};      // of shadow and radiograph in the end
    // How alike the two are in what changes along the specimen, 0 to 1; the worst of its quarters. Too little is refused. ⚑ A smooth bar's shadow
    // matches perfectly wherever along the bar it is laid, and the match does not tell.
    double lengthwise = 0;
    double strain = 0;                  // as a share, along the line through the material's middle:
    double middleX = 0, middleY = 0;    // where that is in the scan
    double acrossX = 0, acrossY = 0;    // how much strain differs from one side to the other, from how it bent
    // between the outermost edges
    double across() const { return std::abs(acrossX) + std::abs(acrossY); }
    double from = 0, to = 0;
};

RadiographReading measureRadiographs(const Matter &scan, const ScannerView &scanView, const ScannerAxis &axis, const RadiographVisit &visit,
                                     const RadiographSettings &settings, int threads, const std::atomic<bool> *stop = nullptr);
