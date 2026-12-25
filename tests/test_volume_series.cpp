// Several scans of one specimen, each against the first, with the movement in every one
// known exactly.
//
// NEGATIVE CHECKS (2026-12-25), each turned a case here red: no start from the scan
// before; the movement of the last step alone; a point looked for in a later scan where
// it was in the first; the noise floor of the last step alone; the scan followed from
// never moved on; steps not added up; a scan of nothing gone on from; a series ended by
// a file that cannot be read; a step preferred whatever its floor; the third volume left
// out of the memory; an average over whichever points are left; a poor scan holding the others
// to its few points; a film by number, or in seconds, whatever the times; scans not padded;
// the steps not in the file.
// Not caught: a cube partly outside a later scan let through, which the engine refuses
// itself; the scan followed from moved on for a handful of points; the start for a step
// from an older scan, which the search finds without.
#include "core/VolumeExport.h"
#include "core/VolumePair.h"
#include "core/VolumeSeries.h"
#include "volume_scans.h"

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QTemporaryDir>

#include <opencv2/core.hpp>

#include <QtTest>

namespace {

// ⚑ Minutes each there, over the same lines as a_scan_that_shows_nothing_costs_that_scan_only.
// What these two add is about numbers, which the ordinary build answers.
#ifdef SURVIEW_MEMORY_CHECKED
#define SKIP_WHERE_MEMORY_IS_CHECKED QSKIP("Numbers, not memory: the ordinary build runs it.")
#else
#define SKIP_WHERE_MEMORY_IS_CHECKED
#endif

constexpr std::array<int, 3> kSize{76, 70, 66};
constexpr Place kMiddle{37, 34, 32};

VolumeSettings settings()
{
    VolumeSettings s;
    s.subsetRadius = 12;
    s.step = 10;
    s.strainRadius = 31;
    return s;
}

// Where matter of the first scan is in one of the others: no term alike.
struct Flow
{
    cv::Matx33d f = cv::Matx33d::eye();
    cv::Vec3d shift;

    Place to(Place p) const
    {
        const cv::Vec3d q = f * cv::Vec3d(p[0] - kMiddle[0], p[1] - kMiddle[1], p[2] - kMiddle[2]) + shift;
        return {q[0] + kMiddle[0], q[1] + kMiddle[1], q[2] + kMiddle[2]};
    }
    Place from(Place q) const
    {
        const cv::Vec3d p = f.inv() * (cv::Vec3d(q[0] - kMiddle[0], q[1] - kMiddle[1], q[2] - kMiddle[2]) - shift);
        return {p[0] + kMiddle[0], p[1] + kMiddle[1], p[2] + kMiddle[2]};
    }
};
Flow flow(double t)
{
    return {cv::Matx33d(1 + 0.012 * t, -0.021 * t, 0.004 * t, 0.017 * t, 1 - 0.006 * t, -0.009 * t, -0.005 * t, 0.013 * t, 1 + 0.005 * t),
            cv::Vec3d(0.83 * t, -0.47 * t, 0.36 * t)};
}

// Material that turns, bit by bit, into something else while it moves: `aged` degrees on,
// it correlates with what it was by the cosine.
Volume agedScan(const Flow &flow, double aged, std::array<int, 3> size = kSize)
{
    static const SimulatedMaterial one(7, 4, 6), other(8, 4, 6);
    const double a = std::cos(aged * M_PI / 180), b = std::sin(aged * M_PI / 180);
    Volume volume = Volume::of(size[0], size[1], size[2], QStringLiteral("aged"));
#pragma omp parallel for
    for (int z = 0; z < size[2]; z++)
        for (int y = 0; y < size[1]; y++)
            for (int x = 0; x < size[0]; x++) {
                const Place p = flow.from({double(x), double(y), double(z)});
                volume.set(x, y, z, float(a * (one.at(p[0], p[1], p[2]) - 1000) + b * (other.at(p[0], p[1], p[2]) - 1000)));
            }
    return volume;
}

VolumeLoad from(const QVector<Volume> &scans)
{
    return [scans](int i, QString *) { return scans.at(i); };
}

double worst(const VolumeResult &r, const Flow &flow)
{
    double most = 0;
    for (const VolumePoint &p : r.points) {
        if (!p.solved)
            continue;
        const Place q = flow.to({p.x, p.y, p.z});
        most = std::max({most, std::abs(p.x + p.u - q[0]), std::abs(p.y + p.v - q[1]), std::abs(p.z + p.w - q[2])});
    }
    return most;
}

const VolumePoint &middle(const VolumeResult &r)
{
    return r.points.at(r.index(r.grid.count[0] / 2, r.grid.count[1] / 2, r.grid.count[2] / 2));
}

// Whether a point's cube, stretched and turned a little, was in the volume in each scan.
bool staysInside(const VolumePoint &p, int scans)
{
    for (int i = 1; i <= scans; i++) {
        const Place q = flow(i).to({p.x, p.y, p.z});
        for (size_t d = 0; d < 3; d++)
            if (q[d] < 16 || q[d] > kSize[d] - 17)
                return false;
    }
    return true;
}

} // namespace

class TestVolumeSeries : public QObject
{
    Q_OBJECT

private slots:
    void two_movements_one_after_the_other_are_one_with_the_slopes_of_both()
    {
        const Flow a = flow(3.1), b{cv::Matx33d(0.97, 0.04, -0.08, 0.02, 1.06, 0.03, 0.07, -0.05, 1.01), cv::Vec3d(1.5, -2.5, 0.75)};
        // read at a place of its own, away from what both turn about
        const Place p{44, 21, 39};
        const auto at = [](const Flow &flow, Place p) {
            const Place q = flow.to(p);
            opencorr::DeformationVector3D d{};
            d.u = float(q[0] - p[0]); d.v = float(q[1] - p[1]); d.w = float(q[2] - p[2]);
            float *rows[3] = {&d.ux, &d.vx, &d.wx};
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    rows[i][j] = float(flow.f(i, j) - (i == j));
            return d;
        };
        const auto both = onward(at(a, p), at(b, a.to(p)));
        const Flow whole{b.f * a.f, b.f * a.shift + b.shift};
        const auto truth = at(whole, p);
        QVERIFY(std::abs(both.u - truth.u) < 1e-4 && std::abs(both.v - truth.v) < 1e-4 && std::abs(both.w - truth.w) < 1e-4);
        for (const auto &[one, other] : {std::pair{&both.ux, &truth.ux}, {&both.vx, &truth.vx}, {&both.wx, &truth.wx}})
            for (int j = 0; j < 3; j++)
                QVERIFY(std::abs(one[j] - other[j]) < 1e-5);
    }

    void scans_the_first_one_still_finds_are_measured_against_it_alone()
    {
        const Volume first = agedScan({}, 0);
        const QVector<Volume> scans{agedScan(flow(1), 0), agedScan(flow(2), 0)};
        const auto results = measureVolumeSeries(first, 2, from(scans), settings());
        QCOMPARE(results.size(), 2);
        for (int i = 0; i < 2; i++) {
            const VolumeResult alone = measureVolume(first, scans.at(i), settings());
            QVERIFY(alone.solved > 60);
            QCOMPARE(results.at(i).solved, alone.solved + results.at(i).stepped);
            // half a voxel can be enough to bring a cube at the side back into the volume
            QVERIFY(results.at(i).stepped < 15);
            QVERIFY(worst(results.at(i), flow(i + 1)) < 0.01);
            for (int n = 0; n < alone.points.size(); n++) {
                if (!alone.points.at(n).solved)
                    continue;
                QCOMPARE(results.at(i).points.at(n).steps, 0);
                QCOMPARE(results.at(i).points.at(n).u, alone.points.at(n).u);
                QCOMPARE(results.at(i).points.at(n).noise, alone.points.at(n).noise);
            }
        }
    }

    void material_that_changes_past_recognition_is_followed_through_the_scans_between()
    {
        SKIP_WHERE_MEMORY_IS_CHECKED;
        const Volume first = agedScan({}, 0);
        QVector<Volume> scans;
        for (int i = 1; i <= 4; i++)
            scans << agedScan(flow(i), 22 * i);
        // the last looks nothing like the first
        QVERIFY(measureVolume(first, scans.last(), settings()).solved < 10);

        const auto results = measureVolumeSeries(first, 4, from(scans), settings());
        QCOMPARE(results.size(), 4);
        const VolumeResult &last = results.last();
        int stayed = 0;
        for (const VolumePoint &p : last.points) {
            if (!staysInside(p, 4))
                continue;
            stayed++;
            QVERIFY(p.solved);
            QVERIFY(p.steps > 0);
        }
        QVERIFY(stayed > 30);
        QCOMPARE(last.stepped, last.solved);
        // Other matter in the same place pulls at the answer: a few hundredths of a voxel
        // for each scan, where the specimen moved by five.
        QVERIFY2(worst(last, flow(4)) < 0.4, qPrintable(QString::number(worst(last, flow(4)))));
        // strain is of the whole way, at the first scan's places
        const cv::Matx33d f = flow(4).f, e = 0.5 * (f.t() * f - cv::Matx33d::eye());
        const double truth[6] = {e(0, 0), e(1, 1), e(2, 2), e(0, 1), e(1, 2), e(2, 0)};
        double mean[6] = {}, fitted = 0;
        for (const VolumePoint &p : last.points) {
            if (!p.strainFitted)
                continue;
            fitted++;
            for (size_t c = 0; c < 6; c++)
                mean[c] += double(p.strain[c]);
        }
        QVERIFY(fitted > 30);
        for (size_t c = 0; c < 6; c++)
            QVERIFY2(std::abs(mean[c] / fitted - truth[c]) < 0.004, qPrintable(QString::number(mean[c] / fitted - truth[c])));
        QVERIFY(volumeReport(last).contains("followed from a later one"));

        VolumeSettings straight = settings();
        straight.throughScans = false;
        QVERIFY(measureVolumeSeries(first, 4, from(scans), straight).last().solved < 10);
    }

    void as_few_scans_between_as_will_do_and_the_first_again_when_it_serves()
    {
        SKIP_WHERE_MEMORY_IS_CHECKED;
        const Volume first = agedScan({}, 0);
        QVector<Volume> scans;
        for (int i = 1; i <= 8; i++)
            scans << agedScan(flow(0.3 * i), 11 * i);
        scans << agedScan(flow(2), 0);      // back to what it was
        const auto results = measureVolumeSeries(first, 9, from(scans), settings());
        QVector<int> steps;
        for (const VolumeResult &r : results) {
            QVERIFY(middle(r).solved);
            steps << middle(r).steps;
        }
        // never moved on, the older scan would end with 2, 3, 4
        QCOMPARE(steps, (QVector<int>{0, 0, 0, 1, 1, 2, 2, 2, 0}));
        // the errors of every scan it went through are in the floor
        QVERIFY(middle(results.at(7)).noise > middle(results.at(1)).noise * 1.5f);
        QVERIFY(worst(results.last(), flow(2)) < 0.01);
    }

    void grainy_scans_are_not_followed_through_each_other()
    {
        // Every scan correlates badly with every other, for its grain alone: another in
        // between would only add its own.
        const SimulatedMaterial material(7, 4, 6);
        const Volume first = scan(material, kSize, [](Place p) { return p; }, 220, 1);
        QVector<Volume> scans;
        for (int i = 1; i <= 2; i++)
            scans << scan(material, kSize, [i](Place q) { return flow(i).from(q); }, 220, unsigned(1 + i));
        const auto results = measureVolumeSeries(first, 2, from(scans), settings());
        const VolumePoint &p = middle(results.last());
        QVERIFY(p.solved && p.zncc < 0.9f);
        QCOMPARE(p.steps, 0);
        QVERIFY(worst(results.last(), flow(2)) < 0.1);
    }

    void a_scan_that_shows_nothing_costs_that_scan_only()
    {
        const Volume first = agedScan({}, 0);
        const Volume nothing = scan(SimulatedMaterial(99, 4, 6), kSize);
        const QVector<Volume> scans{agedScan(flow(1), 25), nothing, Volume(), agedScan(flow(2), 50), agedScan(flow(3), 75)};
        const VolumeLoad load = [&](int i, QString *why) {
            if (i == 2 && why)
                *why = QStringLiteral("it is gone");
            return scans.at(i);
        };
        QVector<int> told;
        const auto results = measureVolumeSeries(first, 5, load, settings(), {}, nullptr,
                                                 [&](int scan, const VolumeResult &r) {
                                                     told << scan;
                                                     QCOMPARE(r.failure.isEmpty(), scan != 2);
                                                 });
        QCOMPARE(told, (QVector<int>{0, 1, 2, 3, 4}));
        QVERIFY(results.at(1).solved < 15);
        QCOMPARE(results.at(2).failure, QStringLiteral("it is gone"));
        QVERIFY(middle(results.at(4)).solved);
        QCOMPARE(middle(results.at(4)).steps, 2);
        QVERIFY(worst(results.at(4), flow(3)) < 0.4);
    }

    void a_specimen_that_turns_further_in_every_scan_is_followed_past_what_a_search_reaches()
    {
        const auto turn = [](double degrees) {
            const double c = std::cos(degrees * M_PI / 180), s = std::sin(degrees * M_PI / 180);
            return Flow{cv::Matx33d(c, -s, 0, s, c, 0, 0, 0, 1), cv::Vec3d(1.2, -0.7, 0.4)};
        };
        const Volume first = agedScan({}, 0);
        QVector<Volume> scans;
        for (int i = 1; i <= 5; i++)
            scans << agedScan(turn(10 * i), 0);
        const auto results = measureVolumeSeries(first, 5, from(scans), settings());
        const VolumeResult &last = results.last();
        QVERIFY(middle(last).solved);
        QCOMPARE(middle(last).steps, 0);
        QVERIFY(last.solved > 8);      // the corners are turned out of the volume
        QVERIFY(worst(last, turn(50)) < 0.02);
    }

    void a_stopped_series_gives_what_it_had_and_says_where_it_was()
    {
        const Volume first = agedScan({}, 0);
        const QVector<Volume> scans{agedScan(flow(1), 0), agedScan(flow(2), 0), agedScan(flow(3), 0)};
        std::atomic<bool> stop{false};
        QStringList stages;
        const auto results = measureVolumeSeries(first, 3, from(scans), settings(),
            [&](qint64, qint64, const QString &stage) {
                stages << stage;
                if (stage.startsWith("Scan 2 of 3") && stage.endsWith("measuring"))
                    stop = true;
            }, &stop);
        QCOMPARE(results.size(), 2);
        QVERIFY(!results.first().cancelled);
        QVERIFY(results.last().cancelled);
        QVERIFY(results.last().solved < results.first().solved);
        QVERIFY(stages.first().startsWith("Scan 1 of 3"));
    }

    void a_curve_is_of_the_same_points_in_every_scan()
    {
        // three points, moving by hand: the middle one, which moves most, is lost at the end
        const auto made = [](std::array<double, 3> u, std::array<bool, 3> solved) {
            VolumeResult r;
            r.inSeries = true;
            r.settings.strain = false;
            r.grid.first = {10, 20, 30};
            r.grid.count = {3, 1, 1};
            r.grid.step = 5;
            for (int i = 0; i < 3; i++) {
                VolumePoint p;
                p.x = float(10 + 5 * i);
                p.y = 20;
                p.z = 30;
                p.u = float(u[size_t(i)]);
                p.solved = solved[size_t(i)];
                p.zncc = 1;
                r.points << p;
                r.solved += p.solved;
            }
            return r;
        };
        const QVector<VolumeResult> results{made({1, 5, 2}, {true, true, true}), made({0, 0, 0}, {false, true, false}),
                                            made({2, 9, 4}, {true, false, true})};
        QCOMPARE(volumeCommonPoints(results), 2);
        QStringList names;
        for (const Series &s : volumeCurves(results, {16, 0, 99})) {
            names << s.name;
            if (s.name == QStringLiteral("Movement along x, average")) {
                QCOMPARE(s.points.size(), 3);
                QCOMPARE(s.points.at(0).value, 1.5);        // not 8/3, which would fall to 3 for the loss alone
                QVERIFY(!s.points.at(1).measured);          // too few there to hold the others to
                QCOMPARE(s.points.at(2).value, 3.0);
                QCOMPARE(s.points.at(2).frame, 3);
                QCOMPARE(s.unit, QStringLiteral("voxels"));
                QVERIFY(seriesCsv(s).contains(QStringLiteral("scan,value\n1,1.5\n2,\n3,3\n")));
            }
            if (s.name == QStringLiteral("Movement along x at 15, 20, 30")) {
                QCOMPARE(s.points.at(0).value, 5.0);
                QVERIFY(s.points.at(1).measured);
                QVERIFY(!s.points.at(2).measured);
            }
        }
        QVERIFY(names.contains(QStringLiteral("Movement along x at 15, 20, 30")));
        QVERIFY(names.contains(QStringLiteral("Movement along x, average")));
        QVERIFY(volumeCurves({}, {}).isEmpty());
    }

    void a_saved_series_opens_as_a_film_in_seconds_with_what_was_said_of_each_scan()
    {
        QTemporaryDir dir;
        const Volume first = agedScan({}, 0);
        const QVector<Volume> scans{agedScan(flow(1), 22), Volume(), agedScan(flow(2), 44)};
        const auto results = measureVolumeSeries(first, 3, from(scans), settings());
        const VolumeScan reference{{}, 0.0, 2.5};
        QVector<VolumeScan> given{{{}, 3600.0, 10.0}, {{}, 7200.0, {}}, {{}, 86400.0, 10.5}};
        QString said;
        const QString path = dir.filePath("test.pvd");
        QCOMPARE(writeVolumeSeries(path, results, volumeTimes(reference, given), volumeForces(reference, given), {}, &said), QString());
        QVERIFY(QFileInfo::exists(dir.filePath("test_01.vtu")));
        QVERIFY(!QFileInfo::exists(dir.filePath("test_02.vtu")));       // nothing was measured in it
        QFile film(path);
        QVERIFY(film.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(film.readAll());
        QVERIFY(text.contains(QStringLiteral("timestep=\"86400\" part=\"0\" file=\"test_03.vtu\"")));
        QVERIFY(said.contains(QStringLiteral("Its time axis is in seconds")));

        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(dir.filePath("test_03.vtu").toLocal8Bit().constData());
        reader->Update();
        auto *data = reader->GetOutput()->GetFieldData();
        QCOMPARE(data->GetArray("scan_number")->GetTuple1(0), 3.0);
        QCOMPARE(data->GetArray("frame_time_s")->GetTuple1(0), 86400.0);
        QCOMPARE(data->GetArray("frame_force_N")->GetTuple1(0), 10.5);
        QCOMPARE(data->GetArray("reference_force_N")->GetTuple1(0), 2.5);
        auto *steps = reader->GetOutput()->GetPointData()->GetArray("scans_between");
        QVERIFY(steps);
        for (int i = 0; i < results.last().points.size(); i++)
            QCOMPARE(int(steps->GetTuple1(i)), results.last().points.at(i).steps);

        given[2].seconds = 100.0;       // earlier than the one before
        QCOMPARE(writeVolumeSeries(path, results, volumeTimes(reference, given), {}, {}, &said), QString());
        QVERIFY(said.contains(QStringLiteral("the scan's number")));
    }

    void the_memory_stated_counts_the_scan_points_are_followed_from()
    {
        VolumeSettings s;
        const VolumeRecord r = Volume::of(20, 30, 40, {}).record();
        QCOMPARE(volumeSeriesMemory(r, s) - volumeMemory(r, r), qint64(4 * 20 * 30 * 40));
        s.throughScans = false;
        QCOMPARE(volumeSeriesMemory(r, s), volumeMemory(r, r));
    }
};

QTEST_GUILESS_MAIN(TestVolumeSeries)
#include "test_volume_series.moc"
