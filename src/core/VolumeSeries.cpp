#include "core/VolumeSeries.h"

#include "core/PoiGrid.h"
#include "core/Recovery.h"
#include "core/VolumePair.h"

#include <QElapsedTimer>
#include <QObject>

#include <algorithm>
#include <cmath>

using namespace opencorr;

namespace {

// Everything known of the points in one scan, movements counted from the first.
struct Known
{
    int scan = -1;                  // -1: nothing yet
    std::vector<POI3D> pois;
    std::vector<char> found;
    std::vector<int> steps;
    std::vector<float> noise;
    std::vector<float> errors;
};

float noiseOf(const Volume &volume, const POI3D &poi, int radius, const ValidVoxelMask3D *valid)
{
    return float(volumeNoise(volume, int(poi.x), int(poi.y), int(poi.z), radius, poi.result.zncc, valid));
}

qsizetype count(const std::vector<char> &flags)
{
    return std::count_if(flags.begin(), flags.end(), [](char f) { return f != 0; });
}

} // namespace

DeformationVector3D onward(const DeformationVector3D &a, const DeformationVector3D &b)
{
    DeformationVector3D sum = a;
    sum.u += b.u;
    sum.v += b.v;
    sum.w += b.w;
    sum.ux += b.ux + b.ux * a.ux + b.uy * a.vx + b.uz * a.wx;
    sum.uy += b.uy + b.ux * a.uy + b.uy * a.vy + b.uz * a.wy;
    sum.uz += b.uz + b.ux * a.uz + b.uy * a.vz + b.uz * a.wz;
    sum.vx += b.vx + b.vx * a.ux + b.vy * a.vx + b.vz * a.wx;
    sum.vy += b.vy + b.vx * a.uy + b.vy * a.vy + b.vz * a.wy;
    sum.vz += b.vz + b.vx * a.uz + b.vy * a.vz + b.vz * a.wz;
    sum.wx += b.wx + b.wx * a.ux + b.wy * a.vx + b.wz * a.wx;
    sum.wy += b.wy + b.wx * a.uy + b.wy * a.vy + b.wz * a.wy;
    sum.wz += b.wz + b.wx * a.uz + b.wy * a.vz + b.wz * a.wz;
    return sum;
}

qint64 volumeSeriesMemory(const VolumeRecord &reference, const VolumeSettings &settings)
{
    // the one a point is followed from stands beside the first and the last
    // and what in it is the specimen
    return volumeMemory(reference, reference, settings)
           + (settings.throughScans ? (reference.bytesEach + (settings.material.isChosen() ? 2 : 0)) * qint64(reference.x) * reference.y * reference.z : 0);
}

QVector<VolumeResult> measureVolumeSeries(const Volume &reference, int count_, const VolumeLoad &load,
                                          const VolumeSettings &settings, const VolumeProgress &progress,
                                          const std::atomic<bool> *stop, const VolumeScanDone &done)
{
    QVector<VolumeResult> all;
    const auto stopped = [&] { return stop && stop->load(); };
    const float reliable = float(RecoveryPolicy{}.reliableZncc);
    const int radius = settings.subsetRadius;

    Known last;         // the last scan in which most was found
    Known anchor;       // the one lost points are followed from
    Volume anchorVolume;
    bool turned = false;
    MaterialMask material;
    if (settings.material.isChosen() && reference.isValid() && count_ > 0) {
        if (progress)
            progress(0, 0, QObject::tr("finding the specimen in the first scan"));
        material = findMaterial(reference, settings.material);
    }

    for (int scan = 0; scan < count_ && !stopped(); scan++) {
        VolumeResult result;
        result.inSeries = count_ > 1;
        result.settings = settings;
        result.reference = reference.record();
        const VolumeProgress say = [&](qint64 at, qint64 total, const QString &stage) {
            if (progress)
                progress(at, total, count_ == 1 ? stage : QObject::tr("Scan %1 of %2, %3").arg(scan + 1).arg(count_).arg(stage));
        };
        QElapsedTimer clock;
        clock.start();
        const auto finish = [&] {
            result.seconds = double(clock.elapsed()) / 1000;
            all << result;
            if (done)
                done(scan, result);
        };

        say(0, 0, QObject::tr("reading"));
        QString why;
        const Volume target = load(scan, &why);
        result.target = target.record();
        result.grid = volumeGrid(reference.record().x, reference.record().y, reference.record().z, settings);
        if (!reference.isValid() || !target.isValid() || !result.grid.isValid()) {
            result.failure = !target.isValid() ? why : !reference.isValid() ? QObject::tr("There is no first scan.") : result.grid.refusal;
            finish();
            continue;
        }
        const VolumeGrid &grid = result.grid;
        try {
            VolumePair pair = onGrid(grid);
            result.failure = keepToMaterial(pair, material);
            if (!result.failure.isEmpty()) {
                finish();
                continue;
            }
            result.materialShare = material.isValid() ? material.share() : 1.0;
            const size_t points = pair.places.size();
            if (last.scan >= 0) {
                pair.starts.resize(points);
                for (size_t i = 0; i < points; i++)
                    if (last.found[i])
                        pair.starts[i] = last.pois[i].deformation;
                // A turn since the scan before is looked for from there, where the material
                // still looks alike.
                pair.turns = !settings.throughScans;
            }
            // ⚑ Against the first scan always: what stood still looks as it did.
            if (!settings.ground.isEmpty())
                result.drift = measureGround(reference, target, settings, say, stop);
            pair.changed = settings.leaveOutChanged;
            pair.cracks = settings.ownSide;
            VolumePairResult found = solvePair(reference, target, pair, grid, settings, say, stop);
            std::vector<int> steps(points, 0);
            std::vector<float> noise(points, -1.f);
            const auto kept = [&](size_t i) {
                return !found.contradicted[i] && measured(found.pois[i], settings.leastCorrelation);
            };
#pragma omp parallel for schedule(dynamic, 64)
            for (size_t i = 0; i < points; i++)
                if (kept(i))
                    noise[i] = noiseOf(reference, found.pois[i], radius, found.kept ? found.kept.get() : material.valid.get());
            turned = turned || found.turned;

            // Follows what the first scan no longer finds surely from another scan. How
            // many it was better for.
            const auto through = [&](const Known &from, const Volume &volume, const std::vector<char> &wanted) {
                VolumePair on;
                on.places = pair.places;
                on.there.assign(points, 0);
                on.starts.resize(points);
                const VolumeRecord &size = volume.record();
                const int side[3] = {size.x, size.y, size.z};
                for (size_t i = 0; i < points; i++) {
                    if (!wanted[i] || !from.found[i])
                        continue;
                    const auto &d = from.pois[i].deformation;
                    on.places[i] = POI3D(pair.places[i].x + d.u, pair.places[i].y + d.v, pair.places[i].z + d.w);
                    const float at[3] = {on.places[i].x, on.places[i].y, on.places[i].z};
                    bool inside = true;
                    for (int a = 0; a < 3; a++)
                        inside = inside && at[a] >= float(radius + kGridMarginBefore)
                                 && at[a] <= float(side[a] - 1 - radius - kGridMarginAfter);
                    on.there[i] = inside;
                    if (from.scan != last.scan && last.found[i]) {
                        DeformationVector3D since;
                        since.u = last.pois[i].deformation.u - d.u;
                        since.v = last.pois[i].deformation.v - d.v;
                        since.w = last.pois[i].deformation.w - d.w;
                        on.starts[i] = since;
                    }
                }
                const qsizetype asked = count(on.there);
                if (asked == 0)
                    return qsizetype(0);
                // a handful of lost points is not a specimen that turned
                on.material = carriedMaterial(size, material, pair.places, from.pois, from.found, settings);
                on.turns = 2 * asked > count(last.found);
                const VolumePairResult next = solvePair(volume, target, on, grid, settings, say, stop);
                qsizetype better = 0;
                for (size_t i = 0; i < points; i++) {
                    if (!on.there[i] || next.contradicted[i] || !measured(next.pois[i], settings.leastCorrelation))
                        continue;
                    const float here = noiseOf(volume, next.pois[i], radius, on.material.valid.get());
                    if (here < 0 || from.noise[i] < 0 || next.errors[i] < 0 || from.errors[i] < 0)
                        continue;
                    const float both = std::hypot(from.errors[i], next.errors[i]);
                    // ⚑ By the expected error, not the correlation: a step correlates well
                    // whatever stands behind it, and only the error counts that too.
                    if (kept(i) && found.errors[i] >= 0 && found.errors[i] <= both)
                        continue;
                    POI3D sum = pair.places[i];
                    sum.deformation = onward(from.pois[i].deformation, next.pois[i].deformation);
                    sum.result = next.pois[i].result;
                    found.pois[i] = sum;
                    found.contradicted[i] = 0;
                    found.recovered[i] = next.recovered[i];
                    steps[i] = from.steps[i] + 1;
                    found.without[i] = 0;
                    noise[i] = std::hypot(from.noise[i], here);
                    found.errors[i] = both;
                    better++;
                }
                turned = turned || next.turned;
                return better;
            };
            const auto unsure = [&] {
                std::vector<char> wanted(points, 0);
                for (size_t i = 0; i < points; i++)
                    wanted[i] = last.found[i] && !(kept(i) && found.pois[i].result.zncc >= reliable);
                return wanted;
            };
            if (settings.throughScans && last.scan >= 0 && !stopped()) {
                const std::vector<char> lost = unsure();
                QString trouble;
                if (anchor.scan >= 0 && count(lost) > 0) {
                    if (!anchorVolume.isValid())
                        anchorVolume = load(anchor.scan, &trouble);
                    if (anchorVolume.isValid())
                        through(anchor, anchorVolume, lost);
                }
                const std::vector<char> still = unsure();
                if (anchor.scan != last.scan && count(still) > 0 && !stopped()) {
                    say(0, 0, QObject::tr("reading"));
                    // ⚑ One at a time: volumeSeriesMemory() counts one beside the first and this one.
                    anchorVolume = Volume();
                    Volume before = load(last.scan, &trouble);
                    if (before.isValid()) {
                        const qsizetype better = through(last, before, still);
                        // As few scans in between as will do: on from the older one, until it
                        // no longer serves one in ten of those that need it.
                        if (anchor.scan < 0 || 10 * better > count(lost)) {
                            anchor = last;
                            anchorVolume = before;
                        }
                    }
                }
            }

            // Held against each other once more, now that they came by different ways.
            found.contradicted = againstNeighbors(found.pois, grid, radius, settings.leastCorrelation);
            found.turned = turned;
            result.inBlocks = found.inBlocks;
            result.card = found.card;
            result.cardTrouble = found.cardTrouble;
            finishVolume(result, reference, target, found, steps, noise, material, stop);

            Known now{scan, found.pois, std::vector<char>(points, 0), steps, noise, found.errors};
            for (size_t i = 0; i < points; i++)
                now.found[i] = kept(i);
            // ⚑ A scan that shows little, moved while it was made or cut short, is not where
            // the next ones go on from.
            if (!stopped() && 2 * count(now.found) >= count(last.found) && count(now.found) > 0)
                last = std::move(now);
        } catch (const std::bad_alloc &) {
            result.failure = QObject::tr("There is not enough memory for volumes of this size.");
        } catch (const std::string &reason) {
            result.failure = QString::fromStdString(reason);
        }
        finish();
    }
    return all;
}

FrameTimes volumeTimes(const VolumeScan &reference, const QVector<VolumeScan> &scans)
{
    FrameTimes times;
    const auto as = [](const std::optional<double> &s) { return FrameTime{s.has_value(), s.value_or(0.0)}; };
    times.reference = as(reference.seconds);
    for (const VolumeScan &scan : scans)
        times.frames << as(scan.seconds);
    if (times.known() > 0)
        times.statement = QObject::tr("Typed by the user for each scan.");
    return times;
}

FrameForces volumeForces(const VolumeScan &reference, const QVector<VolumeScan> &scans)
{
    FrameForces forces;
    const auto as = [](const std::optional<double> &n) { return FrameForce{n.has_value(), n.value_or(0.0)}; };
    forces.reference = as(reference.newtons);
    for (const VolumeScan &scan : scans)
        forces.frames << as(scan.newtons);
    if (forces.known() > 0) {
        forces.source = FrameForceSource::Typed;
        forces.sourceKey = QStringLiteral("typed");
        forces.statement = QObject::tr("Typed by the user for each scan.");
    }
    return forces;
}

namespace {

QVector<int> readable(const QVector<VolumeResult> &results)
{
    int most = 0;
    for (const VolumeResult &r : results)
        most = std::max(most, r.solved);
    QVector<int> which;
    for (int i = 0; i < results.size(); i++)
        if (results.at(i).solved > 0 && 2 * results.at(i).solved >= most)
            which << i;
    return which;
}

std::vector<char> inEveryScan(const QVector<VolumeResult> &results, const QVector<int> &which,
                              const std::function<bool(const VolumePoint &)> &has)
{
    std::vector<char> common(which.isEmpty() ? 0 : size_t(results.at(which.first()).points.size()), 1);
    for (int i : which)
        for (size_t n = 0; n < common.size(); n++)
            common[n] = common[n] && has(results.at(i).points.at(qsizetype(n)));
    return common;
}

} // namespace

int volumeCommonPoints(const QVector<VolumeResult> &results)
{
    return int(count(inEveryScan(results, readable(results), [](const VolumePoint &p) { return p.solved; })));
}

QVector<Series> volumeCurves(const QVector<VolumeResult> &results, std::array<int, 3> place)
{
    const QVector<int> which = readable(results);
    if (which.isEmpty())
        return {};
    const VolumeResult &one = results.at(which.first());
    int near = 0;
    std::array<int, 3> at;
    for (size_t d = 0; d < 3; d++)
        at[d] = std::clamp(int(std::lround(double(place[d] - one.grid.first[d]) / one.grid.step)), 0, one.grid.count[d] - 1);
    near = one.index(at[0], at[1], at[2]);
    const VolumePoint &there = one.points.at(near);

    QVector<Series> averages, points;
    for (const VolumeChannelInfo &info : volumeChannels(one)) {
        if (info.flag || info.channel == VolumeChannel::Steps || info.channel == VolumeChannel::CrackJump)
            continue;
        const auto value = [&](const VolumePoint &p) { return volumeValue(p, info.channel, {}, one.reference.voxelShape); };
        const std::vector<char> common = inEveryScan(results, which, [&](const VolumePoint &p) { return std::isfinite(value(p)); });
        Series average, point;
        average.scans = point.scans = true;
        average.quantity = point.quantity = info.name;
        average.unit = point.unit = info.unit.isEmpty() ? QStringLiteral("dimensionless") : info.unit;
        average.name = QObject::tr("%1, average").arg(info.name);
        point.name = QObject::tr("%1 at %2, %3, %4").arg(info.name).arg(there.x).arg(there.y).arg(there.z);
        for (int i = 0; i < results.size(); i++) {
            SeriesPoint reading;
            reading.frame = i + 1;
            SeriesPoint own = reading;
            if (which.contains(i)) {
                double sum = 0, n = 0;
                for (size_t k = 0; k < common.size(); k++) {
                    if (common[k]) {
                        sum += value(results.at(i).points.at(qsizetype(k)));
                        n++;
                    }
                }
                reading.measured = n > 0;
                reading.value = n > 0 ? sum / n : 0.0;
            }
            if (results.at(i).solved > 0) {
                const double v = value(results.at(i).points.at(near));
                own.measured = std::isfinite(v);
                own.value = own.measured ? v : 0.0;
            }
            average.points << reading;
            point.points << own;
        }
        averages << average;
        points << point;
    }
    return averages + points;
}
