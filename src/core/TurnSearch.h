#pragma once

#include "core/Volume.h"

#include <array>
#include <atomic>
#include <optional>

// Where a cube of the reference went, looked for turned every way.
//
// The solver follows a cube only from a start that is nearly right, and a start that
// knows shifts alone is lost beyond some 15 degrees. So one cube is turned every way up
// to `kMostDegrees`, looked for all around by its correlation, and the best few are
// given to the solver, with a smaller cube first since that forgives more.
//
// ⚑ It gives a START and never an answer: what it returns is measured again on the
// volumes themselves, and believed only if the points beside it agree.
struct TurnedStart
{
    std::array<double, 3> shift{};
    // how the movement changes along x, y and z, a row each for u, v and w
    std::array<std::array<double, 3>, 3> slope{};
    double zncc = 0;
};

inline constexpr double kMostDegrees = 35.0;

std::optional<TurnedStart> findTurned(const Volume &reference, const Volume &target, std::array<int, 3> at,
                                      std::array<int, 3> shift, int radius, int threads,
                                      const std::atomic<bool> *stop = nullptr);

// How far a slope turns the material, whatever it stretches; `shape` as in VolumeRecord.
double turnOf(const std::array<std::array<double, 3>, 3> &slope, const std::array<double, 3> &shape);
