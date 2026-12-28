// Several photographs of each visit, measured one by one and combined. Answers written by hand
// with known noise; tests/test_visit_window.cpp has photographs.
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: the reference visit not taken off, or its
// own zero forgotten; the noise as of one photograph; everything that may be off averaged, or
// nothing; a point or a strain found in the lesser part of them kept; an unfitted strain averaged
// in; the reference left out of the scatter; mm not combined; trembling not said; on the map, a scatter
// that is not known drawn as zero, an empty map offered, or the one in mm offered with one camera.

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/Visits.h"

#include <QtTest>

#include <cmath>
#include <random>

class TestVisits : public QObject
{
    Q_OBJECT

    static constexpr int kPoints = 3000;
    static constexpr double kNoise = 0.01;      // px, of one photograph in one direction

    std::mt19937 m_any{7};
    std::normal_distribution<double> m_noise{0.0, kNoise};
    std::vector<double> m_reference;            // the reference photograph's own, the same in every answer

    void initReference()
    {
        m_reference.clear();
        for (int i = 0; i < 2 * kPoints; i++)
            m_reference.push_back(m_noise(m_any));
    }

    // Everything 1.5 px to the right and 0.25 up, or nothing at all.
    CorrelationResult answer(bool moved, bool space = false)
    {
        CorrelationResult one;
        one.gridColumns = kPoints;
        one.gridRows = 1;
        one.strainRequested = true;
        one.twoCameras.used = space;
        for (int i = 0; i < kPoints; i++) {
            CorrelationPoint p;
            p.gridIndex = i;
            p.x = float(5 * i);
            p.converged = true;
            p.zncc = 0.98f;
            p.u = float((moved ? 1.5 : 0.0) + m_noise(m_any) - m_reference[size_t(2 * i)]);
            p.v = float((moved ? -0.25 : 0.0) + m_noise(m_any) - m_reference[size_t(2 * i + 1)]);
            p.strainFitted = true;
            p.exx = 0.1f * p.u;
            p.noiseFloor = float(kNoise * std::sqrt(2.0));
            p.noiseFloorMeasured = true;
            p.expectedError = 0.02f;
            p.strainError = 0.002f;
            if (space) {
                p.space.located = p.space.measured = true;
                p.space.dx = p.u;
                p.space.dy = p.v;
                p.space.dz = p.u;
                p.space.sigmaX = p.space.sigmaY = p.space.sigmaZ = p.noiseFloor;
                p.space.errorX = p.space.errorY = p.space.errorZ = 0.02f;
            }
            one.points.append(p);
        }
        one.converged = kPoints;
        return one;
    }

    QVector<CorrelationResult> answers(int n, bool moved)
    {
        QVector<CorrelationResult> all;
        for (int i = 0; i < n; i++)
            all.append(answer(moved));
        return all;
    }

    static double off(const CorrelationResult &result)
    {
        double squares = 0;
        for (const CorrelationPoint &p : result.points)
            squares += (std::pow(p.u - 1.5, 2) + std::pow(p.v + 0.25, 2)) / (2 * result.points.size());
        return std::sqrt(squares);
    }

private slots:
    void init() { initReference(); }

    // ⚑ Nine photographs of the later visit alone gain a quarter; nine of each, two thirds.
    void noise_falls_as_it_is_said_to()
    {
        for (const auto &[later, first] : {std::pair(1, 1), std::pair(9, 1), std::pair(9, 9), std::pair(4, 2)}) {
            const CorrelationResult one = combineVisit(answers(later, true), answers(first - 1, false));
            const double is = off(one), expected = kNoise * std::sqrt(1.0 / later + 1.0 / first);
            qInfo("%d and %d: off %.5f px, expected %.5f, said %.5f", later, first, is, expected, one.points.first().noiseFloor);
            QVERIFY(std::fabs(is / expected - 1) < 0.05);
            QVERIFY(std::fabs(one.points.first().noiseFloor / expected - 1) < 0.001);
            QCOMPARE(one.converged, kPoints);
            QCOMPARE(one.visit.photographs, later);
            QCOMPARE(one.visit.ofReference, first);
        }
    }

    void strain_is_averaged_with_the_movement()
    {
        const CorrelationResult one = combineVisit(answers(5, true), answers(4, false));
        for (const CorrelationPoint &p : one.points)
            QVERIFY(std::fabs(p.exx - 0.1f * p.u) < 1e-6);
        QCOMPARE(one.strainFitted, kPoints);
    }

    void only_the_noise_is_taken_from_what_may_be_off()
    {
        const CorrelationResult one = combineVisit(answers(4, true), answers(3, false));
        const double rest = 0.02 * 0.02 - 2 * kNoise * kNoise, noise = 2 * kNoise * kNoise / 4;
        const CorrelationPoint &p = one.points.first();
        QVERIFY(std::fabs(p.expectedError - std::sqrt(rest + noise)) < 1e-6);
        QVERIFY(std::fabs(p.strainError / 0.002 - p.expectedError / 0.02) < 1e-4);
    }

    void how_far_photographs_of_one_moment_differ_is_seen_and_not_calculated()
    {
        const CorrelationResult one = combineVisit(answers(6, true), answers(5, false));
        QVERIFY(std::fabs(one.visit.scatter / kNoise - 1) < 0.1);
        QVERIFY(std::fabs(one.visit.fromNoise / kNoise - 1) < 0.01);
        QVERIFY(!visitReport(one).join(' ').contains("Something else moves"));

        // the camera trembles
        QVector<CorrelationResult> shaken = answers(6, true);
        std::normal_distribution<double> tremble(0, 0.05);
        for (CorrelationResult &photo : shaken) {
            const float by = float(tremble(m_any));
            for (CorrelationPoint &p : photo.points)
                p.u += by;
        }
        const CorrelationResult other = combineVisit(shaken, answers(5, false));
        QVERIFY(other.visit.scatter > 0.02);
        QVERIFY(visitReport(other).join(' ').contains("Something else moves"));

        // two of the reference visit are two photographs of one moment, the reference one of them
        const double two = combineVisit(answers(1, true), answers(1, false)).visit.scatter;
        QVERIFY(two > 0.6 * kNoise && two < 1.2 * kNoise);

        // one photograph of each cannot tell
        const CorrelationResult single = combineVisit(answers(1, true), {});
        QCOMPARE(single.visit.scatter, -1.0);
        QVERIFY(!visitReport(single).join(' ').contains("differ"));
    }

    // One corner of the field trembles and the rest does not: that is where, which the middle point's figure hides.
    void a_map_shows_where_they_differ()
    {
        QVector<CorrelationResult> later = answers(6, true);
        std::normal_distribution<double> tremble(0, 0.1);
        for (CorrelationResult &photo : later) {
            const float by = float(tremble(m_any));
            for (int i = 0; i < 100; i++)
                photo.points[i].v += by;
        }
        const CorrelationResult one = combineVisit(later, answers(5, false));
        QVERIFY(fieldChannelHasValues(FieldChannel::RepeatScatter, one));
        const QVector<float> map = layoutField(one, FieldChannel::RepeatScatter);
        for (int i = 0; i < 100; i++)
            QVERIFY(map.at(i) > 0.025f);
        double rest = 0;
        for (int i = 100; i < kPoints; i++)
            rest += map.at(i) / (kPoints - 100);
        QVERIFY(std::fabs(rest / kNoise - 1) < 0.1);
        QVERIFY(one.visit.scatter < 0.012);
        QCOMPARE(fieldChannelUnit(FieldChannel::RepeatScatter), QString("px"));
        QCOMPARE(fieldChannelUnit(FieldChannel::MovementRepeatScatter), QString("mm"));
        QVERIFY(fieldChannelApplies(FieldChannel::RepeatScatter, false) && !fieldChannelApplies(FieldChannel::RepeatScatter, true));
        QVERIFY(!fieldChannelApplies(FieldChannel::MovementRepeatScatter, false) && fieldChannelApplies(FieldChannel::MovementRepeatScatter, true));

        // Nothing to show: single photographs, one of each visit, and strain lost in a fit, which an average is not asked for.
        QVERIFY(!fieldChannelHasValues(FieldChannel::RepeatScatter, answer(true)));
        QVERIFY(!fieldChannelHasValues(FieldChannel::RepeatScatter, combineVisit(answers(1, true), {})));
        QVERIFY(!fieldChannelHasValues(FieldChannel::StrainFlattened, one));
        CorrelationResult looked = answer(true);
        looked.strainFitted = kPoints;
        looked.points[4].strainFlattened = 0.f;
        QVERIFY(fieldChannelHasValues(FieldChannel::StrainFlattened, looked));
        QVERIFY(fieldChannelHasValues(FieldChannel::StrainXX, looked) && !fieldChannelHasValues(FieldChannel::RecoveredOnSecondPass, looked));
        looked.strainFitted = 0;
        QVERIFY(!fieldChannelHasValues(FieldChannel::StrainXX, looked) && fieldChannelHasValues(FieldChannel::NoiseFloor, looked));
    }

    void a_point_found_in_the_lesser_part_of_them_is_not_measured()
    {
        QVector<CorrelationResult> later = answers(5, true), first = answers(4, false);
        const auto lose = [](CorrelationPoint &p) {
            p.converged = false;
            p.u = 40.f;
            p.failureReason = "lost";
        };
        lose(later[0].points[0]);       // the first of them, and the one its place is taken from
        lose(later[3].points[0]);
        for (int k = 0; k < 3; k++)
            lose(later[k].points[1]);
        for (int k = 0; k < 3; k++)
            lose(first[k].points[2]);
        const CorrelationResult one = combineVisit(later, first);
        QVERIFY(one.points[0].converged);
        QVERIFY(std::fabs(one.points[0].u - 1.5) < 0.04);
        QVERIFY(!one.points[1].converged);
        QCOMPARE(one.points[1].failureReason, QString("lost"));
        QCOMPARE(one.points[1].x, 5.f);
        QVERIFY(!one.points[2].converged);
        QVERIFY(one.points[2].failureReason.contains("reference visit"));
        QCOMPARE(one.converged, kPoints - 2);
        QCOMPARE(one.failuresByReason.size(), 2);
    }

    void strain_fitted_in_the_lesser_part_of_them_is_none()
    {
        QVector<CorrelationResult> later = answers(3, true);
        later[0].points[0].strainFitted = false;
        later[0].points[0].exx = 9.f;
        for (int k = 0; k < 2; k++)
            later[k].points[1].strainFitted = false;
        const CorrelationResult one = combineVisit(later, answers(2, false));
        QVERIFY(one.points[0].strainFitted);
        QVERIFY(std::fabs(one.points[0].exx - 0.15) < 0.01);
        QVERIFY(!one.points[1].strainFitted);
        QCOMPARE(one.strainFitted, kPoints - 1);
    }

    void in_space_the_movement_in_millimeters_is_combined_too()
    {
        QVector<CorrelationResult> later, first;
        for (int i = 0; i < 4; i++)
            later.append(answer(true, true));
        for (int i = 0; i < 3; i++)
            first.append(answer(false, true));
        const CorrelationResult one = combineVisit(later, first);
        double squares = 0;
        for (const CorrelationPoint &p : one.points)
            squares += std::pow(p.space.dz - 1.5, 2) / kPoints;
        QVERIFY(std::fabs(std::sqrt(squares) / (kNoise * std::sqrt(0.5)) - 1) < 0.05);
        QVERIFY(std::fabs(one.points.first().space.sigmaZ / (kNoise * std::sqrt(0.5)) - 1) < 0.001);
        QVERIFY(one.points.first().space.errorZ < 0.02f);
        QVERIFY(std::fabs(one.visit.fromNoise / kNoise - 1) < 0.01);
        QVERIFY(visitReport(one).join(' ').contains("mm at the middle point"));
    }

    void images_belong_to_visits_by_their_place()
    {
        // the reference is image 0
        QCOMPARE(visitOf(1, 3), 0);
        QCOMPARE(visitOf(2, 3), 0);
        QCOMPARE(visitOf(3, 3), 1);
        QCOMPARE(visitOf(5, 3), 1);
        QCOMPARE(visitOf(6, 3), 2);
        QCOMPARE(visitOf(4, 1), 4);
        QVERIFY(photographsPerVisitNote(3, 8).contains("next 3"));
        QVERIFY(!photographsPerVisitNote(3, 8).contains("missing"));
        QVERIFY(photographsPerVisitNote(3, 7).contains("only 2"));
        QVERIFY(photographsPerVisitNote(3, 2).contains("no later visit"));
        QVERIFY(visitReport(CorrelationResult()).isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestVisits)
#include "test_visits.moc"
