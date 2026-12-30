// Following light that changed within a subset (core/ChangedLight.h, CorrelationSettings::followLight).
//
// Photographs of speckles drawn from a formula and moved exactly, then stained, shaded or worn, and measured as any others.
//
// Negative checks, 2026-12-30, each red: a point asked itself where one beside it matches far better; one round only; acting
// where nothing changed, or never; brightness without contrast; pixels already left out asked; looking four times as
// far around; wear not looked for again in the new light; the error judged on the old reference; the share not stated.
#include "core/Correlation.h"
#include "core/Masking.h"

#include "speckle_photos.h"

#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <cmath>

using namespace speckle_photos;

namespace {

struct Scores { double truth = 0, expected = 0, strain = 0; int n = 0; };

class TestChangedLight : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    const std::vector<Speckle> m_speckles = pattern(3);
    const cv::Mat m_before = drawn(m_speckles, false, 1), m_plain = drawn(m_speckles, true, 2);

    CorrelationResult measure(const cv::Mat &after, bool follow, bool leaveOut = true, int order = 1,
                              CorrelationSettings::Solver solver = CorrelationSettings::ICGN, const cv::Mat &before = {})
    {
        const QString a = m_dir.filePath(QStringLiteral("a.png")), b = m_dir.filePath(QStringLiteral("b.png"));
        cv::imwrite(a.toStdString(), before.empty() ? m_before : before);
        cv::imwrite(b.toStdString(), after);
        CorrelationSettings s;
        s.solver = solver;
        s.shapeOrder = order;
        s.gridStep = 12;
        s.maxIterations = 20;
        s.leaveOutChanged = leaveOut;
        s.followLight = follow;
        CorrelationRunner runner(s, {}, a, b);
        CorrelationResult result;
        connect(&runner, &CorrelationRunner::finished, this, [&](const CorrelationResult &r) { result = r; });
        runner.run();
        return result;
    }
    static Scores score(const CorrelationResult &r)
    {
        Scores s;
        int fitted = 0;
        for (const CorrelationPoint &p : r.points) {
            if (!p.converged)
                continue;
            const cv::Point2d to = speckle_photos::moved(p.x, p.y);
            s.truth += (std::pow(p.x + p.u - to.x, 2) + std::pow(p.y + p.v - to.y, 2)) / 2;
            s.expected += double(p.expectedError) * p.expectedError;
            s.n++;
            if (p.strainFitted)
                s.strain += std::pow(p.exx - 0.004, 2), fitted++;
        }
        return {std::sqrt(s.truth / s.n), std::sqrt(s.expected / s.n), std::sqrt(s.strain / std::max(1, fitted)), s.n};
    }
    static QByteArray said(const Scores &a, const Scores &b)
    {
        return QStringLiteral("not followed: %1 px off, %2 expected, strain %3, %4 points; followed: %5, %6, %7, %8")
            .arg(a.truth).arg(a.expected).arg(a.strain).arg(a.n).arg(b.truth).arg(b.expected).arg(b.strain).arg(b.n).toUtf8();
    }
    // A stain that lies on the specimen and moves with it: `take` of the light gone where it is darkest,
    // in patches some 50 px across.
    static cv::Mat stained(const cv::Mat &after, double take)
    {
        cv::Mat out = after.clone();
        for (int y = 0; y < out.rows; y++)
            for (int x = 0; x < out.cols; x++) {
                cv::Point2d p(x, y);
                for (int i = 0; i < 20; i++)
                    p += cv::Point2d(x, y) - speckle_photos::moved(p.x, p.y);
                const double much = 0.5 + 0.5 * std::sin(p.x / 8 + 1) * std::sin(p.y / 9.6 + 0.4 * std::sin(p.x / 20));
                out.at<uchar>(y, x) = cv::saturate_cast<uchar>(after.at<uchar>(y, x) * (1 - take * much));
            }
        return out;
    }

private slots:
    void where_the_light_did_not_change_the_answers_are_the_same_to_the_last_digit()
    {
        const CorrelationResult off = measure(m_plain, false), on = measure(m_plain, true);
        QVERIFY(on.lightLookedFor && !off.lightLookedFor && on.converged > 500);
        QCOMPARE(on.changedLight, 0.0);
        QVERIFY(changedLightReport(on).isEmpty() && changedLightStatement(on).contains("nowhere") && changedLightStatement(off).isEmpty());
        QCOMPARE(on.points.size(), off.points.size());
        for (int i = 0; i < on.points.size(); i++) {
            const CorrelationPoint &a = on.points[i], &b = off.points[i];
            QVERIFY(a.u == b.u && a.v == b.v && a.zncc == b.zncc);
        }
    }

    void a_stain_with_soft_edges_no_longer_pulls_at_the_points()
    {
        const cv::Mat after = stained(m_plain, 0.5);
        for (const SolverChoice &c : offeredSolverChoices()) {
            const CorrelationResult on = measure(after, true, true, c.shapeOrder, c.solver);
            const Scores a = score(measure(after, false, true, c.shapeOrder, c.solver)), b = score(on);
            qInfo() << solverDisplayName(c.solver) << c.shapeOrder << said(a, b).constData() << on.changedLight;
            QVERIFY2(b.truth < a.truth / 4 && b.strain < a.strain / 4 && b.n >= a.n, said(a, b));
            // and what it says of itself is still about right
            QVERIFY2(b.expected > 0.6 * b.truth && b.expected < 2.5 * b.truth, said(a, b));
            QVERIFY(on.changedLight > 0.9 && changedLightReport(on).size() == 1);
        }
    }

    void a_faint_stain_and_slanted_light_are_followed_too()
    {
        cv::Mat slanted = m_plain.clone();
        for (int y = 0; y < slanted.rows; y++)
            for (int x = 0; x < slanted.cols; x++)
                slanted.at<uchar>(y, x) = uchar(slanted.at<uchar>(y, x) * (0.7 + 0.3 * x / slanted.cols));
        const Scores fa = score(measure(stained(m_plain, 0.1), false)), fb = score(measure(stained(m_plain, 0.1), true));
        QVERIFY2(fb.truth < fa.truth / 2, said(fa, fb));
        const Scores sa = score(measure(slanted, false)), sb = score(measure(slanted, true));
        QVERIFY2(sb.truth < 0.85 * sa.truth, said(sa, sb));
    }

    void a_stain_on_a_worn_pattern_is_told_from_the_wear()
    {
        const cv::Mat after = stained(drawn(replaced(m_speckles, 0.05, 9), true, 2), 0.5);
        const CorrelationResult off = measure(after, false), on = measure(after, true), alone = measure(after, true, false);
        const Scores a = score(off), b = score(on), c = score(alone);
        qInfo() << said(a, b).constData() << "without leaving anything out" << c.truth << on.changedPattern << on.changedLight;
        QVERIFY2(b.truth < a.truth / 4 && b.truth < c.truth / 2 && b.n >= a.n, said(a, b));
        QVERIFY(on.changedPattern > 0.02 && on.changedPoints > 0.5 * on.converged);
    }

    // Another pattern altogether is no change of light, and what lies on it must not look better for it.
    void a_place_painted_over_is_not_taken_for_a_change_of_light()
    {
        cv::Mat after = stained(m_plain, 0.2);
        const cv::Rect patch(170, 140, 80, 80);
        drawn(pattern(77), true, 5)(patch).copyTo(after(patch));
        const CorrelationResult off = measure(after, false), on = measure(after, true);
        const Scores a = score(off), b = score(on);
        qInfo() << said(a, b).constData();
        QVERIFY2(b.truth < 0.7 * a.truth && b.strain < 0.5 * a.strain && b.expected > 0.6 * b.truth, said(a, b));
        for (const CorrelationPoint &p : on.points) {
            const cv::Point2d to = speckle_photos::moved(p.x, p.y);
            const double astray = std::hypot(p.x + p.u - to.x, p.y + p.v - to.y);
            QVERIFY2(!p.converged || astray < 0.3 || (p.expectedError > astray / 3 && p.zncc < 0.99f),
                     qPrintable(QStringLiteral("%1 %2: %3 px off, states %4, correlates %5").arg(p.x).arg(p.y).arg(astray).arg(p.expectedError).arg(p.zncc)));
        }
    }

    // Speckles so coarse that a change of light a few px wide could stand in for movement.
    void coarse_speckles_that_moved_are_not_taken_for_a_change_of_light()
    {
        std::vector<Speckle> coarse;
        for (size_t i = 0; i < m_speckles.size(); i += 6) {
            coarse.push_back(m_speckles[i]);
            coarse.back().radius *= 2.5;
        }
        const cv::Mat before = drawn(coarse, false, 1), after = stained(drawn(coarse, true, 2), 0.2);
        const Scores a = score(measure(after, false, true, 1, CorrelationSettings::ICGN, before)),
                     b = score(measure(after, true, true, 1, CorrelationSettings::ICGN, before));
        qInfo() << said(a, b).constData();
        QVERIFY2(b.truth < a.truth / 2.5 && b.n >= a.n, said(a, b));
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestChangedLight)
#include "test_changed_light.moc"
