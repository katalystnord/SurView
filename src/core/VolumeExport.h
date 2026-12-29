#pragma once

#include "core/Landmark.h"
#include "core/VolumeSeries.h"

struct VolumeProvenance
{
    QString applicationVersion;
    QString enginePin;
    double voxelMm = 0;     // 0: not given

    // Of a series: which scan this is, from 1, and what was said of it.
    int scan = 0;
    FrameTime time;
    FrameForce force, referenceForce;
    QVector<VolumeLandmark> landmarks;
};

// The measured inside of a specimen as a VTK unstructured grid: a point where the
// run was asked to measure, eight of them to a cell. As for a photograph, every
// cell that was attempted is there and what was not measured is not a number.
// Empty when it was written, or what went wrong.
QString writeVolumeResult(const QString &path, const VolumeResult &result, const VolumeProvenance &provenance);

// Every scan that measured something, as a file of its own beside `path`, which is the
// .pvd that opens them in ParaView as one film: in seconds where every scan has a time and
// each is later than the last, by number otherwise. `said` gets what was written.
QString writeVolumeSeries(const QString &path, const QVector<VolumeResult> &results, const FrameTimes &times,
                          const FrameForces &forces, const VolumeProvenance &provenance, QString *said);
