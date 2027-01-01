#include "core/VolumeCorrelation.h"

#include "core/PoiGrid.h"
#include "core/StrainError.h"
#include "core/TurnSearch.h"
#include "core/VolumeBlocks.h"
#include "core/VolumeCracks.h"
#include "core/VolumePair.h"

#include <QElapsedTimer>
#include <QLocale>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <map>
#include <limits>

using namespace opencorr;

namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr int kStrainPoints = 10;
constexpr int kPointsOnGround = 120;     // of each piece of it, at least where they fit
// How many times the noise floor the expected error may be before it is remarked on: under
// noise of single voxels it is 1.3 to 1.5 times on simulated scans.
constexpr float kNotNoiseAbove = 3.f;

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

QString groundRefusal(const VolumeBox &box, const VolumeRecord &size, const VolumeSettings &settings)
{
    const int sides[3] = {size.x, size.y, size.z}, cube = 2 * settings.subsetRadius + 1;
    for (size_t d = 0; d < 3; d++) {
        const int from = std::max(box.from[d], kGridMarginBefore), to = std::min(box.to[d], sides[d] - 1 - kGridMarginAfter);
        if (to - from + 1 < cube) {
            return QObject::tr("The still ground is %1 voxels along %2, and a subset must lie wholly on it: that takes %3. "
                               "Mark more of it, or choose a smaller subset.")
                .arg(std::max(0, to - from + 1)).arg(QLatin1Char("xyz"[d])).arg(cube);
        }
    }
    return {};
}

ScannerDrift measureGround(const Volume &reference, const Volume &target, const VolumeSettings &settings,
                           const VolumeProgress &progress, const std::atomic<bool> *stop)
{
    std::vector<POI3D> points;
    double overlap = 1;
    for (const VolumeBox &box : settings.ground) {
        const QString refusal = groundRefusal(box, reference.record(), settings);
        if (!refusal.isEmpty())
            throw refusal.toStdString();
        VolumeSettings on = settings;
        on.material = {};
        for (size_t d = 0; d < 3; d++) {
            on.box.from[d] = box.from[d] + settings.subsetRadius;
            on.box.to[d] = box.to[d] - settings.subsetRadius;
        }
        // Closer than on the specimen where the ground is small, or it would be told by a few.
        const auto gridOf = [&] { return volumeGrid(reference.record().x, reference.record().y, reference.record().z, on); };
        while (on.step > 2 && gridOf().points() < kPointsOnGround)
            on.step--;
        while (gridOf().points() > 8 * kPointsOnGround)
            on.step++;
        const VolumeGrid grid = gridOf();
        const VolumePairResult found = solvePair(reference, target, onGrid(grid), grid, on,
                                                 [&](qint64 done, qint64 total, const QString &) {
                                                     if (progress)
                                                         progress(done, total, QObject::tr("finding the still ground"));
                                                 }, stop);
        for (size_t i = 0; i < found.pois.size(); i++) {
            points.push_back(found.pois[i]);
            if (found.contradicted[i] || !measured(found.pois[i], settings.leastCorrelation))
                points.back().result.zncc = -1.f;
        }
        double shared = 1;
        for (size_t d = 0; d < 3; d++)
            shared *= std::clamp((2.0 * settings.subsetRadius + 1) / on.step, 1.0, double(grid.count[d]));
        overlap = std::max(overlap, shared);
    }
    const auto &shape = reference.record().voxelShape;
    const ScannerDrift drift = findDrift(points, {shape[0], shape[1], shape[2]}, overlap);
    if (!drift.isValid() && !(stop && stop->load()))
        throw drift.trouble.toStdString();
    return drift;
}

qint64 volumeMemory(const VolumeRecord &reference, const VolumeRecord &target, const VolumeSettings &settings)
{
    const qint64 r = qint64(reference.x) * reference.y * reference.z;
    const qint64 t = qint64(target.x) * target.y * target.z;
    // the volumes as they are kept, both in floats with the spline of one, or as much of
    // that as a run is given, and two bytes that say whether a voxel is the specimen
    return reference.bytesEach * r + target.bytesEach * t + std::min(volumeWhole(reference, target), volumeBudget(settings))
           // and for what changed: the marks, and what is left by them, the last ones and the new; then for what
           // lies on one side of a crack, twice
           + (settings.material.isChosen() ? 2 * r : 0) + (settings.leaveOutChanged ? 3 * r : settings.ownSide ? 2 * r : 0);
}

double volumeNoise(const Volume &reference, int x, int y, int z, int radius, double zncc, const ValidVoxelMask3D *valid)
{
    if (!(zncc > 0.0) || zncc > 1.0 + 1e-6)
        return -1.0;
    const VolumeRecord &r = reference.record();
    if (x - radius < 1 || y - radius < 1 || z - radius < 1 || x + radius > r.x - 2 || y + radius > r.y - 2
        || z + radius > r.z - 2)
        return -1.0;
    double sum = 0, squares = 0, gx = 0, gy = 0, gz = 0, count = 0;
    const auto half = [&](float after, float before) {
        const double d = 0.5 * (double(after) - before);
        return d * d;
    };
    for (int k = z - radius; k <= z + radius; k++) {
        for (int j = y - radius; j <= y + radius; j++) {
            for (int i = x - radius; i <= x + radius; i++) {
                if (valid && !valid->isValid(i, j, k))
                    continue;
                const double v = reference.at(i, j, k);
                count++;
                sum += v;
                squares += v * v;
                gx += half(reference.at(i + 1, j, k), reference.at(i - 1, j, k));
                gy += half(reference.at(i, j + 1, k), reference.at(i, j - 1, k));
                gz += half(reference.at(i, j, k + 1), reference.at(i, j, k - 1));
            }
        }
    }
    if (count == 0)
        return -1.0;
    const double variance = std::max(0.0, squares / count - (sum / count) * (sum / count));
    const double weakest = std::min({gx, gy, gz});
    if (!(weakest > 0.0) || !(variance > 0.0))
        return -1.0;
    // 1 - zncc is half the squared difference left between the two cubes, each
    // scaled to the same spread.
    // ⚑ The correlation is a sum of thousands of floats, good to about a millionth. Taken at
    // its word, a 1 would state a floor of zero: a perfect measurement.
    return std::sqrt(2.0 * std::max(1e-6, 1.0 - zncc) * variance / weakest);
}

// From the errors of the points each strain was fitted to, which are those within the radius.
// `sides`: where there are surfaces the movement jumps across, on which side of each every point lies.
static void stateStrainErrors(VolumeResult &result, const std::vector<std::vector<signed char>> &sides)
{
    const VolumeGrid &grid = result.grid;
    const auto &shape = result.reference.voxelShape;
    const double side[3] = {shape[0], shape[1], shape[2]};
    const double radius = result.settings.strainRadius;
    int reach[3];
    for (size_t d = 0; d < 3; d++)
        reach[d] = std::min(int(radius / (grid.step * side[d])), grid.count[d] - 1);
    const VolumePoint *all = result.points.constData();
    VolumePoint *points = result.points.data();
    std::vector<StrainBend> bends(size_t(result.points.size()));
#pragma omp parallel for schedule(dynamic, 64)
    for (qint64 i = 0; i < qint64(result.points.size()); i++) {
        if (!points[i].strainFitted)
            continue;
        const int at[3] = {int(i % grid.count[0]), int(i / grid.count[0] % grid.count[1]),
                           int(i / grid.count[0] / grid.count[1])};
        std::vector<double> errors;
        std::vector<std::array<double, 3>> moved;
        bool known = true;
        for (int c = -reach[2]; c <= reach[2]; c++) {
            for (int b = -reach[1]; b <= reach[1]; b++) {
                for (int a = -reach[0]; a <= reach[0]; a++) {
                    errors.push_back(-1.0);
                    moved.push_back({});
                    const int x = at[0] + a, y = at[1] + b, z = at[2] + c;
                    if (x < 0 || y < 0 || z < 0 || x >= grid.count[0] || y >= grid.count[1] || z >= grid.count[2])
                        continue;
                    // the engine's own rule: closer than the radius, never on it
                    if (!(std::hypot(a * side[0], b * side[1], c * side[2]) * grid.step < radius))
                        continue;
                    const VolumePoint &near = all[result.index(x, y, z)];
                    if (!near.solved || (!sides.empty() && CrackSides::apart(sides[size_t(i)], sides[size_t(result.index(x, y, z))])))
                        continue;
                    errors.back() = double(near.error);
                    moved.back() = {double(near.u), double(near.v), double(near.w)};
                    known = known && near.error >= 0;
                }
            }
        }
        if (!known)
            continue;
        points[i].strainError = float(volumeStrainError(errors, reach, grid.step, side, result.settings.subsetRadius));
        bends[size_t(i)] = volumeStrainBend(errors, moved, reach, grid.step, side, result.settings.subsetRadius);
        points[i].strainFlattened = flattened(bends[size_t(i)]);
    }
    result.leastFlatteningSeen = leastSeen(bends);
}

void finishVolume(VolumeResult &result, const Volume &reference, const Volume &target, VolumePairResult &found, const std::vector<int> &steps,
                  const std::vector<float> &noise, const MaterialMask &material, const std::atomic<bool> *stop)
{
    const VolumeSettings &settings = result.settings;
    const VolumeRecord &size = reference.record();
    const int threads = settings.threads > 0 ? settings.threads : omp_get_max_threads();
    const int radius = settings.subsetRadius;
    const auto stopped = [&] { return stop && stop->load(); };
    std::vector<POI3D> pois = found.pois;      // a series goes on from what the scans show
    result.shift = found.shift;
    result.changedShare = found.changedShare;
    result.changedTooMuch = found.tooMuch;

    const auto kept = [&](size_t i) { return !found.contradicted[i] && measured(pois[i], settings.leastCorrelation); };
    // ⚑ Before the scanner's own change is taken out: the later scan is laid back as it is.
    // In a series some points came by way of other scans since, and then it is looked for again.
    const bool again = !found.cracks.looked || std::any_of(steps.begin(), steps.end(), [](int one) { return one > 0; });
    if (again && !stopped()) {
        std::vector<char> good(pois.size());
        for (size_t i = 0; i < pois.size(); i++)
            good[i] = kept(i);
        found.cracks = findVolumeCracks(reference, target, pois, good, result.grid, radius, material, threads, stop);
    }
    result.cracks = found.cracks.cracks;
    result.cracksLookedFor = found.cracks.looked;
    found.cracks.jump.resize(pois.size(), 0.f);
    // ⚑ A strain fitted across a crack shows it opening as strain.
    const CrackSides surfaces = settings.ownSide ? CrackSides(found.cracks, result.grid) : CrackSides();
    std::vector<std::vector<signed char>> sides;
    if (!surfaces.isEmpty()) {
        sides.resize(pois.size());
        const double reach = settings.strainRadius / std::min({1.0, double(size.voxelShape[1]), double(size.voxelShape[2])}) + 1;
#pragma omp parallel for num_threads(threads) schedule(dynamic, 64)
        for (size_t i = 0; i < pois.size(); i++)
            sides[i] = surfaces.of({double(pois[i].x), double(pois[i].y), double(pois[i].z)}, reach);
    }
    if (result.drift.isValid()) {
        for (size_t i = 0; i < pois.size(); i++)
            if (kept(i))
                result.drift.takeOut(pois[i]);
    }

    if (settings.strain && !stopped()) {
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
            // Beside a surface again, from the points of their own side alone.
            std::map<std::vector<signed char>, std::vector<size_t>> groups;
            for (size_t n = 0; n < which.size() && !sides.empty(); n++)
                if (const auto &side = sides[which[n]]; std::any_of(side.begin(), side.end(), [](signed char one) { return one != 0; }))
                    groups[side].push_back(n);
            for (const auto &group : groups) {     // not [side, members]: Apple's Clang takes no such names into a parallel loop
                const std::vector<signed char> &side = group.first;
                const std::vector<size_t> &members = group.second;
                std::vector<POI3D> own;
                std::vector<size_t> place;
                for (size_t n = 0; n < good.size(); n++) {
                    if (CrackSides::apart(side, sides[which[n]]))
                        continue;
                    if (sides[which[n]] == side)
                        place.push_back(own.size());
                    own.push_back(good[n]);
                }
                if (own.size() == good.size())
                    continue;
                for (size_t n : members) {
                    std::fill(std::begin(good[n].strain.e), std::end(good[n].strain.e), kNaN);
                    good[n].strain_reach = 0.f;
                }
                if (own.size() < size_t(kStrainPoints))
                    continue;
                strain.prepare(own);
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
                for (size_t n = 0; n < members.size(); n++) {
                    strain.compute(&own[place[n]], own);
                    good[members[n]].strain = own[place[n]].strain;
                    good[members[n]].strain_reach = own[place[n]].strain_reach;
                }
            }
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

    if (found.turned) {
        std::array<std::array<double, 3>, 3> slope{};
        double count = 0;
        for (size_t i = 0; i < pois.size(); i++) {
            if (!kept(i))
                continue;
            const auto &d = pois[i].deformation;
            const float own[3][3] = {{d.ux, d.uy, d.uz}, {d.vx, d.vy, d.vz}, {d.wx, d.wy, d.wz}};
            for (size_t a = 0; a < 3; a++)
                for (size_t b = 0; b < 3; b++)
                    slope[a][b] += double(own[a][b]);
            count++;
        }
        for (auto &row : slope)
            for (double &v : row)
                v /= std::max(1.0, count);
        result.turnDegrees = turnOf(slope, size.voxelShape);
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
        point.contradicted = found.contradicted[size_t(i)];
        if (material.isValid()) {
            const int at[3] = {int(poi.x), int(poi.y), int(poi.z)};
            point.outside = !material.at(at[0], at[1], at[2]);
            point.share = float(material.valid->validCount(at[0], at[1], at[2], radius, radius, radius) / std::pow(2.0 * radius + 1.0, 3));
        }
        if (!point.solved)
            continue;
        point.u = poi.deformation.u;
        point.v = poi.deformation.v;
        point.w = poi.deformation.w;
        point.recovered = found.recovered[size_t(i)];
        point.steps = steps.empty() ? 0 : steps[size_t(i)];
        point.noise = !found.noise.empty() && found.noise[size_t(i)] >= 0 && point.steps == 0 ? found.noise[size_t(i)] : noise.empty() ? float(volumeNoise(reference, int(poi.x), int(poi.y), int(poi.z), radius, poi.result.zncc,
                                                              found.kept ? found.kept.get() : material.valid.get()))
                                    : noise[size_t(i)];
        point.error = found.errors[size_t(i)];
        point.crackJump = found.cracks.jump[size_t(i)];
        point.ownSide = !found.ownSide.empty() && found.ownSide[size_t(i)] && point.steps == 0;
        point.without = found.without[size_t(i)];
        point.strainFitted = poi.strain_reach > 0.f;
        if (point.strainFitted) {
            point.strain = {poi.strain.exx, poi.strain.eyy, poi.strain.ezz,
                            poi.strain.exy, poi.strain.eyz, poi.strain.ezx};
        }
    }
    if (settings.strain && !stopped())
        stateStrainErrors(result, sides);
    for (const VolumePoint &point : std::as_const(result.points)) {
        result.solved += point.solved;
        result.outside += point.outside;
        result.withoutChanged += point.without > 0;
        result.byOwnSide += point.ownSide;
        result.recovered += point.recovered;
        result.stepped += point.steps > 0;
        result.contradicted += point.contradicted;
        result.tooThin += !point.outside && point.zncc == float(STATUS_TOO_FEW_VALID_PIXELS);
        result.tooPoor += !point.solved && !point.contradicted && !point.outside && point.zncc >= 0
                          && point.zncc < float(settings.leastCorrelation);
        result.strainFitted += point.strainFitted;
    }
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
        if (settings.material.isChosen())
            say(0, 0, QObject::tr("finding the specimen in the first scan"));
        const MaterialMask material = findMaterial(reference, settings.material);
        VolumePair pair = onGrid(grid);
        result.failure = keepToMaterial(pair, material);
        if (!result.failure.isEmpty())
            return result;
        result.materialShare = material.isValid() ? material.share() : 1.0;
        if (!settings.ground.isEmpty())
            result.drift = measureGround(reference, target, settings, progress, stop);
        pair.changed = settings.leaveOutChanged;
        pair.cracks = settings.ownSide;
        VolumePairResult found = solvePair(reference, target, pair, result.grid, settings, progress, stop);
        result.inBlocks = found.inBlocks;
        result.card = found.card;
        result.cardTrouble = found.cardTrouble;
        if (progress && settings.strain && !(stop && stop->load()))
            progress(0, 0, QObject::tr("fitting strain"));
        finishVolume(result, reference, target, found, {}, {}, material, stop);
    } catch (const std::bad_alloc &) {
        result.failure = QObject::tr("There is not enough memory for volumes of this size.");
        return result;
    } catch (const std::string &reason) {
        result.failure = QString::fromStdString(reason);
        return result;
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
    said << (result.settings.material.isChosen()
                 ? QObject::tr("%1 of the %2 points in the specimen measured, in %3 s.") : QObject::tr("%1 of %2 points measured, in %3 s."))
                .arg(locale.toString(result.solved), locale.toString(result.tried()))
                .arg(result.seconds, 0, 'f', 1);
    if (result.settings.material.isChosen()) {
        said << result.settings.material.describe()
             << QObject::tr("That is %1 % of the volume.").arg(100 * result.materialShare, 0, 'g', 3);
    }
    if (result.recovered)
        said << (result.inSeries ? QObject::tr("%1 of them on a second try, starting from their neighbors or from where the scan before left them.")
                                 : QObject::tr("%1 of them on a second try, starting from their neighbors."))
                    .arg(locale.toString(result.recovered));
    if (result.inBlocks)
        said << QObject::tr("It was measured block by block, for want of memory; that changes the answer by no more than rounding does.");
    if (!result.card.isEmpty())
        said << (result.cardTrouble.isEmpty() ? QObject::tr("The cubes were matched on the graphics card, %1, which changes the answer by no more than rounding does.").arg(result.card)
                                              : QObject::tr("The graphics card, %1, could not finish, so the processor did the rest: %2")
                                                    .arg(result.card, result.cardTrouble));
    else if (!result.cardTrouble.isEmpty())
        said << QObject::tr("The graphics card could not be used, so the processor did the work: %1").arg(result.cardTrouble);
    if ((result.inBlocks || !result.card.isEmpty()) && result.withoutChanged > 0)
        said << QObject::tr("Where the material changed, rounding can decide what is left out, so a few points there come out "
                            "otherwise than in a run without.");
    if (result.stepped)
        said << QObject::tr("%1 could not be followed from the first scan any more, so they were followed from a later one where "
                            "they had been found, and the movements added; the errors of both are in them.")
                    .arg(locale.toString(result.stepped));
    if (result.contradicted)
        said << QObject::tr("Set aside for being found far from where their neighbors went: %1.")
                    .arg(locale.toString(result.contradicted));
    if (result.lost() > 0 && !result.cancelled)
        said << QObject::tr("Found nowhere: %1.").arg(locale.toString(result.lost()));
    if (result.tooThin)
        said << QObject::tr("Not tried because too little of their cubes is the specimen: %1.").arg(locale.toString(result.tooThin));
    if (result.tooPoor)
        said << QObject::tr("Left out because the best match found for them correlates worse than %1: %2.")
                    .arg(result.settings.leastCorrelation).arg(locale.toString(result.tooPoor));
    if (result.turnDegrees > 0) {
        said << QObject::tr("The specimen is turned by about %1 degrees against the first scan, so it was found by looking for "
                            "a few cubes turned every way, and followed from there.").arg(result.turnDegrees, 0, 'f', 1);
    }
    if (result.changedShare > 0) {
        said << QObject::tr("In %1 % of what was looked at the material itself is no longer what it was. The points it reaches, %2 of them, "
                            "were measured without it.")
                    .arg(100 * result.changedShare, 0, 'g', 2).arg(locale.toString(result.withoutChanged));
        if (result.changedTooMuch > 0)
            said << QObject::tr("Of %1 more too little was left, so they were measured with it.").arg(locale.toString(result.changedTooMuch));
    }
    if (result.drift.isValid())
        said << result.drift.describe();
    if (!result.cracks.isEmpty())
        said << volumeCrackReport(result);
    if (result.solved == 0) {
        said << QObject::tr("No part of the first volume was found again in the second. Check that both show the "
                            "same specimen the same way round, turned by no more than %1 degrees, and that a subset holds "
                            "structure to follow.").arg(kMostDegrees);
        return said.join(QLatin1Char(' '));
    }
    if (!result.cancelled && result.solved < 0.75 * double(result.tried())) {
        said << (result.settings.material.isChosen()
                     ? QObject::tr("Where many are not found, their cubes often hold too little structure: try a larger subset radius.")
                     : QObject::tr("Where many are not found, their cubes often hold too little structure, or lie outside the "
                                   "specimen: try a larger subset radius, or say what the specimen is."));
    }
    const auto mean = averageMovement(result);
    said << QObject::tr("On average the specimen moved %1, %2 and %3 voxels along x, y and z.")
                .arg(mean[0], 0, 'f', 2).arg(mean[1], 0, 'f', 2).arg(mean[2], 0, 'f', 2);
    const auto half = [&](float VolumePoint::*what) {
        QVector<float> all;
        for (const VolumePoint &point : result.points)
            if (point.solved && point.*what >= 0)
                all << point.*what;
        std::nth_element(all.begin(), all.begin() + all.size() / 2, all.end());
        return all.isEmpty() ? -1.f : all.at(all.size() / 2);
    };
    const float error = half(&VolumePoint::error), noise = half(&VolumePoint::noise);
    if (error >= 0)
        said << QObject::tr("Half the points have an expected error under %1 voxels.").arg(error, 0, 'g', 2);
    if (error > kNotNoiseAbove * noise && noise > 0) {
        said << QObject::tr("That is %1 times what noise of single voxels would give: the material itself changed between "
                            "these scans, it moved in ways a cube cannot follow, or the scans' own noise is coarse.")
                    .arg(error / noise, 0, 'f', 0);
    }
    if (result.settings.strain) {
        said << QObject::tr("Strain fitted at %1 points, over %2 voxels around each.")
                    .arg(locale.toString(result.strainFitted)).arg(result.settings.strainRadius, 0, 'g', 4);
        const float off = half(&VolumePoint::strainError);
        if (off >= 0)
            said << QObject::tr("Half of those have an expected error of strain under %1.").arg(off, 0, 'g', 2);
        std::vector<double> lost;
        for (const VolumePoint &point : result.points)
            if (point.strainFitted && point.strainFlattened >= 0)
                lost.push_back(double(point.strainFlattened));
        const QString flat = flatteningReport(flattening(std::move(lost)), result.leastFlatteningSeen);
        if (!flat.isEmpty())
            said << flat;
        if (!result.reference.cubes()) {
            said << QObject::tr("The voxels are not cubes, so that radius and the movement whichever way are counted in "
                                "the voxel's side along x.");
        }
        const double one = result.reference.voxelMm, other = result.target.voxelMm;
        if (!result.drift.isValid() && one > 0 && other > 0 && std::abs(other / one - 1) > 1e-4) {
            said << QObject::tr("The two files give voxels of other sizes, %1 and %2 mm. That is not taken out: a strain of "
                                "about %3 in every direction comes from it alone.")
                        .arg(one, 0, 'g', 6).arg(other, 0, 'g', 6).arg(one / other - 1, 0, 'g', 2);
        }
        // A scanner's magnification is never quite the same twice.
        if (!result.drift.isValid()) {
            said << QObject::tr("A scanner that magnified a little more the second time reads as the same strain in "
                                "every direction; something in the scan that stood still, marked as still ground, or two scans "
                                "of the unloaded specimen show how much.");
        }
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
                QObject::tr("The spread to expect from noise alone. Where the expected error is much larger, more than noise changed.")});
    all.append({VolumeChannel::Error, QObject::tr("Expected error, sigma"), voxels,
                QObject::tr("How far off a point may be, from how much the parts of its cube disagree. It knows nothing of the "
                            "scanner's geometry, and is too small where the structure is nearly as large as the cube.")});
    if (result.settings.strain) {
        all.append({VolumeChannel::StrainError, QObject::tr("Expected error of strain, sigma"), QString(),
                    QObject::tr("How far off the least certain part of the strain may be, from the expected error of the movements "
                                "it was fitted to. Strain that changes within the radius is flattened by the fit, and that is "
                                "not in it.")});
        all.append({VolumeChannel::StrainFlattened, QObject::tr("Strain lost in the fit"), QString(),
                    QObject::tr("About how much the fit flattened away at least, of the part of the strain that lost most, because "
                                "strain changes within the radius. Zero where nothing stands out of the noise. A smaller strain "
                                "radius loses less.")});
    }
    if (!result.cracks.isEmpty()) {
        all.append({VolumeChannel::CrackJump, QObject::tr("Jump across a crack"), voxels,
                    QObject::tr("How far one side moved from the other, at the points that lie at a crack or at the boundary between two "
                                "things. 0 everywhere else.")});
    }
    all.append({VolumeChannel::Recovered, QObject::tr("Measured on a second try"), QString(),
                QObject::tr("1 where the first try failed and a start from the neighbors succeeded."), false, true});
    if (result.inSeries) {
        all.append({VolumeChannel::Steps, QObject::tr("Scans followed through"), QString(),
                    QObject::tr("0 where a point was measured against the first scan itself, and otherwise how many scans in "
                                "between it was followed through. The errors of each are in it.")});
    }
    for (VolumeChannelInfo &info : all)
        info.measurement = info.channel <= VolumeChannel::Ezx || info.channel == VolumeChannel::CrackJump;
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
    case VolumeChannel::Error: return p.error >= 0 ? double(p.error) : none;
    case VolumeChannel::StrainError: return p.strainFitted && p.strainError >= 0 ? double(p.strainError) : none;
    case VolumeChannel::StrainFlattened: return p.strainFitted && p.strainFlattened >= 0 ? double(p.strainFlattened) : none;
    case VolumeChannel::Steps: return p.steps;
    case VolumeChannel::CrackJump: return p.crackJump;
    case VolumeChannel::Recovered: return p.recovered ? 1.0 : 0.0;
    default: break;
    }
    return p.strainFitted ? double(p.strain[size_t(int(channel) - int(VolumeChannel::Exx))]) : none;
}
