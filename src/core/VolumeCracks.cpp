#include "core/VolumeCracks.h"

#include "opencorr.h"

#include <Eigen/Dense>

#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

using namespace opencorr;

namespace {

// Two planes must part by so many of their own errors, and by so much, to be looked at.
constexpr double kErrors = 5.0, kLeastJump = 0.1, kLeastError = 0.003;
// How much more a wide step leaves over than a narrow one, of what the narrow one leaves. Of steep strain two places in
// 250 came above it, far apart; a crack open by a quarter of a voxel gave 0.05 at the middle place, one of half a voxel 0.13.
constexpr double kClearlyLess = 0.04;
constexpr int kNarrow[] = {0, 2}, kWide[] = {8, 12, 18, 26};
constexpr int kFarthest = 8;        // voxels from the middle of the window that a step is looked for
constexpr int kWithin = 6;          // and that it may lie: one at the very edge belongs elsewhere
// ⚑ With the narrow step the scans must match nearly as they do clear of the line. In strain that rises very steeply
// neither kind of step fits, and which fits less badly says nothing: strain of 0.2 made cracks out of none.
constexpr double kNearlyAsClear = 1.6;
constexpr double kFarOff = 3.0;     // times what is usual: air in the gap, which no step accounts for
constexpr int kLeastTogether = 4;   // points
// Around a voxel the solver reads two more to each side, and where the surface lies is known to less than one.
constexpr float kClearOfIt = 2.f;

using Vector = Eigen::Vector3d;
using Movement = Eigen::Matrix<double, 4, 3>;       // 1, x, y, z by u, v, w

const std::vector<Vector> &directions()
{
    static const std::vector<Vector> all = [] {
        std::vector<Vector> some;
        for (int z = 0; z <= 1; z++)
            for (int y = -1; y <= 1; y++)
                for (int x = -1; x <= 1; x++)
                    if (z > 0 || y > 0 || (y == 0 && x > 0))
                        some.push_back(Vector(x, y, z).normalized());
        return some;
    }();
    return all;
}

struct Search
{
    const Volume &reference, &target;
    const std::vector<POI3D> &points;
    const std::vector<char> &found;
    const VolumeGrid &grid;
    const MaterialMask &material;
    double gap, reach, along;
    int half;

    Vector at(int i, int j, int k) const
    {
        return {double(grid.first[0] + i * grid.step), double(grid.first[1] + j * grid.step), double(grid.first[2] + k * grid.step)};
    }

    // `bend`: how far apart the two would come at most from strain that changes between them, without any jump.
    struct Sides { Movement plus, minus; double jump = 0, error = 0, bend = 0; };
    std::optional<Sides> sides(const Vector &here, const Vector &normal) const
    {
        const double far = std::hypot(gap + reach, along);
        std::array<int, 3> from, to;
        for (size_t a = 0; a < 3; a++) {
            from[a] = std::max(0, int(std::ceil((here[long(a)] - far - grid.first[a]) / grid.step)));
            to[a] = std::min(grid.count[a] - 1, int(std::floor((here[long(a)] + far - grid.first[a]) / grid.step)));
        }
        std::array<Eigen::Matrix4d, 2> left{Eigen::Matrix4d::Zero(), Eigen::Matrix4d::Zero()};
        std::array<Movement, 2> right{Movement::Zero(), Movement::Zero()};
        std::array<double, 2> squares{};
        std::array<int, 2> many{};
        for (int k = from[2]; k <= to[2]; k++)
            for (int j = from[1]; j <= to[1]; j++)
                for (int i = from[0]; i <= to[0]; i++) {
                    const size_t p = (size_t(k) * size_t(grid.count[1]) + size_t(j)) * size_t(grid.count[0]) + size_t(i);
                    if (!found[p])
                        continue;
                    const Vector d = at(i, j, k) - here;
                    const double n = d.dot(normal);
                    if (std::abs(n) < gap || std::abs(n) > gap + reach || (d - n * normal).squaredNorm() > along * along)
                        continue;
                    const size_t side = n > 0 ? 0 : 1;
                    const Eigen::Vector4d row(1, d[0], d[1], d[2]);
                    const auto &m = points[p].deformation;
                    const Eigen::RowVector3d by(double(m.u), double(m.v), double(m.w));
                    left[side].noalias() += row * row.transpose();
                    right[side].noalias() += row * by;
                    squares[side] += by.squaredNorm();
                    many[side]++;
                }
        std::array<Movement, 2> plane;
        double variance = 0;
        for (size_t s = 0; s < 2; s++) {
            if (many[s] < 8)
                return std::nullopt;
            const Eigen::FullPivLU<Eigen::Matrix4d> lu(left[s]);
            if (!lu.isInvertible())
                return std::nullopt;
            plane[s] = lu.solve(right[s]);
            const double over = std::max(0.0, squares[s] - (plane[s].array() * right[s].array()).sum());
            // Points that overlap err together, hence twice the error.
            variance += 4.0 * over / (3.0 * (many[s] - 4)) * lu.inverse()(0, 0);
        }
        return Sides{plane[0], plane[1], (plane[0].row(0) - plane[1].row(0)).norm(), std::max(std::sqrt(variance), kLeastError),
                     gap * (normal.transpose() * (plane[0] - plane[1]).bottomRows<3>()).norm()};
    }

    // The later scan around a place, between its voxels.
    struct Part
    {
        std::shared_ptr<Image3D> voxels;
        std::array<int, 3> from{}, size{};
        bool value(const Vector &p, double &v) const
        {
            std::array<int, 3> at;
            std::array<std::array<double, 4>, 3> w;
            for (size_t a = 0; a < 3; a++) {
                const double local = p[long(a)] - from[a];
                at[a] = int(std::floor(local)) - 1;
                if (at[a] < 0 || at[a] + 3 >= size[a])
                    return false;
                const double t = local - std::floor(local);
                w[a] = {t * (-0.5 + t * (1 - 0.5 * t)), 1 + t * t * (-2.5 + 1.5 * t), t * (0.5 + t * (2 - 1.5 * t)), t * t * (-0.5 + 0.5 * t)};
            }
            v = 0;
            for (size_t c = 0; c < 4; c++)
                for (size_t b = 0; b < 4; b++) {
                    const float *row = voxels->vol_mat[size_t(at[2]) + c][size_t(at[1]) + b] + at[0];
                    v += w[2][c] * w[1][b] * (w[0][0] * double(row[0]) + w[0][1] * double(row[1]) + w[0][2] * double(row[2]) + w[0][3] * double(row[3]));
                }
            return true;
        }
    };

    // `gain`, `level` and `usual` as they are clear of the line.
    struct Voxels { std::vector<Vector> d; std::vector<double> was; double gain = 1, level = 0, usual = 0; };

    // What is left between the scans with a step of this width, `off` voxels from the middle.
    double left(const Part &part, const Voxels &v, const Sides &of, const Vector &here, const Vector &normal, double off, double width,
                size_t every = 1) const
    {
        double n = 0, sum = 0;
        const double most = kFarOff * kFarOff * v.usual;
        for (size_t k = 0; k < v.was.size(); k += every) {
            const double across = v.d[k].dot(normal);
            const double share = width > 0 ? std::clamp((across - off) / width + 0.5, 0.0, 1.0) : double(across > off);
            const Eigen::RowVector4d row(1, v.d[k][0], v.d[k][1], v.d[k][2]);
            const Eigen::RowVector3d by = share * (row * of.plus) + (1 - share) * (row * of.minus);
            double b;
            if (!part.value(here + v.d[k] + by.transpose(), b))
                continue;
            const double over = v.was[k] - v.gain * b - v.level;
            sum += std::min(over * over, most);
            n++;
        }
        return n < 0.5 * double(v.was.size()) / double(every) || n < 200 ? -1 : sum / n;
    }

    // How the scans match where no step near the middle reaches; false where too little is there.
    bool clearOfIt(const Part &part, Voxels &v, const Sides &of, const Vector &here, const Vector &normal) const
    {
        double n = 0, w = 0, i = 0, ww = 0, ii = 0, wi = 0;
        for (size_t k = 0; k < v.was.size(); k++) {
            const double across = v.d[k].dot(normal);
            if (std::abs(across) < kFarthest)
                continue;
            const Eigen::RowVector3d by = Eigen::RowVector4d(1, v.d[k][0], v.d[k][1], v.d[k][2]) * (across > 0 ? of.plus : of.minus);
            double b;
            if (!part.value(here + v.d[k] + by.transpose(), b))
                continue;
            const double a = v.was[k];
            n++; w += a; i += b; ww += a * a; ii += b * b; wi += a * b;
        }
        if (n < 200)
            return false;
        ww -= w * w / n; ii -= i * i / n; wi -= w * i / n;
        if (!(ii > 0) || !(wi > 0))
            return false;
        v.gain = wi / ii;
        v.level = (w - v.gain * i) / n;
        v.usual = std::max(ww - wi * wi / ii, 1e-9 * ww) / n;
        return v.usual > 0;
    }

    struct Answer { double off = 0; Vector normal; double jump = 0, clearly = 0; Movement ahead, behind; };
    std::optional<Answer> judge(const Vector &here, const Vector &normal, const Sides &of) const
    {
        const VolumeRecord &size = reference.record();
        const std::array<int, 3> most{size.x, size.y, size.z};
        const VolumeRecord &there = target.record();
        const std::array<int, 3> edge{there.x, there.y, there.z};
        Voxels v;
        const Eigen::Vector3i middle = here.array().round().cast<int>();
        const int stride = half > 11 ? 2 : 1;
        for (int c = -half; c <= half; c += stride)
            for (int b = -half; b <= half; b += stride)
                for (int a = -half; a <= half; a += stride) {
                    const std::array<int, 3> p{middle[0] + a, middle[1] + b, middle[2] + c};
                    if (p[0] < 0 || p[1] < 0 || p[2] < 0 || p[0] >= most[0] || p[1] >= most[1] || p[2] >= most[2]
                        || (material.isValid() && !material.at(p[0], p[1], p[2])))
                        continue;
                    v.d.push_back(Vector(p[0], p[1], p[2]) - here);
                    v.was.push_back(double(reference.at(p[0], p[1], p[2])));
                }
        if (v.was.empty())
            return std::nullopt;
        Part part;
        for (size_t a = 0; a < 3; a++) {
            double low = 1e30, high = -1e30;
            for (int corner = 0; corner < 8; corner++) {
                const Vector d(corner & 1 ? half : -half, corner & 2 ? half : -half, corner & 4 ? half : -half);
                const Eigen::RowVector4d row(1, d[0], d[1], d[2]);
                for (const Movement *m : {&of.plus, &of.minus}) {
                    const double p = here[long(a)] + d[long(a)] + (row * *m)[long(a)];
                    low = std::min(low, p), high = std::max(high, p);
                }
            }
            part.from[a] = std::clamp(int(std::floor(low)) - 3, 0, edge[a]);
            part.size[a] = std::clamp(int(std::ceil(high)) + 4, 0, edge[a]) - part.from[a];
            if (part.size[a] < 8)
                return std::nullopt;
        }
        part.voxels = target.floats(part.from, part.size);
        if (!clearOfIt(part, v, of, here, normal))
            return std::nullopt;

        struct Step { double left = -1, off = 0; Vector normal; };
        const auto better = [](Step &best, const Step &one) {
            if (one.left >= 0 && (best.left < 0 || one.left < best.left))
                best = one;
        };
        // Two ways square to the normal, to turn it by.
        const Vector side = normal.unitOrthogonal(), other = normal.cross(side);
        // A quarter of the voxels tells roughly where; all of them are asked from there on.
        const size_t few = v.was.size() > 1600 ? 4 : 1;
        const auto best = [&](const auto &widths, double first) {
            Step rough;
            for (const auto &[a, b] : {std::pair(0.0, 0.0), {0.2, 0.0}, {-0.2, 0.0}, {0.0, 0.2}, {0.0, -0.2}, {0.4, 0.0}, {-0.4, 0.0}, {0.0, 0.4}, {0.0, -0.4}}) {
                const Vector turned = (normal + a * side + b * other).normalized();
                for (int off = -kFarthest; off <= kFarthest; off += 2)
                    better(rough, {left(part, v, of, here, turned, off, first, few), double(off), turned});
            }
            if (rough.left < 0)
                return rough;
            Step fine{left(part, v, of, here, rough.normal, rough.off, first), rough.off, rough.normal};
            for (const auto &[a, b] : {std::pair(0.1, 0.0), {-0.1, 0.0}, {0.0, 0.1}, {0.0, -0.1}, {0.1, 0.1}, {0.1, -0.1}, {-0.1, 0.1}, {-0.1, -0.1}}) {
                const Vector turned = (rough.normal + a * side + b * other).normalized();
                for (int off = -1; off <= 1; off++)
                    better(fine, {left(part, v, of, here, turned, rough.off + off, first), rough.off + off, turned});
            }
            Step b = fine;
            for (int width : widths)
                for (int off = -1; off <= 1; off++)
                    better(b, {left(part, v, of, here, fine.normal, fine.off + off, width), fine.off + off, fine.normal});
            return b;
        };
        const Step narrow = best(kNarrow, 2);
        if (narrow.left <= 0 || std::abs(narrow.off) > kWithin || narrow.left > kNearlyAsClear * v.usual)
            return std::nullopt;
        const Step wide = best(kWide, 12);
        if (wide.left < 0)
            return std::nullopt;
        // Told in voxels along x, as every movement is.
        const auto &shape = size.voxelShape;
        const Vector jump = (of.plus.row(0) - of.minus.row(0)).transpose().cwiseProduct(Vector(shape[0], shape[1], shape[2]));
        return Answer{narrow.off, narrow.normal, jump.norm(), wide.left / narrow.left - 1, of.plus, of.minus};
    }
};

} // namespace

VolumeCracksFound findVolumeCracks(const Volume &reference, const Volume &target, const std::vector<POI3D> &points,
                                   const std::vector<char> &found, const VolumeGrid &grid, int radius, const MaterialMask &material,
                                   int threads, const std::atomic<bool> *stop)
{
    VolumeCracksFound all;
    std::vector<float> &jump = all.jump;
    // ⚑ A cube over the crack answers in between, so the planes begin where none reaches it.
    const Search search{reference, target, points, found, grid, material, double(radius), std::max(1.75 * radius, 2.5 * grid.step),
                        std::max(1.25 * radius, 2.0 * grid.step), std::max(kFarthest + 5, radius + 2)};
    const int many = int(points.size());
    jump.assign(size_t(many), 0.f);
    const auto stopped = [&] { return stop && stop->load(); };
    const auto cell = [&](int p) { return std::array<int, 3>{p % grid.count[0], p / grid.count[0] % grid.count[1], p / grid.count[0] / grid.count[1]}; };
    const auto index = [&](int i, int j, int k) { return (k * grid.count[1] + j) * grid.count[0] + i; };

    // --- where planes on either side disagree ---
    struct Hint { double times = 0; int way = -1; };
    std::vector<Hint> hints(static_cast<size_t>(many));
#pragma omp parallel for num_threads(threads) schedule(dynamic, 32)
    for (int p = 0; p < many; p++) {
        if (stopped())
            continue;
        const auto c = cell(p);
        for (int d = 0; d < int(directions().size()); d++) {
            const auto of = search.sides(search.at(c[0], c[1], c[2]), directions()[size_t(d)]);
            if (of && of->jump > kLeastJump && of->jump > kErrors * of->error && of->jump > of->bend && of->jump / of->error > hints[size_t(p)].times)
                hints[size_t(p)] = {of->jump / of->error, d};
        }
    }
    // The most of those along the way across, so that a surface is one point thick.
    std::vector<int> ask;
    for (int p = 0; p < many; p++) {
        const Hint &own = hints[size_t(p)];
        if (own.way < 0)
            continue;
        const auto c = cell(p);
        const Vector n = directions()[size_t(own.way)] / directions()[size_t(own.way)].cwiseAbs().maxCoeff();
        bool most = true;
        for (int s : {-2, -1, 1, 2}) {
            const int i = c[0] + int(std::lround(s * n[0])), j = c[1] + int(std::lround(s * n[1])), k = c[2] + int(std::lround(s * n[2]));
            if (i < 0 || j < 0 || k < 0 || i >= grid.count[0] || j >= grid.count[1] || k >= grid.count[2])
                continue;
            const double theirs = hints[size_t(index(i, j, k))].times;
            most = most && (theirs < own.times || (theirs == own.times && s > 0));
        }
        if (most)
            ask.push_back(p);
    }

    // --- each of them asked of the scans ---
    std::vector<std::optional<Search::Answer>> answers(ask.size());
#pragma omp parallel for num_threads(threads) schedule(dynamic, 1)
    for (int a = 0; a < int(ask.size()); a++) {
        if (stopped())
            continue;
        const auto c = cell(ask[size_t(a)]);
        const Vector here = search.at(c[0], c[1], c[2]), normal = directions()[size_t(hints[size_t(ask[size_t(a)])].way)];
        if (const auto of = search.sides(here, normal))
            answers[size_t(a)] = search.judge(here, normal, *of);
    }
    std::vector<int> at(size_t(many), -1);
    for (size_t a = 0; a < ask.size(); a++)
        if (answers[a] && answers[a]->clearly > kClearlyLess)
            at[size_t(ask[a])] = int(a);
    // Those beside each other are one surface.
    std::vector<std::pair<VolumeCrack, std::vector<VolumeCrackPlace>>> cracks;
    std::vector<char> seen(size_t(many), 0);
    for (int first : ask) {
        if (at[size_t(first)] < 0 || seen[size_t(first)])
            continue;
        std::vector<int> together{first};
        seen[size_t(first)] = 1;
        for (size_t next = 0; next < together.size(); next++) {
            const auto c = cell(together[next]);
            for (int k = std::max(0, c[2] - 2); k <= std::min(grid.count[2] - 1, c[2] + 2); k++)
                for (int j = std::max(0, c[1] - 2); j <= std::min(grid.count[1] - 1, c[1] + 2); j++)
                    for (int i = std::max(0, c[0] - 2); i <= std::min(grid.count[0] - 1, c[0] + 2); i++) {
                        const int p = index(i, j, k);
                        if (at[size_t(p)] >= 0 && !seen[size_t(p)]) {
                            seen[size_t(p)] = 1;
                            together.push_back(p);
                        }
                    }
        }
        if (int(together.size()) < kLeastTogether)
            continue;
        VolumeCrack crack;
        crack.from = {1e9f, 1e9f, 1e9f};
        crack.to = {-1e9f, -1e9f, -1e9f};
        std::vector<double> jumps;
        std::vector<VolumeCrackPlace> places;
        for (int p : together) {
            const Search::Answer &a = *answers[size_t(at[size_t(p)])];
            const auto c = cell(p);
            const Vector here = search.at(c[0], c[1], c[2]), place = here + a.off * a.normal;
            VolumeCrackPlace one{0, place, a.normal, a.ahead, a.behind};
            for (Movement *m : {&one.ahead, &one.behind})       // from the point to the place
                m->row(0) += (place - here).transpose() * m->bottomRows<3>();
            places.push_back(one);
            for (size_t k = 0; k < 3; k++) {
                crack.from[k] = std::min(crack.from[k], float(place[long(k)]));
                crack.to[k] = std::max(crack.to[k], float(place[long(k)]));
            }
            jumps.push_back(a.jump);
            jump[size_t(p)] = float(a.jump);
        }
        crack.points = int(together.size());
        crack.largestJump = float(*std::max_element(jumps.begin(), jumps.end()));
        cracks.emplace_back(crack, std::move(places));
    }
    std::stable_sort(cracks.begin(), cracks.end(), [](const auto &a, const auto &b) { return a.first.points > b.first.points; });
    for (auto &[crack, places] : cracks) {
        for (VolumeCrackPlace &one : places) {
            one.crack = int(all.cracks.size());
            all.places.push_back(one);
        }
        all.cracks << crack;
    }
    all.looked = !stopped();
    return all;
}

CrackSides::CrackSides(const VolumeCracksFound &found, const VolumeGrid &grid) : m_along(1.5 * grid.step)
{
    m_places.resize(size_t(found.cracks.size()));
    for (const VolumeCrackPlace &one : found.places)
        m_places[size_t(one.crack)].push_back(one);
    for (std::vector<VolumeCrackPlace> &places : m_places) {
        // All normals to one side, from each place on to those beside it.
        std::vector<char> seen(places.size(), 0);
        for (size_t first = 0; first < places.size(); first++) {
            if (seen[first])
                continue;
            seen[first] = 1;
            std::vector<size_t> wave{first};
            for (size_t n = 0; n < wave.size(); n++) {
                const VolumeCrackPlace from = places[wave[n]];
                for (size_t other = 0; other < places.size(); other++) {
                    VolumeCrackPlace &to = places[other];
                    if (seen[other] || (to.at - from.at).cwiseAbs().maxCoeff() > 3 * grid.step)
                        continue;
                    seen[other] = 1;
                    if (to.normal.dot(from.normal) < 0) {
                        to.normal = -to.normal;
                        std::swap(to.ahead, to.behind);
                    }
                    wave.push_back(other);
                }
            }
        }
        // ⚑ Each place was looked for by itself, its normal good to some degrees: a voxel too far to one side a step
        // away. Together they say where the surface lies.
        const std::vector<VolumeCrackPlace> as = places;
        for (VolumeCrackPlace &one : places) {
            std::vector<Vector> near;
            Vector middle = Vector::Zero();
            for (const VolumeCrackPlace &other : as)
                if ((other.at - one.at).norm() < 3 * grid.step) {
                    near.push_back(other.at);
                    middle += other.at;
                }
            if (near.size() < 6)
                continue;
            middle /= double(near.size());
            Eigen::Matrix3d spread = Eigen::Matrix3d::Zero();
            for (const Vector &p : near)
                spread += (p - middle) * (p - middle).transpose();
            const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> ways(spread);
            // along the edge of a surface they may lie in a line, which has no one normal
            if (ways.eigenvalues()[1] < 0.1 * ways.eigenvalues()[2])
                continue;
            Vector normal = ways.eigenvectors().col(0);
            if (normal.dot(one.normal) < 0)
                normal = -normal;
            if (normal.dot(one.normal) < 0.7)
                continue;
            const Vector moved = -normal * normal.dot(one.at - middle);
            one.at += moved;
            one.normal = normal;
            for (Movement *m : {&one.ahead, &one.behind})
                m->row(0) += moved.transpose() * m->bottomRows<3>();
        }
    }
}

std::vector<signed char> CrackSides::of(const Vector &place, double reach) const
{
    std::vector<signed char> side(m_places.size(), 0);
    for (size_t c = 0; c < m_places.size(); c++) {
        double least = std::numeric_limits<double>::infinity();
        for (const VolumeCrackPlace &one : m_places[c]) {
            const Vector d = place - one.at;
            const double across = d.dot(one.normal), square = d.squaredNorm();
            if (square < least && std::abs(across) < reach && square - across * across <= m_along * m_along) {
                least = square;
                side[c] = across > 0 ? 1 : -1;
            }
        }
    }
    return side;
}

bool CrackSides::apart(const std::vector<signed char> &a, const std::vector<signed char> &b)
{
    for (size_t c = 0; c < a.size(); c++)
        if (a[c] * b[c] < 0)
            return true;
    return false;
}

Movement CrackSides::movement(const Vector &place, const std::vector<signed char> &side) const
{
    Movement by = Movement::Zero();
    double least = std::numeric_limits<double>::infinity();
    for (size_t c = 0; c < m_places.size(); c++)
        for (const VolumeCrackPlace &one : m_places[c])
            if (const Vector d = place - one.at; side[c] != 0 && d.squaredNorm() < least) {
                least = d.squaredNorm();
                by = side[c] > 0 ? one.ahead : one.behind;
                by.row(0) += d.transpose() * by.bottomRows<3>();
            }
    return by;
}

void CrackSides::keepOnly(const std::vector<signed char> &side, double reach, std::vector<uint8_t> &inside, std::array<int, 3> size, int threads) const
{
    for (size_t c = 0; c < m_places.size(); c++) {
        if (side[c] == 0)
            continue;
        const std::vector<VolumeCrackPlace> &places = m_places[c];
        const double far = std::hypot(reach, m_along);
        int from = size[2], to = -1;
        for (const VolumeCrackPlace &one : places) {
            from = std::min(from, int(std::floor(one.at[2] - far)));
            to = std::max(to, int(std::ceil(one.at[2] + far)));
        }
        from = std::max(0, from);
        to = std::min(size[2] - 1, to);
#pragma omp parallel for num_threads(threads) schedule(dynamic, 1)
        for (int z = from; z <= to; z++) {
            // how near the nearest of its places is, and how far across the surface a voxel lies, for the part they reach
            int left = size[0], right = -1, top = size[1], bottom = -1;
            std::vector<const VolumeCrackPlace *> here;
            for (const VolumeCrackPlace &one : places) {
                if (std::abs(one.at[2] - z) > far)
                    continue;
                here.push_back(&one);
                left = std::min(left, int(std::floor(one.at[0] - far)));
                right = std::max(right, int(std::ceil(one.at[0] + far)));
                top = std::min(top, int(std::floor(one.at[1] - far)));
                bottom = std::max(bottom, int(std::ceil(one.at[1] + far)));
            }
            left = std::max(0, left), top = std::max(0, top);
            right = std::min(size[0] - 1, right), bottom = std::min(size[1] - 1, bottom);
            if (right < left || bottom < top)
                continue;
            const int wide = right - left + 1;
            std::vector<float> nearest(size_t(wide) * size_t(bottom - top + 1), std::numeric_limits<float>::infinity()), across(nearest.size());
            for (const VolumeCrackPlace *one : here)
                for (int y = std::max(top, int(std::floor(one->at[1] - far))); y <= std::min(bottom, int(std::ceil(one->at[1] + far))); y++)
                    for (int x = std::max(left, int(std::floor(one->at[0] - far))); x <= std::min(right, int(std::ceil(one->at[0] + far))); x++) {
                        const Vector d = Vector(x, y, z) - one->at;
                        const double a = d.dot(one->normal), square = d.squaredNorm();
                        const size_t v = size_t(y - top) * size_t(wide) + size_t(x - left);
                        if (square < double(nearest[v]) && std::abs(a) < reach && square - a * a <= m_along * m_along) {
                            nearest[v] = float(square);
                            across[v] = float(a);
                        }
                    }
            for (int y = top; y <= bottom; y++)
                for (int x = left; x <= right; x++) {
                    const size_t v = size_t(y - top) * size_t(wide) + size_t(x - left);
                    if (std::isfinite(nearest[v]) && float(side[c]) * across[v] < kClearOfIt)
                        inside[(size_t(z) * size_t(size[1]) + size_t(y)) * size_t(size[0]) + size_t(x)] = 0;
                }
        }
    }
}

QString volumeCrackReport(const VolumeResult &result)
{
    const auto place = [](const std::array<float, 3> &p) { return QObject::tr("(%1, %2, %3)").arg(qRound(p[0])).arg(qRound(p[1])).arg(qRound(p[2])); };
    QStringList said;
    for (const VolumeCrack &crack : result.cracks.mid(0, 3))
        said << QObject::tr("The movement jumps by up to %1 voxels across a surface between %2 and %3: a crack, or the boundary between "
                            "two things.").arg(crack.largestJump, 0, 'f', 2).arg(place(crack.from), place(crack.to));
    if (result.cracks.size() > 3)
        said << QObject::tr("So it does across %1 smaller ones.").arg(result.cracks.size() - 3);
    if (!result.cracks.isEmpty())
        said << (!result.settings.ownSide
                     ? QObject::tr("Points whose cube reaches one are off, and strain across it is not the material's.")
                 : result.byOwnSide > 0
                     ? QObject::tr("The %1 points whose cube reaches one were measured by what lies on their own side of it, and no strain was "
                                   "fitted across it.").arg(result.byOwnSide)
                     : QObject::tr("No strain was fitted across it."));
    return said.join(QLatin1Char(' '));
}
