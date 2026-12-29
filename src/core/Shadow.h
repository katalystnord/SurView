#pragma once

#include "core/Volume.h"

#include <QString>

#include <array>
#include <atomic>
#include <vector>

// The shadow a scan would throw in the scanner it was made in, calculated, and where that scanner's axis
// stood, found by laying such shadows on the scan's own radiographs. For strain from two radiographs:
// docs/specs/radiograph-strain-design.md.
//
// Lengths are in voxels of the scan. The source stands at one point, and each ray goes from it
// to a pixel; pixels are counted where the axis is, since that is what a scanner states their size for.

// How much there is in each voxel: 0 for air.
struct Matter
{
    int x = 0, y = 0, z = 0;
    std::vector<float> much;    // x fastest, then y

    bool isValid() const { return !much.empty(); }
};

// Of the part from `from`, `size` voxels large. Air, and what lies less than a quarter of the way up
// to the material, is nothing: a scan's streaks and halos are not there to throw a shadow.
Matter matterOf(const Volume &scan, std::array<int, 3> from, std::array<int, 3> size);

// What holds for all radiographs of a scanner.
struct ScannerView
{
    double source = 0;          // to the axis
    double pixel = 1;           // a pixel's width at the axis
    int width = 0, height = 0;  // of a radiograph
};

// Where the axis stood. ⚑ It is put right in the scan and not by moving the shadow alone: ten voxels nearer the
// source look just like 0.1 per cent of stretch.
struct ScannerAxis
{
    double x = 0, y = 0;    // in the matter's voxels
    double z = 0;           // the height of the radiograph's middle, where the source is too, in the same
    double column = 0;      // of the axis, in pixels from the radiograph's middle
    // Whether the scan's slices are numbered down the radiograph (1) or up (-1), and which way its angles
    // go (1: from x to y). Programs that export a scan differ.
    int down = 1, sense = 1;
    // -1: the scan is a mirror image of the specimen, as when its rows were written from the bottom up. ⚑ Seen from where
    // it is thin that looks almost right: only the spreading of the rays tells near from far.
    int mirrored = 1;
};

// One radiograph's own place: the direction, in radians, and how far the scanner had moved it, in pixels.
struct ShotPlace
{
    double angle = 0, shiftX = 0, shiftY = 0;
};

// How a long specimen has moved, by height: a line for each voxel along it, where the material is now.
struct Movement
{
    struct At { double along = 0, x = 0, y = 0, widerX = 0, widerY = 0, leanX = 0, leanY = 0; };
    double middleX = 0, middleY = 0;    // what it widens and leans about
    std::vector<At> at;                 // as many as the matter is high
};

// Every `step`-th pixel of a part of a radiograph.
struct PixelPart
{
    int column = 0, row = 0, columns = 0, rows = 0, step = 1;
};

// The sum along each ray, looked at every `along` voxels; as large as the part.
std::vector<float> shadowOf(const Matter &matter, const ScannerView &view, const ScannerAxis &axis, const ShotPlace &place,
                            const PixelPart &part, double along, int threads, const Movement *moved = nullptr);

struct AxisFound
{
    ScannerAxis axis;
    QString trouble;            // why it cannot be told; empty where it is
    double leftAcross = 0, leftAlong = 0;   // rms of what is left over, in pixels
    double match = 0;           // correlation of shadow and radiograph, the middle one
    int used = 0;
};

// From radiographs of the scan itself, as attenuation() gives them (RadiographFile.h), whole.
AxisFound findAxis(const Matter &matter, const ScannerView &view, const std::vector<std::vector<float>> &radiographs,
                   const std::vector<ShotPlace> &places, int threads, const std::atomic<bool> *stop = nullptr);
