#pragma once

#include "core/Volume.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <random>

// The same numbers on every system. ⚑ The standard fixes what std::mt19937 gives and not what its distributions
// make of it: on a Mac the same seed was another material, and cases measured on this one failed there
// (2026-12-27). As GCC's library makes them, so nothing here changed.
struct Dice
{
    std::mt19937 random;
    double kept = 0;
    bool has = false;

    explicit Dice(unsigned seed) : random(seed) {}
    double one()        // 0 to 1
    {
        const double low = random(), high = random();
        return std::min((low + high * 4294967296.0) / 18446744073709551616.0, std::nextafter(1.0, 0.0));
    }
    double between(double a, double b) { return one() * (b - a) + a; }
    double normal()
    {
        if (has) {
            has = false;
            return kept;
        }
        double x, y, square;
        do {
            x = 2 * one() - 1;
            y = 2 * one() - 1;
            square = x * x + y * y;
        } while (square > 1 || square == 0);
        const double by = std::sqrt(-2 * std::log(square) / square);
        kept = x * by;
        has = true;
        return y * by;
    }
};

// Scans of a specimen whose movement is known exactly: gray values from a formula,
// so the moved volume is computed afresh and never resampled.
struct SimulatedMaterial
{
    struct Wave { double x, y, z, phase; };
    std::vector<Wave> waves;

    explicit SimulatedMaterial(unsigned seed = 7, double shortest = 7, double longest = 16)
    {
        Dice dice(seed);
        for (int i = 0; i < 24; i++) {
            const double x = dice.normal(), y = dice.normal(), z = dice.normal();
            const double k = 2 * M_PI / dice.between(shortest, longest) / std::sqrt(x * x + y * y + z * z);
            waves.push_back({x * k, y * k, z * k, dice.between(0, 2 * M_PI)});
        }
    }
    double at(double x, double y, double z) const
    {
        double sum = 0;
        for (const Wave &w : waves)
            sum += std::cos(w.x * x + w.y * y + w.z * z + w.phase);
        return 1000 + 100 * sum;
    }
};

using Place = std::array<double, 3>;

// `from` says where in the unmoved specimen the matter now at a voxel came from.
inline Volume scan(const SimulatedMaterial &material, std::array<int, 3> size,
                   const std::function<Place(Place)> &from = [](Place p) { return p; }, double noise = 0,
                   unsigned seed = 1)
{
    Volume volume = Volume::of(size[0], size[1], size[2], QStringLiteral("simulated"));
#pragma omp parallel for
    for (int z = 0; z < size[2]; z++) {
        Dice dice(seed * 1000 + unsigned(z));
        for (int y = 0; y < size[1]; y++) {
            for (int x = 0; x < size[0]; x++) {
                const Place p = from({double(x), double(y), double(z)});
                volume.set(x, y, z, float(material.at(p[0], p[1], p[2]) + noise * dice.normal()));
            }
        }
    }
    return volume;
}
