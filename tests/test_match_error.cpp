// How far off a point may be, when the pattern itself changed (core/MatchError.h).
//
// Photographs of speckles drawn from a formula, moved exactly, saved at 8 bits and measured
// as any others. Some of the speckles are then replaced by others, as paint that came off.
//
// Negative checks, 2026-12-26. Caught: what is left taken for noise of single pixels; the
// better direction for the worse; the fit not allowed for; masked pixels taking part; the
// stretch, or the curvature, left out; second order taken for first; one slope doubled;
// banked errors lost, or an unknown one taken for none, or kept by a lost point.
// NOT caught: not dividing by the correlation, which is near 1 in these patterns (the case
// for volumes catches it there); too few blocks trusted, which ends as not a number either
// way; and pixels off the picture read, which only the memory-checked build can see.
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/MatchError.h"
#include "core/ReferenceUpdate.h"
#include "core/Roi.h"

#include "opencorr.h"

#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>

#include <cmath>
#include <random>

namespace {

constexpr int kWidth = 420, kHeight = 360;

struct Speckle { double x, y, radius, dark, wide = 1; };

std::vector<Speckle> pattern(unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> any(0, 1);
    std::vector<Speckle> all;
    for (int i = 0; i < 5600; i++)
        all.push_back({any(random) * (kWidth + 40) - 20, any(random) * (kHeight + 40) - 20, 1.75 + 1.5 * any(random),
                       60 + 60 * any(random)});
    return all;
}

std::vector<Speckle> replaced(std::vector<Speckle> all, double share, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> any(0, 1);
    for (Speckle &s : all) {
        if (any(random) < share) {
            s.x = any(random) * kWidth;
            s.y = any(random) * kHeight;
        }
    }
    return all;
}

// No term alike, so nothing can stand in for anything else.
cv::Point2d moved(double x, double y)
{
    const double dx = x - kWidth / 2.0, dy = y - kHeight / 2.0;
    return {x + 1.37 + 0.004 * dx - 0.006 * dy, y - 0.62 + 0.003 * dx - 0.003 * dy};
}

// The same with a bend in it, which a second-order subset follows: 0.3 px at its side.
cv::Point2d bent(double x, double y)
{
    const double dx = x - kWidth / 2.0, dy = y - kHeight / 2.0;
    return moved(x, y) + cv::Point2d(0.0012 * dx * dx - 0.0007 * dx * dy, 0.0009 * dy * dy);
}

cv::Mat drawn(const std::vector<Speckle> &all, bool after, unsigned seed, cv::Point2d (*moved)(double, double) = ::moved)
{
    cv::Mat1d picture(kHeight, kWidth, 210.0);
    for (const Speckle &s : all) {
        const cv::Point2d at = after ? moved(s.x, s.y) : cv::Point2d(s.x, s.y);
        // every speckle stretched and turned as the ground under it is
        cv::Matx22d back = cv::Matx22d::eye();
        if (after) {
            const cv::Point2d alongX = moved(s.x + 0.5, s.y) - moved(s.x - 0.5, s.y), alongY = moved(s.x, s.y + 0.5) - moved(s.x, s.y - 0.5);
            back = cv::Matx22d(alongX.x, alongY.x, alongX.y, alongY.y).inv();
        }
        const int reach = int(3.5 * s.radius * s.wide + 2);
        for (int y = std::max(0, int(at.y) - reach); y <= std::min(kHeight - 1, int(at.y) + reach); y++)
            for (int x = std::max(0, int(at.x) - reach); x <= std::min(kWidth - 1, int(at.x) + reach); x++)
            {
                const cv::Vec2d from = back * cv::Vec2d(x - at.x, y - at.y);
                picture(y, x) -= s.dark * std::exp(-(from[0] * from[0] / (s.wide * s.wide) + from[1] * from[1]) / (s.radius * s.radius));
            }
    }
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0, 2);
    for (double &v : picture)
        v += noise(random);
    cv::Mat out;
    picture.convertTo(out, CV_8U);
    return out;
}

struct Scores { double truth = 0, floor = 0, expected = 0; int n = 0, unknown = 0; };

class TestMatchError : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    CorrelationResult measure(const cv::Mat &before, const cv::Mat &after, int order = 1,
                              const RegionOfInterest &region = {})
    {
        const QString a = m_dir.filePath(QStringLiteral("a.png")), b = m_dir.filePath(QStringLiteral("b.png"));
        cv::imwrite(a.toStdString(), before);
        cv::imwrite(b.toStdString(), after);
        CorrelationSettings s;
        s.solver = CorrelationSettings::ICGN;
        s.shapeOrder = order;
        s.subsetRadius = 16;
        s.gridStep = 18;
        s.maxIterations = 20;
        s.convergence = 0.001;
        s.strainEnabled = false;
        CorrelationRunner runner(s, region, a, b);
        CorrelationResult result;
        connect(&runner, &CorrelationRunner::finished, this, [&](const CorrelationResult &r) { result = r; });
        runner.run();
        return result;
    }

    static Scores score(const CorrelationResult &r, const std::function<bool(const CorrelationPoint &)> &which = {})
    {
        Scores s;
        for (const CorrelationPoint &p : r.points) {
            if (!p.converged || (which && !which(p)))
                continue;
            const cv::Point2d to = moved(p.x, p.y);
            s.truth += (std::pow(p.x + p.u - to.x, 2) + std::pow(p.y + p.v - to.y, 2)) / 2;
            s.floor += double(p.noiseFloor) * p.noiseFloor;
            s.unknown += p.expectedError < 0;
            s.expected += double(p.expectedError) * p.expectedError;
            s.n++;
        }
        return {std::sqrt(s.truth / s.n), std::sqrt(s.floor / s.n), std::sqrt(s.expected / s.n), s.n, s.unknown};
    }
    static QByteArray said(const Scores &s)
    {
        return QStringLiteral("%1 points: %2 px off, floor %3, expected %4").arg(s.n).arg(s.truth).arg(s.floor).arg(s.expected).toUtf8();
    }

private slots:
    void under_noise_alone_it_is_the_error_there_is()
    {
        const auto speckles = pattern(3);
        for (int order : {1, 2}) {
            const CorrelationResult r = measure(drawn(speckles, false, 1), drawn(speckles, true, 2), order);
            const Scores s = score(r);
            qInfo() << order << said(s).constData();
            QVERIFY2(s.n > 200 && s.unknown == 0, said(s));
            QVERIFY2(s.expected > 0.9 * s.truth && s.expected < 1.7 * s.truth, said(s));
            double typical = 0, highest = 0, times = 0;
            QVERIFY(expectedErrorSpread(r, typical, highest, times));
            QVERIFY(times < kNotNoiseAbove && typical < highest);
        }
    }

    void where_a_few_speckles_were_replaced_the_floor_is_blind_and_this_is_not()
    {
        const auto speckles = pattern(3);
        for (int order : {1, 2}) {
            const CorrelationResult r = measure(drawn(speckles, false, 1), drawn(replaced(speckles, 0.05, 9), true, 2), order);
            const Scores s = score(r);
            qInfo() << order << said(s).constData();
            QVERIFY2(s.n > 200 && s.unknown == 0, said(s));
            QVERIFY2(s.floor < 0.15 * s.truth, said(s));
            QVERIFY2(s.expected > 0.85 * s.truth && s.expected < 1.6 * s.truth, said(s));
            double typical = 0, highest = 0, times = 0;
            QVERIFY(expectedErrorSpread(r, typical, highest, times));
            QVERIFY(times > kNotNoiseAbove);
        }
    }

    // Two halves, one changed: a map that said the same everywhere would pass the cases above.
    void it_is_high_where_the_pattern_changed_and_only_there()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat after = drawn(speckles, true, 2);
        const cv::Rect right(kWidth / 2, 0, kWidth / 2, kHeight);
        drawn(replaced(speckles, 0.05, 9), true, 2)(right).copyTo(after(right));
        const CorrelationResult r = measure(before, after);
        const Scores calm = score(r, [](const CorrelationPoint &p) { return p.x < kWidth / 2 - 25; });
        const Scores changed = score(r, [](const CorrelationPoint &p) { return p.x > kWidth / 2 + 25; });
        QVERIFY2(calm.n > 80 && changed.n > 80 && changed.expected > 8 * calm.expected,
                 said(calm) + "; " + said(changed));
        QVERIFY2(std::abs(calm.floor - changed.floor) < 0.2 * calm.floor, said(calm) + "; " + said(changed));
    }

    void beside_a_cut_it_speaks_of_the_ground_that_was_measured()
    {
        // What is in the cut is another picture altogether afterwards.
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat after = drawn(speckles, true, 2);
        const cv::Rect hole(180, 150, 70, 60);
        drawn(pattern(77), true, 5)(hole).copyTo(after(hole));
        RegionOfInterest region;
        region.shapes = {{RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(kWidth - 1, kHeight - 1)}},
                         {RegionShape::Rectangle, RegionShape::Cut,
                          {QPoint(hole.x - 4, hole.y - 4), QPoint(hole.x + hole.width + 4, hole.y + hole.height + 4)}}};
        const CorrelationResult r = measure(before, after, 1, region);
        const Scores beside = score(r, [](const CorrelationPoint &p) { return p.masked && p.expectedError >= 0; });
        const Scores clear = score(r, [](const CorrelationPoint &p) { return !p.masked; });
        QVERIFY2(beside.n > 10 && clear.n > 100, said(beside) + "; " + said(clear));
        QVERIFY2(beside.expected > 0.9 * beside.truth && beside.expected < 2.2 * beside.truth, said(beside));
    }

    void it_is_that_of_the_direction_with_the_least_pattern()
    {
        // Speckles twice as wide as high, and one in twenty replaced. One pattern may be off
        // by twice as much as another, so six of them.
        double along = 0, across = 0, expected = 0;
        int n = 0;
        for (unsigned seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
            auto speckles = pattern(seed);
            speckles.resize(speckles.size() / 2);
            for (Speckle &s : speckles)
                s.wide = 2;
            const CorrelationResult r = measure(drawn(speckles, false, 1), drawn(replaced(speckles, 0.05, seed + 50), true, 2));
            for (const CorrelationPoint &p : r.points) {
                const cv::Point2d to = ::moved(p.x, p.y);
                const double u = p.x + p.u - to.x, v = p.y + p.v - to.y;
                // one that went elsewhere altogether is not a matter of a standard deviation
                if (!p.converged || std::hypot(u, v) > 3)
                    continue;
                along += u * u;
                across += v * v;
                expected += double(p.expectedError) * p.expectedError;
                n++;
            }
        }
        along = std::sqrt(along / n), across = std::sqrt(across / n), expected = std::sqrt(expected / n);
        const QByteArray said = QStringLiteral("%1 points: %2 px off along, %3 across, expected %4").arg(n).arg(along).arg(across).arg(expected).toUtf8();
        qInfo() << said.constData();
        QVERIFY2(n > 1000 && along > 1.6 * across, said);
        QVERIFY2(expected > 0.8 * along && expected < 1.25 * along, said);
    }

    void a_bend_the_subset_follows_is_no_error()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1), after = drawn(speckles, true, 2, bent);
        const auto typical = [&](int order) {
            double middle = 0, highest = 0, times = 0;
            return expectedErrorSpread(measure(before, after, order), middle, highest, times) ? middle : -1.0;
        };
        const double second = typical(2), first = typical(1);
        QVERIFY2(second > 0 && second < 0.03 && first > 2 * second, qPrintable(QStringLiteral("%1, %2").arg(second).arg(first)));
    }

    // Which a point beside the border of the picture is, and the memory-checked build watches.
    void a_subset_that_touches_the_border_is_judged_by_the_rest_of_it()
    {
        Eigen::MatrixXf picture(kHeight, kWidth);
        const cv::Mat from = drawn(pattern(3), false, 1);
        for (int y = 0; y < kHeight; y++)
            for (int x = 0; x < kWidth; x++)
                picture(y, x) = from.at<uchar>(y, x);
        opencorr::Image2D same(kWidth, kHeight);
        same.eg_mat = picture;
        opencorr::BicubicBspline spline(same);
        spline.prepare();
        for (const auto &[x, y] : {std::pair{16, 16}, {kWidth - 17, kHeight - 17}, {16, kHeight - 17}, {kWidth - 17, 16}}) {
            opencorr::POI2D poi(x, y);
            poi.result.zncc = 1.f;
            const double error = matchError(picture, spline, poi, 16, 1, nullptr);
            QVERIFY2(error >= 0 && error < 1e-3, qPrintable(QString::number(error)));
        }
    }

    void a_point_followed_over_a_new_reference_carries_the_error_of_both_matches()
    {
        CorrelationResult step;
        CorrelationPoint p;
        p.converged = true;
        p.x = 50; p.y = 40; p.u = 1; p.v = 2; p.expectedError = 0.03f;
        step.points = {p, p, p};
        step.points[1].expectedError = -1.f;
        step.points[2].converged = false;
        QVector<TrackedPoint> tracked = startTracking(step);
        bankIncrement(tracked, step);
        for (CorrelationPoint &q : step.points) {
            q.converged = true;
            q.expectedError = 0.04f;
        }
        const CorrelationResult total = composeTotalField(tracked, step);
        QVERIFY(std::abs(total.points.at(0).expectedError - 0.05f) < 1e-6f);
        // one of the two unknown, and lost
        QCOMPARE(total.points.at(1).expectedError, -1.f);
        QCOMPARE(total.points.at(2).expectedError, -1.f);
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestMatchError)
#include "test_match_error.moc"
