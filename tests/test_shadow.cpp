// The shadow of a made-up specimen, a cloud of soft blobs: a ray's sum through one is known from how far it passes from
// the blob's middle, worked out here from the source, the pixel and the turned specimen, not the way the program goes.
//
// NEGATIVE CHECKS (2026-12-29), each turned a case here red: rays that do not spread; their slant forgotten (once a near
// source was in the test); the scanner's shift the wrong way across, and forgotten along; the specimen turned the other
// way; one way round, or one way up, or a mirrored scan not tried, and the better of the two not kept; the axis moved the wrong way, and put right in the shadow alone;
// what is left over not looked at; radiographs from one side not noticed; air left in.
// NOT caught: a step of the search along the specimen in pixels and not voxels. It arrives all the same, a round later.

#include "core/Shadow.h"

#include <QtTest>

#include <opencv2/core.hpp>

#include <cmath>
#include <random>

namespace {

struct Blob { cv::Vec3d at; double size, much; };       // from the scan's middle

struct Specimen
{
    std::vector<Blob> blobs;
    explicit Specimen(unsigned seed)
    {
        std::mt19937 dice(seed);
        const auto any = [&](double from, double to) { return from + (to - from) * (dice() / 4294967296.0); };
        // longer than wide, wider one way than the other
        for (int i = 0; i < 220; i++)
            blobs.push_back({{any(-24, 24), any(-15, 15), any(-46, 46)}, any(2.4, 4), any(20, 60)});
    }
    Matter scan(std::array<int, 3> size) const
    {
        Matter m{size[0], size[1], size[2], std::vector<float>(size_t(size[0]) * size_t(size[1]) * size_t(size[2]))};
#pragma omp parallel for
        for (int z = 0; z < m.z; z++)
            for (int y = 0; y < m.y; y++)
                for (int x = 0; x < m.x; x++) {
                    double sum = 0;
                    const cv::Vec3d here(x - (m.x - 1) / 2.0, y - (m.y - 1) / 2.0, z - (m.z - 1) / 2.0);
                    for (const Blob &b : blobs) {
                        const cv::Vec3d d = here - b.at;
                        const double far = d.dot(d) / (2 * b.size * b.size);
                        if (far < 12)
                            sum += b.much * std::exp(-far);
                    }
                    m.much[(size_t(z) * size_t(m.y) + size_t(y)) * size_t(m.x) + size_t(x)] = float(sum);
                }
        return m;
    }
};

// A scanner of its own: the source at the origin, the axis `source` away along y, z down the detector.
struct Scanner
{
    double source = 420, pixel = 0.8;
    int width = 161, height = 145;
    cv::Vec3d middle{0, 0, 0};      // of the scan, from the axis
    double column = 0;              // the axis on the detector
    int sense = 1, down = 1, mirrored = 1;

    std::vector<float> radiograph(const Specimen &of, const ViewPlace &place) const
    {
        std::vector<float> all(size_t(width) * size_t(height));
        const double t = sense * place.angle;
#pragma omp parallel for
        for (int r = 0; r < height; r++)
            for (int c = 0; c < width; c++) {
                const cv::Vec3d pixelAt((c - (width - 1) / 2.0 - column + place.shiftX) * pixel, source, (r - (height - 1) / 2.0 + place.shiftY) * pixel);
                const cv::Vec3d ray = pixelAt / cv::norm(pixelAt);
                double sum = 0;
                for (const Blob &b : of.blobs) {
                    const cv::Vec3d p = b.at + middle;
                    // the scan is of the specimen in a mirror: what is near the source there was far from it
                    // turned about the axis the other way, which is the source going round
                    const cv::Vec3d here(std::cos(t) * p[0] + std::sin(t) * p[1], source + mirrored * (std::cos(t) * p[1] - std::sin(t) * p[0]), down * p[2]);
                    const double along = here.dot(ray), away = here.dot(here) - along * along;
                    sum += b.much * b.size * std::sqrt(2 * M_PI) * std::exp(-away / (2 * b.size * b.size));
                }
                all[size_t(r) * size_t(width) + size_t(c)] = float(sum);
            }
        return all;
    }
    ScannerView view() const { return {source, pixel, width, height}; }
};

constexpr std::array<int, 3> kSize{77, 59, 121};

std::vector<ViewPlace> round(int count, double from = -97, double to = 97)
{
    std::vector<ViewPlace> all;
    for (int i = 0; i < count; i++)
        all.push_back({(from + (to - from) * i / (count - 1)) * M_PI / 180, 3.0 * std::sin(5.0 * i), 2.0 * std::cos(3.0 * i)});
    return all;
}

} // namespace

class TestShadow : public QObject
{
    Q_OBJECT
    const Specimen m_specimen{3};
    Matter m_scan;

    std::vector<std::vector<float>> all(const Scanner &scanner, const std::vector<ViewPlace> &places)
    {
        std::vector<std::vector<float>> pictures;
        for (const ViewPlace &place : places)
            pictures.push_back(scanner.radiograph(m_specimen, place));
        return pictures;
    }

private slots:
    void initTestCase() { m_scan = m_specimen.scan(kSize); }

    void a_shadow_is_what_the_rays_pass_through_data()
    {
        QTest::addColumn<double>("source");
        QTest::newRow("a source far away") << 420.0;
        QTest::newRow("a near one, whose rays go aslant") << 130.0;
    }
    void a_shadow_is_what_the_rays_pass_through()
    {
        QFETCH(double, source);
        Scanner scanner;
        scanner.source = source;
        scanner.middle = {4.3, -2.8, 5.2};
        scanner.column = 3.5;
        ScannerAxis axis;
        axis.x = (kSize[0] - 1) / 2.0 - 4.3;
        axis.y = (kSize[1] - 1) / 2.0 + 2.8;
        axis.z = (kSize[2] - 1) / 2.0 - 5.2;
        axis.column = 3.5;
        for (double degrees : {0.0, 33.0, 90.0, -128.0}) {
            const ViewPlace place{degrees * M_PI / 180, 1.5, -2.25};
            const std::vector<float> right = scanner.radiograph(m_specimen, place);
            const PixelPart part{4, 7, 70, 60, 2};
            const std::vector<float> made = shadowOf(m_scan, scanner.view(), axis, place, part, 1, 4);
            QCOMPARE(made.size(), size_t(70 * 60));
            double most = 0, off = 0;
            for (int r = 0; r < part.rows; r++)
                for (int c = 0; c < part.columns; c++) {
                    const double v = double(right[size_t(7 + 2 * r) * 161 + size_t(4 + 2 * c)]);
                    most = std::max(most, v);
                    off = std::max(off, std::abs(double(made[size_t(r * 70 + c)]) - v));
                }
            // what is lost is that of taking the scan as straight between its voxels
            QVERIFY2(off < 0.02 * most, qPrintable(QStringLiteral("%1 degrees: %2 of %3").arg(degrees).arg(off).arg(most)));
        }
    }

    void the_axis_is_found_wherever_it_stood_and_whichever_way_the_scan_lies()
    {
        for (int way = 0; way < 8; way++) {
            const int sense = way & 1 ? -1 : 1, down = way & 2 ? -1 : 1, mirrored = way & 4 ? -1 : 1;
            Scanner scanner;
            scanner.middle = {5.7, -4.2, 6.4};
            scanner.column = 7.3;
            scanner.sense = sense;
            scanner.down = down;
            scanner.mirrored = mirrored;
            const auto places = round(17);
            const AxisFound found = findAxis(m_scan, scanner.view(), all(scanner, places), places, 8);
            const QString said = QStringLiteral("%1 | %2 %3 | %4 %5 | %6 %7 | left %8 %9").arg(found.trouble).arg(found.axis.x - 38).arg(found.axis.y - 29)
                                     .arg(found.axis.column).arg(found.axis.z - 60).arg(found.axis.sense).arg(found.axis.down).arg(found.leftAcross).arg(found.leftAlong);
            qInfo() << said;
            QVERIFY2(found.trouble.isEmpty() && found.axis.sense == sense && found.axis.down == down && found.axis.mirrored == mirrored, qPrintable(said));
            QVERIFY2(std::abs(found.axis.x - 38 + 5.7) < 0.1 && std::abs(found.axis.y - 29 - 4.2) < 0.1 && std::abs(found.axis.column - 7.3) < 0.1
                         && std::abs(found.axis.z - 60 + 6.4) < 0.1, qPrintable(said));
            QVERIFY(found.used == 17 && found.leftAcross < 0.1 && found.leftAlong < 0.1 && found.match > 0.95);
        }
    }

    void radiographs_of_something_else_or_from_one_side_are_refused()
    {
        const auto places = round(9);
        Scanner scanner;
        std::vector<std::vector<float>> other;
        for (const ViewPlace &place : places)
            other.push_back(scanner.radiograph(Specimen(8), place));
        const AxisFound wrong = findAxis(m_scan, scanner.view(), other, places, 8);
        QVERIFY2(wrong.trouble.contains("does not match"), qPrintable(QStringLiteral("%1 %2 %3 %4 %5").arg(wrong.trouble).arg(wrong.match).arg(wrong.leftAcross).arg(wrong.leftAlong).arg(wrong.used)));
        const auto narrow = round(9, 10, 25);
        QVERIFY(findAxis(m_scan, scanner.view(), all(scanner, narrow), narrow, 8).trouble.contains("too much in one direction"));
        const auto few = round(4);
        QVERIFY(findAxis(m_scan, scanner.view(), all(scanner, few), few, 8).trouble.contains("at least 5"));
    }

    void air_throws_no_shadow()
    {
        Volume scan = Volume::of(30, 24, 20, {});
        std::mt19937 dice(1);
        for (int z = 0; z < 20; z++)
            for (int y = 0; y < 24; y++)
                for (int x = 0; x < 30; x++)
                    scan.set(x, y, z, (x > 9 && x < 19 && y > 7 ? 900.f : 300.f) + float(dice() % 41) - 20);
        const Matter m = matterOf(scan, {4, 3, 2}, {20, 18, 15});
        QVERIFY(m.x == 20 && m.y == 18 && m.z == 15);
        for (int z = 0; z < 15; z++)
            for (int y = 0; y < 18; y++)
                for (int x = 0; x < 20; x++) {
                    const bool in = x + 4 > 9 && x + 4 < 19 && y + 3 > 7;
                    const float much = m.much[size_t((z * 18 + y) * 20 + x)];
                    QVERIFY(in ? std::abs(much - 450) < 45 : much == 0.f);
                }
    }
};

QTEST_GUILESS_MAIN(TestShadow)
#include "test_shadow.moc"
