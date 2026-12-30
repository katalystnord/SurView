#pragma once

#include <functional>
#include <memory>
#include <vector>

namespace opencorr
{
class POI2D;
class Image2D;
class ValidPixelMask2D;
}

// Light, or color, that changed within a subset: a stain, a bleached place, an edge of shade.
//
// Every solver evens out brightness and contrast over the whole of a subset and no finer. What
// changed within one pulls at the answer, and nothing shows it: 0.1 px where a stain some 50 px
// across took half the light. So how the light changed is told around every pixel, by laying the target
// back over the reference, and the reference is given the same.
//
// ⚑ The reference and never the target: its pixels are used where they lie, so nothing is
// resampled, and the target stays as it was recorded.
//
// ⚑ Finer than a speckle or two it takes the movement itself for a change of light, and the
// answer comes near the truth only slowly; hence the rounds, until nothing moves any more.
struct ChangedLight
{
    std::unique_ptr<opencorr::Image2D> reference;   // null where nothing had changed so
    double share = 0;       // of the points, those whose subset it changed within
    int rounds = 0;

    ChangedLight();
    ChangedLight(ChangedLight &&) noexcept;
    ChangedLight &operator=(ChangedLight &&) noexcept;
    ~ChangedLight();
};

// How wide it looks around each pixel, px, as the width of a Gaussian.
inline constexpr double kLightWidth = 3.0;
inline constexpr int kLightRounds = 8;

// `masks`: for each point the pixels it is measured on, null for all. `solve` measures the points
// of the queue it is told again, on the reference it is given and each from where it is put, and returns false to stop.
ChangedLight followLight(const opencorr::Image2D &reference, opencorr::Image2D &target, std::vector<opencorr::POI2D> &queue, int radius,
                         int shapeOrder, const std::function<const opencorr::ValidPixelMask2D *(int)> &masks, int threads,
                         const std::function<bool(opencorr::Image2D &, const std::vector<int> &, std::vector<opencorr::POI2D> &)> &solve);
