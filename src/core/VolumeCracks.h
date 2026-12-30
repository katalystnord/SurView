#pragma once

#include "core/VolumeCorrelation.h"
#include "core/VolumeMaterial.h"

#include <atomic>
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
// `found`: which points have an answer. `jump` is filled for every point of the grid that lies at such a surface, how
// far one side moved from the other in voxels, and 0 elsewhere.
QVector<VolumeCrack> findVolumeCracks(const Volume &reference, const Volume &target, const std::vector<opencorr::POI3D> &points,
                                      const std::vector<char> &found, const VolumeGrid &grid, int radius, const MaterialMask &material,
                                      int threads, const std::atomic<bool> *stop, std::vector<float> &jump);

// Empty where none was found or none was looked for.
QString volumeCrackReport(const VolumeResult &result);
