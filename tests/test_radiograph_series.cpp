// From files to a curve: a scan with air round it, the radiographs it was made from, and visits, all written here. The
// specimen and its radiographs come from shadow_photos.h, by formula.
//
// NEGATIVE CHECKS (2026-12-30), each turned a case here red: what is read at rest not taken off, of the strain and of the bending;
// a wrong voxel size not noticed; the reading at rest made anew for each visit, or from any direction; directions counted
// past a full turn; another file in a visit's place; the scan's distances taken for the visit's; the difference of
// two pictures measured; the visit's own empty picture not used; no reading written as zero; the material cut too close.

#include "compound_writer.h"
#include "core/RadiographSeries.h"
#include "shadow_photos.h"

#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace shadow_photos;

namespace {

constexpr double kVoxelUm = 4;
constexpr float kEmpty = 40000;
constexpr int kBefore[2] = {23, 31};        // air round the material in the scan

struct Shot { double angle; Moved moved = still; };

struct Kind { bool empty = true; double source = kSource; double odd = 0; bool difference = false; };

QByteArray file(const std::vector<Blob> &blobs, const std::vector<Shot> &shots, const Kind &kind)
{
    using namespace compound_writer;
    Contents c;
    const auto each = [&](const std::function<float(size_t)> &f) {
        QByteArray raw(qsizetype(shots.size()) * 4, 0);
        for (size_t i = 0; i < shots.size(); i++)
            put(raw, qint64(i) * 4, f(i));
        return raw;
    };
    // a detector is not even: each pixel has its own share, the same in the picture without a specimen
    const auto share = [](int i) { return 1.f + 0.2f * float((i * 7919) % 101) / 101.f; };
    c["ImageInfo/ImageWidth"] = whole(kWidth);
    c["ImageInfo/ImageHeight"] = whole(kHeight);
    c["ImageInfo/NoOfImages"] = c["ImageInfo/ImagesTaken"] = whole(int(shots.size()));
    c["ImageInfo/DataType"] = whole(10);
    c["ImageInfo/Angles"] = each([&](size_t i) { return float(shots[i].angle); });
    c["ImageInfo/StoRADistance"] = each([&](size_t) { return float(-kind.source * kVoxelUm / 1000); });
    c["ImageInfo/DtoRADistance"] = each([](size_t) { return 9.f; });
    c["ImageInfo/PixelSize"] = numbers({float(kPixel * kVoxelUm)});
    c["Alignment/X-Shifts"] = each([](size_t i) { return 0.5f * float(i % 7); });
    c["Alignment/Y-Shifts"] = each([](size_t i) { return -0.75f * float(i % 5); });
    QByteArray empty(kWidth * kHeight * 4, 0);
    for (int i = 0; i < kWidth * kHeight; i++)
        put(empty, 4 * i, kEmpty * share(i));
    for (size_t s = 0; s < shots.size(); s++) {
        const ViewPlace place{double(float(shots[s].angle)) * M_PI / 180, 0.5 * double(s % 7), -0.75 * double(s % 5)};
        const std::vector<float> deep = radiograph(blobs, shots[s].moved, place, unsigned(100 * shots[s].angle + 9000 + kind.odd));
        QByteArray raw(kWidth * kHeight * 4, 0);
        for (int i = 0; i < kWidth * kHeight; i++)
            put(raw, 4 * i, kEmpty * share(i) * std::exp(-deep[size_t(i)] / 1500) - (kind.difference ? 20000.f : 0.f));
        c[QStringLiteral("ImageData1/Image%1").arg(s + 1)] = raw;
    }
    if (kind.empty) {
        c["ReferenceData/Image"] = empty;
        c["ReferenceData/DataType"] = whole(10);
    }
    return compound(c, 4096);
}

Moved stretched(double by)
{
    return [by](const cv::Vec3d &p) { return cv::Vec3d(p[0] * (1 - by / 3) + 2.5, p[1] * (1 - by / 3) - 1.5, p[2] * (1 + by) + 3); };
}

} // namespace

class TestRadiographSeries : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    const std::vector<Blob> m_blobs = specimen(4);
    Volume m_scan;
    QString m_own;
    RadiographSeriesSettings m_settings;

    QString write(const QString &name, const std::vector<Shot> &shots, const Kind &kind = {})
    {
        const QString path = m_dir.filePath(name);
        const QByteArray bytes = file(m_blobs, shots, kind);
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
            qFatal("cannot write");
        return path;
    }
    RadiographPair pair(const QStringList &paths)
    {
        RadiographPair p;
        const QString why = radiographPair(paths, &p);
        if (!why.isEmpty())
            qFatal("%s", qPrintable(why));
        return p;
    }
    RadiographPair visit(const QString &name, double by, double first = 20, double second = 112, const Kind &kind = {})
    {
        return pair({write(name, {{first, stretched(by)}, {second, stretched(by)}}, kind)});
    }

private slots:
    void initTestCase()
    {
        m_settings.voxelUm = kVoxelUm;
        const Matter m = scanOf(m_blobs);
        m_scan = Volume::of(kX + kBefore[0] + 14, kY + kBefore[1] + 9, kZ, {});
        std::mt19937 dice(2);
        const VolumeRecord &r = m_scan.record();
        for (int z = 0; z < r.z; z++)
            for (int y = 0; y < r.y; y++)
                for (int x = 0; x < r.x; x++) {
                    const int i = x - kBefore[0], j = y - kBefore[1];
                    const bool in = i >= 0 && j >= 0 && i < kX && j < kY;
                    m_scan.set(x, y, z, 500 + float(dice() % 9) + (in ? 20 * m.much[(size_t(z) * kY + size_t(j)) * kX + size_t(i)] : 0.f));
                }
        std::vector<Shot> shots;
        for (double angle = -30; angle < 150; angle += 13)
            shots.push_back({angle});
        for (double angle : {18.5, 19.25, 21., 21.5, 110., 111.25, 112.5, 113.})
            shots.push_back({angle});
        m_own = write("own.txrm", shots);
    }

    void the_material_is_found_in_the_air_round_it()
    {
        const auto [from, size] = materialWithin(m_scan);
        // the blobs' middles span 38 by 24 round the middle of theirs
        QVERIFY(from[0] <= kBefore[0] + 11 && from[0] > 0 && from[0] + size[0] >= kBefore[0] + kX - 11 && from[0] + size[0] <= m_scan.record().x);
        QVERIFY(from[1] <= kBefore[1] + 11 && from[1] > 8 && from[1] + size[1] >= kBefore[1] + kY - 11);
        QVERIFY(from[2] == 0 && size[2] == kZ);
    }

    void strain_by_visit_and_how_far_it_can_be_trusted()
    {
        QStringList stages;
        const QVector<RadiographPair> visits{visit("a.txrm", 0.002), visit("b.xrm", 0.009, 20.5, 111.5, {false}), visit("c.txrm", 0.02, -339.5)};       // the same direction, a turn on
        const RadiographSeriesResult r = measureRadiographSeries(m_scan, m_own, visits, m_settings, 8, [&](double, const QString &s) { stages << s; });
        const QString said = radiographReport(r);
        qInfo().noquote() << said;
        QVERIFY2(r.trouble.isEmpty() && r.visits.size() == 3, qPrintable(r.trouble));
        for (int v = 0; v < 3; v++) {
            const double right[] = {0.002, 0.009, 0.02};
            QVERIFY2(std::abs(r.visits[v].strain - right[v]) < 2e-4, qPrintable(said));
            // what lies below a quarter of the material is taken for air, and these blobs have soft edges
            QVERIFY2(std::abs(r.atRest[v]) < 5e-4, qPrintable(QString::number(r.atRest[v])));
            QVERIFY2(r.visits[v].across() < 2e-4, qPrintable(QString::number(r.visits[v].across())));
        }
        // what the first pair of directions reads at rest is off by more than its readings scatter, so it has to be taken off
        const RadiographSeriesResult own = measureRadiographSeries(m_scan, m_own, {pair({write("p.txrm", {{20}, {112}})})}, m_settings, 8);
        qInfo() << "a visit at rest" << own.visits[0].strain << "taken off" << own.atRest[0] << "scatter" << own.scatter;
        QVERIFY(std::abs(own.visits[0].strain) < 5e-5 && std::abs(own.atRest[0]) > 6e-5);
        QCOMPARE(r.restReadings, 4);        // once for all three, whose directions are the same
        QVERIFY(r.scatter > 0 && r.scatter < 1e-4);
        QCOMPARE(r.borrowedEmpty, (QVector<bool>{false, true, false}));
        QVERIFY(!said.contains("It bent"));
        QVERIFY(said.contains("Visit 2: strain 0.") && said.contains("measured 4 times") && said.contains("For 1 visits the scan's own picture without"));
        QVERIFY(stages.contains("Visit 2 of 3"));

        const Series curve = radiographCurve(r);
        QVERIFY(curve.points.size() == 3 && curve.scans && curve.points[2].frame == 3 && curve.points[2].value == r.visits[2].strain);
        const QStringList table = radiographTable(r).split('\n', Qt::SkipEmptyParts).filter(QRegularExpression("^[^#]"));
        QCOMPARE(table.size(), 1 + 3 * 9);
        for (const QString &line : table)
            QCOMPARE(line.count(','), table.first().count(','));
    }

    void a_visit_that_cannot_be_read_costs_only_itself()
    {
        QVector<RadiographPair> visits{visit("d.txrm", 0.004), visit("e.txrm", 0.004, 20, 112, {true, kSource * 1.002}), visit("f.xrm", 0.004, 20, 112, {false, kSource, 0, true}),
                                       visit("g.txrm", 0.004), visit("h.txrm", 0.004, 65, 160)};
        write("g.txrm", {{70, still}, {160, still}});       // another file in its place
        const RadiographSeriesResult r = measureRadiographSeries(m_scan, m_own, visits, m_settings, 8);
        QCOMPARE(r.trouble, QString());
        QVERIFY(r.visits[0].trouble.isEmpty() && std::abs(r.visits[0].strain - 0.004) < 2e-4);
        QVERIFY2(r.visits[1].trouble.contains("stood elsewhere"), qPrintable(r.visits[1].trouble));
        QVERIFY2(r.visits[2].trouble.contains("difference of two pictures"), qPrintable(r.visits[2].trouble));
        QVERIFY2(r.visits[3].trouble.contains("no longer the one"), qPrintable(r.visits[3].trouble));
        // measured, but the scan has none at 160 degrees to say what that reads at rest
        QVERIFY(r.visits[4].trouble.isEmpty() && !std::isfinite(r.atRest[4]));
        QVERIFY(radiographReport(r).contains("For 1 visits the scan has no radiographs in their directions"));
        const Series curve = radiographCurve(r);
        QVERIFY(curve.points[0].measured && !curve.points[1].measured && !curve.points[3].measured);
        const QStringList table = radiographTable(r).split('\n', Qt::SkipEmptyParts).filter(QRegularExpression("^[^#]"));
        for (const QString &line : table)
            QCOMPARE(line.count(','), table.first().count(','));
        QCOMPARE(table.size(), 1 + 9 + 3 + 9);
    }

    void the_two_pictures_of_a_visit_are_those_nearest_a_right_angle_apart()
    {
        const RadiographPair one = pair({write("i.txrm", {{10}, {40}, {355}, {102}})});
        QVERIFY(one.places[0].picture == 0 && one.places[1].picture == 3);      // 92 and not 93 by 355 and 262
        const QString a = write("j.xrm", {{15}}), b = write("k.xrm", {{-73}});
        const RadiographPair two = pair({a, b});
        QVERIFY(two.places[0].path == a && two.places[1].path == b && two.name() == "j.xrm, k.xrm");
        RadiographPair none;
        QVERIFY(radiographPair({a}, &none).contains("needs two radiographs"));
        QVERIFY(radiographPair({a, write("l.xrm", {{200}})}, &none).contains("same direction"));
        QVERIFY(radiographPair({m_dir.filePath("none.txrm")}, &none).contains("cannot be opened"));
    }

    // The file says how large a pixel is, 3.6; the scan was made with voxels of 4.
    void a_wrong_voxel_size_is_told_by_the_scans_own_radiographs()
    {
        const RadiographPair p = visit("o.txrm", 0.004);
        for (double size : {0.0, 4.02}) {
            m_settings.voxelUm = size;
            const RadiographSeriesResult r = measureRadiographSeries(m_scan, m_own, {p}, m_settings, 8);
            QVERIFY2(r.trouble.contains("probably not") && r.visits.isEmpty(), qPrintable(r.trouble));
        }
        m_settings.voxelUm = kVoxelUm;
    }

    void a_run_can_be_stopped_and_a_scan_without_its_empty_picture_is_refused()
    {
        const std::atomic<bool> stop{true};
        const RadiographPair p = visit("m.txrm", 0.004);
        QCOMPARE(measureRadiographSeries(m_scan, m_own, {p}, m_settings, 8, {}, &stop).trouble, QStringLiteral("Stopped."));
        const QString bare = write("n.txrm", {{0}, {30}, {60}, {90}, {120}}, {false});
        QVERIFY(measureRadiographSeries(m_scan, bare, {p}, {}, 8).trouble.contains("no picture without a specimen"));
    }
};

QTEST_GUILESS_MAIN(TestRadiographSeries)
#include "test_radiograph_series.moc"
