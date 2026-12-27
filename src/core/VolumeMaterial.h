#pragma once

#include "core/Volume.h"

#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

namespace opencorr {
class ValidVoxelMask3D;
}

// What in a scan is the specimen. The rest, air, a holder, a platen, is where no point
// is placed, and is left out of every cube that reaches into it: a holder moves its own
// way, and a cube that holds some of it is pulled along.
//
// ⚑ It is found in the FIRST scan only, where the points stand. The other scans need no
// such thing: what a cube is laid over is told by where it went.

struct VolumeMaterial
{
    enum class Rule { Everything, GrayValues, File };
    Rule rule = Rule::Everything;
    // GrayValues: the specimen's, both ends included, and how wide a gap in it still belongs
    // to it, in voxels. ⚑ The pores of a foam are part of what is followed.
    double least = 0, most = 0;
    int pores = 6;
    // File: a volume of the same size, not 0 where the specimen is. From another program.
    VolumeRecord file;
    // The one value in it that is the specimen's; 0: every value but 0. ⚑ Programs that part a
    // scan often number its parts, and the holder has a number as well.
    int mark = 0;

    bool isChosen() const { return rule != Rule::Everything; }
    // one sentence, for the report and the file
    QString describe() const;
};

// One of the values a marking file holds, 0 left out.
struct VolumeMark
{
    int value = 0;
    qint64 count = 0;
};

struct MaterialMask
{
    int x = 0, y = 0, z = 0;
    std::vector<uint8_t> inside;    // a byte a voxel, x fastest and then y
    qint64 count = 0;
    // what the engine asks, pulled back from the edges like a photograph's cuts
    std::shared_ptr<const opencorr::ValidVoxelMask3D> valid;
    QString trouble;                // why there is none
    // A marking file's, by value. Empty for one with gray values in it: more than kMostMarks
    // of them, or some that are not whole numbers.
    std::vector<VolumeMark> marks;
    // How much of the specimen lies clear of its edges, the only part a cube uses.
    double usable() const;

    bool isValid() const { return !inside.empty(); }
    bool at(int i, int j, int k) const { return inside[(size_t(k) * size_t(y) + size_t(j)) * size_t(x) + size_t(i)] != 0; }
    double share() const { return isValid() ? double(count) / double(inside.size()) : 0.0; }
};

constexpr int kMostMarks = 100;

// Not valid and without trouble where everything counts. Of the pieces of the right gray,
// those under a hundredth of the largest are taken for noise; what a piece encloses is in it.
MaterialMask findMaterial(const Volume &volume, const VolumeMaterial &material);

// From a byte for each voxel: for one carried on to a later scan.
MaterialMask materialMask(std::vector<uint8_t> inside, int x, int y, int z);

// The gray value that parts a volume's values in two best (Otsu), for a start.
double suggestedGrayLimit(const Volume &volume);
