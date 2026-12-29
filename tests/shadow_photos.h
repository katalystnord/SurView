#pragma once

// A made-up long specimen, a cloud of soft blobs, and radiographs of it by formula, wherever its blobs have gone.

#include "core/Shadow.h"

#include <opencv2/core.hpp>

#include <cmath>
#include <functional>
#include <random>
#include <vector>

namespace shadow_photos {

constexpr int kX = 61, kY = 47, kZ = 260;
constexpr double kSource = 700, kPixel = 0.9;
constexpr int kWidth = 131, kHeight = 301;
// of the scan's middle, from the axis
const cv::Vec3d kAside{3.4, -2.6, 4.5};

struct Blob { cv::Vec3d at; double size, much; };
using Moved = std::function<cv::Vec3d(const cv::Vec3d &)>;

inline std::vector<Blob> specimen(unsigned seed)
{
    std::mt19937 dice(seed);
    const auto any = [&](double from, double to) { return from + (to - from) * (dice() / 4294967296.0); };
    std::vector<Blob> blobs;
    for (int i = 0; i < 600; i++)
        blobs.push_back({{any(-19, 19), any(-12, 12), any(-122, 122)}, any(2.2, 3.4), any(20, 60)});
    return blobs;
}

inline Matter scanOf(const std::vector<Blob> &blobs)
{
    Matter m{kX, kY, kZ, std::vector<float>(size_t(kX) * kY * kZ)};
#pragma omp parallel for
    for (int z = 0; z < kZ; z++)
        for (const Blob &b : blobs) {
            const double dz = z - (kZ - 1) / 2.0 - b.at[2];
            if (std::abs(dz) > 5 * b.size)
                continue;
            for (int y = 0; y < kY; y++)
                for (int x = 0; x < kX; x++) {
                    const double dx = x - (kX - 1) / 2.0 - b.at[0], dy = y - (kY - 1) / 2.0 - b.at[1];
                    m.much[(size_t(z) * kY + size_t(y)) * kX + size_t(x)] += float(b.much * std::exp(-(dx * dx + dy * dy + dz * dz) / (2 * b.size * b.size)));
                }
        }
    return m;
}

inline std::vector<float> radiograph(std::vector<Blob> blobs, const Moved &moved, const ViewPlace &place, unsigned noise)
{
    for (Blob &b : blobs)
        b.at = moved(b.at) + kAside;
    std::vector<float> all(size_t(kWidth) * kHeight);
#pragma omp parallel for
    for (int r = 0; r < kHeight; r++)
        for (int c = 0; c < kWidth; c++) {
            const cv::Vec3d pixelAt((c - (kWidth - 1) / 2.0 + place.shiftX) * kPixel, kSource, (r - (kHeight - 1) / 2.0 + place.shiftY) * kPixel);
            const cv::Vec3d ray = pixelAt / cv::norm(pixelAt);
            double sum = 0;
            for (const Blob &b : blobs) {
                const cv::Vec3d here(std::cos(place.angle) * b.at[0] + std::sin(place.angle) * b.at[1],
                                     kSource - std::sin(place.angle) * b.at[0] + std::cos(place.angle) * b.at[1], b.at[2]);
                const double along = here.dot(ray), away = here.dot(here) - along * along;
                if (away < 25 * b.size * b.size)
                    sum += b.much * b.size * std::sqrt(2 * M_PI) * std::exp(-away / (2 * b.size * b.size));
            }
            all[size_t(r) * kWidth + size_t(c)] = float(sum);
        }
    std::mt19937 dice(noise);
    std::normal_distribution<float> some(0, 6);     // the shadow is some 1000 deep
    for (float &v : all)
        v += some(dice);
    return all;
}

inline ScannerView view() { return {kSource, kPixel, kWidth, kHeight}; }

inline ScannerAxis axis()
{
    ScannerAxis a;
    a.x = (kX - 1) / 2.0 - kAside[0];
    a.y = (kY - 1) / 2.0 - kAside[1];
    a.z = (kZ - 1) / 2.0 - kAside[2];
    return a;
}

inline cv::Vec3d still(const cv::Vec3d &p) { return p; }

} // namespace shadow_photos
