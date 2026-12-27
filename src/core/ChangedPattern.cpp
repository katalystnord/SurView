#include "core/ChangedPattern.h"

#include "opencorr.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace opencorr;

namespace {

// Of the usual difference around it, and of the pattern's contrast. Both must be passed: the
// first alone would find faults in a picture without noise, the second alone in a noisy one.
constexpr double kTimesUsual = 4.0;
constexpr double kShareOfContrast = 0.2;

} // namespace

ChangedPixels changedPixels(const Eigen::MatrixXf &reference, BicubicBspline &target, const std::vector<POI2D> &points, int radius,
                            int shapeOrder, const ValidPixelMask2D *valid, int threads)
{
    const int width = int(reference.cols()), height = int(reference.rows()), n = 2 * radius + 1;
    // Every pixel is judged by the nearest point that was measured, whose movement holds there best.
    Eigen::ArrayXXi owner = Eigen::ArrayXXi::Constant(height, width, -1), distance = Eigen::ArrayXXi::Constant(height, width, 1 << 30);
    for (size_t i = 0; i < points.size(); i++) {
        const POI2D &poi = points[i];
        if (!(poi.result.zncc > 0.f))
            continue;
        const int cx = int(poi.x), cy = int(poi.y);
        for (int y = std::max(1, cy - radius); y <= std::min(height - 2, cy + radius); y++)
            for (int x = std::max(1, cx - radius); x <= std::min(width - 2, cx + radius); x++) {
                const int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (d < distance(y, x)) {
                    distance(y, x) = d;
                    owner(y, x) = int(i);
                }
            }
    }
    ChangedPixels found;
    found.at.setZero(height, width);
    found.judged = int((owner >= 0).count());
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
    for (int i = 0; i < int(points.size()); i++) {
        const POI2D &poi = points[size_t(i)];
        if (!(poi.result.zncc > 0.f))
            continue;
        const int cx = int(poi.x), cy = int(poi.y);
        const DeformationVector2D &d = poi.deformation;
        Eigen::ArrayXXd was = Eigen::ArrayXXd::Zero(n, n), is = was, counts = was;
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                const int x = cx - radius + a, y = cy - radius + b;
                if (x < 1 || y < 1 || x > width - 2 || y > height - 2)
                    continue;
                const float dx = float(x) - poi.x, dy = float(y) - poi.y;
                float u = d.u + d.ux * dx + d.uy * dy, v = d.v + d.vx * dx + d.vy * dy;
                if (shapeOrder == 2) {
                    u += 0.5f * d.uxx * dx * dx + d.uxy * dx * dy + 0.5f * d.uyy * dy * dy;
                    v += 0.5f * d.vxx * dx * dx + d.vxy * dx * dy + 0.5f * d.vyy * dy * dy;
                }
                Point2D there(float(x) + u, float(y) + v);
                const float value = target.compute(there);
                if (value == BicubicBspline::OUT_OF_BOUNDS)
                    continue;
                was(b, a) = double(reference(y, x));
                is(b, a) = double(value);
                counts(b, a) = 1;
            }
        // brightness and contrast by the pixels that count so far
        Eigen::ArrayXXd fair = counts;
        if (valid)
            for (int b = 0; b < n; b++)
                for (int a = 0; a < n; a++)
                    if (!valid->isValid(cx - radius + a, cy - radius + b))
                        fair(b, a) = 0;
        const double many = fair.sum();
        if (many < 25)
            continue;
        const double wasMean = (was * fair).sum() / many, isMean = (is * fair).sum() / many;
        const double wasSize = std::sqrt(((was - wasMean).square() * fair).sum() / many),
                     isSize = std::sqrt(((is - isMean).square() * fair).sum() / many);
        if (!(wasSize > 0) || !(isSize > 0))
            continue;
        const Eigen::ArrayXXd left = ((is - isMean) * (wasSize / isSize) - (was - wasMean)) * counts;
        Eigen::ArrayXXd smooth = Eigen::ArrayXXd::Zero(n, n);
        std::vector<double> sizes;
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                if (counts(b, a) == 0)
                    continue;
                const int b0 = std::max(0, b - 1), a0 = std::max(0, a - 1), h = std::min(n, b + 2) - b0, w = std::min(n, a + 2) - a0;
                smooth(b, a) = std::abs(left.block(b0, a0, h, w).sum() / counts.block(b0, a0, h, w).sum());
                sizes.push_back(smooth(b, a));
            }
        std::nth_element(sizes.begin(), sizes.begin() + sizes.size() / 2, sizes.end());
        const double limit = std::max(kTimesUsual * 1.4826 * sizes[sizes.size() / 2], kShareOfContrast * wasSize);
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                const int x = cx - radius + a, y = cy - radius + b;
                // each pixel has one owner, so no two threads write the same
                if (counts(b, a) != 0 && smooth(b, a) > limit && owner(y, x) == i)
                    found.at(y, x) = 1;
            }
    }
    found.changed = int(found.at.cast<int>().sum());
    return found;
}
