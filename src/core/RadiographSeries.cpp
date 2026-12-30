#include "core/RadiographSeries.h"

#include "core/VolumeSeries.h"

#include <QFileInfo>
#include <QObject>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kNear = 3;             // degrees the scan's own radiographs may lie from a visit's
constexpr int kRestReadings = 4;
constexpr double kMostAtRest = 0.001;    // real bars read up to 0.0002

// How far two directions are apart, 0 to 180 degrees.
double apart(double a, double b)
{
    const double d = std::fmod(std::abs(a - b), 360.0);
    return d > 180 ? 360 - d : d;
}

QString percent(double share, int places = 3) { return QString::number(100 * share, 'f', places); }

struct Opened
{
    RadiographFile file;
    std::vector<float> empty;
};

} // namespace

QString RadiographPair::name() const
{
    const QString a = QFileInfo(places[0].path).fileName(), b = QFileInfo(places[1].path).fileName();
    return a == b ? a : a + QStringLiteral(", ") + b;
}

QString radiographPair(const QStringList &paths, RadiographPair *pair)
{
    std::vector<RadiographPlace> all;
    for (const QString &path : paths) {
        RadiographFile file;
        if (const QString why = file.open(path); !why.isEmpty())
            return QObject::tr("%1: %2").arg(QFileInfo(path).fileName(), why);
        for (int i = 0; i < file.count(); i++)
            all.push_back({path, i, file.at(i).angle, file.at(i).taken});
    }
    if (all.size() < 2)
        return QObject::tr("A visit needs two radiographs, from directions about 90 degrees apart.");
    double best = 0;
    // a whole scan holds thousands: the first of each pair from at most 200 of them
    const size_t every = std::max<size_t>(1, all.size() / 200);
    for (size_t i = 0; i < all.size(); i += every) {
        for (size_t j = i + 1; j < all.size(); j++) {
            const double square = std::sin(apart(all[i].angle, all[j].angle) * M_PI / 180);
            if (square > best + 1e-6) {
                best = square;
                pair->places = {all[i], all[j]};
            }
        }
    }
    if (best < 0.5)
        return QObject::tr("These radiographs were taken from almost the same direction. They need to be at least 30 degrees apart, and 90 is best.");
    return {};
}

QVector<RadiographPair> radiographVisits(const QStringList &paths, QString *why)
{
    QVector<RadiographPair> visits;
    QStringList single, trouble;
    for (const QString &path : paths) {
        RadiographFile file;
        if (const QString problem = file.open(path); !problem.isEmpty()) {
            trouble << QObject::tr("%1: %2").arg(QFileInfo(path).fileName(), problem);
        } else if (file.count() == 1) {
            single << path;
        } else {
            RadiographPair pair;
            if (const QString problem = radiographPair({path}, &pair); problem.isEmpty())
                visits << pair;
            else
                trouble << QObject::tr("%1: %2").arg(QFileInfo(path).fileName(), problem);
        }
    }
    if (single.size() == 2) {
        RadiographPair pair;
        if (const QString problem = radiographPair(single, &pair); problem.isEmpty())
            visits << pair;
        else
            trouble << problem;
    } else if (!single.isEmpty()) {
        trouble << QObject::tr("Files with one radiograph each are added two at a time, the two of one visit; these were %1.").arg(single.size());
    }
    *why = trouble.join(QLatin1Char(' '));
    return visits;
}

RadiographOwn radiographOwn(const QString &path)
{
    RadiographOwn own;
    own.path = path;
    RadiographFile file;
    own.problem = file.open(path);
    if (!own.problem.isEmpty())
        return own;
    own.count = file.count();
    own.pixelUm = file.pixelUm();
    own.from = own.to = file.at(0).angle;
    own.began = file.at(0).taken;
    for (int i = 0; i < file.count(); i++) {
        own.from = std::min(own.from, file.at(i).angle);
        own.to = std::max(own.to, file.at(i).angle);
        if (file.at(i).taken.isValid() && (!own.began.isValid() || file.at(i).taken < own.began))
            own.began = file.at(i).taken;
    }
    if (!file.hasEmpty())
        own.problem = QObject::tr("It holds no picture without a specimen, which the radiographs have to be held against.");
    else if (own.count < 5 || own.to - own.from < 90)
        own.problem = QObject::tr("It holds %1 radiographs over %2 degrees. The file the scan was made from is needed, which has them from all round.")
                          .arg(own.count).arg(own.to - own.from, 0, 'f', 0);
    return own;
}

FrameTimes radiographTimes(const QVector<RadiographPair> &visits)
{
    FrameTimes times;
    times.reference = {true, 0.0};
    for (const RadiographPair &visit : visits)
        times.frames << FrameTime{visit.seconds.has_value(), visit.seconds.value_or(0.0)};
    if (times.known() > 0)
        times.statement = QObject::tr("From the scan's first radiograph, by the scanner's clock or as typed by the user.");
    return times;
}

FrameForces radiographForces(const QVector<RadiographPair> &visits)
{
    QVector<VolumeScan> scans;
    for (const RadiographPair &visit : visits)
        scans << VolumeScan{{}, visit.seconds, visit.newtons};
    return volumeForces({}, scans);
}

QVector<StretchPiece> stretchAlong(const RadiographReading &reading)
{
    QVector<StretchPiece> pieces;
    for (size_t i = 1; i < reading.heights.size(); i++) {
        const HeightReading &a = reading.heights[i - 1], &b = reading.heights[i];
        if (b.height > a.height)
            pieces << StretchPiece{a.height, b.height, (b.along - a.along) / (b.height - a.height)};
    }
    return pieces;
}

std::array<std::array<int, 3>, 2> materialWithin(const Volume &scan)
{
    const int step = std::max(1, std::min(scan.record().x, scan.record().y) / 150);
    const Matter few = matterOf(scan, {0, 0, scan.record().z / 2}, {scan.record().x, scan.record().y, 1});
    double most = 0;
    for (float v : few.much)
        most = std::max(most, double(v));
    // what counts as material in the middle slice is what does in the others
    float least = std::numeric_limits<float>::max();
    for (int y = 0; y < scan.record().y; y++)
        for (int x = 0; x < scan.record().x; x++)
            if (double(few.much[size_t(y) * size_t(scan.record().x) + size_t(x)]) > most / 4)
                least = std::min(least, scan.at(x, y, scan.record().z / 2));
    std::array<int, 2> low{scan.record().x, scan.record().y}, high{0, 0};
    for (int z = 0; z < scan.record().z; z += std::max(1, scan.record().z / 60)) {
        std::vector<int> columns(size_t(scan.record().x)), rows(size_t(scan.record().y));
        for (int y = 0; y < scan.record().y; y += step)
            for (int x = 0; x < scan.record().x; x += step)
                if (scan.at(x, y, z) >= least)
                    columns[size_t(x)]++, rows[size_t(y)]++;
        const auto widen = [&](const std::vector<int> &many, size_t d) {
            for (int i = 0; i < int(many.size()); i++)
                if (many[size_t(i)] > 2)        // a speck of noise is not the specimen
                    low[d] = std::min(low[d], i), high[d] = std::max(high[d], i);
        };
        widen(columns, 0);
        widen(rows, 1);
    }
    const int round = 10 + step;
    std::array<int, 3> from{std::max(0, low[0] - round), std::max(0, low[1] - round), 0};
    std::array<int, 3> size{std::min(scan.record().x, high[0] + round + 1) - from[0], std::min(scan.record().y, high[1] + round + 1) - from[1], scan.record().z};
    if (size[0] < 2 || size[1] < 2)
        return {std::array<int, 3>{0, 0, 0}, std::array<int, 3>{scan.record().x, scan.record().y, scan.record().z}};
    return {from, size};
}

RadiographSeriesResult measureRadiographSeries(const Volume &scan, const QString &own, const QVector<RadiographPair> &visits,
                                               const RadiographSeriesSettings &settings, int threads, const RadiographProgress &progress,
                                               const std::atomic<bool> *stop)
{
    RadiographSeriesResult result;
    result.settings = settings;
    result.pairs = visits;
    const auto refuse = [&](const QString &why) {
        result.trouble = why;
        result.visits.clear();
        return result;
    };
    const auto stopped = [&] { return stop && stop->load(); };
    const auto say = [&](double share, const QString &stage) {
        if (progress)
            progress(share, stage);
    };

    say(0, QObject::tr("Reading the scan's own radiographs"));
    Opened first;
    if (const QString why = first.file.open(own); !why.isEmpty())
        return refuse(QObject::tr("%1: %2").arg(QFileInfo(own).fileName(), why));
    QString why;
    first.empty = first.file.empty(&why);
    if (first.empty.empty())
        return refuse(QObject::tr("%1 holds no picture without a specimen, which its radiographs have to be held against.").arg(QFileInfo(own).fileName()));
    result.voxelUm = settings.voxelUm > 0 ? settings.voxelUm : first.file.pixelUm();
    if (!(result.voxelUm > 0))
        return refuse(QObject::tr("Neither the radiographs nor you say how large the scan's voxels are."));
    const auto viewOf = [&](const RadiographFile &file, int i) {
        const double pixel = file.pixelUm() > 0 ? file.pixelUm() : first.file.pixelUm();
        return ScannerView{file.at(i).sourceMm * 1000 / result.voxelUm, pixel / result.voxelUm, file.width(), file.height()};
    };
    const auto placeOf = [](const Radiograph &r) { return ShotPlace{r.angle * M_PI / 180, r.shiftX, r.shiftY}; };
    const auto picture = [&](RadiographFile &file, int i, const std::vector<float> &empty) {
        const std::vector<float> raw = file.picture(i, &why);
        if (raw.empty())
            return raw;
        // ⚑ one picture less another has as much below nothing as above it, and its logarithm means nothing
        if (std::count_if(raw.begin(), raw.end(), [](float v) { return !(v > 0); }) > qint64(raw.size() / 20)) {
            why = QObject::tr("The picture has values of zero and below, as the difference of two pictures has. The radiograph itself is needed.");
            return std::vector<float>();
        }
        return attenuation(raw, empty, &why);
    };

    const auto [from, size] = materialWithin(scan);
    const Matter matter = matterOf(scan, from, size);
    const ScannerView view = viewOf(first.file, 0);

    say(0.02, QObject::tr("Finding where the scanner's axis stood"));
    {
        std::vector<std::vector<float>> pictures;
        std::vector<ShotPlace> places;
        const int some = std::min(21, first.file.count());
        for (int k = 0; k < some; k++) {
            const int i = some > 1 ? int(qint64(k) * (first.file.count() - 1) / (some - 1)) : 0;
            pictures.push_back(picture(first.file, i, first.empty));
            if (pictures.back().empty())
                return refuse(QObject::tr("%1: %2").arg(QFileInfo(own).fileName(), why));
            places.push_back(placeOf(first.file.at(i)));
        }
        result.axis = findAxis(matter, view, pictures, places, threads, stop);
        if (!result.axis.trouble.isEmpty())
            return refuse(result.axis.trouble);
    }

    // from and to are slices of the scan and the matter is as high as it, so they hold as they are
    const auto measure = [&](const RadiographVisit &visit) { return measureRadiographs(matter, view, result.axis.axis, visit, settings.one, threads, stop); };

    // What the scan's own radiographs read, once for each pair of directions.
    struct Rest { std::array<double, 2> angles; std::vector<RadiographReading> readings; QString trouble; };
    std::vector<Rest> rests;
    const auto restFor = [&](const RadiographPair &pair) {
        for (size_t r = 0; r < rests.size(); r++)
            if (apart(rests[r].angles[0], pair.places[0].angle) < 1 && apart(rests[r].angles[1], pair.places[1].angle) < 1)
                return r;
        Rest rest{{pair.places[0].angle, pair.places[1].angle}, {}, {}};
        std::array<std::vector<int>, 2> near;
        for (size_t j = 0; j < 2; j++) {
            std::vector<int> all(size_t(first.file.count()));
            for (int i = 0; i < first.file.count(); i++)
                all[size_t(i)] = i;
            const auto off = [&](int i) { return apart(first.file.at(i).angle, rest.angles[j]); };
            std::stable_sort(all.begin(), all.end(), [&](int a, int b) { return off(a) < off(b); });
            for (int i : all)
                if (off(i) < kNear && near[j].size() < size_t(kRestReadings))
                    near[j].push_back(i);
        }
        for (size_t k = 0; k < std::min(near[0].size(), near[1].size()) && !stopped(); k++) {
            RadiographVisit visit;
            visit.view = view;
            for (size_t j = 0; j < 2; j++) {
                visit.pictures[j] = picture(first.file, near[j][k], first.empty);
                visit.places[j] = placeOf(first.file.at(near[j][k]));
            }
            const RadiographReading reading = measure(visit);
            if (reading.trouble.isEmpty())
                rest.readings.push_back(reading);
            else
                rest.trouble = reading.trouble;
        }
        rests.push_back(rest);
        return rests.size() - 1;
    };

    double squares = 0;
    int free = 0;
    std::vector<size_t> counted;
    for (int v = 0; v < visits.size(); v++) {
        const double share = 0.1 + 0.9 * v / double(visits.size());
        say(share, QObject::tr("Visit %1 of %2").arg(v + 1).arg(visits.size()));
        RadiographReading reading;
        RadiographVisit visit;
        bool borrowed = false;
        for (size_t j = 0; j < 2 && reading.trouble.isEmpty(); j++) {
            const RadiographPlace &place = visits.at(v).places[j];
            RadiographFile file;
            reading.trouble = file.open(place.path);
            if (reading.trouble.isEmpty() && (place.picture >= file.count() || std::abs(file.at(place.picture).angle - place.angle) > 1e-3
                                              || file.at(place.picture).taken != place.taken))
                reading.trouble = QObject::tr("The file is no longer the one that was added.");
            if (!reading.trouble.isEmpty())
                break;
            if (file.width() != first.file.width() || file.height() != first.file.height()) {
                reading.trouble = QObject::tr("The visit's radiographs are not of the size of the scan's own.");
                break;
            }
            std::vector<float> empty;
            if (file.hasEmpty())
                empty = file.empty(&why);
            borrowed = borrowed || empty.empty();
            const ScannerView here = viewOf(file, place.picture);
            // ⚑ both pictures of a visit are held against the scan's distances, not only the last
            if (j == 0 || std::abs(here.source / view.source - 1) > std::abs(visit.view.source / view.source - 1))
                visit.view = here;
            visit.places[j] = placeOf(file.at(place.picture));
            visit.pictures[j] = picture(file, place.picture, empty.empty() ? first.empty : empty);
            if (visit.pictures[j].empty())
                reading.trouble = why;
        }
        const bool looked = reading.trouble.isEmpty();
        if (looked)
            reading = measure(visit);
        if (stopped())
            return refuse(QObject::tr("Stopped."));
        double atRest = std::numeric_limits<double>::quiet_NaN();
        // ⚑ a visit that was not found is held against the scan's own as well: where those are not either, it is not the visit
        if (reading.trouble.isEmpty() || looked) {
            say(share + 0.2 / double(visits.size()), QObject::tr("Visit %1 of %2: what the scan's own radiographs read").arg(v + 1).arg(visits.size()));
            const size_t which = restFor(visits.at(v));
            if (stopped())
                return refuse(QObject::tr("Stopped."));
            const std::vector<RadiographReading> &all = rests[which].readings;
            // ⚑ no radiographs of its own there is one thing, and radiographs that cannot be read another
            if (all.empty() && !rests[which].trouble.isEmpty())
                reading.trouble = QObject::tr("The scan's own radiographs could not be measured in these directions either. The size of the scan's voxels may "
                                              "not be %1 micrometers. If it is: %2").arg(result.voxelUm, 0, 'g', 5).arg(rests[which].trouble);
            if (reading.trouble.isEmpty() && !all.empty()) {
                atRest = 0;
                for (const RadiographReading &r : all)
                    atRest += r.strain / double(all.size());
                // ⚑ a voxel size that is wrong still gives a strain, and one that looks right
                if (std::abs(atRest) > kMostAtRest)
                    return refuse(QObject::tr("The scan's own radiographs read a strain of %1 % where there was none. The size of the scan's voxels is "
                                              "probably not %2 micrometers.").arg(percent(atRest, 2)).arg(result.voxelUm, 0, 'g', 5));
                if (std::find(counted.begin(), counted.end(), which) == counted.end()) {
                    counted.push_back(which);
                    for (const RadiographReading &r : all)
                        squares += (r.strain - atRest) * (r.strain - atRest);
                    free += int(all.size()) - 1;
                    result.restReadings += int(all.size());
                }
                reading.strain -= atRest;
                for (const RadiographReading &r : all) {
                    reading.acrossX -= r.acrossX / double(all.size());
                    reading.acrossY -= r.acrossY / double(all.size());
                }
                for (size_t h = 0; h < reading.heights.size(); h++)
                    for (const RadiographReading &r : all) {
                        const double part = 1 / double(all.size());
                        reading.heights[h].along -= part * r.heights[h].along;
                        reading.heights[h].x -= part * r.heights[h].x;
                        reading.heights[h].y -= part * r.heights[h].y;
                        reading.heights[h].widerX -= part * r.heights[h].widerX;
                        reading.heights[h].widerY -= part * r.heights[h].widerY;
                    }
            }
        }
        result.visits << reading;
        result.atRest << atRest;
        result.borrowedEmpty << borrowed;
    }
    result.scatter = free > 0 ? std::sqrt(squares / free) : 0;
    say(1, {});
    return result;
}

QString radiographReport(const RadiographSeriesResult &result)
{
    if (!result.trouble.isEmpty())
        return result.trouble;
    QStringList said;
    int read = 0, borrowed = 0, noRest = 0;
    for (int v = 0; v < result.visits.size(); v++) {
        const RadiographReading &r = result.visits.at(v);
        if (!r.trouble.isEmpty()) {
            said << QObject::tr("Visit %1 has no reading. %2").arg(v + 1).arg(r.trouble);
            continue;
        }
        read++;
        borrowed += result.borrowedEmpty.at(v);
        noRest += !std::isfinite(result.atRest.at(v));
        QString line = QObject::tr("Visit %1: strain %2 %, along the middle of the specimen between slices %3 and %4 of the scan.")
                           .arg(v + 1).arg(percent(r.strain)).arg(r.from, 0, 'f', 0).arg(r.to, 0, 'f', 0);
        // worth saying where it is more than what cannot be told anyway
        if (r.across() > std::max(2e-4, 3 * result.scatter))
            line += QLatin1Char(' ') + QObject::tr("It bent: strain differs by %1 % between its outermost edges.").arg(percent(r.across(), 2));
        if (r.notFound > 0)
            line += QLatin1Char(' ') + QObject::tr("%1 of %2 heights were not found again; their neighbors speak for them.").arg(r.notFound).arg(r.heights.size());
        said << line;
    }
    if (read > 0 && result.scatter > 0)
        said << QObject::tr("The scan's own radiographs, measured %1 times as if they were a visit, scatter by %2 % of strain. That is the least a "
                            "reading is uncertain by: what taking the specimen out and putting it back adds is not in it.")
                    .arg(result.restReadings).arg(percent(result.scatter));
    else if (read > 0)
        said << QObject::tr("How uncertain a reading is cannot be told: the scan has too few radiographs of its own in the visits' directions.");
    if (noRest > 0 && result.scatter > 0)
        said << QObject::tr("For %1 visits the scan has no radiographs in their directions, so what those directions read at rest is not taken off.").arg(noRest);
    if (borrowed > 0)
        said << QObject::tr("For %1 visits the scan's own picture without a specimen was used, since theirs held none.").arg(borrowed);
    said << QObject::tr("The scan's shadow lay %1 pixels off its own radiographs across and %2 along, once the scanner's axis was found.")
                .arg(result.axis.leftAcross, 0, 'f', 2).arg(result.axis.leftAlong, 0, 'f', 2);
    said << QObject::tr("Two shadows do not show the inside: there is a figure for each height and none for each point.");
    return said.join(QLatin1Char('\n'));
}

Series radiographCurve(const RadiographSeriesResult &result)
{
    Series curve;
    curve.scans = curve.visits = true;
    curve.name = QObject::tr("Strain along the specimen");
    curve.quantity = QObject::tr("Strain along the specimen");
    curve.unit = QStringLiteral("dimensionless");
    for (int v = 0; v < result.visits.size(); v++) {
        SeriesPoint point;
        point.frame = v + 1;
        point.measured = result.visits.at(v).trouble.isEmpty();
        point.value = point.measured ? result.visits.at(v).strain : 0.0;
        curve.points << point;
    }
    return curve;
}

QString radiographTable(const RadiographSeriesResult &result)
{
    QString text;
    QTextStream out(&text);
    const QStringList lines = radiographReport(result).split(QLatin1Char('\n'));
    for (const QString &line : lines)
        out << "# " << line << '\n';
    out << "# voxel_um: " << result.voxelUm << "\n# strain_scatter: " << result.scatter << '\n';
    out << "visit,file,time_s,force_N,strain,strain_across,strain_at_rest,height_slice,along_mm,x_mm,y_mm,wider_x,wider_y\n";
    const auto maybe = [](const std::optional<double> &v) { return v ? QString::number(*v, 'g', 10) : QString(); };
    for (int v = 0; v < result.visits.size(); v++) {
        const RadiographReading &r = result.visits.at(v);
        const RadiographPair &pair = result.pairs.at(v);
        const QString start = QStringLiteral("%1,\"%2\",%3,%4,").arg(v + 1).arg(pair.name().replace(QLatin1Char('"'), QStringLiteral("\"\"")), maybe(pair.seconds), maybe(pair.newtons));
        if (!r.trouble.isEmpty()) {
            out << start << ",,,,,,,,\n";       // ⚑ empty and never zero
            continue;
        }
        const double mm = result.voxelUm / 1000;
        for (const HeightReading &h : r.heights)
            out << start << r.strain << ',' << r.across() << ',' << (std::isfinite(result.atRest.at(v)) ? QString::number(result.atRest.at(v)) : QString()) << ','
                << h.height << ',' << h.along * mm << ',' << h.x * mm << ',' << h.y * mm << ',' << h.widerX << ',' << h.widerY << '\n';
    }
    return text;
}
