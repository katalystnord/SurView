// A made-up long specimen, a cloud of soft blobs, moved by a known amount and photographed by formula: the radiographs come
// from where the blobs went, never from the program's own shadows or its own way of moving a scan.
//
// NEGATIVE CHECKS (2026-12-30), each turned a case here red: the bend not followed; the width not followed; strain over
// the length now and not then; the rough place the wrong way, along and across; one direction enough; a moved detector not
// noticed; another specimen measured; one round of five; the piece asked for forgotten; the sides' difference halved;
// the lean counted from where the middle was, which is how the bent case found that fault.
// So did, the same day: the likeness along the specimen never asked for; counted over whole quarters and not short pieces; and
// what looks the same further along not taken off (only by the grain leaning 0.08: at 0.02 and 0.05 it is refused either way).
// NOT caught: neighbors held a thousand times more firmly to a straight line. The curves here are gentle; the real bars are not.

#include "core/RadiographStrain.h"
#include "shadow_photos.h"

#include <QtTest>

#include <cmath>

namespace {

using namespace shadow_photos;

RadiographVisit visit(const std::vector<Blob> &blobs, const Moved &moved, double first = 20, double second = 112)
{
    RadiographVisit v;
    v.view = view();
    v.places = {ShotPlace{first * M_PI / 180, 1.5, -2}, ShotPlace{second * M_PI / 180, -2.25, 3}};
    for (size_t j = 0; j < 2; j++)
        v.pictures[j] = radiograph(blobs, moved, v.places[j], unsigned(5 + j));
    return v;
}

// Columns of blobs so close that nothing changes along them, as in wood or drawn plastic.
std::vector<Blob> smooth(double from, double to)
{
    std::vector<Blob> blobs;
    for (int c = 0; c < 9; c++)
        for (double z = from; z <= to; z += 3)
            blobs.push_back({{-14. + 3.5 * c, 9 * std::sin(2. * c), z}, 3, 12});
    return blobs;
}

// The scan's own noise, which is all a smooth bar's scan has to offer.
Matter grainy(const std::vector<Blob> &blobs)
{
    Matter m = scanOf(blobs);
    std::mt19937 dice(3);
    std::normal_distribution<float> some(0, 1.5f);
    for (float &v : m.much)
        v += v > 5 ? some(dice) : 0;
    return m;
}

} // namespace

class TestRadiographStrain : public QObject
{
    Q_OBJECT
    const std::vector<Blob> m_blobs = specimen(4);
    Matter m_scan;

    RadiographReading measure(const Moved &moved, const RadiographSettings &settings = {})
    {
        const RadiographReading r = measureRadiographs(m_scan, view(), axis(), visit(m_blobs, moved), settings, 8);
        QString said = QStringLiteral("%1 strain %2 % across %3 % match %4 %5 |").arg(r.trouble).arg(100 * r.strain).arg(100 * r.across()).arg(r.match[0]).arg(r.match[1]);
        for (const HeightReading &h : r.heights)
            said += QStringLiteral(" %1:%2,%3,%4").arg(h.height, 0, 'f', 0).arg(h.along, 0, 'f', 2).arg(h.x, 0, 'f', 2).arg(h.y, 0, 'f', 2);
        qInfo().noquote() << said;
        return r;
    }

private slots:
    void initTestCase() { m_scan = scanOf(m_blobs); }

    void what_did_not_move_did_not_stretch()
    {
        const RadiographReading r = measure(still);
        QVERIFY2(r.trouble.isEmpty(), qPrintable(r.trouble));
        QCOMPARE(r.heights.size(), size_t(9));
        QVERIFY(std::abs(r.strain) < 2e-4 && r.across() < 5e-4 && r.match[0] > 0.99 && r.match[1] > 0.99);
        for (const HeightReading &h : r.heights)
            QVERIFY(std::abs(h.along) < 0.05 && std::abs(h.x) < 0.05 && std::abs(h.y) < 0.05);
    }

    void a_specimen_put_back_nearer_the_source_did_not_stretch()
    {
        const RadiographReading r = measure([](const cv::Vec3d &p) { return p + cv::Vec3d(-4.4, 6.2, 9.3); });
        QVERIFY(r.trouble.isEmpty() && std::abs(r.strain) < 2e-4);
        for (const HeightReading &h : r.heights)
            QVERIFY(std::abs(h.along - 9.3) < 0.06 && std::abs(h.x + 4.4) < 0.06 && std::abs(h.y - 6.2) < 0.06);
    }

    // Twice as much in one half, thinner by a third of that.
    void an_uneven_stretch_is_read_where_it_was()
    {
        const auto along = [](double z) { return -5 + 0.02 * z + 0.00004 * z * z; };
        const RadiographReading r = measure([&](const cv::Vec3d &p) { return cv::Vec3d(p[0] * 0.993, p[1] * 0.993, p[2] + along(p[2])); });
        QVERIFY(r.trouble.isEmpty());
        for (const HeightReading &h : r.heights)
            QVERIFY2(std::abs(h.along - along(h.height - 129.5)) < 0.05, qPrintable(QString::number(h.height)));
        // over the piece, its middle's slope: that of the curve there
        const double middle = (r.from + r.to) / 2 - 129.5;
        QVERIFY(std::abs(r.strain - (0.02 + 0.00008 * middle)) < 1e-4);
        QVERIFY(std::abs(r.heights[4].widerX + 0.007) < 0.003 && std::abs(r.heights[4].widerY + 0.007) < 0.003);
        RadiographSettings low;
        low.from = 40, low.to = 110;
        const RadiographReading half = measure([&](const cv::Vec3d &p) { return cv::Vec3d(p[0] * 0.993, p[1] * 0.993, p[2] + along(p[2])); }, low);
        QVERIFY(std::abs(half.strain - (0.02 + 0.00008 * (75 - 129.5))) < 2e-4);
    }

    // One side of a bent bar is stretched and the other pressed together; its middle is neither.
    void a_bent_specimen_has_no_strain_in_its_middle_and_says_how_much_the_sides_differ()
    {
        const auto x = [](double z) { return 0.00016 * z * z; };
        const RadiographReading r = measure([&](const cv::Vec3d &p) { return cv::Vec3d(p[0] + x(p[2]), p[1], p[2] - p[0] * 0.00032 * p[2]); });
        QVERIFY(r.trouble.isEmpty());
        // ⚑ the middle of the material, which is not that of the scan
        const double off = r.middleX - (kX - 1) / 2.0;
        QVERIFY2(std::abs(r.strain + 0.00032 * off) < 1e-4, qPrintable(QStringLiteral("%1 at %2").arg(r.strain).arg(off)));
        for (const HeightReading &h : r.heights)
            QVERIFY(std::abs(h.x - x(h.height - 129.5)) < 0.12);
        const double wide = 0.00032 * 2 * 19;       // as wide as the blobs' middles; the material is a little wider
        QVERIFY2(r.across() > wide * 0.95 && r.across() < wide * 1.4, qPrintable(QStringLiteral("%1 of %2").arg(r.across()).arg(wide)));
    }

    // Its shadow fits perfectly wherever along the bar it is laid. Before this was asked, one read 17 per cent at rest.
    void a_bar_that_looks_the_same_all_along_is_refused()
    {
        const RadiographReading r = measureRadiographs(grainy(smooth(-180, 180)), view(), axis(), visit(smooth(-180, 180), still), {}, 8);
        QVERIFY2(r.match[0] > 0.98 && r.match[1] > 0.98, "it is no test if the shadows do not fit");
        QVERIFY2(r.trouble.contains("Too little in this specimen"), qPrintable(QStringLiteral("%1 %2 %3").arg(r.trouble).arg(r.lengthwise).arg(r.strain)));
        QVERIFY(r.strain == 0);
    }

    // Wood's grain is seldom upright. It then changes along the specimen, but moving it along looks like moving it aside. The most
    // askew read 20 per cent at rest, and passed before what looks the same further along was taken off.
    void grain_that_stands_askew_is_refused_too()
    {
        for (double lean : {0.02, 0.05, 0.08}) {
            std::vector<Blob> blobs = smooth(-180, 180);
            for (Blob &b : blobs)
                b.at[0] += lean * b.at[2];
            const RadiographReading r = measureRadiographs(grainy(blobs), view(), axis(), visit(blobs, still), {}, 8);
            qInfo() << lean << r.lengthwise << r.trouble;
            QVERIFY2(r.trouble.contains("Too little in this specimen"), qPrintable(QStringLiteral("%1 %2 %3").arg(r.trouble).arg(r.lengthwise).arg(r.strain)));
        }
    }

    // Three quarters of it can be followed, and the strain would still be told from the whole.
    void a_bar_with_nothing_to_follow_in_one_part_is_refused()
    {
        std::vector<Blob> blobs = smooth(-180, 180);
        for (const Blob &b : m_blobs)
            if (b.at[2] < 45)
                blobs.push_back(b);
        const RadiographReading r = measureRadiographs(grainy(blobs), view(), axis(), visit(blobs, still), {}, 8);
        QVERIFY2(r.trouble.contains("Too little in this specimen"), qPrintable(QStringLiteral("%1 %2 %3").arg(r.trouble).arg(r.lengthwise).arg(r.strain)));
        for (const Blob &b : m_blobs)
            if (b.at[2] >= 45)
                blobs.push_back(b);
        const RadiographReading all = measureRadiographs(grainy(blobs), view(), axis(), visit(blobs, still), {}, 8);
        QVERIFY2(all.trouble.isEmpty() && std::abs(all.strain) < 3e-4, qPrintable(QStringLiteral("%1 %2 %3").arg(all.trouble).arg(all.lengthwise).arg(all.strain)));
    }

    void what_cannot_be_told_is_refused()
    {
        const auto trouble = [&](const RadiographVisit &v, const std::atomic<bool> *stop = nullptr) {
            return measureRadiographs(m_scan, view(), axis(), v, {}, 8, stop).trouble;
        };
        QVERIFY(trouble(visit(m_blobs, still, 20, 45)).contains("same direction"));
        QVERIFY(trouble(visit(m_blobs, still, 20, 190)).contains("same direction"));     // seen from behind
        RadiographVisit v = visit(m_blobs, still);
        v.view.source *= 1.001;
        QVERIFY(trouble(v).contains("stood elsewhere"));
        v = visit(m_blobs, still);
        v.view.pixel *= 0.999;
        QVERIFY(trouble(v).contains("stood elsewhere"));
        v = visit(m_blobs, still);
        v.pictures[1].pop_back();
        QVERIFY(trouble(v).contains("size"));
        const QString other = trouble(visit(specimen(77), still));
        QVERIFY2(other.contains("found again at only"), qPrintable(other));
        const std::atomic<bool> stop{true};
        QCOMPARE(trouble(visit(m_blobs, still), &stop), QStringLiteral("Stopped."));
    }
};

QTEST_GUILESS_MAIN(TestRadiographStrain)
#include "test_radiograph_strain.moc"
