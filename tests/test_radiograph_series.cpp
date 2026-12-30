// From files to a curve: a scan with air round it, the radiographs it was made from, and visits, all written here. The
// specimen and its radiographs come from shadow_photos.h, by formula.
//
// NEGATIVE CHECKS (2026-12-30), each turned a case here red: what is read at rest not taken off, of the strain and of the bending;
// a wrong voxel size not noticed; the reading at rest made anew for each visit, or from any direction; directions counted
// past a full turn; another file in a visit's place; the scan's distances taken for the visit's; the difference of
// two pictures measured; the visit's own empty picture not used; no reading written as zero; the material cut too close;
// the scan's own radiographs that cannot be measured taken for none being there; a visit not found not held against them, so
// that a wrong voxel size was put down to the specimen.

#include "core/RadiographSeries.h"
#include "radiograph_files.h"

#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace radiograph_files;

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
        m_scan = scanInAir(m_blobs);
        m_own = write("own.txrm", ownShots());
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
            // thinner by a third of what it is longer
            for (const HeightReading &h : r.visits[v].heights)
                QVERIFY2(std::abs((h.widerX + h.widerY) / 2 + right[v] / 3) < 4e-3, qPrintable(QStringLiteral("%1 %2").arg(h.widerX).arg(h.widerY)));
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

    // The scan's own are of a bar with nothing to follow in these directions; the visit's are not. It used to be given a strain
    // with nothing taken off, as if the scan had none there.
    void a_visit_is_not_read_where_the_scans_own_radiographs_cannot_be()
    {
        std::vector<Shot> shots = ownShots();
        for (Shot &shot : shots)
            if (std::abs(shot.angle - 111.5) < 2)       // carried far out of the picture
                shot.moved = [](const cv::Vec3d &p) { return p + cv::Vec3d(0, 0, 900); };
        const RadiographSeriesResult r = measureRadiographSeries(m_scan, write("far.txrm", shots), {visit("q.txrm", 0.004)}, m_settings, 8);
        QCOMPARE(r.trouble, QString());
        QVERIFY2(r.visits[0].trouble.contains("own radiographs could not be measured"), qPrintable(radiographReport(r)));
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

    // So far off nothing is found again, not even in the scan's own radiographs, and it was put down to the specimen.
    void a_voxel_size_far_off_is_not_blamed_on_the_specimen()
    {
        const RadiographPair p = visit("r.txrm", 0.004);
        m_settings.voxelUm = 1.05 * kVoxelUm;
        const RadiographSeriesResult r = measureRadiographSeries(m_scan, m_own, {p}, m_settings, 8);
        m_settings.voxelUm = kVoxelUm;
        const QString said = radiographReport(r);
        QVERIFY2(said.contains("voxels") && said.contains("4.2 micrometers"), qPrintable(said));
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
