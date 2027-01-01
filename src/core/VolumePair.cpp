#include "core/VolumePair.h"

#include "core/ChangedMaterial.h"
#include "core/Recovery.h"
#include "core/TurnSearch.h"
#include "core/VolumeBlocks.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

#include <opencv2/core.hpp>

using namespace opencorr;

DeformationVector3D carried(const DeformationVector3D &start, float x, float y, float z)
{
    DeformationVector3D d = start;
    d.u += d.ux * x + d.uy * y + d.uz * z;
    d.v += d.vx * x + d.vy * y + d.vz * z;
    d.w += d.wx * x + d.wy * y + d.wz * z;
    return d;
}

// Which points went somewhere else than the points right around them: more than
// half a subset radius from the median of where the up to 26 say it should have
// gone, in any direction.
//
// ⚑ Each neighbor says so with its own slope. Compared with how far they went
// themselves, a right point at the edge of a specimen stretched by a fifth was set
// aside: all its neighbors lie to one side.
//
// ⚑ Whatever their correlation: a wrong place has been seen to correlate at 0.83.
// The median, because one more wrong point must not move it, and because at the
// face of a crack most of the neighbors are on the point's own side.
//
// ⚑ Wrong places come together where the right ones have left the scan, at its rim, and there are few others
// there. So one that is set aside has no say about the next, and where fewer than five are left to ask, those a
// step or two farther off are asked as well.
std::vector<char> againstNeighbors(const std::vector<POI3D> &pois, const VolumeGrid &grid, int radius, double least)
{
    constexpr int kEnough = 5, kFarthest = 3, kRounds = 10;
    std::vector<char> against(pois.size(), 0);
    const auto &n = grid.count;
    const auto index = [&](int i, int j, int k) { return (size_t(k) * size_t(n[1]) + size_t(j)) * size_t(n[0]) + size_t(i); };
    for (int round = 0; round < kRounds; round++) {
        std::vector<char> now(pois.size(), 0);
#pragma omp parallel for
        for (int k = 0; k < n[2]; k++) {
            std::array<std::vector<float>, 3> around;
            for (int j = 0; j < n[1]; j++) {
                for (int i = 0; i < n[0]; i++) {
                    const POI3D &here = pois[index(i, j, k)];
                    if (!measured(here, least))
                        continue;
                    for (int reach = 1; reach <= kFarthest; reach++) {
                        for (auto &one : around)
                            one.clear();
                        for (int c = std::max(0, k - reach); c <= std::min(n[2] - 1, k + reach); c++) {
                            for (int b = std::max(0, j - reach); b <= std::min(n[1] - 1, j + reach); b++) {
                                for (int a = std::max(0, i - reach); a <= std::min(n[0] - 1, i + reach); a++) {
                                    const size_t other = index(a, b, c);
                                    const POI3D &there = pois[other];
                                    if ((a == i && b == j && c == k) || against[other] || !measured(there, least))
                                        continue;
                                    const auto said = carried(there.deformation, here.x - there.x, here.y - there.y, here.z - there.z);
                                    around[0].push_back(said.u);
                                    around[1].push_back(said.v);
                                    around[2].push_back(said.w);
                                }
                            }
                        }
                        if (around[0].size() >= size_t(kEnough))
                            break;
                    }
                    if (around[0].size() < size_t(kEnough))
                        continue;       // too few to say which of them is wrong
                    const float own[3] = {here.deformation.u, here.deformation.v, here.deformation.w};
                    for (size_t d = 0; d < 3; d++) {
                        const auto middle = around[d].begin() + std::ptrdiff_t(around[d].size() / 2);
                        std::nth_element(around[d].begin(), middle, around[d].end());
                        if (std::abs(own[d] - *middle) > 0.5f * float(radius))
                            now[index(i, j, k)] = 1;
                    }
                }
            }
        }
        if (now == against)
            break;
        against = now;
    }
    return against;
}

bool measured(const POI3D &poi, double least)
{
    return std::isfinite(poi.result.zncc) && poi.result.zncc > 0.f && poi.result.zncc >= float(least)
           && std::isfinite(poi.deformation.u) && std::isfinite(poi.deformation.v) && std::isfinite(poi.deformation.w);
}

namespace {

constexpr int kTurnSeeds = 4;

// Each voxel the mean of a cube of `by`.
Volume smaller(const Volume &volume, int by)
{
    const VolumeRecord &r = volume.record();
    Volume small = Volume::of(r.x / by, r.y / by, r.z / by, {});
#pragma omp parallel for
    for (int z = 0; z < r.z / by; z++) {
        for (int y = 0; y < r.y / by; y++) {
            for (int x = 0; x < r.x / by; x++) {
                double sum = 0;
                for (int k = 0; k < by; k++)
                    for (int j = 0; j < by; j++)
                        for (int i = 0; i < by; i++)
                            sum += volume.at(x * by + i, y * by + j, z * by + k);
                small.set(x, y, z, float(sum / (double(by) * by * by)));
            }
        }
    }
    return small;
}

// How far the middle of the box moved, to the nearest voxel of the smaller copies.
// ⚑ Of the specimen alone where it is known: a holder is often the brighter of the two.
std::array<int, 3> wholeShift(const Volume &reference, const Volume &target, const VolumeGrid &grid,
                              const MaterialMask &material, int threads)
{
    const VolumeRecord &r = reference.record();
    const VolumeRecord &t = target.record();
    int by = 1;
    while (std::max({r.x, r.y, r.z}) / by > 128 && std::min({r.x, r.y, r.z, t.x, t.y, t.z}) / (2 * by) >= 16)
        by *= 2;
    Volume a = smaller(reference, by);
    Volume b = smaller(target, by);
    std::array<int, 3> middle, radius;
    const std::array<int, 3> size{std::min(a.record().x, b.record().x), std::min(a.record().y, b.record().y),
                                  std::min(a.record().z, b.record().z)};
    for (int d = 0; d < 3; d++) {
        middle[d] = (grid.first[d] + (grid.count[d] - 1) * grid.step / 2) / by;
        middle[d] = std::clamp(middle[d], 2, std::max(2, size[d] - 4));
        radius[d] = std::min({middle[d], size[d] - 1 - middle[d], 48});
        if (radius[d] < 2)
            return {};
    }
    FFTCC3D search(radius[0], radius[1], radius[2], threads);
    const auto one = a.floats(), other = b.floats();
    search.setImages(*one, *other);
    std::unique_ptr<ValidVoxelMask3D> valid;
    if (material.isValid()) {
        const int nx = r.x / by, ny = r.y / by, nz = r.z / by;
        std::vector<uint8_t> inside(size_t(nx) * size_t(ny) * size_t(nz));
        for (int z = 0; z < nz; z++)
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                    inside[(size_t(z) * size_t(ny) + size_t(y)) * size_t(nx) + size_t(x)] =
                        material.at(x * by + by / 2, y * by + by / 2, z * by + by / 2);
        valid = std::make_unique<ValidVoxelMask3D>(inside, nx, ny, nz, 0);
        search.setValidVoxels(valid.get());
    }
    search.prepare();
    POI3D poi(middle[0], middle[1], middle[2]);
    search.compute(&poi);
    // ⚑ A shift found by chance is worse than none: every cube would start from it.
    if (!(poi.result.zncc > 0.3f))
        return {};
    return {int(poi.deformation.u) * by, int(poi.deformation.v) * by, int(poi.deformation.w) * by};
}

// A point to look for turned: with structure in its cube, in the middle of what is
// lost at first, and then far from those looked for before.
std::optional<size_t> nextSeed(const Volume &reference, const std::vector<POI3D> &pois, const VolumeGrid &grid, int radius,
                               const std::vector<size_t> &tried, const std::function<bool(size_t)> &done)
{
    std::vector<size_t> lost;
    for (size_t i = 0; i < pois.size(); i++)
        if (!done(i))
            lost.push_back(i);
    const size_t every = std::max<size_t>(1, lost.size() / 4000);
    std::vector<std::pair<double, size_t>> structure(lost.size() / every);
    const int skip = std::max(1, radius / 4);
#pragma omp parallel for
    for (size_t n = 0; n < structure.size(); n++) {
        const POI3D &p = pois[lost[n * every]];
        double sum = 0, squares = 0, count = 0;
        for (int z = int(p.z) - radius; z <= int(p.z) + radius; z += skip)
            for (int y = int(p.y) - radius; y <= int(p.y) + radius; y += skip)
                for (int x = int(p.x) - radius; x <= int(p.x) + radius; x += skip) {
                    const double v = reference.at(x, y, z);
                    sum += v;
                    squares += v * v;
                    count++;
                }
        structure[n] = {squares / count - sum / count * sum / count, lost[n * every]};
    }
    if (structure.empty())
        return {};
    std::sort(structure.begin(), structure.end());
    const double enough = 0.25 * structure[structure.size() * 9 / 10].first;
    const auto apart = [&](size_t i, const std::array<double, 3> &q) {
        return std::hypot(pois[i].x - q[0], pois[i].y - q[1], pois[i].z - q[2]);
    };
    std::array<double, 3> middle;
    for (size_t d = 0; d < 3; d++)
        middle[d] = grid.first[d] + 0.5 * (grid.count[d] - 1) * grid.step;
    std::optional<size_t> best;
    double most = -std::numeric_limits<double>::infinity();
    for (const auto &[spread, i] : structure) {
        if (!(spread > 0) || spread < enough)
            continue;
        double score = -apart(i, middle);
        if (!tried.empty()) {
            // far from the others, but not out at the edge, which a turn takes out of sight
            double nearest = std::numeric_limits<double>::infinity();
            for (size_t other : tried)
                nearest = std::min(nearest, apart(i, {pois[other].x, pois[other].y, pois[other].z}));
            if (nearest == 0)
                continue;
            score += 1.5 * nearest;
        }
        if (score > most) {
            most = score;
            best = i;
        }
    }
    return best;
}

// Measures the point from its start, then the points beside it from where it went, and
// so on. False, and nothing changed, where the points right beside it do not agree.
template <typename Solve>
bool spreadFrom(size_t seed, const TurnedStart &start, std::vector<POI3D> &pois, const std::vector<char> &there,
                const VolumeGrid &grid, int radius,
                double reliable, std::vector<char> &recovered, const std::vector<char> &contradicted,
                const Solve &solve)
{
    const auto from = [](const POI3D &at, const POI3D &near) {
        POI3D fresh(at.x, at.y, at.z);
        fresh.clear();
        fresh.deformation = carried(near.deformation, at.x - near.x, at.y - near.y, at.z - near.z);
        return fresh;
    };
    const auto good = [&](const POI3D &poi) { return measured(poi, reliable); };
    // where it was expected: from beside it, a cube does not leap
    const auto expected = [&](const POI3D &poi, const POI3D &guess) {
        return std::max({std::abs(poi.deformation.u - guess.deformation.u), std::abs(poi.deformation.v - guess.deformation.v),
                         std::abs(poi.deformation.w - guess.deformation.w)}) <= 0.5f * float(radius);
    };
    POI3D first(pois[seed].x, pois[seed].y, pois[seed].z);
    first.clear();
    first.deformation.u = float(start.shift[0]);
    first.deformation.v = float(start.shift[1]);
    first.deformation.w = float(start.shift[2]);
    float *rows[3] = {&first.deformation.ux, &first.deformation.vx, &first.deformation.wx};
    for (size_t a = 0; a < 3; a++)
        for (size_t b = 0; b < 3; b++)
            rows[a][b] = float(start.slope[a][b]);
    const POI3D guess = first;
    std::vector<POI3D> piece{first};
    solve(piece);
    if (!good(piece[0]) || !expected(piece[0], guess))
        return false;

    std::vector<char> done(pois.size(), 0);
    for (size_t i = 0; i < pois.size(); i++)
        done[i] = !there[i];
    std::vector<std::pair<size_t, POI3D>> wave{{seed, piece[0]}};
    done[seed] = 1;
    for (int number = 0; !wave.empty(); number++) {
        // each point beside the wave, from the surest of its neighbors there
        std::vector<size_t> which;
        std::vector<POI3D> best;
        std::unordered_map<size_t, size_t> place;
        for (const auto &[i, poi] : wave) {
            const int a = int(i % size_t(grid.count[0])), b = int(i / size_t(grid.count[0]) % size_t(grid.count[1])),
                      c = int(i / (size_t(grid.count[0]) * size_t(grid.count[1])));
            for (int z = std::max(0, c - 1); z <= std::min(grid.count[2] - 1, c + 1); z++) {
                for (int y = std::max(0, b - 1); y <= std::min(grid.count[1] - 1, b + 1); y++) {
                    for (int x = std::max(0, a - 1); x <= std::min(grid.count[0] - 1, a + 1); x++) {
                        const size_t n = (size_t(z) * size_t(grid.count[1]) + size_t(y)) * size_t(grid.count[0]) + size_t(x);
                        if (done[n] || (good(pois[n]) && !contradicted[n] && number > 0))
                            continue;
                        const auto [known, fresh] = place.try_emplace(n, best.size());
                        if (fresh) {
                            which.push_back(n);
                            best.push_back(poi);
                        } else if (poi.result.zncc > best[known->second].result.zncc) {
                            best[known->second] = poi;
                        }
                    }
                }
            }
        }
        std::vector<POI3D> todo, guesses;
        for (size_t n = 0; n < which.size(); n++)
            todo.push_back(from(pois[which[n]], best[n]));
        guesses = todo;
        solve(todo);
        std::vector<std::pair<size_t, POI3D>> next;
        for (size_t n = 0; n < which.size(); n++)
            if (good(todo[n]) && expected(todo[n], guesses[n]))
                next.emplace_back(which[n], todo[n]);
        // ⚑ Out of hundreds of turns and a million places something correlates by
        // chance. Its neighbors do not, from there.
        if (number == 0 && (next.size() < 3 || 3 * next.size() < which.size()))
            return false;
        for (const auto &[n, poi] : number == 0 ? wave : std::vector<std::pair<size_t, POI3D>>{}) {
            pois[n] = poi;
            recovered[n] = 1;
        }
        for (size_t n : which)
            done[n] = 1;
        for (const auto &[n, poi] : next) {
            pois[n] = poi;
            recovered[n] = 1;
        }
        wave = std::move(next);
    }
    return true;
}

} // namespace

VolumePair onGrid(const VolumeGrid &grid)
{
    VolumePair pair;
    pair.places.reserve(size_t(grid.points()));
    for (int k = 0; k < grid.count[2]; k++)
        for (int j = 0; j < grid.count[1]; j++)
            for (int i = 0; i < grid.count[0]; i++)
                pair.places.emplace_back(grid.first[0] + i * grid.step, grid.first[1] + j * grid.step,
                                         grid.first[2] + k * grid.step);
    pair.there.assign(pair.places.size(), 1);
    return pair;
}

QString keepToMaterial(VolumePair &pair, const MaterialMask &material)
{
    if (!material.isValid())
        return material.trouble;
    pair.material = material;
    bool any = false;
    for (size_t i = 0; i < pair.places.size(); i++) {
        const POI3D &p = pair.places[i];
        pair.there[i] = pair.there[i] && material.at(int(p.x), int(p.y), int(p.z));
        any = any || pair.there[i];
    }
    return any ? QString() : QObject::tr("No point of the grid lies in the specimen. Choose a smaller grid step, or look at what "
                                         "counts as the specimen.");
}

MaterialMask carriedMaterial(const VolumeRecord &size, const MaterialMask &material, const std::vector<POI3D> &places,
                             const std::vector<POI3D> &pois, const std::vector<char> &found, const VolumeSettings &settings)
{
    if (!material.isValid())
        return {};
    struct Point { double at[3], place[3], back[9]; };
    const int cell = std::max(4, settings.step);
    const int n[3] = {size.x / cell + 1, size.y / cell + 1, size.z / cell + 1};
    std::vector<std::vector<Point>> cells(size_t(n[0]) * size_t(n[1]) * size_t(n[2]));
    const auto index = [&](int a, int b, int c) { return (size_t(c) * size_t(n[1]) + size_t(b)) * size_t(n[0]) + size_t(a); };
    for (size_t i = 0; i < places.size(); i++) {
        if (!found[i])
            continue;
        const auto &d = pois[i].deformation;
        const cv::Matx33d f(1 + double(d.ux), d.uy, d.uz, d.vx, 1 + double(d.vy), d.vz, d.wx, d.wy, 1 + double(d.wz));
        bool possible = false;
        const cv::Matx33d back = f.inv(cv::DECOMP_LU, &possible);
        Point p{{double(places[i].x) + double(d.u), double(places[i].y) + double(d.v), double(places[i].z) + double(d.w)},
                {places[i].x, places[i].y, places[i].z}, {}};
        std::copy(back.val, back.val + 9, p.back);
        int c[3];
        for (int k = 0; k < 3; k++) {
            c[k] = int(std::floor(p.at[k] / cell));
            possible = possible && c[k] >= 0 && c[k] < n[k];
        }
        if (possible)
            cells[index(c[0], c[1], c[2])].push_back(p);
    }
    const int reach = (settings.subsetRadius + settings.step) / cell + 1;
    std::vector<uint8_t> inside(size_t(size.x) * size_t(size.y) * size_t(size.z), 0);
    constexpr int kBlock = 4;
#pragma omp parallel for schedule(dynamic)
    for (int z0 = 0; z0 < size.z; z0 += kBlock) {
        for (int y0 = 0; y0 < size.y; y0 += kBlock) {
            for (int x0 = 0; x0 < size.x; x0 += kBlock) {
                const double at[3] = {x0 + 1.5, y0 + 1.5, z0 + 1.5};
                const int c[3] = {int(at[0]) / cell, int(at[1]) / cell, int(at[2]) / cell};
                const Point *nearest = nullptr;
                double least = INFINITY;
                // ring by ring; one more after the first found, whose corner may be nearer
                for (int ring = 0, last = reach; ring <= last; ring++) {
                    for (int k = std::max(0, c[2] - ring); k <= std::min(n[2] - 1, c[2] + ring); k++) {
                        for (int j = std::max(0, c[1] - ring); j <= std::min(n[1] - 1, c[1] + ring); j++) {
                            for (int i = std::max(0, c[0] - ring); i <= std::min(n[0] - 1, c[0] + ring); i++) {
                                if (std::max({std::abs(i - c[0]), std::abs(j - c[1]), std::abs(k - c[2])}) != ring)
                                    continue;
                                for (const Point &p : cells[index(i, j, k)]) {
                                    const double q = (p.at[0] - at[0]) * (p.at[0] - at[0]) + (p.at[1] - at[1]) * (p.at[1] - at[1])
                                                     + (p.at[2] - at[2]) * (p.at[2] - at[2]);
                                    if (q < least) {
                                        least = q;
                                        nearest = &p;
                                    }
                                }
                            }
                        }
                    }
                    if (nearest)
                        last = std::min(last, ring + 1);
                }
                if (!nearest)
                    continue;
                for (int z = z0; z < std::min(size.z, z0 + kBlock); z++) {
                    for (int y = y0; y < std::min(size.y, y0 + kBlock); y++) {
                        for (int x = x0; x < std::min(size.x, x0 + kBlock); x++) {
                            const double q[3] = {x - nearest->at[0], y - nearest->at[1], z - nearest->at[2]};
                            const double *b = nearest->back;
                            int was[3];
                            for (int k = 0; k < 3; k++)
                                was[k] = int(std::lround(nearest->place[k] + b[3 * k] * q[0] + b[3 * k + 1] * q[1] + b[3 * k + 2] * q[2]));
                            // what the first scan did not show goes on as its side did
                            inside[(size_t(z) * size_t(size.y) + size_t(y)) * size_t(size.x) + size_t(x)] =
                                material.at(std::clamp(was[0], 0, material.x - 1), std::clamp(was[1], 0, material.y - 1),
                                            std::clamp(was[2], 0, material.z - 1));
                        }
                    }
                }
            }
        }
    }
    return materialMask(std::move(inside), size.x, size.y, size.z);
}

VolumePairResult solvePair(const Volume &first, const Volume &second, const VolumePair &pair, const VolumeGrid &grid,
                           const VolumeSettings &settings, const VolumeProgress &progress, const std::atomic<bool> *stop)
{
    const auto stopped = [&] { return stop && stop->load(); };
    const auto say = [&](qint64 done, qint64 total, const QString &stage) {
        if (progress)
            progress(done, total, stage);
    };
    const int threads = settings.threads > 0 ? settings.threads : omp_get_max_threads();
    const int radius = settings.subsetRadius;
    const std::vector<char> &there = pair.there;

    VolumePairResult found;
    found.pois = pair.places;
    std::vector<POI3D> &pois = found.pois;
    say(0, 0, QObject::tr("finding how far the specimen moved"));
    found.shift = wholeShift(first, second, grid, pair.material, threads);
    const ValidVoxelMask3D *const valid = pair.material.valid.get();

    VolumeSolver solver(first, second, valid, radius, threads, volumeBudget(settings), settings.card);
    if (!stopped()) {
        say(0, 0, QObject::tr("preparing the volumes"));
        solver.prepare();
    }

    // What a stopped run did not reach was not measured, whatever stands in it.
    std::vector<size_t> all;
    for (size_t i = 0; i < pois.size(); i++) {
        pois[i].result.zncc = float(STATUS_INVALID_SUBSET_OR_GUESS);
        if (there[i])
            all.push_back(i);
    }
    std::vector<POI3D> once;
    for (size_t i : all)
        once.push_back(pois[i]);
    for (POI3D &poi : once) {
        poi.clear();
        poi.deformation.u = float(found.shift[0]);
        poi.deformation.v = float(found.shift[1]);
        poi.deformation.w = float(found.shift[2]);
        // for a run that is stopped before it gets there
        poi.result.iteration = 0;
    }
    solver.compute(once, true, QObject::tr("measuring"), progress, stop);
    for (size_t n = 0; n < all.size(); n++)
        if (once[n].result.iteration > 0 || once[n].result.zncc < 0)
            pois[all[n]] = once[n];

    std::vector<char> &recovered = found.recovered, &contradicted = found.contradicted;
    recovered.assign(pois.size(), 0);
    contradicted.assign(pois.size(), 0);
    const RecoveryPolicy policy;
    const RecoveryNeighbourhood near = deriveRecoveryNeighbourhood(grid.step);
    // Whether `again` is the better answer for a point, and then its answer.
    const auto keepBetter = [&](size_t i, const POI3D &again) {
        if (!measured(again, settings.leastCorrelation)
            || (!contradicted[i] && measured(pois[i], settings.leastCorrelation) && again.result.zncc <= pois[i].result.zncc))
            return false;
        pois[i] = again;
        recovered[i] = 1;
        return true;
    };
    const auto reliable = [&](size_t i) {
        return measured(pois[i], settings.leastCorrelation) && pois[i].result.zncc >= float(policy.reliableZncc);
    };
    // From where it was thought to have gone, whatever is not sure yet.
    if (!pair.starts.empty() && !stopped()) {
        contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
        std::vector<size_t> which;
        for (size_t i : all)
            if (pair.starts[i] && (contradicted[i] || !reliable(i)))
                which.push_back(i);
        std::vector<POI3D> again;
        for (size_t i : which) {
            again.emplace_back(pois[i].x, pois[i].y, pois[i].z);
            again.back().clear();
            again.back().deformation = *pair.starts[i];
        }
        solver.compute(again, false, QObject::tr("trying again from where the scan before left them"), progress, stop);
        for (size_t n = 0; n < which.size(); n++)
            keepBetter(which[n], again[n]);
    }
    // ⚑ A point is tried again only when a neighbor has become reliable since:
    // the same neighbors would give the same start and the same failure.
    std::vector<char> news(pois.size(), 1);
    const int reach = int(std::ceil(near.searchRadius / float(grid.step)));
    const auto newsNear = [&](size_t at) {
        const int i = int(at % size_t(grid.count[0]));
        const int j = int(at / size_t(grid.count[0]) % size_t(grid.count[1]));
        const int k = int(at / (size_t(grid.count[0]) * size_t(grid.count[1])));
        for (int c = std::max(0, k - reach); c <= std::min(grid.count[2] - 1, k + reach); c++)
            for (int b = std::max(0, j - reach); b <= std::min(grid.count[1] - 1, j + reach); b++)
                for (int a = std::max(0, i - reach); a <= std::min(grid.count[0] - 1, i + reach); a++)
                    if (news[size_t((qint64(c) * grid.count[1] + b) * grid.count[0] + a)])
                        return true;
        return false;
    };
    std::vector<char> cubeChanged(pois.size(), 0);     // or it is measured by other voxels since
    const auto tryAgain = [&] {
        for (int round = 0; settings.secondPass && round < policy.maxRounds && !stopped(); round++) {
            // Everything short of reliable: a wrong place can correlate at 0.73, and a
            // second try that does no better is thrown away.
            contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
            std::vector<POI3D> sure, again;
            std::vector<size_t> which;
            for (size_t i = 0; i < pois.size(); i++) {
                if (!there[i])
                    continue;
                const bool good = !contradicted[i] && measured(pois[i], settings.leastCorrelation);
                if (good && reliable(i)) {
                    sure.push_back(pois[i]);
                } else if (cubeChanged[i] || newsNear(i)) {
                    POI3D fresh(pois[i].x, pois[i].y, pois[i].z);
                    // the solver leaves alone what no neighbor could give a start
                    fresh.result.zncc = float(STATUS_INVALID_SUBSET_OR_GUESS);
                    again.push_back(fresh);
                    which.push_back(i);
                }
            }
            if (again.empty() || sure.size() < size_t(near.minNeighbours))
                break;
            RegionFit3D fit(near.searchRadius, near.minNeighbours, threads);
            fit.setNeighbor(sure);
            fit.prepare();
            fit.compute(again);
            solver.compute(again, false, QObject::tr("trying failed points again, round %1").arg(round + 1), progress, stop);
            int better = 0;
            std::fill(news.begin(), news.end(), 0);
            std::fill(cubeChanged.begin(), cubeChanged.end(), 0);
            for (size_t i = 0; i < again.size(); i++) {
                if (keepBetter(which[i], again[i])) {
                    news[which[i]] = reliable(which[i]);
                    better++;
                }
            }
            if (!better)
                break;
        }
    };
    tryAgain();

    // Most of it lost: perhaps because it is turned, or sheared, further than a start
    // that knows shifts can follow. A few cubes are looked for turned every way, and
    // from one that is found the rest is reached neighbor by neighbor.
    const auto mostLost = [&] {
        qint64 good = 0;
        for (size_t i = 0; i < pois.size(); i++)
            good += reliable(i) && !contradicted[i];
        return 2 * good < qint64(all.size());
    };
    if (settings.secondPass && pair.turns && !stopped()) {
        contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
        std::vector<size_t> tried;
        while (tried.size() < size_t(kTurnSeeds) && mostLost() && !stopped()) {
            const std::optional<size_t> seed = nextSeed(first, pois, grid, radius, tried,
                                                        [&](size_t i) { return !there[i] || (reliable(i) && !contradicted[i]); });
            if (!seed)
                break;
            tried.push_back(*seed);
            say(qint64(tried.size()) - 1, kTurnSeeds, QObject::tr("looking for the specimen turned"));
            const POI3D &at = pois[*seed];
            const auto start = findTurned(first, second, {int(at.x), int(at.y), int(at.z)}, found.shift, radius,
                                          threads, stop);
            if (!start)
                continue;
            if (spreadFrom(*seed, *start, pois, there, grid, radius, policy.reliableZncc, recovered, contradicted,
                           [&](std::vector<POI3D> &some) {
                               solver.compute(some, false, QObject::tr("following the turned specimen from neighbor to neighbor"),
                                              progress, stop);
                           })) {
                found.turned = true;
                std::fill(news.begin(), news.end(), 1);
                tryAgain();
                contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
            }
        }
    }

    if (!stopped())
        contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);

    found.without.assign(pois.size(), 0.f);
    std::vector<char> stayed(pois.size(), 0);
    const auto usable = [&](const ValidVoxelMask3D *mask, size_t i) {
        const int n = 2 * radius + 1;
        return mask ? mask->validCount(int(pois[i].x), int(pois[i].y), int(pois[i].z), radius, radius, radius) : n * n * n;
    };
    // The new answers lie better and show more of it, hence the rounds.
    constexpr int kRounds = 3;
    qint64 before = 0;
    for (int round = 0; pair.changed && round < kRounds && !stopped(); round++) {
        say(0, 0, QObject::tr("looking for material that changed"));
        std::vector<char> good(pois.size(), 0);
        std::vector<size_t> which;
        for (size_t i = 0; i < pois.size(); i++) {
            good[i] = there[i] && !contradicted[i] && measured(pois[i], settings.leastCorrelation);
            if (good[i])
                which.push_back(i);
        }
        ChangedMaterial look(first, pois, good, grid, radius, valid, found.kept ? found.kept.get() : valid);
        solver.overSecond(pois, which, stop, [&](const auto &some, TricubicBspline &moved, std::array<int, 3> from) {
            look.learn(some, moved, from, threads);
        });
        solver.overSecond(look.points(), look.byAnother(), stop, [&](const auto &some, TricubicBspline &moved, std::array<int, 3> from) {
            look.mark(some, moved, from, threads);
        });
        // or hardly another voxel
        if (stopped() || 30 * std::abs(look.changed() - before) <= before)
            break;
        before = look.changed();
        found.changedShare = double(look.changed()) / double(look.judged());
        const std::shared_ptr<const ValidVoxelMask3D> last = std::exchange(found.kept, look.kept());
        solver.setValid(found.kept.get());
        // those whose cube is another one than the last time
        std::erase_if(which, [&](size_t i) { return usable(found.kept.get(), i) == usable(last ? last.get() : valid, i); });
        std::vector<POI3D> again;
        for (size_t i : which)
            again.push_back(look.points()[i]);
        solver.compute(again, false, QObject::tr("measuring without what changed"), progress, stop);
        if (stopped())
            break;
        // A lost point is worth another try where its own cube is another one now, or a
        // neighbor has become reliable.
        std::fill(news.begin(), news.end(), 0);
        for (size_t i = 0; i < pois.size(); i++)
            cubeChanged[i] = there[i] && !good[i] && usable(found.kept.get(), i) != usable(last ? last.get() : valid, i);
        for (size_t n = 0; n < which.size(); n++) {
            const bool was = reliable(which[n]);
            // With too little left, or no answer, the point keeps the one it had.
            stayed[which[n]] = !measured(again[n], settings.leastCorrelation);
            if (!stayed[which[n]])
                pois[which[n]] = again[n];
            news[which[n]] = !was && reliable(which[n]);
        }
        // Lost for the change, some are found now, and the next round judges by them.
        tryAgain();
        contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
    }
    if (found.kept && !stopped()) {
        for (size_t i = 0; i < pois.size(); i++) {
            if (!there[i] || contradicted[i] || !measured(pois[i], settings.leastCorrelation))
                continue;
            if (stayed[i])
                found.tooMuch++;
            else
                found.without[i] = 1.f - float(usable(found.kept.get(), i)) / float(std::max(1, usable(valid, i)));
        }
    }

    std::vector<char> wanted(pois.size(), 0);
    for (size_t i = 0; i < pois.size(); i++)
        wanted[i] = there[i] && !stopped() && measured(pois[i], settings.leastCorrelation);
    found.errors = solver.errors(pois, wanted, progress, stop);

    found.ownSide.assign(pois.size(), 0);
    found.noise.assign(pois.size(), -1.f);
    if (pair.cracks && !stopped()) {
        say(0, 0, QObject::tr("looking for cracks"));
        std::vector<char> good(pois.size(), 0);
        for (size_t i = 0; i < pois.size(); i++)
            good[i] = there[i] && !contradicted[i] && measured(pois[i], settings.leastCorrelation);
        found.cracks = findVolumeCracks(first, second, pois, good, grid, radius, pair.material, threads, stop);
        const CrackSides sides(found.cracks, grid);
        // Points on the same side of the same surfaces are measured together.
        std::map<std::vector<signed char>, std::vector<size_t>> groups;
        // ⚑ A cube stands square to the grid, so its corner is what comes nearest to a surface aslant.
        const double corner = std::sqrt(3.0) * (radius + 2);
        for (size_t i = 0; i < pois.size() && !sides.isEmpty(); i++) {
            if (!there[i])
                continue;
            const std::vector<signed char> side = sides.of({double(pois[i].x), double(pois[i].y), double(pois[i].z)}, corner);
            if (std::any_of(side.begin(), side.end(), [](signed char one) { return one != 0; }))
                groups[side].push_back(i);
        }
        const ValidVoxelMask3D *const until = found.kept ? found.kept.get() : valid;
        const VolumeRecord &size = first.record();
        for (auto &[side, which] : groups) {
            if (stopped())
                break;
            std::vector<uint8_t> inside(size_t(size.x) * size_t(size.y) * size_t(size.z), 1);
            if (until) {
#pragma omp parallel for num_threads(threads)
                for (int z = 0; z < size.z; z++)
                    for (int y = 0; y < size.y; y++)
                        for (int x = 0; x < size.x; x++)
                            inside[(size_t(z) * size_t(size.y) + size_t(y)) * size_t(size.x) + size_t(x)] = until->isValid(x, y, z);
            }
            sides.keepOnly(side, 2 * corner, inside, {size.x, size.y, size.z}, threads);
            const ValidVoxelMask3D own(inside, size.x, size.y, size.z, 0);
            inside = {};
            std::erase_if(which, [&](size_t i) { return usable(&own, i) == usable(until, i); });
            std::vector<POI3D> again;
            for (size_t i : which) {
                again.emplace_back(pois[i].x, pois[i].y, pois[i].z);
                again.back().clear();
                // From how its side moved farther off, where no cube reached across.
                const auto by = sides.movement({double(pois[i].x), double(pois[i].y), double(pois[i].z)}, side);
                DeformationVector3D &d = again.back().deformation;
                float *to[3][4] = {{&d.u, &d.ux, &d.uy, &d.uz}, {&d.v, &d.vx, &d.vy, &d.vz}, {&d.w, &d.wx, &d.wy, &d.wz}};
                for (long a = 0; a < 3; a++)
                    for (long b = 0; b < 4; b++)
                        *to[a][b] = float(by(b, a));
            }
            solver.setValid(&own);
            solver.compute(again, false, QObject::tr("measuring each side of a crack by itself"), progress, stop);
            if (stopped())
                break;
            std::vector<char> mine(pois.size(), 0);
            for (size_t n = 0; n < which.size(); n++) {
                const size_t i = which[n];
                // With too little left, or no answer, the point keeps the one it had.
                if (!measured(again[n], settings.leastCorrelation))
                    continue;
                pois[i] = again[n];
                contradicted[i] = 0;
                mine[i] = found.ownSide[i] = 1;
            }
            const std::vector<float> errors = solver.errors(pois, mine, progress, stop);
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
            for (size_t i = 0; i < pois.size(); i++) {
                if (!mine[i])
                    continue;
                found.errors[i] = errors[i];
                found.noise[i] = float(volumeNoise(first, int(pois[i].x), int(pois[i].y), int(pois[i].z), radius, pois[i].result.zncc, &own));
            }
            solver.setValid(until);
        }
    }
    found.inBlocks = solver.inBlocks();
    found.card = solver.card();
    found.cardTrouble = solver.cardTrouble();
    return found;
}
