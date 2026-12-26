#pragma once

// Photographs of speckles drawn from a formula and moved exactly, for the cases about how
// far off an answer may be.

#include <opencv2/core.hpp>

#include <cmath>
#include <random>
#include <vector>

namespace speckle_photos {

constexpr int kWidth = 420, kHeight = 360;

struct Speckle { double x, y, radius, dark, wide = 1; };

inline std::vector<Speckle> pattern(unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> any(0, 1);
    std::vector<Speckle> all;
    for (int i = 0; i < 5600; i++)
        all.push_back({any(random) * (kWidth + 40) - 20, any(random) * (kHeight + 40) - 20, 1.75 + 1.5 * any(random),
                       60 + 60 * any(random)});
    return all;
}

inline std::vector<Speckle> replaced(std::vector<Speckle> all, double share, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> any(0, 1);
    for (Speckle &s : all) {
        if (any(random) < share) {
            s.x = any(random) * kWidth;
            s.y = any(random) * kHeight;
        }
    }
    return all;
}

// No term alike, so nothing can stand in for anything else.
inline cv::Point2d moved(double x, double y)
{
    const double dx = x - kWidth / 2.0, dy = y - kHeight / 2.0;
    return {x + 1.37 + 0.004 * dx - 0.006 * dy, y - 0.62 + 0.003 * dx - 0.003 * dy};
}

// The same with a bend in it, which a second-order subset follows: 0.3 px at its side.
inline cv::Point2d bent(double x, double y)
{
    const double dx = x - kWidth / 2.0, dy = y - kHeight / 2.0;
    return moved(x, y) + cv::Point2d(0.0012 * dx * dx - 0.0007 * dx * dy, 0.0009 * dy * dy);
}

inline cv::Mat drawn(const std::vector<Speckle> &all, bool after, unsigned seed, cv::Point2d (*moved)(double, double) = speckle_photos::moved)
{
    cv::Mat1d picture(kHeight, kWidth, 210.0);
    for (const Speckle &s : all) {
        const cv::Point2d at = after ? moved(s.x, s.y) : cv::Point2d(s.x, s.y);
        // every speckle stretched and turned as the ground under it is
        cv::Matx22d back = cv::Matx22d::eye();
        if (after) {
            const cv::Point2d alongX = moved(s.x + 0.5, s.y) - moved(s.x - 0.5, s.y), alongY = moved(s.x, s.y + 0.5) - moved(s.x, s.y - 0.5);
            back = cv::Matx22d(alongX.x, alongY.x, alongX.y, alongY.y).inv();
        }
        const int reach = int(3.5 * s.radius * s.wide + 2);
        for (int y = std::max(0, int(at.y) - reach); y <= std::min(kHeight - 1, int(at.y) + reach); y++)
            for (int x = std::max(0, int(at.x) - reach); x <= std::min(kWidth - 1, int(at.x) + reach); x++)
            {
                const cv::Vec2d from = back * cv::Vec2d(x - at.x, y - at.y);
                picture(y, x) -= s.dark * std::exp(-(from[0] * from[0] / (s.wide * s.wide) + from[1] * from[1]) / (s.radius * s.radius));
            }
    }
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0, 2);
    for (double &v : picture)
        v += noise(random);
    cv::Mat out;
    picture.convertTo(out, CV_8U);
    return out;
}

} // namespace speckle_photos
