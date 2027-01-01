#pragma once

#include "core/ScannerDrift.h"
#include "core/StrainFit.h"
#include "core/Volume.h"
#include "core/VolumeMaterial.h"

#include <QString>
#include <QVector>

#include <array>
#include <atomic>
#include <functional>

// Following the inside of a specimen from one volume to another: digital volume
// correlation. What 2D correlation does with squares of a photograph, done with
// cubes of a scan, so movement and strain are of the material's interior.
//
// Everything is in voxels of the reference volume, x, y and z as in core/Volume.h.
// ⚑ Where a voxel is not a cube, strain is still the material's own: places and
// movements are put on one scale, the voxel's side along x, before it is fitted.

// Both ends are inside. Not valid: the whole volume.
struct VolumeBox
{
    std::array<int, 3> from{0, 0, 0};
    std::array<int, 3> to{-1, -1, -1};

    bool isValid() const { return to[0] >= from[0] && to[1] >= from[1] && to[2] >= from[2]; }
    bool operator==(const VolumeBox &) const = default;
};

struct VolumeSettings
{
    int subsetRadius = 12;
    int step = 8;
    VolumeBox box;
    VolumeMaterial material;     // within the box
    // Where something stood still and did not deform, outside the specimen (ScannerDrift.h).
    // Empty: the scanner's own change stays in every answer.
    QVector<VolumeBox> ground;

    // A cube of plain noise, or of the air around a specimen, still converges on
    // something. Below this it is taken for not measured.
    double leastCorrelation = 0.5;

    // Where the material itself is no longer what it was, a pore that grew or a crack that
    // opened, measure without it.
    bool leaveOutChanged = true;
    // Beside a crack, or the boundary between two things, go by the point's own side of it, in its cube and in its
    // strain. Where none is found nothing changes.
    bool ownSide = true;

    // Points that failed, tried again from where their neighbors went.
    bool secondPass = true;

    // In a series, a point the first scan no longer finds is followed from a later one
    // (VolumeSeries.h). Says nothing about a single pair.
    bool throughScans = true;

    bool strain = true;
    double strainRadius = 24.0;
    // ⚑ Not the linear form that is the default for photographs' small strains: a
    // specimen put back in a scanner is always turned a little, and the linear form
    // reads a turn as strain.
    StrainMeasure strainMeasure = StrainMeasure::GreenLagrange;

    int threads = 0;    // 0: as many as the computer has
    // Bytes to work within, beside the volumes themselves; 0: some of what is free now. A
    // pair that needs more is measured block by block (VolumeBlocks.h). Not kept in a project.
    qint64 memory = 0;
    // Match the cubes on the graphics card. ⚑ Not kept in a project either: whether a card may be
    // taken is for whoever sits at it to say. The answer is the same but for rounding (VolumeBlocks.h).
    bool card = false;
};

struct VolumePoint
{
    float x = 0, y = 0, z = 0;
    float u = 0, v = 0, w = 0;
    float zncc = 0;             // the engine's status code where it is negative
    float noise = -1;           // voxels, see volumeNoise(); -1 where there is none
    float error = -1;           // voxels, see volumeError(); the same
    bool solved = false;
    bool contradicted = false;  // found, and set aside; see VolumeResult::contradicted
    bool recovered = false;
    int steps = 0;              // how many scans between it was followed through
    bool outside = false;       // not in the specimen, so nothing was tried
    float share = 1;            // of its cube that is the specimen
    float without = 0;          // of that, left out because the material changed
    bool strainFitted = false;
    std::array<float, 6> strain{};  // xx yy zz xy yz zx, shear as tensor components
    float strainFlattened = -1; // what the fit lost of it (strainBend()); 0 for none told from noise, -1 where it cannot be
    float strainError = -1;     // of the least known of them (core/StrainError.h); -1 where there is none
    bool ownSide = false;       // measured by its own side of a crack alone
    float crackJump = 0;        // voxels, how far the movement jumps where the point lies at a crack; 0 elsewhere
};

// Where a run can place points, or why it can place none.
struct VolumeGrid
{
    QString refusal;
    std::array<int, 3> first{};
    std::array<int, 3> count{};
    int step = 1;

    bool isValid() const { return refusal.isEmpty(); }
    qint64 points() const { return qint64(count[0]) * count[1] * count[2]; }
};

VolumeGrid volumeGrid(int x, int y, int z, const VolumeSettings &settings);

// Why this box cannot serve as still ground, or empty. ⚑ Every cube must lie wholly on it, or
// what moved beside it would pull at what stood still.
QString groundRefusal(const VolumeBox &box, const VolumeRecord &size, const VolumeSettings &settings);

// A surface the movement jumps across (core/VolumeCracks.h).
struct VolumeCrack
{
    int points = 0;             // of the grid, along it
    std::array<float, 3> from{}, to{};      // voxels, the box it lies in
    float largestJump = 0;      // voxels
};

struct VolumeResult
{
    QString failure;            // in words; empty for a run that was made
    bool cancelled = false;

    VolumeRecord reference, target;
    VolumeSettings settings;
    VolumeGrid grid;
    QVector<VolumePoint> points;    // every place in the grid, x fastest, then y

    // What the scanner did between the two, where there is still ground; taken out of every
    // movement and strain below.
    ScannerDrift drift;
    // How far the whole specimen had moved, found first on both volumes made smaller.
    std::array<int, 3> shift{};
    int solved = 0, recovered = 0, strainFitted = 0, stepped = 0, outside = 0;
    double changedShare = 0;    // of the voxels looked at, those that changed
    int withoutChanged = 0, changedTooMuch = 0;     // points measured without them; and with, for want of what is left
    double materialShare = 1;   // of the first scan's voxels that are the specimen
    int tried() const { return int(points.size()) - outside; }
    bool inSeries = false;      // measured as one of several scans
    // ⚑ Material that repeats itself is found again in the wrong place, and
    // correlates there. A point more than half a subset radius from where most of
    // the points right around it went is tried again, and set aside if it stays.
    int contradicted = 0;
    // Surfaces the movement jumps across.
    bool cracksLookedFor = false;
    QVector<VolumeCrack> cracks;
    int byOwnSide = 0;          // points beside one, measured without what lies across it
    // Found, and left out for matching worse than settings.leastCorrelation.
    int tooPoor = 0;
    // With less of the specimen in their cubes than the solver goes by.
    int tooThin = 0;
    // Tried, and found nowhere at all.
    int lost() const { return tried() - solved - contradicted - tooPoor - tooThin; }
    // Where most of the specimen was found only by trying turns (TurnSearch.h), how far
    // it is turned on average. 0 where that was not needed, or found nothing.
    double turnDegrees = 0;
    double leastFlatteningSeen = 0;     // at the middle point
    double seconds = 0;
    bool inBlocks = false;      // for want of memory; the same answer but for rounding
    QString card;               // the graphics card that matched cubes for it; empty for none
    QString cardTrouble;        // why it did not, or not all of them

    int index(int i, int j, int k) const { return (k * grid.count[1] + j) * grid.count[0] + i; }
};

using VolumeProgress = std::function<void(qint64 done, qint64 total, const QString &stage)>;

// Blocks; `stop` is looked at every few hundred points.
VolumeResult measureVolume(const Volume &reference, const Volume &target, const VolumeSettings &settings,
                           const VolumeProgress &progress = {}, const std::atomic<bool> *stop = nullptr);

// What the run holds in memory at its largest, both volumes included.
qint64 volumeMemory(const VolumeRecord &reference, const VolumeRecord &target, const VolumeSettings &settings = {});

// The spread in each displacement to expect of one cube, from what is left between
// the two cubes and how strongly the reference's gray values change. It knows
// nothing of a wrong scan geometry or of a cube that spans a crack.
// `valid`: only over the voxels it keeps.
double volumeNoise(const Volume &reference, int x, int y, int z, int radius, double zncc,
                   const opencorr::ValidVoxelMask3D *valid = nullptr);

// The run in a few sentences.
QString volumeReport(const VolumeResult &result);

enum class VolumeChannel { Movement, U, V, W, Exx, Eyy, Ezz, Exy, Eyz, Ezx, Correlation, Noise, Error, StrainError, Recovered, Steps, StrainFlattened, CrackJump };
struct VolumeChannelInfo
{
    VolumeChannel channel;
    QString name;
    QString unit;
    QString note;       // what it is, and what it is not
    bool diverging = false;
    bool flag = false;
    bool measurement = true;    // what the specimen did, not how well it was measured
};
// The maps this result has; strain only where strain was asked for.
QVector<VolumeChannelInfo> volumeChannels(const VolumeResult &result);
// Not a number where nothing was measured. `movement` is taken from u, v and w when
// the whole specimen's own shift is to be left out of them.
// `shape` is the voxel's, for how far a point went whichever way.
double volumeValue(const VolumePoint &point, VolumeChannel channel, const std::array<double, 3> &movement = {},
                   const std::array<double, 3> &shape = {1, 1, 1});
std::array<double, 3> averageMovement(const VolumeResult &result);
