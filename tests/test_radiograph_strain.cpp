// A made-up long specimen, a cloud of soft blobs, moved by a known amount and photographed by formula: the radiographs come
// from where the blobs went, never from the program's own shadows or its own way of moving a scan.
//
// NEGATIVE CHECKS (2026-12-30), each turned a case here red: the bend not followed; the width not followed; strain over
// the length now and not then; the rough place the wrong way, along and across; one direction enough; a moved detector not
// noticed; another specimen measured; one round of five; the piece asked for forgotten; the sides' difference halved;
// the lean counted from where the middle was, which is how the bent case found that fault.
// NOT caught: neighbors held a thousand times more firmly to a straight line. The curves here are gentle; the real bars are not.

#include "core/RadiographStrain.h"

#include <QtTest>

#include <opencv2/core.hpp>

#include <cmath>
#include <functional>
#include <random>

namespace {

constexpr int kX = 61, kY = 47, kZ = 260;
constexpr double kSource = 700, kPixel = 0.9;
constexpr int kWidth = 131, kHeight = 301;
// of the scan's middle, from the axis
const cv::Vec3d kAside{3.4, -2.6, 4.5};

struct Blob { cv::Vec3d at; double size, much; };
using Moved = std::function<cv::Vec3d(const cv::Vec3d &)>;

std::vector<Blob> specimen(unsigned seed)
{
    std::mt19937 dice(seed);
    const auto any = [&](double from, double to) { return from + (to - from) * (dice() / 4294967296.0); };
    std::vector<Blob> blobs;
    for (int i = 0; i < 600; i++)
        blobs.push_back({{any(-19, 19), any(-12, 12), any(-122, 122)}, any(2.2, 3.4), any(20, 60)});
    return blobs;
}

Matter scanOf(const std::vector<Blob> &blobs)
{
    Matter m{kX, kY, kZ, std::vector<float>(size_t(kX) * kY * kZ)};
#pragma omp parallel for
    for (int z = 0; z < kZ; z++)
        for (const Blob &b : blobs) {
            const double dz = z - (kZ - 1) / 2.0 - b.at[2];
            if (std::abs(dz) > 5 * b.size)
                continue;
            for (int y = 0; y < kY; y++)
                for (int x = 0; x < kX; x++) {
                    const double dx = x - (kX - 1) / 2.0 - b.at[0], dy = y - (kY - 1) / 2.0 - b.at[1];
                    m.much[(size_t(z) * kY + size_t(y)) * kX + size_t(x)] += float(b.much * std::exp(-(dx * dx + dy * dy + dz * dz) / (2 * b.size * b.size)));
                }
        }
    return m;
}

std::vector<float> radiograph(std::vector<Blob> blobs, const Moved &moved, const ViewPlace &place, unsigned noise)
{
    for (Blob &b : blobs)
        b.at = moved(b.at) + kAside;
    std::vector<float> all(size_t(kWidth) * kHeight);
#pragma omp parallel for
    for (int r = 0; r < kHeight; r++)
        for (int c = 0; c < kWidth; c++) {
            const cv::Vec3d pixelAt((c - (kWidth - 1) / 2.0 + place.shiftX) * kPixel, kSource, (r - (kHeight - 1) / 2.0 + place.shiftY) * kPixel);
            const cv::Vec3d ray = pixelAt / cv::norm(pixelAt);
            double sum = 0;
            for (const Blob &b : blobs) {
                const cv::Vec3d here(std::cos(place.angle) * b.at[0] + std::sin(place.angle) * b.at[1],
                                     kSource - std::sin(place.angle) * b.at[0] + std::cos(place.angle) * b.at[1], b.at[2]);
                const double along = here.dot(ray), away = here.dot(here) - along * along;
                if (away < 25 * b.size * b.size)
                    sum += b.much * b.size * std::sqrt(2 * M_PI) * std::exp(-away / (2 * b.size * b.size));
            }
            all[size_t(r) * kWidth + size_t(c)] = float(sum);
        }
    std::mt19937 dice(noise);
    std::normal_distribution<float> some(0, 6);     // the shadow is some 1000 deep
    for (float &v : all)
        v += some(dice);
    return all;
}

ScannerView view() { return {kSource, kPixel, kWidth, kHeight}; }

ScannerAxis axis()
{
    ScannerAxis a;
    a.x = (kX - 1) / 2.0 - kAside[0];
    a.y = (kY - 1) / 2.0 - kAside[1];
    a.z = (kZ - 1) / 2.0 - kAside[2];
    return a;
}

RadiographVisit visit(const std::vector<Blob> &blobs, const Moved &moved, double first = 20, double second = 112)
{
    RadiographVisit v;
    v.view = view();
    v.places = {ViewPlace{first * M_PI / 180, 1.5, -2}, ViewPlace{second * M_PI / 180, -2.25, 3}};
    for (size_t j = 0; j < 2; j++)
        v.pictures[j] = radiograph(blobs, moved, v.places[j], unsigned(5 + j));
    return v;
}

cv::Vec3d still(const cv::Vec3d &p) { return p; }

} // namespace

class TestRadiographStrain : public QObject
{
    Q_OBJECT
    const std::vector<Blob> m_blobs = specimen(4);
    Matter m_scan;

    RadiographReading measure(const Moved &moved, const RadiographSettings &settings = {})
    {
        const RadiographReading r = measureRadiographs(m_scan, view(), axis(), visit(m_blobs, moved), settings, 8);
        QString said = QStringLiteral("%1 strain %2 % across %3 % match %4 %5 |").arg(r.trouble).arg(100 * r.strain).arg(100 * r.across).arg(r.match[0]).arg(r.match[1]);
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
        QVERIFY(std::abs(r.strain) < 2e-4 && r.across < 5e-4 && r.match[0] > 0.99 && r.match[1] > 0.99);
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
        QVERIFY2(r.across > wide * 0.95 && r.across < wide * 1.4, qPrintable(QStringLiteral("%1 of %2").arg(r.across).arg(wide)));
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
