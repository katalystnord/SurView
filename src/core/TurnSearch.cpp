#include "core/TurnSearch.h"

#include "opencorr.h"

#include <opencv2/core.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace opencorr;

namespace {

constexpr int kReach = 40;      // voxels a cube is looked for beyond where the whole went
constexpr double kReliable = 0.8;
// ⚑ A larger cube is not looked for whole: it needs its turns closer together, eight
// times as many at twice the size, and a stretch blurs it sooner.
constexpr int kLargestCube = 15;

cv::Matx33d turnBy(const cv::Vec3d &v)
{
    const double t = cv::norm(v);
    if (t < 1e-12)
        return cv::Matx33d::eye();
    const cv::Vec3d a = v / t;
    const cv::Matx33d k(0, -a[2], a[1], a[2], 0, -a[0], -a[1], a[0], 0);
    return cv::Matx33d::eye() + std::sin(t) * k + (1 - std::cos(t)) * (k * k);
}

// Turns of the material, in voxels: they are turns only on the material's own scale.
std::vector<cv::Matx33d> turnsToTry(int radius, const std::array<double, 3> &shape)
{
    // Between two of them the cube's faces move by under two voxels.
    const double apart = 1.8 / radius, most = kMostDegrees * M_PI / 180;
    const int n = int(most / apart);
    const cv::Matx33d scale = cv::Matx33d::diag({shape[0], shape[1], shape[2]});
    std::vector<cv::Matx33d> all;
    for (int k = -n; k <= n; k++)
        for (int j = -n; j <= n; j++)
            for (int i = -n; i <= n; i++)
                if (const cv::Vec3d v(i * apart, j * apart, k * apart); cv::norm(v) <= most)
                    all.push_back(scale.inv() * turnBy(v) * scale);
    return all;
}

float between(const Volume &volume, double x, double y, double z)
{
    const VolumeRecord &r = volume.record();
    x = std::clamp(x, 0.0, r.x - 1.001);
    y = std::clamp(y, 0.0, r.y - 1.001);
    z = std::clamp(z, 0.0, r.z - 1.001);
    const int i = int(x), j = int(y), k = int(z);
    const float a = float(x - i), b = float(y - j), c = float(z - k);
    const auto row = [&](int jj, int kk) { return volume.at(i, jj, kk) * (1 - a) + volume.at(i + 1, jj, kk) * a; };
    return (row(j, k) * (1 - b) + row(j + 1, k) * b) * (1 - c) + (row(j, k + 1) * (1 - b) + row(j + 1, k + 1) * b) * c;
}

struct Candidate
{
    double score = -1;
    cv::Matx33d turn;
    std::array<int, 3> middle{};    // in the window
};

} // namespace

double turnOf(const std::array<std::array<double, 3>, 3> &slope, const std::array<double, 3> &shape)
{
    cv::Matx33d f;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            f(i, j) = (slope[size_t(i)][size_t(j)] + (i == j)) * shape[size_t(i)] / shape[size_t(j)];
    cv::Matx33d u, vt;
    cv::Vec3d w;
    cv::SVD::compute(f, w, u, vt);
    return std::acos(std::clamp((cv::trace(u * vt) - 1) / 2, -1.0, 1.0)) * 180 / M_PI;
}

std::optional<TurnedStart> findTurned(const Volume &reference, const Volume &target, std::array<int, 3> at,
                                      std::array<int, 3> shift, int radius, int threads, const std::atomic<bool> *stop)
{
    radius = std::min(radius, kLargestCube);
    const VolumeRecord &r = reference.record(), &t = target.record();
    const std::array<int, 3> from{r.x, r.y, r.z}, into{t.x, t.y, t.z};
    std::array<int, 3> first, size;
    for (size_t d = 0; d < 3; d++) {
        first[d] = std::clamp(at[d] + shift[d] - radius - kReach, 0, into[d] - 1);
        const int last = std::clamp(at[d] + shift[d] + radius + kReach, 0, into[d] - 1);
        size[d] = last - first[d] + 1;
        if (size[d] < 2 * radius + 1 || at[d] < radius || at[d] + radius >= from[d])
            return {};
    }
    const std::vector<int> dims{size[2], size[1], size[0]};
    const size_t row = size_t(size[0]), layer = row * size_t(size[1]), all = layer * size_t(size[2]);
    const size_t half = size_t(size[2]) * size_t(size[1]) * size_t(size[0] / 2 + 1);

    // The window, its spectrum, and its spread under the cube at every place, from
    // running sums.
    std::vector<float> window(all);
    double mean = 0;
    for (int z = 0; z < size[2]; z++)
        for (int y = 0; y < size[1]; y++)
            for (int x = 0; x < size[0]; x++)
                mean += window[size_t(z) * layer + size_t(y) * row + size_t(x)] = target.at(first[0] + x, first[1] + y, first[2] + z);
    mean /= double(all);
    for (float &v : window)
        v -= float(mean);
    std::vector<std::complex<float>> spectrum(half);
    fourier(dims, window.data(), spectrum.data());

    const size_t sx = size_t(size[0]) + 1, sxy = sx * (size_t(size[1]) + 1);
    std::vector<double> sum(sxy * (size_t(size[2]) + 1)), squares(sum.size());
    for (size_t z = 1; z <= size_t(size[2]); z++) {
        for (size_t y = 1; y <= size_t(size[1]); y++) {
            double one = 0, two = 0;
            for (size_t x = 1; x <= size_t(size[0]); x++) {
                const double v = window[(z - 1) * layer + (y - 1) * row + x - 1];
                one += v;
                two += v * v;
                const size_t i = z * sxy + y * sx + x;
                sum[i] = one + sum[i - sx] + sum[i - sxy] - sum[i - sx - sxy];
                squares[i] = two + squares[i - sx] + squares[i - sxy] - squares[i - sx - sxy];
            }
        }
    }
    const int side = 2 * radius + 1;
    const double count = double(side) * side * side;
    const auto under = [&](const std::vector<double> &s, size_t x, size_t y, size_t z) {
        const size_t n = size_t(side), i = z * sxy + y * sx + x, a = n, b = n * sx, c = n * sxy;
        return s[i + a + b + c] - s[i + b + c] - s[i + a + c] - s[i + a + b] + s[i + a] + s[i + b] + s[i + c] - s[i];
    };
    const std::array<int, 3> places{size[0] - side + 1, size[1] - side + 1, size[2] - side + 1};
    std::vector<float> spread(size_t(places[0]) * size_t(places[1]) * size_t(places[2]));
    float widest = 0;
    for (size_t z = 0, i = 0; z < size_t(places[2]); z++)
        for (size_t y = 0; y < size_t(places[1]); y++)
            for (size_t x = 0; x < size_t(places[0]); x++, i++) {
                const double m = under(sum, x, y, z);
                spread[i] = float(std::sqrt(std::max(0.0, under(squares, x, y, z) - m * m / count)));
                widest = std::max(widest, spread[i]);
            }
    if (!(widest > 0))
        return {};

    const std::vector<cv::Matx33d> turns = turnsToTry(radius, r.voxelShape);
    std::vector<Candidate> found(turns.size());
#pragma omp parallel num_threads(threads)
    {
        std::vector<float> cube(all);
        std::vector<std::complex<float>> its(half);
#pragma omp for schedule(dynamic)
        for (qint64 i = 0; i < qint64(turns.size()); i++) {
            if (stop && stop->load())
                continue;
            std::fill(cube.begin(), cube.end(), 0.f);
            const cv::Matx33d back = turns[size_t(i)].inv();
            double total = 0, square = 0;
            for (int z = 0; z < side; z++) {
                for (int y = 0; y < side; y++) {
                    for (int x = 0; x < side; x++) {
                        const cv::Vec3d p = back * cv::Vec3d(x - radius, y - radius, z - radius);
                        const float v = between(reference, at[0] + p[0], at[1] + p[1], at[2] + p[2]);
                        cube[size_t(z) * layer + size_t(y) * row + size_t(x)] = v;
                        total += v;
                    }
                }
            }
            const float own = float(total / count);
            for (int z = 0; z < side; z++)
                for (int y = 0; y < side; y++)
                    for (int x = 0; x < side; x++) {
                        float &v = cube[size_t(z) * layer + size_t(y) * row + size_t(x)];
                        v -= own;
                        square += double(v) * v;
                    }
            if (!(square > 0))
                continue;
            fourier(dims, cube.data(), its.data());
            for (size_t k = 0; k < half; k++)
                its[k] = spectrum[k] * std::conj(its[k]);
            inverseFourier(dims, its.data(), cube.data());
            const double scale = 1.0 / (std::sqrt(square) * double(all));
            Candidate &best = found[size_t(i)];
            best.turn = turns[size_t(i)];
            for (int z = 0, k = 0; z < places[2]; z++)
                for (int y = 0; y < places[1]; y++)
                    for (int x = 0; x < places[0]; x++, k++) {
                        // next to nothing under the cube: anything correlates with that
                        if (spread[size_t(k)] < 0.02f * widest)
                            continue;
                        const double score = cube[size_t(z) * layer + size_t(y) * row + size_t(x)] * scale / spread[size_t(k)];
                        if (score > best.score) {
                            best.score = score;
                            best.middle = {x + radius, y + radius, z + radius};
                        }
                    }
        }
    }
    if (stop && stop->load())
        return {};
    const size_t few = std::min<size_t>(16, found.size());
    std::partial_sort(found.begin(), found.begin() + long(few), found.end(),
                      [](const Candidate &a, const Candidate &b) { return a.score > b.score; });

    // The solver, on cut-outs just large enough: the cube, and the window.
    const int margin = radius + 4;
    std::array<int, 3> cut, wide;
    for (size_t d = 0; d < 3; d++) {
        cut[d] = std::max(0, at[d] - margin);
        wide[d] = std::min(from[d] - 1, at[d] + margin) - cut[d] + 1;
        wide[d] = std::max(wide[d], size[d]);       // the solver wants no larger a shift than the reference is wide
        cut[d] = std::max(0, std::min(cut[d], from[d] - wide[d]));
        wide[d] = std::min(wide[d], from[d] - cut[d]);
    }
    Volume here = Volume::of(wide[0], wide[1], wide[2], {}), there = Volume::of(size[0], size[1], size[2], {});
    for (int z = 0; z < wide[2]; z++)
        for (int y = 0; y < wide[1]; y++)
            for (int x = 0; x < wide[0]; x++)
                here.set(x, y, z, reference.at(cut[0] + x, cut[1] + y, cut[2] + z));
    for (int z = 0; z < size[2]; z++)
        for (int y = 0; y < size[1]; y++)
            for (int x = 0; x < size[0]; x++)
                there.set(x, y, z, target.at(first[0] + x, first[1] + y, first[2] + z));
    std::vector<POI3D> tries;
    for (size_t i = 0; i < few; i++) {
        const Candidate &c = found[i];
        if (c.score <= 0)
            break;
        POI3D poi(float(at[0] - cut[0]), float(at[1] - cut[1]), float(at[2] - cut[2]));
        poi.clear();
        poi.deformation.u = float(c.middle[0]) - poi.x;
        poi.deformation.v = float(c.middle[1]) - poi.y;
        poi.deformation.w = float(c.middle[2]) - poi.z;
        float *rows[3] = {&poi.deformation.ux, &poi.deformation.vx, &poi.deformation.wx};
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                rows[a][b] = float(c.turn(a, b) - (a == b));
        tries.push_back(poi);
    }
    if (tries.empty())
        return {};
    const auto cube = here.floats(), moved = there.floats();
    for (int cubeRadius : {std::max(4, radius / 2), radius}) {
        ICGN3D1 solver(cubeRadius, cubeRadius, cubeRadius, 0.001f, 30, threads);
        solver.setImages(*cube, *moved);
        solver.prepare();
        solver.compute(tries);
    }
    std::optional<TurnedStart> best;
    for (const POI3D &poi : tries) {
        if (!std::isfinite(poi.result.zncc) || poi.result.zncc < kReliable || (best && poi.result.zncc <= best->zncc))
            continue;
        const auto &d = poi.deformation;
        best = TurnedStart{{poi.x + d.u + first[0] - at[0], poi.y + d.v + first[1] - at[1], poi.z + d.w + first[2] - at[2]},
                           {{{d.ux, d.uy, d.uz}, {d.vx, d.vy, d.vz}, {d.wx, d.wy, d.wz}}},
                           poi.result.zncc};
    }
    return best;
}
