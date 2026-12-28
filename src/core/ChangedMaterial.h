#pragma once

#include "core/VolumeCorrelation.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace opencorr {
class POI3D;
class TricubicBspline;
class ValidVoxelMask3D;
}

// Where the material inside a specimen is no longer what it was: a pore that grew, a crack
// that opened, a grain that came loose. What core/ChangedPattern.h does for photographs: the
// later scan is laid back over the first by the movement just measured, and what then differs
// far more than is usual there is left out of the cubes.
//
// Measured on simulated scans with pores that grew: 0.133 voxels off with them, 0.003 without,
// as where nothing had changed. On published scans of a foam put back in the scanner the
// answers stay as they were.
class ChangedMaterial
{
public:
    // `measured`: which points have an answer. They stand on the grid. `specimen`: what is
    // looked at, null for everything; `kept`: what they were measured by, if less.
    ChangedMaterial(const Volume &first, const std::vector<opencorr::POI3D> &points, const std::vector<char> &measured,
                    const VolumeGrid &grid, int radius, const opencorr::ValidVoxelMask3D *specimen, const opencorr::ValidVoxelMask3D *kept);

    // The points as each is judged: by its own movement, or by that of one beside it which
    // correlates far better, since a point much of whose cube changed bends to it.
    const std::vector<opencorr::POI3D> &points() const { return m_judged; }
    const std::vector<int> &judgedBy() const { return m_by; }

    // `second` begins at voxel `from`. What is usual around the points `which`, by their own
    // movement, and their marks; then those of the points judged by another, for which that
    // one's usual has to be known.
    void learn(const std::vector<size_t> &which, opencorr::TricubicBspline &second, std::array<int, 3> from, int threads);
    void mark(const std::vector<size_t> &which, opencorr::TricubicBspline &second, std::array<int, 3> from, int threads);

    std::vector<size_t> byAnother() const;

    qint64 judged() const { return m_seen; }
    qint64 changed() const { return m_changed; }
    // What the solver goes by from here on: the specimen without the changed voxels and the one next to each.
    std::shared_ptr<const opencorr::ValidVoxelMask3D> kept() const;

private:
    struct Usual { double wasMean = 0, isMean = 0, gain = 0, limit = 0; };
    struct Laid;
    void lay(const opencorr::POI3D &poi, opencorr::TricubicBspline &second, const std::array<int, 3> &from, Laid &laid) const;
    void markOne(size_t point, const Laid &laid, double limit);
    bool owns(size_t point, int x, int y, int z) const;

    const Volume &m_first;
    const std::vector<opencorr::POI3D> &m_points;
    const std::vector<char> &m_measured;
    const VolumeGrid &m_grid;
    int m_radius;
    const opencorr::ValidVoxelMask3D *m_specimen, *m_kept;
    std::vector<int> m_by;
    std::vector<opencorr::POI3D> m_judged;
    std::vector<Usual> m_usual;
    std::vector<uint8_t> m_marks;
    std::atomic<qint64> m_seen{0}, m_changed{0};
};
