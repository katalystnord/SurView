#pragma once

#include <QString>

#include <array>
#include <vector>

namespace opencorr {
class POI3D;
}

// A scanner is never quite the same twice: between two scans its table shifts and turns, and
// it magnifies a little more or less. In a series over months that is as large as the creep it
// is there to show, and it reads as a strain that is the same in every direction. Something in
// the scan that did not deform, a platen, a glass ball, the rod of the rig, shows it.
//
// ⚑ ONE SHIFT, TURN AND SCALE, and no more: whatever else is fitted would be taken from the
// specimen's strain as well. ⚑ Applied to places and movements, never to the voxels.
struct ScannerDrift
{
    // Where still matter at voxel x of the first scan is in the other: by * x + shift.
    std::array<std::array<double, 3>, 3> by{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    std::array<double, 3> shift{};
    double scale = 1, turnDegrees = 0;
    int used = 0, tried = 0;        // points on the ground
    double off = 0;                 // voxels, how far those used are off it (rms)
    // What of the specimen's strain, the same in every direction, may be this fit's own.
    double scaleError = 0;
    QString trouble;                // why there is none

    bool isValid() const { return used > 0 && trouble.isEmpty(); }
    // A point as it would have moved in a scanner that stayed the same.
    void takeOut(opencorr::POI3D &poi) const;
    QString describe() const;
};

// From the points measured on the ground. Those that do not go with most of it are left out.
// `side`: of a voxel along x, y and z, the first being 1. `overlap`: how many points look at
// the same voxels, since those err together.
ScannerDrift findDrift(const std::vector<opencorr::POI3D> &ground, const std::array<double, 3> &side, double overlap);
