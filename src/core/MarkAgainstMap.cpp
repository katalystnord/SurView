#include "core/MarkAgainstMap.h"

#include "core/Correlation.h"
#include "core/Series.h"

#include <QObject>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace {

// How many times what both state together the two may differ. What each states is of noise and of what a
// subset shows of a changed pattern, not of everything.
constexpr double kTimesStated = 4.0;

const CorrelationPoint *nearestMeasured(const CorrelationResult &map, const QPointF &at)
{
    const CorrelationPoint *nearest = nullptr;
    double least = 0;
    for (const CorrelationPoint &p : map.points) {
        const double far = std::hypot(p.x - at.x(), p.y - at.y());
        if (p.converged && (!nearest || far < least))
            nearest = &p, least = far;
    }
    return nearest;
}

} // namespace

MarkFrame marksOnMap(const QVector<Mark> &marks, const MarkFrame &frame, const CorrelationResult &map)
{
    MarkFrame on;
    on.path = frame.path;
    on.twoCameras = frame.twoCameras;
    on.readings.resize(marks.size());
    if (!frame.problem.isEmpty())
        on.problem = frame.problem;
    else if (frame.twoCameras != (map.twoCameras.used && !map.twoCameras.carried))
        on.problem = QObject::tr("the map was not measured with the same cameras as the marks");
    else if (!frame.twoCameras && map.alignment.isAligned() && !frame.cameraOut)
        on.problem = QObject::tr("the camera's movement is out of the map and not out of the marks. Say which marks stand still");
    if (!on.problem.isEmpty())
        return on;
    for (int i = 0; i < marks.size(); i++) {
        const MarkReading &read = frame.readings.at(i);
        const FieldSample sample = sampleFieldAt(map, marks.at(i).at.x(), marks.at(i).at.y());
        if (!read.found || !sample.measured || sample.inSpace != frame.twoCameras)
            continue;
        const CorrelationPoint *point = nearestMeasured(map, marks.at(i).at);
        MarkReading &r = on.readings[i];
        r.found = true;
        // What is stated of the map is of the movement; a reading's own is of one photograph of the two.
        if (!frame.twoCameras) {
            r.noise = std::max(point->expectedError, point->noiseFloor) / std::sqrt(2.0);
            r.moved = QPointF(sample.u, sample.v);
            if (frame.cameraOut && !map.alignment.isAligned())
                r.moved -= (read.at - marks.at(i).at) - read.moved;     // what the camera did at this mark
            r.at = marks.at(i).at + r.moved;
            continue;
        }
        const SpecimenAxes &axes = map.twoCameras.axes;
        const double by[3] = {sample.dx, sample.dy, sample.dz};
        const SpaceReading &s = point->space;
        const double sure[3] = {std::max(s.errorX, s.sigmaX), std::max(s.errorY, s.sigmaY), std::max(s.errorZ, s.sigmaZ)};
        const double *along[3] = {axes.x, axes.y, axes.z};
        const auto moved = [&](int k) { return by[0] * axes.x[k] + by[1] * axes.y[k] + by[2] * axes.z[k]; };
        r.from = {sample.x, sample.y, sample.z};
        r.place = {sample.x + moved(0), sample.y + moved(1), sample.z + moved(2)};
        int c = 0;
        for (int a = 0; a < 3; a++)
            for (int b = a; b < 3; b++, c++) {
                r.place.covariance[c] = 0;
                for (int k = 0; k < 3; k++)
                    r.place.covariance[c] += sure[k] * sure[k] / 2 * along[k][a] * along[k][b];
                r.from.covariance[c] = r.place.covariance[c];
            }
    }
    return on;
}

bool MapStrains::any() const
{
    return std::any_of(frames.begin(), frames.end(), [](const QVector<MarkStrain> &frame) {
        return std::any_of(frame.begin(), frame.end(), [](const MarkStrain &s) { return s.measured(); });
    });
}

MarkStrain strainDifference(const MarkStrain &marks, const MarkStrain &map)
{
    // not-a-number where either is, by itself
    return {marks.exx - map.exx, marks.eyy - map.eyy, marks.exy - map.exy, marks.largest - map.largest, std::hypot(marks.noise, map.noise)};
}

bool strainsApart(const MarkStrain &marks, const MarkStrain &map)
{
    const MarkStrain off = strainDifference(marks, map);
    return off.measured() && std::max({std::abs(off.exx), std::abs(off.eyy), std::abs(off.exy)}) > kTimesStated * off.noise;
}

QVector<QVector<MarkStrain>> strainDifferences(const QVector<QVector<MarkStrain>> &marks, const MapStrains &map)
{
    QVector<QVector<MarkStrain>> all(marks.size());
    for (int f = 0; f < marks.size(); f++)
        for (int t = 0; t < marks.at(f).size(); t++)
            all[f].append(strainDifference(marks.at(f).at(t), map.frames.value(f).value(t)));
    return all;
}

QString markAgainstMapReport(const QVector<Mark> &marks, const MarkTriangles &triangles, const QVector<QVector<MarkStrain>> &strains,
                             const MapStrains &map)
{
    int last = int(std::min(strains.size(), map.frames.size())) - 1;
    while (last >= 0 && map.frames.at(last).isEmpty() && map.problems.value(last).isEmpty())
        last--;
    if (last < 0 || triangles.all.isEmpty())
        return {};
    if (!map.problems.value(last).isEmpty())
        return QObject::tr("Not held against the full map: %1.").arg(map.problems.at(last));
    double x = 0, y = 0, xx = 0, yy = 0;
    int both = 0, apart = 0;
    QStringList where;
    QVector<int> of(marks.size(), 0), held(marks.size(), 0);     // for each mark: its triangles that differ, and all of them
    for (int t = 0; t < triangles.all.size(); t++) {
        const MarkStrain &a = strains.at(last).at(t), &b = map.frames.at(last).at(t);
        const MarkStrain off = strainDifference(a, b);
        if (!off.measured())
            continue;
        both++;
        x += off.exx, y += off.eyy, xx += off.exx * off.exx, yy += off.eyy * off.eyy;
        const MarkTriangle &corner = triangles.all.at(t);
        for (int i : corner)
            held[i]++;
        if (!strainsApart(a, b))
            continue;
        for (int i : corner)
            of[i]++;
        if (++apart <= 4)
            where << QObject::tr("%1, %2 and %3").arg(marks.at(corner[0]).name, marks.at(corner[1]).name, marks.at(corner[2]).name);
    }
    if (both == 0)
        return QObject::tr("Not held against the full map: no triangle has all three marks where the map was measured, in photograph %1.").arg(last + 1);
    x /= both, y /= both;
    const auto scatter = [&](double squares, double mean) { return std::sqrt(std::max(0.0, squares / both - mean * mean)); };
    QString said = QObject::tr("Held against the full map, in %1 of photograph %2: strain between the marks less the map's is %3 along x "
                               "and %4 along y on average, and varies by %5 and %6 between triangles.")
                       .arg(both == 1 ? QObject::tr("one triangle") : QObject::tr("%1 triangles").arg(both)).arg(last + 1).arg(x, 0, 'f', 6).arg(y, 0, 'f', 6).arg(scatter(xx, x), 0, 'g', 2).arg(scatter(yy, y), 0, 'g', 2);
    said += QLatin1Char(' ');
    if (apart == 0)
        said += QObject::tr("Nowhere is that more than what both state explains.");
    else
        said += QObject::tr("In %1 of them that is more than what both state explains, so one of the two is wrong there: %2%3.")
                    .arg(apart).arg(where.join(QStringLiteral("; ")), apart > where.size() ? QObject::tr("; and others") : QString());
    // one mark that slipped or was mistaken puts all of its triangles off, and no others
    QStringList suspects;
    for (int i = 0; i < marks.size(); i++)
        if (apart >= 2 && of.at(i) == apart && held.at(i) == apart)
            suspects << marks.at(i).name;
    if (suspects.size() == 1)
        said += QLatin1Char(' ') + QObject::tr("They are all the triangles that %1 is a corner of, and no others.").arg(suspects.first());
    return said;
}
