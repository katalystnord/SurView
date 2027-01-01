#include "core/VolumeError.h"

#include "opencorr.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace opencorr;

namespace {

constexpr int kBlocks = 3;      // a side
constexpr int kUnknowns = 12;

using Pull = Eigen::Matrix<double, kUnknowns, 1>;
using Slopes = Eigen::Matrix<double, kUnknowns, kUnknowns>;

} // namespace

static double errorInBlocks(const Volume &first, TricubicBspline &second, const POI3D &poi, int radius,
                            const ValidVoxelMask3D *valid, std::array<int, 3> from, int aSide, bool &tooFew)
{
    const VolumeRecord &size = first.record();
    const int at[3] = {int(poi.x), int(poi.y), int(poi.z)}, side[3] = {size.x, size.y, size.z};
    for (int d = 0; d < 3; d++)
        if (at[d] - radius < 1 || at[d] + radius > side[d] - 2)
            return -1.0;
    if (!(poi.result.zncc > 0.f))
        return -1.0;

    const int n = 2 * radius + 1;
    const Eigen::Index count = Eigen::Index(n) * n * n;
    Eigen::VectorXf was(count), is(count), here = Eigen::VectorXf::Ones(count);
    Eigen::Index i = 0;
    const DeformationVector3D &m = poi.deformation;
    for (int c = 0; c < n; c++) {
        for (int b = 0; b < n; b++) {
            for (int a = 0; a < n; a++, i++) {
                const int x = at[0] - radius + a, y = at[1] - radius + b, z = at[2] - radius + c;
                // a point followed here stands between voxels, and its slopes count from there
                const float dx = float(x) - poi.x, dy = float(y) - poi.y, dz = float(z) - poi.z;
                Point3D there(float(x - from[0]) + m.u + m.ux * dx + m.uy * dy + m.uz * dz,
                              float(y - from[1]) + m.v + m.vx * dx + m.vy * dy + m.vz * dz,
                              float(z - from[2]) + m.w + m.wx * dx + m.wy * dy + m.wz * dz);
                if (valid && !valid->isValid(x, y, z)) {
                    was[i] = is[i] = here[i] = 0.f;
                    continue;
                }
                was[i] = first.at(x, y, z);
                is[i] = second.compute(there);
                if (is[i] == TricubicBspline::OUT_OF_BOUNDS)
                    return -1.0;
            }
        }
    }
    const float counted = here.sum();
    if (!(counted > 0.f))
        return -1.0;
    was -= here * (was.sum() / counted);
    is -= here * (is.sum() / counted);
    const float wasSpread = was.norm(), isSpread = is.norm();
    if (!(wasSpread > 0.f) || !(isSpread > 0.f))
        return -1.0;
    // ⚑ Divided by the correlation: only that share of the second cube is the first one's
    // structure. Subtracted whole, the rest would shrink with it and look like less.
    const Eigen::VectorXf left = is * (wasSpread / isSpread / poi.result.zncc) - was;

    Slopes slopes = Slopes::Zero();
    std::vector<Pull, Eigen::aligned_allocator<Pull>> pulls(size_t(aSide * aSide * aSide), Pull::Zero());
    std::vector<float> held(pulls.size(), 0.f);
    Eigen::Matrix<float, kUnknowns, Eigen::Dynamic> row(kUnknowns, n);
    i = 0;
    for (int c = 0; c < n; c++) {
        for (int b = 0; b < n; b++, i += n) {
            const int y = at[1] - radius + b, z = at[2] - radius + c;
            for (int a = 0; a < n; a++) {
                const int x = at[0] - radius + a;
                const float g[3] = {0.5f * (first.at(x + 1, y, z) - first.at(x - 1, y, z)),
                                    0.5f * (first.at(x, y + 1, z) - first.at(x, y - 1, z)),
                                    0.5f * (first.at(x, y, z + 1) - first.at(x, y, z - 1))};
                // from the point itself, so the first of each four is its movement
                const float from[4] = {1.f, (float(x) - poi.x) / float(radius), (float(y) - poi.y) / float(radius),
                                       (float(z) - poi.z) / float(radius)};
                for (int d = 0; d < 3; d++)
                    for (int k = 0; k < 4; k++)
                        row(4 * d + k, a) = here[i + a] * g[d] * from[k];
            }
            slopes.noalias() += (row * row.transpose()).cast<double>();
            const int block = (c * aSide / n * aSide + b * aSide / n) * aSide;
            for (int a = 0; a < n; a++) {
                const size_t which = size_t(block + a * aSide / n);
                pulls[which] += (row.col(a) * left[i + a]).cast<double>();
                held[which] += here[i + a];
            }
        }
    }
    const Eigen::LDLT<Slopes> solved(slopes);
    if (solved.info() != Eigen::Success || !solved.isPositive() || !(solved.vectorD().minCoeff() > 0.0))
        return -1.0;
    double squares[3] = {};
    for (const Pull &pull : pulls) {
        const Pull off = solved.solve(pull);
        for (int d = 0; d < 3; d++)
            squares[d] += off[4 * d] * off[4 * d];
    }
    // The answer was fitted to these same blocks, which hides that many of their pulls.
    const double blocks = double(std::count_if(held.begin(), held.end(), [](float h) { return h > 0.f; }));
    tooFew = blocks < kUnknowns + 2;
    if (tooFew)
        return -1.0;
    const double most = std::max({squares[0], squares[1], squares[2]}) * blocks / (blocks - kUnknowns);
    return std::isfinite(most) ? std::sqrt(most) : -1.0;
}

double volumeError(const Volume &first, TricubicBspline &second, const POI3D &poi, int radius,
                   const ValidVoxelMask3D *valid, std::array<int, 3> from)
{
    bool tooFew = false;
    const double error = errorInBlocks(first, second, poi, radius, valid, from, kBlocks, tooFew);
    // Half a cube, beside a crack or the edge of the specimen, has too few of those to tell anything by.
    return tooFew ? errorInBlocks(first, second, poi, radius, valid, from, kBlocks + 1, tooFew) : error;
}
