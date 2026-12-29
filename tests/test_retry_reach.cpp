// Which failed points the second pass tries again.
//
// Every round once tried every failed point, though most had the same reliable points around
// them as the last time and so ended the same: half of a run on a photograph with a large torn part.
// What must hold is that nothing is skipped whose fit has changed, and that is asked of the
// engine's own fit rather than of the rule worked out again here.
//
// NEGATIVE CHECK (2026-12-29), each noticed: the radius alone taken for how far a fit goes; the
// farthest of the nearest alone; how far it went never renewed (not noticed until
// once_there_are_enough_nearby... was written, since it only costs needless tries); newcomers not
// told from the ones there before; a point that failed later not tried.
//
// ⚑ What this cannot show: on a real grid many points lie equally far, and which of them a fit
// takes, and in what order it adds them, may differ from round to round. So a try skipped here
// would now and then have ended otherwise: 5 in 30,000 a round on a real photograph, points on the
// very edge of being measured, most of whose start had moved by less than a millionth of a pixel.

#include "core/RetryReach.h"

#include "opencorr.h"

#include <QTest>

#include <random>

using namespace opencorr;

namespace {

constexpr float kRadius = 20.f;
constexpr int kLeast = 9;

// Scattered, so that no two are equally far; dense on the left and thin on the right, where the
// fit has to go beyond its radius.
std::vector<POI2D> scattered(int count, unsigned seed)
{
    std::mt19937 random(seed);
    const auto any = [&] { return float(random() / 4294967295.0); };
    std::vector<POI2D> points;
    for (int i = 0; i < count; i++) {
        const float x = 600.f * std::pow(any(), 2.f), y = 200.f * any();
        POI2D point(x, y);
        point.deformation.u = 3.f * any();
        point.deformation.v = 5.f * any();
        points.push_back(point);
    }
    return points;
}

std::vector<float> fitted(std::vector<POI2D> points, const std::vector<int> &failed, const std::vector<int> &seeds)
{
    std::vector<POI2D> around;
    for (int i : seeds)
        around.push_back(points[size_t(i)]);
    RegionFit2D fit(kRadius, kLeast, 1);
    fit.setNeighbor(around);
    fit.prepare();
    std::vector<float> u;
    for (int i : failed) {
        POI2D point = points[size_t(i)];
        fit.compute(&point);
        u.push_back(point.deformation.u);
    }
    return u;
}

}  // namespace

class TestRetryReach : public QObject
{
    Q_OBJECT

private slots:
    void every_point_is_tried_the_first_time();
    void with_no_new_reliable_point_none_is_tried_again();
    void a_point_is_tried_again_exactly_where_its_fit_has_changed();
    void a_new_point_beyond_the_radius_counts_where_the_fit_had_to_go_that_far();
    void once_there_are_enough_nearby_one_farther_off_no_longer_counts();
    void a_point_that_failed_only_later_is_tried();
};

void TestRetryReach::every_point_is_tried_the_first_time()
{
    const auto points = scattered(100, 1);
    RetryReach reach(kRadius, kLeast, 2);
    std::vector<int> seeds;
    for (int i = 10; i < 100; i++)
        seeds.push_back(i);
    QCOMPARE(reach.worthTrying(points, {0, 1, 7}, seeds), (std::vector<int>{0, 1, 7}));
}

void TestRetryReach::with_no_new_reliable_point_none_is_tried_again()
{
    const auto points = scattered(100, 1);
    RetryReach reach(kRadius, kLeast, 2);
    std::vector<int> seeds;
    for (int i = 10; i < 100; i++)
        seeds.push_back(i);
    reach.worthTrying(points, {0, 1, 7}, seeds);
    QVERIFY(reach.worthTrying(points, {0, 1, 7}, seeds).empty());
}

void TestRetryReach::a_point_is_tried_again_exactly_where_its_fit_has_changed()
{
    const auto points = scattered(1200, 3);
    std::vector<int> failed, seeds;
    for (int i = 0; i < 1200; i++)
        (i < 400 ? failed : seeds).push_back(i);
    std::vector<int> fewer(seeds.begin() + 60, seeds.end());
    RetryReach reach(kRadius, kLeast, 4);
    reach.worthTrying(points, failed, fewer);
    // Over several rounds, so that how far the fit went is kept up to date.
    int again = 0, skipped = 0;
    for (int round = 0; round < 6; round++) {
        std::vector<int> more(seeds.begin() + 50 - 10 * round, seeds.end());
        const auto before = fitted(points, failed, fewer), after = fitted(points, failed, more);
        const auto tried = reach.worthTrying(points, failed, more);
        for (size_t k = 0; k < failed.size(); k++) {
            const bool is = std::find(tried.begin(), tried.end(), failed[k]) != tried.end();
            const bool changed = std::abs(before[k] - after[k]) > 1e-4f;
            QVERIFY2(!changed || is, qPrintable(QStringLiteral("round %1: point %2 has another fit and is not tried").arg(round).arg(k)));
            // and not much more often than that: some newcomers happen to agree
            if (is && std::abs(before[k] - after[k]) < 1e-6f)
                skipped++;
            again += is;
        }
        fewer = more;
    }
    QVERIFY2(again > 100, qPrintable(QString::number(again)));
    QVERIFY2(skipped < again / 50, qPrintable(QStringLiteral("%1 of %2 for nothing").arg(skipped).arg(again)));
}

void TestRetryReach::a_new_point_beyond_the_radius_counts_where_the_fit_had_to_go_that_far()
{
    std::vector<POI2D> points{POI2D(0, 0)};
    for (int i = 0; i < kLeast; i++)
        points.push_back(POI2D(int(100 + 10 * i), 3 * i));      // the ninth is 182 px away
    points.push_back(POI2D(150, 0));
    points.push_back(POI2D(190, 0));
    std::vector<int> seeds;
    for (int i = 1; i <= kLeast; i++)
        seeds.push_back(i);
    RetryReach reach(kRadius, kLeast, 1);
    reach.worthTrying(points, {0}, seeds);
    seeds.push_back(kLeast + 2);
    QVERIFY(reach.worthTrying(points, {0}, seeds).empty());
    seeds.push_back(kLeast + 1);
    QCOMPARE(reach.worthTrying(points, {0}, seeds), std::vector<int>{0});
}

void TestRetryReach::once_there_are_enough_nearby_one_farther_off_no_longer_counts()
{
    std::vector<POI2D> points{POI2D(0, 0)};
    for (int i = 0; i < kLeast; i++)
        points.push_back(POI2D(int(100 + 10 * i), 3 * i));
    for (int i = 0; i < kLeast; i++)
        points.push_back(POI2D(5 + i, 5));
    points.push_back(POI2D(60, 0));
    std::vector<int> seeds;
    for (int i = 1; i <= kLeast; i++)
        seeds.push_back(i);
    RetryReach reach(kRadius, kLeast, 1);
    reach.worthTrying(points, {0}, seeds);
    for (int i = 0; i < kLeast; i++)
        seeds.push_back(kLeast + 1 + i);
    QCOMPARE(reach.worthTrying(points, {0}, seeds), std::vector<int>{0});
    seeds.push_back(2 * kLeast + 1);
    QVERIFY(reach.worthTrying(points, {0}, seeds).empty());
}

void TestRetryReach::a_point_that_failed_only_later_is_tried()
{
    const auto points = scattered(100, 1);
    RetryReach reach(kRadius, kLeast, 2);
    std::vector<int> seeds;
    for (int i = 10; i < 100; i++)
        seeds.push_back(i);
    reach.worthTrying(points, {0}, seeds);
    QCOMPARE(reach.worthTrying(points, {0, 4}, seeds), std::vector<int>{4});
}

QTEST_APPLESS_MAIN(TestRetryReach)
#include "test_retry_reach.moc"
