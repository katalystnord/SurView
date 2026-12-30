// Lines the movement jumps across, found by themselves (core/CrackSearch.h).
//
// Photographs of speckles drawn from a formula, each speckle moved by the movement at its own place.
//
// Negative checks, 2026-12-28. Caught: no wide step asked for (steep strain becomes a crack);
// followed one way only; a weak place not stepped over; ends not joined; no pattern asked for
// along the line; planes laid through subsets over the crack; the two sides swapped; light not
// evened out; the jump not held against its own error; a step at the very edge of its window
// taken; a line on ground already cut (by the case in test_workspace_walkthrough); the cut not carried on to the region's edge; later frames of a series not looked at.
// 2026-12-31: no evenly bending movement asked for (four of nine bands of strain became cracks).
// NOT caught: ends joined however they point, since no case has two cracks near each other.
#include "core/Correlation.h"
#include "core/CrackSearch.h"
#include "core/Roi.h"
#include "core/RoiDetect.h"
#include "core/SequenceRunner.h"

#include "speckle_photos.h"

#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>

#include <cmath>

using namespace speckle_photos;

namespace {

// The line of every crack here, and how far below it a place is.
constexpr double kAngle = 0.2;
double below(double x, double y) { return -(x - 200) * std::sin(kAngle) + (y - 190) * std::cos(kAngle); }
double alongIt(double x, double y) { return (x - 200) * std::cos(kAngle) + (y - 190) * std::sin(kAngle); }

cv::Point2d opened(double x, double y, double by)
{
    const double s = below(x, y) > 0 ? by : 0;
    return moved(x, y) + cv::Point2d(-s * std::sin(kAngle) * 0.5, s * std::cos(kAngle));
}
cv::Point2d openedOne(double x, double y) { return opened(x, y, 1.0); }
cv::Point2d openedHair(double x, double y) { return opened(x, y, 0.25); }
// Open at the left and closed from x = 240 on, wider with the root of the distance as a real one.
cv::Point2d tip(double x, double y) { return opened(x, y, 0.2 * std::sqrt(std::max(0.0, 40.0 - alongIt(x, y)))); }
cv::Point2d steep(double x, double y) { return moved(x, y) + cv::Point2d(0, 0.5 * std::tanh(below(x, y) / 10)); }
cv::Point2d steepSmall(double x, double y) { return moved(x, y) + cv::Point2d(0, 0.15 * std::tanh(below(x, y) / 10)); }

cv::Point2d waves(double x, double y) { return moved(x, y) + cv::Point2d(0, 1.2 * std::sin(below(x, y) / 14)); }
cv::Point2d wavesWide(double x, double y) { return moved(x, y) + cv::Point2d(0, 2.5 * std::sin(below(x, y) / 25)); }
// As beside a notch: strain that falls off with the distance from it.
cv::Point2d notch(double x, double y) { const double r = std::hypot(x - 200, y - 150); return moved(x, y) + cv::Point2d(0, (y - 150) * 40 / (r + 25) * 0.12); }

// A band that stretches by `kBandStrain` at its middle and half that `kBandHalf` px from it: the strain
// goes on rising for farther than a window sees.
double kBandStrain = 0.036, kBandHalf = 24;
cv::Point2d band(double x, double y) { return moved(x, y) + cv::Point2d(0, kBandStrain * kBandHalf * std::atan(below(x, y) / kBandHalf)); }

class TestCrackSearch : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    CorrelationResult measure(cv::Point2d (*by)(double, double), const RegionOfInterest &region = {}, int step = 8, unsigned seed = 3,
                              const std::vector<Speckle> *given = nullptr, bool stained = false)
    {
        const QString a = m_dir.filePath(QStringLiteral("a.png")), b = m_dir.filePath(QStringLiteral("b.png"));
        const std::vector<Speckle> all = given ? *given : pattern(seed);
        cv::imwrite(a.toStdString(), drawn(all, false, seed + 1));
        cv::Mat after = drawn(all, true, seed + 2, by);
        for (int y = 0; stained && y < after.rows; y++)
            for (int x = 0; x < after.cols; x++)
                after.at<uchar>(y, x) = uchar(after.at<uchar>(y, x) * (0.75 + 0.25 * std::sin(x / 8.0) * std::sin(y / 9.6)));
        cv::imwrite(b.toStdString(), after);
        CorrelationSettings s;
        s.gridStep = step;
        CorrelationRunner runner(s, region, a, b);
        CorrelationResult result;
        connect(&runner, &CorrelationRunner::finished, this, [&](const CorrelationResult &r) { result = r; });
        runner.run();
        return result;
    }
    static double farthestOff(const CrackLine &line)
    {
        double most = 0;
        for (const CrackPlace &p : line.places)
            most = std::max(most, std::abs(below(p.at.x(), p.at.y())));
        return most;
    }

private slots:
    void a_crack_through_the_picture_is_found_where_it_is()
    {
        for (auto by : {openedOne, openedHair}) {
            const CorrelationResult r = measure(by);
            QVERIFY(r.cracksLookedFor);
            QCOMPARE(r.cracks.size(), 1);
            const CrackLine &line = r.cracks.first();
            QVERIFY2(line.length() > 280, qPrintable(QString::number(line.length())));
            QVERIFY2(farthestOff(line) < 4, qPrintable(QString::number(farthestOff(line))));
            const double by1 = by == openedOne ? std::hypot(std::sin(kAngle) * 0.5, std::cos(kAngle)) : 0.25 * std::hypot(std::sin(kAngle) * 0.5, std::cos(kAngle));
            QVERIFY2(std::abs(line.largestJump() - by1) < 0.06, qPrintable(QString::number(line.largestJump())));
        }
    }

    void every_frame_of_a_series_is_looked_at()
    {
        const std::vector<Speckle> all = pattern(3);
        QStringList paths;
        for (auto by : {speckle_photos::moved, speckle_photos::moved, openedOne}) {
            paths << m_dir.filePath(QStringLiteral("s%1.png").arg(paths.size()));
            cv::imwrite(paths.last().toStdString(), drawn(all, paths.size() > 1, unsigned(paths.size()), by));
        }
        CorrelationSettings s;
        s.gridStep = 8;
        QVector<CorrelationResult> frames;
        SequenceRunner runner(s, {}, paths.first(), paths.mid(1));
        connect(&runner, &SequenceRunner::frameFinished, this, [&](int, const CorrelationResult &r) { frames << r; });
        runner.run();
        QCOMPARE(frames.size(), 2);
        QCOMPARE(crackStatement(frames.at(0)), QStringLiteral("none found"));
        QCOMPARE(frames.at(1).cracks.size(), 1);
    }

    void a_crack_whose_middle_shows_no_pattern_is_one_line_data()
    {
        QTest::addColumn<double>("bare");
        for (double bare : {24.0, 32.0, 40.0})
            QTest::newRow(qPrintable(QString::number(bare))) << bare;
    }
    void a_crack_whose_middle_shows_no_pattern_is_one_line()
    {
        QFETCH(double, bare);
        // Paint worn off a stretch of it: neither photograph shows anything to tell by.
        std::vector<Speckle> all = pattern(3);
        std::erase_if(all, [bare](const Speckle &s) { return std::abs(alongIt(s.x, s.y)) < bare && std::abs(below(s.x, s.y)) < 24; });
        const CorrelationResult r = measure(openedOne, {}, 8, 3, &all);
        QCOMPARE(r.cracks.size(), 1);
        QVERIFY2(r.cracks.first().length() > 280, qPrintable(QString::number(r.cracks.first().length())));
        QVERIFY2(farthestOff(r.cracks.first()) < 5, qPrintable(QString::number(farthestOff(r.cracks.first()))));
    }

    void a_faint_crack_is_one_line_whatever_the_pattern()
    {
        for (unsigned seed : {5u, 7u, 13u, 17u, 19u, 23u}) {
            const CorrelationResult r = measure(openedHair, {}, 8, seed);
            QVERIFY2(r.cracks.size() == 1 && r.cracks.first().length() > 250,
                     qPrintable(QStringLiteral("seed %1: %2 lines. %3").arg(seed).arg(r.cracks.size()).arg(crackStatement(r))));
        }
    }

    void a_crack_that_ends_is_followed_nearly_to_its_tip_and_not_beyond()
    {
        const CorrelationResult r = measure(tip);
        QCOMPARE(r.cracks.size(), 1);
        double farthest = -1e9;
        for (const CrackPlace &p : r.cracks.first().places)
            farthest = std::max(farthest, alongIt(p.at.x(), p.at.y()));
        QVERIFY2(farthest > 0 && farthest < 50, qPrintable(QString::number(farthest)));
        QVERIFY2(farthestOff(r.cracks.first()) < 4, qPrintable(QString::number(farthestOff(r.cracks.first()))));
    }

    void strain_that_only_rises_steeply_is_not_a_crack()
    {
        for (auto by : {steep, steepSmall, waves, wavesWide, notch, speckle_photos::moved})
            for (unsigned seed : {3u, 11u, 29u}) {
                const CorrelationResult r = measure(by, {}, 8, seed);
                QVERIFY(r.cracksLookedFor);
                QCOMPARE(r.cracks.size(), 0);
                QCOMPARE(crackStatement(r), QStringLiteral("none found"));
            }
    }

    // Where the light changed too, the reference is given that light, which must neither make a crack nor hide one.
    void a_band_that_stretches_more_than_the_rest_is_not_a_crack_data()
    {
        QTest::addColumn<double>("strain");
        QTest::addColumn<double>("half");
        for (double strain : {0.02, 0.036, 0.06})
            for (double half : {12.0, 24.0, 40.0})
                QTest::addRow("%g over %g px", strain, half) << strain << half;
    }
    void a_band_that_stretches_more_than_the_rest_is_not_a_crack()
    {
        QFETCH(double, strain);
        QFETCH(double, half);
        kBandStrain = strain;
        kBandHalf = half;
        for (unsigned seed : {3u, 7u, 13u}) {
            const CorrelationResult r = measure(band, {}, 5, seed);
            QVERIFY2(r.cracks.isEmpty(), qPrintable(QStringLiteral("seed %1: %2").arg(seed).arg(crackStatement(r))));
        }
    }

    void on_a_stained_specimen_a_crack_is_told_from_steep_strain_all_the_same()
    {
        for (auto by : {steep, steepSmall, notch, speckle_photos::moved}) {
            const CorrelationResult r = measure(by, {}, 8, 3, nullptr, true);
            QVERIFY(r.changedLight > 0.5);
            QCOMPARE(r.cracks.size(), 0);
        }
        for (auto by : {openedOne, openedHair}) {
            const CorrelationResult r = measure(by, {}, 8, 3, nullptr, true);
            QVERIFY(r.changedLight > 0.5);
            // a hair's width may come out in two pieces; without the light followed it was not found at all
            double length = 0, off = 0;
            for (const CrackLine &line : r.cracks)
                length += line.length(), off = std::max(off, farthestOff(line));
            QVERIFY2(length > 250 && off < 6, qPrintable(QStringLiteral("%1 px long, %2 off. %3").arg(length).arg(off).arg(crackStatement(r))));
        }
    }

    void cut_along_it_the_points_beside_it_are_right_and_it_is_not_found_again()
    {
        const CorrelationResult first = measure(openedOne);
        QCOMPARE(first.cracks.size(), 1);
        RegionOfInterest whole;
        whole.shapes << RegionShape{RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(kWidth - 1, kHeight - 1)}};
        const RegionShape cut = cutAlong(first.cracks.first(), regionInsideTest(whole));
        QVERIFY(cut.isValid() && cut.isCut());
        const CorrelationResult second = measure(openedOne, withShapeAdded(whole, cut));
        QCOMPARE(second.cracks.size(), 0);
        const auto offBeside = [](const CorrelationResult &r) {
            double sum = 0; int n = 0;
            for (const CorrelationPoint &p : r.points)
                if (p.converged && std::abs(below(p.x, p.y)) > 5 && std::abs(below(p.x, p.y)) < 14) {
                    const cv::Point2d to = openedOne(p.x, p.y);
                    sum += std::hypot(p.x + p.u - to.x, p.y + p.v - to.y); n++;
                }
            return sum / n;
        };
        const double before = offBeside(first), after = offBeside(second);
        QVERIFY2(after < 0.02 && before > 5 * after, qPrintable(QStringLiteral("%1 before, %2 after").arg(before).arg(after)));
        // from side to side: the two halves are no longer one ground
        const auto inside = regionInsideTest(withShapeAdded(whole, cut));
        for (int x : {0, 1, 2, kWidth - 3, kWidth - 2, kWidth - 1}) {
            bool divided = false;
            for (int y = 0; y < kHeight; y++)
                divided = divided || !inside(x, y);
            QVERIFY2(divided, qPrintable(QString::number(x)));
        }
    }

    void it_is_said_with_where_it_runs_and_what_to_do()
    {
        const CorrelationResult r = measure(openedOne);
        const QString said = crackReport(r).join(QLatin1Char(' '));
        QVERIFY2(said.contains(QStringLiteral("jumps by up to 0.9")) && said.contains(cutAlongCracksLabel()), qPrintable(said));
        QVERIFY(crackStatement(r).contains(QStringLiteral("a crack")) && !crackNote(r).isEmpty());
        QCOMPARE(crackReport(CorrelationResult()).size(), 0);
        QCOMPARE(crackStatement(CorrelationResult()), QStringLiteral("not looked for"));
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestCrackSearch)
#include "test_crack_search.moc"
