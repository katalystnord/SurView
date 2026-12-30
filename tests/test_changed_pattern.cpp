// Leaving out where the pattern itself changed (core/ChangedPattern.h,
// CorrelationSettings::leaveOutChanged).
//
// Photographs of speckles drawn from a formula, moved exactly, some of them then moved
// elsewhere as paint that came off, and measured as any others.
//
// Negative checks, 2026-12-28. Caught: either of the two limits gone; brightness not evened
// out, or evened by what had changed; pixels judged one by one; the cuts forgotten; one round
// only; an answer the solver failed at taken; no pull-in; the error stated for the whole
// subset; the share not stated, and the points with too little left not counted.
// Caught as well: no far better neighbor asked how a point moves, or not asked what is usual; the
// changed pixels taken for something that divides the specimen.
// Caught, 2026-12-30: a point given its whole subset back keeping its earlier answer (3 of 770, 0.0034 px).
// NOT caught: the second-order terms left out in the judging, which are small over the few
// pixels that each point judges.
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/Roi.h"

#include "speckle_photos.h"

#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <cmath>
#include <functional>

using namespace speckle_photos;

namespace {

struct Scores { double truth = 0, expected = 0; int n = 0; };

class TestChangedPattern : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    CorrelationResult measure(const cv::Mat &before, const cv::Mat &after, bool leaveOut, int order = 1, const RegionOfInterest &region = {},
                              CorrelationSettings::Solver solver = CorrelationSettings::ICGN)
    {
        const QString a = m_dir.filePath(QStringLiteral("a.png")), b = m_dir.filePath(QStringLiteral("b.png"));
        cv::imwrite(a.toStdString(), before);
        cv::imwrite(b.toStdString(), after);
        CorrelationSettings s;
        s.solver = solver;
        s.shapeOrder = order;
        s.gridStep = 12;
        s.maxIterations = 20;
        s.leaveOutChanged = leaveOut;
        s.followLight = false;       // has cases of its own (test_changed_light)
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
            const cv::Point2d to = speckle_photos::moved(p.x, p.y);
            s.truth += (std::pow(p.x + p.u - to.x, 2) + std::pow(p.y + p.v - to.y, 2)) / 2;
            s.expected += double(p.expectedError) * p.expectedError;
            s.n++;
        }
        return {std::sqrt(s.truth / s.n), std::sqrt(s.expected / s.n), s.n};
    }
    // How many points differ in each number, and the first of them; empty if none does.
    static QByteArray difference(const CorrelationResult &a, const CorrelationResult &b)
    {
        const std::pair<const char *, float CorrelationPoint::*> numbers[] = {
            {"u", &CorrelationPoint::u}, {"v", &CorrelationPoint::v}, {"zncc", &CorrelationPoint::zncc},
            {"eyy", &CorrelationPoint::eyy}, {"expectedError", &CorrelationPoint::expectedError}};
        QString all;
        for (const auto &[name, number] : numbers) {
            int many = 0, first = -1;
            for (int i = 0; i < a.points.size(); i++) {
                if (!(a.points[i].*number == b.points[i].*number) && many++ == 0)
                    first = i;
            }
            if (many > 0)
                all += QStringLiteral("%1 at %2 points, first %3: %4 and %5. ").arg(QLatin1String(name)).arg(many).arg(first)
                           .arg(a.points[first].*number, 0, 'g', 9).arg(b.points[first].*number, 0, 'g', 9);
        }
        return all.toUtf8();
    }
    static QByteArray said(const Scores &a, const Scores &b)
    {
        return QStringLiteral("kept in: %1 px off, %2 expected, %3 points; left out: %4, %5, %6")
            .arg(a.truth).arg(a.expected).arg(a.n).arg(b.truth).arg(b.expected).arg(b.n).toUtf8();
    }

private slots:
    void where_nothing_changed_the_answers_are_the_same_to_the_last_digit()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1), after = drawn(speckles, true, 2);
        const CorrelationResult in = measure(before, after, false), out = measure(before, after, true);
        QVERIFY(out.changeLookedFor && !in.changeLookedFor);
        QCOMPARE(out.changedPattern, 0.0);
        QCOMPARE(out.points.size(), in.points.size());
        QVERIFY(in.converged > 500);
        // ⚑ Failed on GitHub's Linux computers and never here, 2026-12-28: their compiler builds for x86-64-v3,
        // and the expected error's last digit followed where its values lay in memory. To see it here,
        // configure with -DCMAKE_CXX_FLAGS=-march=x86-64-v3 and run it a few times. So it says which
        // number differs, and whether it does between two runs of the same settings as well.
        const QByteArray differs = difference(in, out);
        if (!differs.isEmpty())
            QFAIL(differs + "; the same run twice: " + difference(in, measure(before, after, false)));
        for (const CorrelationPoint &p : out.points)
            QVERIFY(p.changedShare == 0.f && p.validShare == 1.f);
        QVERIFY(changedPatternReport(out).isEmpty());
    }

    void speckles_that_went_elsewhere_no_longer_pull_at_the_points()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1), after = drawn(replaced(speckles, 0.05, 9), true, 2);
        for (const SolverChoice &c : offeredSolverChoices()) {
            const CorrelationResult out = measure(before, after, true, c.shapeOrder, {}, c.solver);
            const Scores in = score(measure(before, after, false, c.shapeOrder, {}, c.solver)), left = score(out);
            qInfo() << solverDisplayName(c.solver) << c.shapeOrder << said(in, left).constData() << out.changedPattern;
            QVERIFY2(left.truth < in.truth / 5 && left.n >= in.n, said(in, left));
            // and what it says of itself is still about right
            QVERIFY2(left.expected > 0.75 * left.truth && left.expected < 1.8 * left.truth, said(in, left));
            QVERIFY(out.changedPattern > 0.01 && out.changedPattern < 0.2 && out.changedPoints > 0.9 * out.converged);
            QVERIFY(!changedPatternReport(out).isEmpty());
        }
    }

    void other_light_and_a_softer_focus_are_not_a_changed_pattern()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat soft, light;
        cv::GaussianBlur(drawn(speckles, true, 2), soft, {}, 1.0);
        drawn(speckles, true, 2).convertTo(light, CV_32F);
        for (int y = 0; y < kHeight; y++)
            for (int x = 0; x < kWidth; x++)
                light.at<float>(y, x) *= float(0.7 + 0.3 * x / kWidth);
        light.convertTo(light, CV_8U);
        for (const cv::Mat &after : {soft, light}) {
            const Scores in = score(measure(before, after, false)), out = score(measure(before, after, true));
            qInfo() << said(in, out).constData();
            QVERIFY2(out.truth < 1.05 * in.truth && out.n == in.n, said(in, out));
        }
    }

    void beside_a_cut_both_are_left_out_and_told_apart()
    {
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat after = drawn(replaced(speckles, 0.05, 9), true, 2);
        const cv::Rect hole(180, 150, 70, 60);
        drawn(pattern(77), true, 5)(hole).copyTo(after(hole));
        RegionOfInterest region;
        region.shapes = {{RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(kWidth - 1, kHeight - 1)}},
                         {RegionShape::Rectangle, RegionShape::Cut,
                          {QPoint(hole.x - 4, hole.y - 4), QPoint(hole.x + hole.width + 4, hole.y + hole.height + 4)}}};
        const CorrelationResult in = measure(before, after, false, 1, region), out = measure(before, after, true, 1, region);
        const auto beside = [](const CorrelationPoint &p) { return p.masked; };
        const Scores a = score(in, beside), b = score(out, beside);
        QVERIFY2(b.n > 20 && b.truth < a.truth / 3, said(a, b));
        QCOMPARE(out.maskedPoints, in.maskedPoints);
        for (int i = 0; i < in.points.size(); i++) {
            QCOMPARE(out.points[i].masked, in.points[i].masked);
            QVERIFY(std::abs(out.points[i].validShare + out.points[i].changedShare - in.points[i].validShare) < 1e-5f);
        }
    }

    void where_too_little_is_left_the_point_keeps_its_answer_and_is_counted()
    {
        // A patch painted over altogether: nothing in it can be measured again.
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat after = drawn(speckles, true, 2);
        const cv::Rect patch(170, 140, 80, 80);
        drawn(pattern(77), true, 5)(patch).copyTo(after(patch));
        const CorrelationResult in = measure(before, after, false), out = measure(before, after, true);
        QCOMPARE(out.converged, in.converged);
        QVERIFY(out.changedTooMuch > 0);
        QCOMPARE(changedPatternReport(out).size(), 2);
        // and around it the points come right
        const auto around = [&](const CorrelationPoint &p) {
            return p.x > patch.x - 14 && p.x < patch.x + 94 && p.y > patch.y - 14 && p.y < patch.y + 94
                   && !(p.x > patch.x - 4 && p.x < patch.x + 84 && p.y > patch.y - 4 && p.y < patch.y + 84);
        };
        const Scores a = score(in, around), b = score(out, around);
        qInfo() << said(a, b).constData();
        QVERIFY2(b.n >= 10 && b.truth < a.truth / 5, said(a, b));
    }

    void a_point_that_nothing_changed_for_after_all_is_measured_on_its_whole_subset()
    {
        // The first look, by answers the patch still pulled at, takes too much for changed. A later
        // one gives some of it back, and the points there kept the answer without it.
        const auto speckles = pattern(3);
        const cv::Mat before = drawn(speckles, false, 1);
        cv::Mat after = drawn(speckles, true, 2);
        const cv::Rect patch(170, 140, 80, 80);
        drawn(pattern(77), true, 5)(patch).copyTo(after(patch));
        const CorrelationResult in = measure(before, after, false), out = measure(before, after, true);
        int whole = 0, off = 0;
        double worst = 0;
        for (int i = 0; i < in.points.size(); i++) {
            const CorrelationPoint &p = out.points[i], &q = in.points[i];
            if (!p.converged || !q.converged || p.changedShare != 0.f || q.zncc < 0.9f)
                continue;
            const double d = std::hypot(p.u - q.u, p.v - q.v);
            whole++;
            off += d > 0.001;
            worst = std::max(worst, d);
        }
        QVERIFY(whole > 500);
        QVERIFY2(off == 0, qPrintable(QStringLiteral("%1 of %2, up to %3 px").arg(off).arg(whole).arg(worst)));
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestChangedPattern)
#include "test_changed_pattern.moc"
