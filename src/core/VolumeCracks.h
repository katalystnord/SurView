#pragma once

#include "core/VolumeCorrelation.h"
#include "core/VolumeMaterial.h"

#include <Eigen/Core>

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace opencorr {
class POI3D;
}

// Surfaces inside a specimen that the movement jumps across: a crack that opened, or the boundary between two
// things that moved apart. What core/CrackSearch.h does for photographs, and by the same two questions.
//
// ⚑ The points say where to look, by planes fitted on either side that disagree; they alone cannot tell a crack from
// strain that rises steeply. The scans decide: the later one is laid back with the step of several widths, and a crack is
// where a narrow one leaves clearly less over than any wide one.
//
// One place on such a surface, for one point of the grid beside it.
struct VolumeCrackPlace
{
    int crack = 0;                          // which of them
    Eigen::Vector3d at, normal;             // voxels; the normals of one surface all point to its one side
    // How what lies to either side moved: u, v, w as 1, x, y, z from `at`.
    Eigen::Matrix<double, 4, 3> ahead, behind;
};

struct VolumeCracksFound
{
    bool looked = false;
    QVector<VolumeCrack> cracks;
    std::vector<VolumeCrackPlace> places;
    // For every point of the grid how far one side moved from the other, where it lies at a surface; 0 elsewhere. Voxels.
    std::vector<float> jump;
};

// `found`: which points have an answer.
VolumeCracksFound findVolumeCracks(const Volume &reference, const Volume &target, const std::vector<opencorr::POI3D> &points,
                                   const std::vector<char> &found, const VolumeGrid &grid, int radius, const MaterialMask &material,
                                   int threads, const std::atomic<bool> *stop);

// On which side of each surface something lies. ⚑ Only beside the surface and not past its edge: round the end
// of a crack the two sides are one piece, and belong together.
class CrackSides
{
public:
    CrackSides() = default;
    CrackSides(const VolumeCracksFound &found, const VolumeGrid &grid);

    bool isEmpty() const { return m_places.empty(); }
    // For each surface 1, -1, or 0 where it is no nearer than `reach` voxels along its normal.
    std::vector<signed char> of(const Eigen::Vector3d &place, double reach) const;
    // One of them lies ahead of a surface the other lies behind.
    static bool apart(const std::vector<signed char> &a, const std::vector<signed char> &b);
    // How that side moved, at this place, from the surface nearest to it.
    Eigen::Matrix<double, 4, 3> movement(const Eigen::Vector3d &place, const std::vector<signed char> &side) const;

    // Takes out of `inside`, a byte a voxel, x fastest, what lies across a surface from `side`, and what is nearer to it
    // than what the solver reads around a voxel.
    void keepOnly(const std::vector<signed char> &side, double reach, std::vector<uint8_t> &inside, std::array<int, 3> size, int threads) const;

private:
    double m_along = 0;         // how far beside one of its places a surface goes on
    std::vector<std::vector<VolumeCrackPlace>> m_places;      // by surface
};

// Empty where none was found or none was looked for.
QString volumeCrackReport(const VolumeResult &result);
