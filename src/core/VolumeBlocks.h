#pragma once

#include "core/VolumeCorrelation.h"

#include "oc_icgn_device.h"
#include "opencorr.h"

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

// The engine's solver for one pair of volumes, whole where there is memory for it and
// otherwise block by block. The engine wants both volumes in floats and a spline of the
// second beside them, 12 bytes for a voxel, and a scan of 2000 voxels a side is 8 billion.
//
// A block is however many of the points asked for fit, with everything around them that
// their cubes can reach in either volume: the points are halved, along the direction in
// which they or where they went lie farthest apart, until each half fits.
//
// ⚑ Rounding is not always small: where material that changed is left out, it decides which voxels on the edge
// of it are, and on the foam 3 points in 100 came out more than 0.01 voxel otherwise, in blocks as on a card.
//
// ⚑ The answer is the same to the solver's own rounding. What a cube sees of the volumes
// is the same voxels, and the spline, which sums over 7 voxels to each side, is given them.
class VolumeSolver
{
public:
    // `memory`: bytes to stay within, volumes and what they are kept in not counted.
    // One cube and its surroundings are always taken, however little it is.
    // `card`: match on the graphics card, and on the processor whatever that cannot do.
    VolumeSolver(const Volume &first, const Volume &second, const opencorr::ValidVoxelMask3D *valid, int radius, int threads,
                 qint64 memory, bool card = false);
    ~VolumeSolver();

    bool inBlocks() const { return m_blocks; }
    QString card() const { return m_cardName; }     // empty if it did nothing
    QString cardTrouble() const { return m_cardTrouble; }
    // Works out what does not depend on the points; compute() would otherwise.
    void prepare();
    // From the movement each point has; `search` first looks around it by correlation.
    void compute(std::vector<opencorr::POI3D> &points, bool search, const QString &stage, const VolumeProgress &progress,
                 const std::atomic<bool> *stop);
    // volumeError() for the points wanted; -1 for the others
    std::vector<float> errors(const std::vector<opencorr::POI3D> &points, const std::vector<char> &wanted,
                              const VolumeProgress &progress, const std::atomic<bool> *stop);

    // The cubes' voxels from here on.
    void setValid(const opencorr::ValidVoxelMask3D *valid);
    // `work` on the points `which`, given the spline of what of the second volume they reach,
    // and the voxel it begins at. Takes the solver's place in memory.
    using SecondWork = std::function<void(const std::vector<size_t> &which, opencorr::TricubicBspline &second, std::array<int, 3> from)>;
    void overSecond(const std::vector<opencorr::POI3D> &points, std::vector<size_t> which, const std::atomic<bool> *stop,
                    const SecondWork &work);

private:
    struct Box
    {
        std::array<int, 3> from{}, size{};
        qint64 voxels() const { return qint64(size[0]) * size[1] * size[2]; }
    };
    struct Block
    {
        std::vector<size_t> which;
        Box first, second;
    };
    // Makes ready to match cubes of `a` in `b`, on the card if it will.
    void hand(opencorr::Image3D &a, opencorr::Image3D &b, const opencorr::ValidVoxelMask3D *valid);
    void match(std::vector<opencorr::POI3D> &points);
    void withoutCard(const QString &why);
    std::vector<Block> split(const std::vector<opencorr::POI3D> &points, std::vector<size_t> which) const;

    const Volume &m_first, &m_second;
    const opencorr::ValidVoxelMask3D *m_valid;
    int m_radius, m_threads;
    qint64 m_memory;
    bool m_blocks;
    std::shared_ptr<opencorr::Image3D> m_whole[2];
    std::unique_ptr<opencorr::TricubicBspline> m_moved;
    std::unique_ptr<opencorr::FFTCC3D> m_search;
    std::unique_ptr<opencorr::ICGN3D1> m_solver;
    std::shared_ptr<opencorr::ComputeDevice> m_card;
    std::unique_ptr<opencorr::ICGN3D1Device> m_onCard;
    QString m_cardName, m_cardTrouble;
    size_t m_piece;         // points between two looks at whether to stop
    // what hand() was given, for the processor to go on with
    opencorr::Image3D *m_a = nullptr, *m_b = nullptr;
    const opencorr::ValidVoxelMask3D *m_ab = nullptr;
};

// What a pair of volumes of these sizes takes whole, and what a run stays within.
qint64 volumeWhole(const VolumeRecord &first, const VolumeRecord &second);
qint64 volumeBudget(const VolumeSettings &settings);
