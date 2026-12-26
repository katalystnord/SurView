// A strain map as a relief: where it stands, what is left out, and what is said of it.
//
// NEGATIVE CHECKS (2026-12-26), six, each red: a point without strain set at zero; corners
// named by their number before the gap; any map taken; its size measured from the least strain
// and not from zero; strain no larger than its error drawn as tall as any; the holes not said.

#include "core/Correlation.h"
#include "core/Relief.h"

#include <QtTest>

namespace {

// 5 by 4 points, 10 px apart; exx grows along x, eyy is all one value below zero.
CorrelationResult plate()
{
    CorrelationResult result;
    result.gridColumns = 5;
    result.gridRows = 4;
    result.step = 10;
    result.strainRequested = true;
    for (int row = 0; row < 4; row++) {
        for (int column = 0; column < 5; column++) {
            CorrelationPoint point;
            point.gridIndex = row * 5 + column;
            point.x = 100.f + 10.f * column;
            point.y = 40.f + 10.f * row;
            point.converged = point.strainFitted = true;
            point.exx = 0.002f * column;
            point.eyy = -0.004f;
            result.points.append(point);
        }
    }
    result.converged = result.strainFitted = 20;
    return result;
}

} // namespace

class TestRelief : public QObject
{
    Q_OBJECT

private slots:
    void every_point_with_strain_stands_as_tall_as_its_strain()
    {
        const Relief relief = strainRelief(plate(), FieldChannel::StrainXX);
        QCOMPARE(relief.value.size(), 20);
        QCOMPARE(relief.quads.size(), 12);
        QCOMPARE(relief.without, 0);
        QVERIFY(std::abs(relief.value.at(3) - 0.006) < 1e-8);
        QVERIFY(std::abs(strainRelief(plate(), FieldChannel::StrainYY).value.at(3) + 0.004) < 1e-8);
    }

    void a_point_without_strain_is_a_hole_and_never_stands_at_zero()
    {
        CorrelationResult result = plate();
        result.points[6].strainFitted = false;      // its strain is left at whatever it was
        result.points[6].exx = 0;
        const Relief relief = strainRelief(result, FieldChannel::StrainXX);
        QCOMPARE(relief.without, 1);
        QCOMPARE(relief.quads.size(), 8);       // the four cells around it are gone
        QVERIFY(!relief.pointSource.contains(6));
        for (const FieldMeshQuad &q : relief.quads) {
            // a cell still joins neighbors: 10 px a side
            const auto at = [&](int i) { return result.points.at(relief.pointSource.at(i)); };
            QCOMPARE(at(q.b).x - at(q.a).x, 10.f);
            QCOMPARE(at(q.d).y - at(q.a).y, 10.f);
            QCOMPARE(at(q.c).x, at(q.b).x);
        }
        QVERIFY(reliefNote(result, FieldChannel::StrainXX, relief).contains("1 of 20 points have no strain"));
    }

    void only_strain_is_shown_this_way()
    {
        for (FieldChannel channel : {FieldChannel::DisplacementX, FieldChannel::NoiseFloor, FieldChannel::Height}) {
            QVERIFY(strainRelief(plate(), channel).isEmpty());
            QVERIFY(reliefNote(plate(), channel, {}).contains("Choose a map of strain"));
        }
    }

    void it_is_drawn_a_third_as_tall_as_it_is_wide_to_a_round_number()
    {
        const CorrelationResult result = plate();
        // 40 px wide and 0.008 of strain: 13.3 px for all of it is 16.7 px for 0.01
        QCOMPARE(reliefTallness(result, strainRelief(result, FieldChannel::StrainXX)), 10.0);
        // all of it one value: what counts is how far that is from zero
        QCOMPARE(reliefTallness(result, strainRelief(result, FieldChannel::StrainYY)), 20.0);
        // strain no larger than its own error stays low
        CorrelationResult noise = result;
        for (CorrelationPoint &p : noise.points)
            p.strainError = 0.004f;
        QCOMPARE(reliefTallness(noise, strainRelief(noise, FieldChannel::StrainXX)), 1.0);
        for (CorrelationPoint &p : noise.points)
            p.strainError = 0.0001f;
        QCOMPARE(reliefTallness(noise, strainRelief(noise, FieldChannel::StrainXX)), 10.0);
        CorrelationResult still = result;
        for (CorrelationPoint &p : still.points)
            p.exx = 0;
        QCOMPARE(reliefTallness(still, strainRelief(still, FieldChannel::StrainXX)), 0.0);
        QCOMPARE(reliefScale(200), QString("0.01 of strain stands 200 px tall"));
    }

    void its_axis_is_marked_at_round_strains_with_zero_among_them()
    {
        const auto same = [](const QVector<double> &a, const QVector<double> &b) {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](double p, double q) { return std::abs(p - q) < 1e-12; });
        };
        QVERIFY(same(reliefTicks(-0.032, 0.049), {-0.02, 0, 0.02, 0.04}));
        QVERIFY(same(reliefTicks(0.011, 0.031), {0, 0.01, 0.02, 0.03}));
        QVERIFY(same(reliefTicks(-0.004, -0.004), {-0.004, -0.003, -0.002, -0.001, 0}));
        for (double most = 1e-5; most < 1; most *= 1.13) {
            const int marks = int(reliefTicks(-0.3 * most, most).size());
            QVERIFY2(marks >= 2 && marks <= 7, qPrintable(QStringLiteral("%1: %2").arg(most).arg(marks)));
        }
    }

    void nothing_said_of_it_could_be_said_of_a_measured_shape()
    {
        for (FieldChannel channel : {FieldChannel::StrainXX, FieldChannel::StrainYY, FieldChannel::StrainXY, FieldChannel::DisplacementX}) {
            const QString said = (reliefNote(plate(), channel, strainRelief(plate(), channel)) + reliefScale(10)).toLower();
            for (const char *word : {"height", "out-of-plane", "out of plane", "surface", "depth", " mm"})
                QVERIFY2(!said.contains(QLatin1String(word)), word);
        }
        QVERIFY(reliefNote(plate(), FieldChannel::StrainXX, strainRelief(plate(), FieldChannel::StrainXX)).contains("NOT the shape"));
    }
};

QTEST_GUILESS_MAIN(TestRelief)
#include "test_relief.moc"
