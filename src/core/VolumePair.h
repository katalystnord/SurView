#pragma once

#include "core/VolumeCorrelation.h"
#include "core/VolumeCracks.h"

#include "opencorr.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// One volume against another, for the points of a grid: what a run of two scans does
// once, and a run of a series (VolumeSeries.h) once or more for each scan. Shares the
// engine's points between those two files; nothing else should need it.

struct VolumePair
{
    // Where each point of the grid stands in the first of the two volumes, between
    // voxels where it was itself followed there, and whether that is known at all.
    std::vector<opencorr::POI3D> places;
    std::vector<char> there;
    // How far each is thought to have moved, tried where nothing better was found.
    // Empty, or one for each point.
    std::vector<std::optional<opencorr::DeformationVector3D>> starts;
    bool turns = true;      // whether to look for it turned, where most is lost
    // What of the first volume is the specimen; everything where it is not valid.
    MaterialMask material;
    // Whether to look for places where the material changed, and measure without them
    // (ChangedMaterial.h). Only for points that stand on the grid.
    bool changed = false;
    // Whether to look for cracks, and measure each side of one by itself (VolumeCracks.h). Likewise.
    bool cracks = false;
};

struct VolumePairResult
{
    std::vector<opencorr::POI3D> pois;      // zncc negative where there is no answer
    std::vector<char> recovered;
    std::vector<char> contradicted;
    std::vector<float> errors;              // volumeError(); -1 where there is none
    std::array<int, 3> shift{};
    bool turned = false;
    // Where the material changed: what was left to measure by (null: everything), of all
    // that was looked at the share left out, and of each point's cube.
    std::shared_ptr<const opencorr::ValidVoxelMask3D> kept;
    double changedShare = 0;
    std::vector<float> without;
    int tooMuch = 0;        // points that kept the answer they had, for too little was left
    // The surfaces found, and which points went by their own side of one; what such a point's noise floor is,
    // told by the voxels it was measured by, and -1 for the others.
    VolumeCracksFound cracks;
    std::vector<char> ownSide;
    std::vector<float> noise;
    bool inBlocks = false;
    QString card, cardTrouble;      // as in VolumeResult
};

// Throws what the engine throws.
VolumePairResult solvePair(const Volume &first, const Volume &second, const VolumePair &pair, const VolumeGrid &grid,
                           const VolumeSettings &settings, const VolumeProgress &progress, const std::atomic<bool> *stop);

bool measured(const opencorr::POI3D &poi, double least);

// How `start` reads at another place, by its slopes.
opencorr::DeformationVector3D carried(const opencorr::DeformationVector3D &start, float x, float y, float z);

// The movement to one volume and then on to another, with the slopes of both.
opencorr::DeformationVector3D onward(const opencorr::DeformationVector3D &first, const opencorr::DeformationVector3D &then);

std::vector<char> againstNeighbors(const std::vector<opencorr::POI3D> &pois, const VolumeGrid &grid, int radius,
                                   double least);

// The grid's own places, each there.
VolumePair onGrid(const VolumeGrid &grid);

// Leaves out the points that are not in the specimen. Why nothing can be measured, if so.
QString keepToMaterial(VolumePair &pair, const MaterialMask &material);

// The specimen in a later scan: each voxel there asks the point found nearest where it came
// from. A voxel with none within a cube's reach is not the specimen, as far as is known.
//
// ⚑ Asked of the first scan's specimen and not found anew, or a specimen that opened a
// crack, or came to touch its holder, would be another one from scan to scan.
MaterialMask carriedMaterial(const VolumeRecord &size, const MaterialMask &material,
                             const std::vector<opencorr::POI3D> &places, const std::vector<opencorr::POI3D> &pois,
                             const std::vector<char> &found, const VolumeSettings &settings);

// What the scanner did, from settings.ground. Throws a QString where the ground does not say.
ScannerDrift measureGround(const Volume &reference, const Volume &target, const VolumeSettings &settings,
                           const VolumeProgress &progress, const std::atomic<bool> *stop);

// What a run states, from what was found for each point of the grid: strain is fitted
// here, on the movements given, at the places they are given for. `steps` and `noise`
// may be empty: then every point was measured directly, and the noise is worked out.
void finishVolume(VolumeResult &result, const Volume &reference, const Volume &target, VolumePairResult &found,
                  const std::vector<int> &steps, const std::vector<float> &noise, const MaterialMask &material,
                  const std::atomic<bool> *stop);
