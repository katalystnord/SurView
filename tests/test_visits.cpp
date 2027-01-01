// Several photographs of each visit, measured one by one and combined. Answers written by hand
// with known noise; tests/test_visit_window.cpp has photographs.
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: the reference visit not taken off, or its
// own zero forgotten; the noise as of one photograph; everything that may be off averaged, or
// nothing; a point or a strain found in the lesser part of them kept; an unfitted strain averaged
// in; the reference left out of the scatter; mm not combined; trembling not said; on the map, a scatter
// that is not known drawn as zero, an empty map offered, or the one in mm offered with one camera.
// Flattened strain in an average (2027-01-01): caught with a turned face not laid flat, its movement or places not, the
// error along z forgotten, or the strain's own error told anew.

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/StrainError.h"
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

    static constexpr int kSide = 61, kStep = 5;
    static constexpr double kPeak = 0.01, kWide = 22;     // strain along x, and px from its middle
    // A peak of strain 150 px from the left, on a flat face or one turned by `turned` about its y axis.
    CorrelationResult peaked(bool moved, bool peak, double turned = -1)
    {
        CorrelationResult one;
        one.gridColumns = one.gridRows = kSide;
        one.step = kStep;
        one.strainRequested = true;
        one.strainRadius = 25;
        one.twoCameras.used = turned >= 0;
        for (int i = 0; i < kSide * kSide; i++) {
            CorrelationPoint p;
            p.gridIndex = i;
            p.x = float(kStep * (i % kSide));
            p.y = float(kStep * (i / kSide));
            const double off = (double(p.x) - 150) / kWide;
            const double by = !moved ? 0.0 : !peak ? 0.004 * (double(p.x) - 150) : kPeak * kWide * std::sqrt(M_PI / 2) * std::erf(off / M_SQRT2);
            p.converged = true;
            p.zncc = 0.98f;
            p.u = float(by + m_noise(m_any) - m_reference[size_t(2 * i) % m_reference.size()]);
            p.v = float(m_noise(m_any) - m_reference[size_t(2 * i + 1) % m_reference.size()]);
            p.noiseFloor = float(kNoise * std::sqrt(2.0));
            p.noiseFloorMeasured = true;
            p.expectedError = p.noiseFloor;
            p.strainFitted = true;
            p.strainReach = 25;
            p.strainError = 0.0003f;
            if (one.twoCameras.used) {
                // ten px to the mm, and the movement along the face
                p.space.located = p.space.measured = true;
                p.space.x = float(0.1 * double(p.x) * std::cos(turned));
                p.space.y = 0.1f * p.y;
                p.space.z = float(0.1 * double(p.x) * std::sin(turned));
                p.space.dx = float(0.1 * double(p.u) * std::cos(turned));
                p.space.dy = 0.1f * p.v;
                p.space.dz = float(0.1 * double(p.u) * std::sin(turned));
                p.space.sigmaX = p.space.sigmaY = p.space.sigmaZ = p.space.errorX = p.space.errorY = p.space.errorZ = 0.1f * p.noiseFloor;
                p.u = p.v = 0;      // what the left photograph shows is not what counts
            }
            one.points.append(p);
        }
        one.converged = one.strainFitted = kSide * kSide;
        return one;
    }

private slots:
    void init() { initReference(); }

    // ⚑ Fewer peaks hide in the noise of an average, and one that is flattened has to be said as with a single photograph.
    void a_peak_the_fit_flattened_is_told_in_an_average_too_data()
    {
        QTest::addColumn<double>("turned");
        QTest::newRow("one camera") << -1.0;
        QTest::newRow("two cameras") << 0.0;
        QTest::newRow("two cameras, a face turned by 50 degrees") << 50 * M_PI / 180;
    }
    void a_peak_the_fit_flattened_is_told_in_an_average_too()
    {
        QFETCH(double, turned);
        const auto many = [&](int n, bool moved, bool peak) {
            QVector<CorrelationResult> all;
            for (int i = 0; i < n; i++)
                all.append(peaked(moved, peak, turned));
            return all;
        };
        // strains looked at in the middle of the peak, and those said to have lost something
        const auto told = [](const CorrelationResult &r, bool there, int &looked, double &by) {
            int n = 0;
            looked = 0, by = 0;
            for (const CorrelationPoint &p : r.points) {
                if ((std::abs(p.x - 150) < 8) != there || (!there && std::abs(p.x - 150) < 90) || p.strainFlattened < 0)
                    continue;
                looked++;
                n += p.strainFlattened > 0;
                by += double(p.strainFlattened);
            }
            by /= std::max(1, n);
            return n;
        };
        CorrelationResult single = peaked(true, true, turned);
        stateFlattening(single, 8, 1);
        CorrelationResult both = combineVisit(many(8, true, true), many(7, false, true));
        QVERIFY(std::all_of(both.points.begin(), both.points.end(), [](const CorrelationPoint &p) { return p.strainFlattened < 0; }));
        const float error = both.points.at(1830).strainError;
        stateFlattening(both, 8, 1);
        int looked = 0, far = 0;
        double by = 0, away = 0, unused = 0;
        const int alone = told(single, true, looked, unused), now = told(both, true, looked, by), wrong = told(both, false, far, away);
        // what a plane within 25 px makes of the peak in its middle: the slope of the movement over a disk of points
        double top = 0, bottom = 0;
        for (int b = -5; b <= 5; b++)
            for (int a = -5; a <= 5; a++)
                if (a * a + b * b <= 25) {
                    top += 5 * a * kPeak * kWide * std::sqrt(M_PI / 2) * std::erf(5 * a / kWide / M_SQRT2);
                    bottom += 25 * a * a;
                }
        const double lost = kPeak - top / bottom;
        qInfo("lost %.5f; told at %d of %d in one photograph, %d in eight of each, by %.5f; elsewhere %d of %d; least seen %.5f, %.5f",
              lost, alone, looked, now, by, wrong, far, single.leastFlatteningSeen, both.leastFlatteningSeen);
        QVERIFY(looked > 150 && far > 1000);
        QVERIFY(now > 0.9 * looked && now > 2 * alone);
        QVERIFY(by > 0.4 * lost && by < 1.1 * lost);
        QVERIFY(wrong <= 0.003 * far);
        QVERIFY(std::abs(both.leastFlatteningSeen / single.leastFlatteningSeen - std::sqrt(1 / 8.0)) < 0.02);
        QCOMPARE(both.points.at(1830).strainError, error);      // that was told already
        QVERIFY(flatteningReport(both).contains("the fit flattened it"));

        CorrelationResult even = combineVisit(many(8, true, false), many(7, false, false));
        stateFlattening(even, 8, 1);
        QVERIFY2(flatteningReport(even).startsWith("No sign"), qPrintable(flatteningReport(even)));
    }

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

        // Half of them is not most, and of the reference visit its first photograph counts: two of four are not enough.
        QVector<CorrelationResult> four = answers(4, true), first = answers(3, false);
        for (int k = 0; k < 2; k++) {
            four[k].points[0].strainFitted = false;
            first[k].points[1].strainFitted = false;
        }
        first[0].points[2].strainFitted = false;
        const CorrelationResult half = combineVisit(four, first);
        QVERIFY(!half.points[0].strainFitted && !half.points[1].strainFitted && half.points[2].strainFitted);
    }

    // What may be off where the noise is not known: nothing of it is taken for noise.
    void an_error_without_a_noise_floor_is_not_made_smaller()
    {
        QVector<CorrelationResult> later = answers(4, true);
        for (CorrelationResult &photo : later) {
            photo.points[0].noiseFloorMeasured = false;
            photo.points[0].noiseFloor = 0.f;
            photo.points[1].expectedError = -1.f;
        }
        const CorrelationResult one = combineVisit(later, answers(3, false));
        QCOMPARE(one.points[0].expectedError, 0.02f);
        QVERIFY(one.points[1].expectedError < 0);
        QVERIFY(one.points[2].expectedError < 0.019f);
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
