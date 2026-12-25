#include "core/VolumeCorrelation.h"

#include "core/PoiGrid.h"
#include "core/Recovery.h"

#include "opencorr.h"

#include <QElapsedTimer>
#include <QLocale>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace opencorr;

namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr size_t kPointsAtOnce = 512;
constexpr int kStrainPoints = 10;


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
std::array<int, 3> wholeShift(const Volume &reference, const Volume &target, const VolumeGrid &grid, int threads)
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
    search.setImages(a.image(), b.image());
    search.prepare();
    POI3D poi(middle[0], middle[1], middle[2]);
    search.compute(&poi);
    // ⚑ A shift found by chance is worse than none: every cube would start from it.
    if (!(poi.result.zncc > 0.3f))
        return {};
    return {int(poi.deformation.u) * by, int(poi.deformation.v) * by, int(poi.deformation.w) * by};
}

bool measured(const POI3D &poi, double least);

// Which points went somewhere else than the points right around them: more than
// half a subset radius from the median of the up to 26, in any direction.
//
// ⚑ Whatever their correlation: a wrong place has been seen to correlate at 0.83.
// The median, because one more wrong point must not move it, and because at the
// face of a crack most of the neighbors are on the point's own side.
std::vector<char> againstNeighbors(const std::vector<POI3D> &pois, const VolumeGrid &grid, int radius, double least)
{
    std::vector<char> against(pois.size(), 0);
    const auto &n = grid.count;
    const auto index = [&](int i, int j, int k) { return (size_t(k) * size_t(n[1]) + size_t(j)) * size_t(n[0]) + size_t(i); };
#pragma omp parallel for
    for (int k = 0; k < n[2]; k++) {
        for (int j = 0; j < n[1]; j++) {
            for (int i = 0; i < n[0]; i++) {
                const POI3D &here = pois[index(i, j, k)];
                if (!measured(here, least))
                    continue;
                std::array<std::array<float, 26>, 3> around;
                int count = 0;
                for (int c = std::max(0, k - 1); c <= std::min(n[2] - 1, k + 1); c++) {
                    for (int b = std::max(0, j - 1); b <= std::min(n[1] - 1, j + 1); b++) {
                        for (int a = std::max(0, i - 1); a <= std::min(n[0] - 1, i + 1); a++) {
                            const POI3D &there = pois[index(a, b, c)];
                            if ((a == i && b == j && c == k) || !measured(there, least))
                                continue;
                            around[0][size_t(count)] = there.deformation.u;
                            around[1][size_t(count)] = there.deformation.v;
                            around[2][size_t(count)] = there.deformation.w;
                            count++;
                        }
                    }
                }
                if (count < 5)
                    continue;       // too few to say which of them is wrong
                const float own[3] = {here.deformation.u, here.deformation.v, here.deformation.w};
                for (size_t d = 0; d < 3; d++) {
                    std::nth_element(around[d].begin(), around[d].begin() + count / 2, around[d].begin() + count);
                    if (std::abs(own[d] - around[d][size_t(count / 2)]) > 0.5f * float(radius))
                        against[index(i, j, k)] = 1;
                }
            }
        }
    }
    return against;
}

bool measured(const POI3D &poi, double least)
{
    return std::isfinite(poi.result.zncc) && poi.result.zncc > 0.f && poi.result.zncc >= float(least)
           && std::isfinite(poi.deformation.u) && std::isfinite(poi.deformation.v) && std::isfinite(poi.deformation.w);
}

} // namespace

VolumeGrid volumeGrid(int x, int y, int z, const VolumeSettings &settings)
{
    VolumeGrid grid;
    grid.step = settings.step;
    if (settings.subsetRadius < 2 || settings.step < 1) {
        grid.refusal = QObject::tr("The subset radius must be 2 voxels or more, and the grid step 1 or more.");
        return grid;
    }
    const std::array<int, 3> size{x, y, z};
    const std::array<QString, 3> name{QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
    for (int d = 0; d < 3; d++) {
        int from = settings.subsetRadius + kGridMarginBefore;
        int to = size[d] - 1 - settings.subsetRadius - kGridMarginAfter;
        if (to < from) {
            grid.refusal = QObject::tr("The volume is %1 voxels along %2, and a subset of radius %3 needs %4. "
                                       "Choose a smaller subset.")
                               .arg(size[d]).arg(name[d]).arg(settings.subsetRadius)
                               .arg(2 * settings.subsetRadius + 1 + kGridMarginBefore + kGridMarginAfter);
            return grid;
        }
        if (settings.box.isValid()) {
            from = std::max(from, settings.box.from[d]);
            to = std::min(to, settings.box.to[d]);
        }
        if (to < from) {
            grid.refusal = QObject::tr("The box lies too near the volume's sides along %1: no subset of radius %2 "
                                       "in it fits inside the volume.").arg(name[d]).arg(settings.subsetRadius);
            return grid;
        }
        grid.first[d] = from;
        grid.count[d] = (to - from) / settings.step + 1;
    }
    if (grid.points() > 20'000'000) {
        grid.refusal = QObject::tr("That is %1 points. Choose a larger grid step or a smaller box.")
                           .arg(QLocale().toString(grid.points()));
    }
    return grid;
}

qint64 volumeMemory(const VolumeRecord &reference, const VolumeRecord &target)
{
    const qint64 r = qint64(reference.x) * reference.y * reference.z;
    const qint64 t = qint64(target.x) * target.y * target.z;
    // the volumes, three gradients of one and the spline of the other, as floats
    return 4 * (r + t + 3 * r + t);
}

double volumeNoise(const Volume &reference, int x, int y, int z, int radius, double zncc)
{
    if (!(zncc > 0.0) || zncc > 1.0 + 1e-6)
        return -1.0;
    const VolumeRecord &r = reference.record();
    if (x - radius < 1 || y - radius < 1 || z - radius < 1 || x + radius > r.x - 2 || y + radius > r.y - 2
        || z + radius > r.z - 2)
        return -1.0;
    double sum = 0, squares = 0, gx = 0, gy = 0, gz = 0;
    const auto half = [&](float after, float before) {
        const double d = 0.5 * (double(after) - before);
        return d * d;
    };
    for (int k = z - radius; k <= z + radius; k++) {
        for (int j = y - radius; j <= y + radius; j++) {
            for (int i = x - radius; i <= x + radius; i++) {
                const double v = reference.at(i, j, k);
                sum += v;
                squares += v * v;
                gx += half(reference.at(i + 1, j, k), reference.at(i - 1, j, k));
                gy += half(reference.at(i, j + 1, k), reference.at(i, j - 1, k));
                gz += half(reference.at(i, j, k + 1), reference.at(i, j, k - 1));
            }
        }
    }
    const double count = std::pow(2.0 * radius + 1.0, 3);
    const double variance = std::max(0.0, squares / count - (sum / count) * (sum / count));
    const double weakest = std::min({gx, gy, gz});
    if (!(weakest > 0.0) || !(variance > 0.0))
        return -1.0;
    // 1 - zncc is half the squared difference left between the two cubes, each
    // scaled to the same spread.
    return std::sqrt(2.0 * std::max(0.0, 1.0 - zncc) * variance / weakest);
}

VolumeResult measureVolume(const Volume &reference, const Volume &target, const VolumeSettings &settings,
                           const VolumeProgress &progress, const std::atomic<bool> *stop)
{
    VolumeResult result;
    result.settings = settings;
    result.reference = reference.record();
    result.target = target.record();
    if (!reference.isValid() || !target.isValid()) {
        result.failure = QObject::tr("Two volumes are needed: the reference and one to compare with it.");
        return result;
    }
    const VolumeRecord &size = reference.record();
    result.grid = volumeGrid(size.x, size.y, size.z, settings);
    if (!result.grid.isValid()) {
        result.failure = result.grid.refusal;
        return result;
    }
    const auto stopped = [&] { return stop && stop->load(); };
    const auto say = [&](qint64 done, qint64 total, const QString &stage) {
        if (progress)
            progress(done, total, stage);
    };
    QElapsedTimer clock;
    clock.start();

    const VolumeGrid &grid = result.grid;
    const int threads = settings.threads > 0 ? settings.threads : omp_get_max_threads();
    const int radius = settings.subsetRadius;
    try {
        say(0, 0, QObject::tr("finding how far the specimen moved"));
        result.shift = wholeShift(reference, target, grid, threads);

        std::vector<POI3D> pois;
        pois.reserve(size_t(grid.points()));
        for (int k = 0; k < grid.count[2]; k++)
            for (int j = 0; j < grid.count[1]; j++)
                for (int i = 0; i < grid.count[0]; i++)
                    pois.emplace_back(grid.first[0] + i * grid.step, grid.first[1] + j * grid.step,
                                      grid.first[2] + k * grid.step);

        FFTCC3D search(radius, radius, radius, threads);
        search.setImages(reference.image(), target.image());
        search.prepare();
        ICGN3D1 solver(radius, radius, radius, 0.001f, 20, threads);
        solver.setImages(reference.image(), target.image());
        if (!stopped()) {
            say(0, 0, QObject::tr("preparing the volumes"));
            solver.prepare();
        }

        // `todo` a piece at a time, so there is progress to show and a stop is heard
        const auto inPieces = [&](std::vector<POI3D> &todo, const QString &stage, const auto &compute) {
            for (size_t start = 0; start < todo.size() && !stopped(); start += kPointsAtOnce) {
                say(qint64(start), qint64(todo.size()), stage);
                const size_t end = std::min(todo.size(), start + kPointsAtOnce);
                std::vector<POI3D> piece(todo.begin() + long(start), todo.begin() + long(end));
                compute(piece);
                std::copy(piece.begin(), piece.end(), todo.begin() + long(start));
            }
        };

        // What a stopped run did not reach was not measured, whatever stands in it.
        for (POI3D &poi : pois)
            poi.result.zncc = float(STATUS_INVALID_SUBSET_OR_GUESS);
        inPieces(pois, QObject::tr("measuring"), [&](std::vector<POI3D> &piece) {
            for (POI3D &poi : piece) {
                poi.clear();
                poi.deformation.u = float(result.shift[0]);
                poi.deformation.v = float(result.shift[1]);
                poi.deformation.w = float(result.shift[2]);
            }
            search.compute(piece);
            solver.compute(piece);
        });

        std::vector<char> recovered(pois.size(), 0), contradicted(pois.size(), 0);
        const RecoveryPolicy policy;
        const RecoveryNeighbourhood near = deriveRecoveryNeighbourhood(grid.step);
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
                        if (news[size_t(result.index(a, b, c))])
                            return true;
            return false;
        };
        for (int round = 0; settings.secondPass && round < policy.maxRounds && !stopped(); round++) {
            // Everything short of reliable: a wrong place can correlate at 0.73, and a
            // second try that does no better is thrown away.
            contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
            std::vector<POI3D> reliable, again;
            std::vector<size_t> which;
            for (size_t i = 0; i < pois.size(); i++) {
                const bool good = !contradicted[i] && measured(pois[i], settings.leastCorrelation);
                if (good && pois[i].result.zncc >= float(policy.reliableZncc)) {
                    reliable.push_back(pois[i]);
                } else if (newsNear(i)) {
                    POI3D fresh(pois[i].x, pois[i].y, pois[i].z);
                    // the solver leaves alone what no neighbor could give a start
                    fresh.result.zncc = float(STATUS_INVALID_SUBSET_OR_GUESS);
                    again.push_back(fresh);
                    which.push_back(i);
                }
            }
            if (again.empty() || reliable.size() < size_t(near.minNeighbours))
                break;
            RegionFit3D fit(near.searchRadius, near.minNeighbours, threads);
            fit.setNeighbor(reliable);
            fit.prepare();
            inPieces(again, QObject::tr("trying failed points again, round %1").arg(round + 1),
                     [&](std::vector<POI3D> &piece) {
                         fit.compute(piece);
                         solver.compute(piece);
                     });
            int better = 0;
            std::fill(news.begin(), news.end(), 0);
            for (size_t i = 0; i < again.size(); i++) {
                POI3D &before = pois[which[i]];
                if (!measured(again[i], settings.leastCorrelation)
                    || (!contradicted[which[i]] && measured(before, settings.leastCorrelation) && again[i].result.zncc <= before.result.zncc))
                    continue;
                before = again[i];
                recovered[which[i]] = 1;
                news[which[i]] = before.result.zncc >= float(policy.reliableZncc);
                better++;
            }
            if (!better)
                break;
        }

        if (!stopped())
            contradicted = againstNeighbors(pois, grid, radius, settings.leastCorrelation);
        const auto kept = [&](size_t i) { return !contradicted[i] && measured(pois[i], settings.leastCorrelation); };

        if (settings.strain && !stopped()) {
            say(0, 0, QObject::tr("fitting strain"));
            // ⚑ Only measured points, and not a number until the engine writes one:
            // it leaves the strain alone where it gives up.
            std::vector<POI3D> good;
            std::vector<size_t> which;
            for (size_t i = 0; i < pois.size(); i++) {
                if (!kept(i))
                    continue;
                good.push_back(pois[i]);
                std::fill(std::begin(good.back().strain.e), std::end(good.back().strain.e), kNaN);
                POI3D &it = good.back();
                it.y *= float(size.voxelShape[1]);
                it.z *= float(size.voxelShape[2]);
                it.deformation.v *= float(size.voxelShape[1]);
                it.deformation.w *= float(size.voxelShape[2]);
                which.push_back(i);
            }
            if (good.size() >= size_t(kStrainPoints)) {
                Strain strain(float(settings.strainRadius), kStrainPoints, threads);
                strain.setZnccThreshold(0.f);
                strain.setApproximation(settings.strainMeasure == StrainMeasure::GreenLagrange ? 2 : 1);
                strain.prepare(good);
                strain.compute(good);
                for (size_t i = 0; i < good.size(); i++) {
                    // ⚑ With too few points within the radius the engine takes the
                    // nearest ones however far off. Here that is no strain at all.
                    if (good[i].strain_reach < float(settings.strainRadius) && std::isfinite(good[i].strain.exx)) {
                        pois[which[i]].strain = good[i].strain;
                        pois[which[i]].strain_reach = good[i].strain_reach;
                    }
                }
            }
        }

        result.cancelled = stopped();
        result.points.resize(qsizetype(pois.size()));
#pragma omp parallel for schedule(dynamic, 64)
        for (qint64 i = 0; i < qint64(pois.size()); i++) {
            const POI3D &poi = pois[size_t(i)];
            VolumePoint &point = result.points[i];
            point.x = poi.x;
            point.y = poi.y;
            point.z = poi.z;
            point.zncc = poi.result.zncc;
            point.solved = kept(size_t(i));
            point.contradicted = contradicted[size_t(i)];
            if (!point.solved)
                continue;
            point.u = poi.deformation.u;
            point.v = poi.deformation.v;
            point.w = poi.deformation.w;
            point.recovered = recovered[size_t(i)];
            point.noise = float(volumeNoise(reference, int(poi.x), int(poi.y), int(poi.z), radius, poi.result.zncc));
            point.strainFitted = poi.strain_reach > 0.f;
            if (point.strainFitted) {
                point.strain = {poi.strain.exx, poi.strain.eyy, poi.strain.ezz,
                                poi.strain.exy, poi.strain.eyz, poi.strain.ezx};
            }
        }
    } catch (const std::bad_alloc &) {
        result.failure = QObject::tr("There is not enough memory for volumes of this size.");
        return result;
    } catch (const std::string &reason) {
        result.failure = QString::fromStdString(reason);
        return result;
    }

    for (const VolumePoint &point : std::as_const(result.points)) {
        result.solved += point.solved;
        result.recovered += point.recovered;
        result.contradicted += point.contradicted;
        result.strainFitted += point.strainFitted;
    }
    result.seconds = double(clock.elapsed()) / 1000.0;
    return result;
}

std::array<double, 3> averageMovement(const VolumeResult &result)
{
    std::array<double, 3> sum{};
    int count = 0;
    for (const VolumePoint &point : result.points) {
        if (!point.solved)
            continue;
        sum[0] += point.u;
        sum[1] += point.v;
        sum[2] += point.w;
        count++;
    }
    for (double &s : sum)
        s = count ? s / count : 0.0;
    return sum;
}

QString volumeReport(const VolumeResult &result)
{
    if (!result.failure.isEmpty())
        return result.failure;
    const QLocale locale;
    QStringList said;
    if (result.cancelled)
        said << QObject::tr("Stopped before the end.");
    said << QObject::tr("%1 of %2 points measured, in %3 s.")
                .arg(locale.toString(result.solved), locale.toString(result.grid.points()))
                .arg(result.seconds, 0, 'f', 1);
    if (result.recovered)
        said << QObject::tr("%1 of them on a second try, starting from their neighbors.").arg(locale.toString(result.recovered));
    if (result.contradicted)
        said << QObject::tr("Set aside for being found far from where their neighbors went: %1.")
                    .arg(locale.toString(result.contradicted));
    if (result.solved == 0) {
        said << QObject::tr("No part of the first volume was found again in the second. Check that both show the "
                            "same specimen the same way round, and that a subset holds structure to follow.");
        return said.join(QLatin1Char(' '));
    }
    if (!result.cancelled && result.solved < 0.75 * double(result.grid.points())) {
        said << QObject::tr("Where many are not found, their cubes often hold too little structure, or lie outside the "
                            "specimen: try a larger subset radius, or a box around the specimen.");
    }
    const auto mean = averageMovement(result);
    said << QObject::tr("On average the specimen moved %1, %2 and %3 voxels along x, y and z.")
                .arg(mean[0], 0, 'f', 2).arg(mean[1], 0, 'f', 2).arg(mean[2], 0, 'f', 2);
    QVector<float> noise;
    for (const VolumePoint &point : result.points)
        if (point.solved && point.noise >= 0)
            noise << point.noise;
    if (!noise.isEmpty()) {
        std::nth_element(noise.begin(), noise.begin() + noise.size() / 2, noise.end());
        said << QObject::tr("Half the points have a noise floor under %1 voxels.").arg(noise.at(noise.size() / 2), 0, 'g', 2);
    }
    if (result.settings.strain) {
        said << QObject::tr("Strain fitted at %1 points, over %2 voxels around each.")
                    .arg(locale.toString(result.strainFitted)).arg(result.settings.strainRadius, 0, 'g', 4);
        if (!result.reference.cubes()) {
            said << QObject::tr("The voxels are not cubes, so that radius and the movement whichever way are counted in "
                                "the voxel's side along x.");
        }
        const double one = result.reference.voxelMm, other = result.target.voxelMm;
        if (one > 0 && other > 0 && std::abs(other / one - 1) > 1e-4) {
            said << QObject::tr("The two files give voxels of other sizes, %1 and %2 mm. That is not taken out: a strain of "
                                "about %3 in every direction comes from it alone.")
                        .arg(one, 0, 'g', 6).arg(other, 0, 'g', 6).arg(one / other - 1, 0, 'g', 2);
        }
        // A scanner's magnification is never quite the same twice.
        said << QObject::tr("A scanner that magnified a little more the second time reads as the same strain in "
                            "every direction; two scans of the unloaded specimen show how much.");
    }
    return said.join(QLatin1Char(' '));
}

QVector<VolumeChannelInfo> volumeChannels(const VolumeResult &result)
{
    const QString voxels = QObject::tr("voxels");
    QVector<VolumeChannelInfo> all{
        {VolumeChannel::Movement, QObject::tr("Movement"), voxels, QObject::tr("How far each point moved, whichever way.")},
        {VolumeChannel::U, QObject::tr("Movement along x"), voxels, QObject::tr("Positive toward larger x.")},
        {VolumeChannel::V, QObject::tr("Movement along y"), voxels, QObject::tr("Positive toward larger y, which is down in a slice.")},
        {VolumeChannel::W, QObject::tr("Movement along z"), voxels, QObject::tr("Positive toward later slices.")},
    };
    if (result.settings.strain) {
        const QString note = QObject::tr("Fitted to the movements of the points around, so a crack inside the radius is smeared over it.");
        const std::pair<VolumeChannel, QString> strains[] = {
            {VolumeChannel::Exx, QObject::tr("Strain xx")}, {VolumeChannel::Eyy, QObject::tr("Strain yy")},
            {VolumeChannel::Ezz, QObject::tr("Strain zz")}, {VolumeChannel::Exy, QObject::tr("Shear strain xy")},
            {VolumeChannel::Eyz, QObject::tr("Shear strain yz")}, {VolumeChannel::Ezx, QObject::tr("Shear strain zx")}};
        for (const auto &[channel, name] : strains)
            all.append({channel, name, QString(), note, true});
    }
    all.append({VolumeChannel::Correlation, QObject::tr("Correlation"), QString(),
                QObject::tr("How alike the two cubes are: 1 is the same. High where the structure is strong, which is not the same as right.")});
    all.append({VolumeChannel::Noise, QObject::tr("Noise floor, sigma"), voxels,
                QObject::tr("The spread to expect from noise alone. Not a total error: it knows nothing of the scanner's geometry.")});
    all.append({VolumeChannel::Recovered, QObject::tr("Measured on a second try"), QString(),
                QObject::tr("1 where the first try failed and a start from the neighbors succeeded."), false, true});
    return all;
}

double volumeValue(const VolumePoint &p, VolumeChannel channel, const std::array<double, 3> &movement,
                   const std::array<double, 3> &shape)
{
    constexpr double none = std::numeric_limits<double>::quiet_NaN();
    if (!p.solved)
        return none;
    const double u = p.u - movement[0], v = p.v - movement[1], w = p.w - movement[2];
    switch (channel) {
    case VolumeChannel::Movement: return std::hypot(u * shape[0], v * shape[1], w * shape[2]);
    case VolumeChannel::U: return u;
    case VolumeChannel::V: return v;
    case VolumeChannel::W: return w;
    case VolumeChannel::Correlation: return p.zncc;
    case VolumeChannel::Noise: return p.noise >= 0 ? double(p.noise) : none;
    case VolumeChannel::Recovered: return p.recovered ? 1.0 : 0.0;
    default: break;
    }
    return p.strainFitted ? double(p.strain[size_t(int(channel) - int(VolumeChannel::Exx))]) : none;
}
