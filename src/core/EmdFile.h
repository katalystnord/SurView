#pragma once

#include <QString>

#include <array>
#include <functional>

// A volume in the file tomviz saves (.emd, an HDF5 file laid out in the manner of the
// Electron Microscopy Dataset). Read through the HDF5 that VTK carries.
//
// ⚑ ITS AXES RUN THE OTHER WAY ROUND FROM A STACK OF SLICES. tomviz's x is the
// slowest index in the file and z the fastest. Read as slices in the file's order,
// x and z change places, and the field is plausible and turned.
struct EmdVolume
{
    int x = 0, y = 0, z = 0;                // as tomviz names them
    int bits = 0;
    bool isFloat = false, isSigned = false;
    QString quantity;                       // which of the file's quantities was read; may be empty
    std::array<double, 3> step{1, 1, 1};    // between voxels, in `unit`
    double millimeters = 0;                 // in one unit of `step`; 0: the file does not say
};

bool isEmdPath(const QString &path);

// `begin` is told the size before any value comes, and says whether there is room for
// it. Values then come a plane of x at a time, y slowest: value(y, z) = plane[y * z size + z].
// Empty when it was read, or why not.
QString readEmdVolume(const QString &path, EmdVolume *volume, const std::function<void()> &begin,
                      const std::function<void(int x, const float *plane)> &plane);
