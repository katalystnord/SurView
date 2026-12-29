#pragma once

#include "core/Landmark.h"
#include "core/Series.h"
#include "core/VolumeCorrelation.h"

#include <optional>

// Several scans of one specimen, each against the first: a specimen loaded step by
// step, or creeping under a weight and scanned now and then.
//
// Every movement is counted from the FIRST scan and stands at the place its point has
// there, however it was found, so all the scans' fields can be compared.
//
// ⚑ A point is measured against the first scan wherever that can be done, in every scan
// anew, because nothing adds up from scan to scan then. Material that rearranges looks,
// in the end, like something else; a point lost that way is followed from a later scan
// in which it was still found, as few scans in between as will do, and the movements are
// added. It is marked, with how many it went through (VolumePoint::steps), and its noise
// floor counts the errors of each.
//
// ⚑ Nothing is given up by that: a scan that shows nothing, or a point lost for one scan,
// costs that scan only.

// The volume of a scan after the first, 0 being the next one. Called more than once for
// some, one at a time, so that a long series need not be in memory at once.
using VolumeLoad = std::function<Volume(int scan, QString *why)>;
// Each scan's result as soon as it is there.
using VolumeScanDone = std::function<void(int scan, const VolumeResult &result)>;

// One result for each scan, in their order; one that could not be read or measured says
// why in `failure`. Shorter than `count` when it was stopped.
QVector<VolumeResult> measureVolumeSeries(const Volume &reference, int count, const VolumeLoad &load,
                                          const VolumeSettings &settings, const VolumeProgress &progress = {},
                                          const std::atomic<bool> *stop = nullptr, const VolumeScanDone &done = {});

// A scan as it was when it was read, and when it was made and under what force, where the
// person who made it says. Zero of the time is theirs to choose; it is seconds here.
struct VolumeScan
{
    VolumeRecord record;
    std::optional<double> seconds;
    std::optional<double> newtons;
};
// What a project keeps of a series: which files, not what is in them.
struct VolumeSession
{
    VolumeScan reference;
    QVector<VolumeScan> scans;
    VolumeSettings settings;
    double voxelMm = 0;     // 0: not given
    QVector<VolumeLandmark> landmarks;      // in the reference

    bool isEmpty() const { return !reference.record.isValid() && scans.isEmpty(); }
};
// The same as the curves and the saved files take them. The first is the reference.
FrameTimes volumeTimes(const VolumeScan &reference, const QVector<VolumeScan> &scans);
FrameForces volumeForces(const VolumeScan &reference, const QVector<VolumeScan> &scans);

// How each quantity went from scan to scan: averaged, and at the point nearest `place`.
//
// ⚑ Averaged over the points that were measured in EVERY scan. Points are lost as a
// specimen loads up, most of them where it moves most, and an average over whichever were
// left would bend for that alone. A scan with less than half the points of the best has
// no reading, or it would leave the others too few.
QVector<Series> volumeCurves(const QVector<VolumeResult> &results, std::array<int, 3> place);
// Over how many points that average is.
int volumeCommonPoints(const QVector<VolumeResult> &results);

// What a run of a series holds in memory at its largest, volumes of the first one's size.
qint64 volumeSeriesMemory(const VolumeRecord &reference, const VolumeSettings &settings);
