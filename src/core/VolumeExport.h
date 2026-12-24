#pragma once

#include "core/VolumeCorrelation.h"

struct VolumeProvenance
{
    QString applicationVersion;
    QString enginePin;
    double voxelMm = 0;     // 0: not given
};

// The measured inside of a specimen as a VTK unstructured grid: a point where the
// run was asked to measure, eight of them to a cell. As for a photograph, every
// cell that was attempted is there and what was not measured is not a number.
// Empty when it was written, or what went wrong.
QString writeVolumeResult(const QString &path, const VolumeResult &result, const VolumeProvenance &provenance);
