#include "core/MatchError.h"

#include "opencorr.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace opencorr;

namespace {

// Blocks a side: more unknowns hide more of the pulls, and need more blocks.
constexpr int kBlocksFirst = 4;
constexpr int kBlocksSecond = 5;

} // namespace

MatchPulls matchPulls(const Eigen::MatrixXf &reference, QuinticBspline &target, const POI2D &poi, int radius, int shapeOrder,
                      const ValidPixelMask2D *valid)
{
    if (!(poi.result.zncc > 0.f) || radius < 1)
        return {};
    const int cx = int(poi.x), cy = int(poi.y), n = 2 * radius + 1;
    const int width = int(reference.cols()), height = int(reference.rows());
    const bool second = shapeOrder == 2;
    const int terms = second ? 6 : 3, unknowns = 2 * terms, blocks = second ? kBlocksSecond : kBlocksFirst;
    const DeformationVector2D &d = poi.deformation;

    Eigen::MatrixXf counts;     // what the solver correlated over
    if (valid)
        valid->fillWeight(cx, cy, radius, radius, counts);
    struct Pixel { int x, y, block; };
    std::vector<Pixel> pixels;
    std::vector<float> was, is;
    pixels.reserve(size_t(n) * size_t(n));
    was.reserve(pixels.capacity());
    is.reserve(pixels.capacity());
    for (int b = 0; b < n; b++) {
        for (int a = 0; a < n; a++) {
            const int x = cx - radius + a, y = cy - radius + b;
            // a pixel at the very edge of the picture has no slope
            if (x < 1 || y < 1 || x > width - 2 || y > height - 2 || (valid && counts(b, a) == 0.f))
                continue;
            const float dx = float(x) - poi.x, dy = float(y) - poi.y;
            float u = d.u + d.ux * dx + d.uy * dy, v = d.v + d.vx * dx + d.vy * dy;
            if (second) {
                u += 0.5f * d.uxx * dx * dx + d.uxy * dx * dy + 0.5f * d.uyy * dy * dy;
                v += 0.5f * d.vxx * dx * dx + d.vxy * dx * dy + 0.5f * d.vyy * dy * dy;
            }
            Point2D there(float(x) + u, float(y) + v);
            const float value = target.compute(there);
            if (value == QuinticBspline::OUT_OF_BOUNDS)
                continue;
            pixels.push_back({x, y, b * blocks / n * blocks + a * blocks / n});
            was.push_back(reference(y, x));
            is.push_back(value);
        }
    }
    std::vector<char> used(size_t(blocks * blocks), 0);
    for (const Pixel &p : pixels)
        used[size_t(p.block)] = 1;
    const double parts = double(std::count(used.begin(), used.end(), 1));
    // beside a cut some blocks are gone, and too few of them say nothing
    if (parts <= unknowns)
        return {};

    const Eigen::Index count = Eigen::Index(pixels.size());
    // ⚑ Copied, not mapped: a sum over memory that is not Eigen's own is added up in an order that
    // depends on where it lies, and a compiler for newer processors makes the last digit follow.
    Eigen::VectorXf f = Eigen::Map<const Eigen::VectorXf>(was.data(), count), g = Eigen::Map<const Eigen::VectorXf>(is.data(), count);
    f.array() -= f.mean();
    g.array() -= g.mean();
    if (!(f.norm() > 0.f) || !(g.norm() > 0.f))
        return {};
    // ⚑ Divided by the correlation: only that share of the target is the reference's
    // pattern. Subtracted whole, the rest would shrink with it and look like less.
    const Eigen::VectorXf left = g * (f.norm() / g.norm() / poi.result.zncc) - f;

    Eigen::MatrixXd slopes = Eigen::MatrixXd::Zero(unknowns, unknowns), pulls = Eigen::MatrixXd::Zero(unknowns, blocks * blocks);
    Eigen::VectorXd row(unknowns);
    for (Eigen::Index i = 0; i < count; i++) {
        const Pixel &p = pixels[size_t(i)];
        const double gx = 0.5 * double(reference(p.y, p.x + 1) - reference(p.y, p.x - 1)),
                     gy = 0.5 * double(reference(p.y + 1, p.x) - reference(p.y - 1, p.x));
        // from the point itself, so the first of each group is its movement
        const double x = double(float(p.x) - poi.x) / radius, y = double(float(p.y) - poi.y) / radius;
        const double from[6] = {1.0, x, y, x * x, x * y, y * y};
        for (int k = 0; k < terms; k++) {
            row[k] = gx * from[k];
            row[terms + k] = gy * from[k];
        }
        slopes.selfadjointView<Eigen::Lower>().rankUpdate(row);
        pulls.col(p.block) += row * double(left[i]);
    }
    const Eigen::LDLT<Eigen::MatrixXd> solved(slopes);
    if (solved.info() != Eigen::Success || !(solved.vectorD().minCoeff() > 0.0))
        return {};
    const Eigen::MatrixXd off = solved.solve(pulls);
    // The answer was fitted to these same blocks, which hides that many of their pulls.
    MatchPulls each(2, blocks * blocks);
    each << off.row(0), off.row(terms);
    each *= std::sqrt(parts / (parts - unknowns));
    return each.allFinite() ? each : MatchPulls();
}

double matchError(const Eigen::MatrixXf &reference, QuinticBspline &target, const POI2D &poi, int radius, int shapeOrder,
                  const ValidPixelMask2D *valid)
{
    const MatchPulls each = matchPulls(reference, target, poi, radius, shapeOrder, valid);
    return each.cols() > 0 ? each.rowwise().norm().maxCoeff() : -1.0;
}
