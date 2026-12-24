#pragma once

#include "core/Volume.h"

#include <array>
#include <cmath>
#include <functional>
#include <random>

// Scans of a specimen whose movement is known exactly: gray values from a formula,
// so the moved volume is computed afresh and never resampled.
struct SimulatedMaterial
{
    struct Wave { double x, y, z, phase; };
    std::vector<Wave> waves;

    explicit SimulatedMaterial(unsigned seed = 7, double shortest = 7, double longest = 16)
    {
        std::mt19937 random(seed);
        std::normal_distribution<double> way;
        std::uniform_real_distribution<double> length(shortest, longest), phase(0, 2 * M_PI);
        for (int i = 0; i < 24; i++) {
            double x = way(random), y = way(random), z = way(random);
            const double k = 2 * M_PI / length(random) / std::sqrt(x * x + y * y + z * z);
            waves.push_back({x * k, y * k, z * k, phase(random)});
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
        std::mt19937 random(seed * 1000 + unsigned(z));
        std::normal_distribution<double> spread(0, 1);
        for (int y = 0; y < size[1]; y++) {
            for (int x = 0; x < size[0]; x++) {
                const Place p = from({double(x), double(y), double(z)});
                volume.set(x, y, z, float(material.at(p[0], p[1], p[2]) + noise * spread(random)));
            }
        }
    }
    return volume;
}
