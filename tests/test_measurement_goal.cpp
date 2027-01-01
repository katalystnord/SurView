// What a pattern was drawn to see, read from PatternFab's own file, and what a run says it reached.
//
// The fixture is what `patternfab-cli plan 10 6 400 0.002` wrote on 2027-01-01, all speckles but three taken out.
//
// NEGATIVE CHECKS (2027-01-01), thirteen changes, each red: the noise floor read for the expected error, points that
// were lost left out of the count, the planned scale used over the marked one, a newer goal read, two cameras in pixels.

#include "core/Correlation.h"
#include "core/MeasurementGoal.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

namespace {

const QString kFixture = QStringLiteral(SURVIEW_TEST_FIXTURES "/patternfab-goal.json");

// 5 µm to be seen at 50 px to the millimeter: a point may be off by 5 / 3 µm, which is 0.0833 px.
MeasurementGoal five()
{
    return {0.005, 12, 0.004, 50.0, QStringLiteral("plate.json")};
}

// `good` points that may be off by 0.01 px, then `poor` by 0.1, then `lost`.
CorrelationResult pointsOf(int good, int poor, int lost)
{
    CorrelationResult result;
    for (int i = 0; i < good + poor + lost; i++) {
        CorrelationPoint point;
        point.converged = i < good + poor;
        point.expectedError = i < good ? 0.01f : i < good + poor ? 0.1f : -1.f;
        // ⚑ A noise floor that says the opposite, so that a report reading it is found out.
        point.noiseFloor = 0.5f;
        point.noiseFloorMeasured = true;
        result.points.append(point);
    }
    return result;
}

} // namespace

class TestMeasurementGoal : public QObject
{
    Q_OBJECT

private slots:
    void the_goal_is_read_as_patternfab_writes_it()
    {
        MeasurementGoal goal;
        QCOMPARE(readMeasurementGoal(kFixture, goal), QString());
        QCOMPARE(goal.smallestMovementMm, 0.002);
        QCOMPARE(goal.subsetRadius, 8);
        QCOMPARE(goal.plannedPxPerMm, 40.0);
        QVERIFY(std::abs(goal.promisedNoisePx - 0.00688) < 1e-5);
        QCOMPARE(goal.name, QStringLiteral("patternfab-goal.json"));
    }

    void what_cannot_be_read_says_why_and_leaves_the_goal_alone_data()
    {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        QTest::addColumn<QString>("why");
        QTest::newRow("newer") << QByteArray("\"formatVersion\": 1") << QByteArray("\"formatVersion\": 2") << "newer PatternFab";
        QTest::newRow("no goal") << QByteArray("\"measurementGoal\"") << QByteArray("\"other\"") << "does not say what it was made to measure";
        QTest::newRow("no pattern") << QByteArray("\"physicalParameters\"") << QByteArray("\"other\"") << "is not a pattern file";
        QTest::newRow("no movement") << QByteArray("\"smallestMovementMm\": 0.002") << QByteArray("\"smallestMovementMm\": 0") << "lacks";
        QTest::newRow("no scale") << QByteArray("\"imagingResolutionPxPerMm\": 40.0") << QByteArray("\"imagingResolutionPxPerMm\": 0") << "lacks";
    }
    void what_cannot_be_read_says_why_and_leaves_the_goal_alone()
    {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        QFETCH(QString, why);
        QFile fixture(kFixture);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QByteArray text = fixture.readAll();
        QCOMPARE(text.count(from), 1);
        text.replace(from, to);
        QTemporaryDir folder;
        const QString path = folder.filePath(QStringLiteral("changed.json"));
        QFile changed(path);
        QVERIFY(changed.open(QIODevice::WriteOnly));
        changed.write(text);
        changed.close();
        MeasurementGoal goal = five();
        const QString problem = readMeasurementGoal(path, goal);
        QVERIFY2(problem.contains(why) && problem.contains(QStringLiteral("changed.json")), qPrintable(problem));
        QCOMPARE(goal.subsetRadius, 12);
    }

    void a_goal_is_met_where_95_of_100_points_see_it()
    {
        const QString met = measurementGoalReport(five(), pointsOf(95, 5, 0), 12, 0.02).join(QLatin1Char(' '));
        QVERIFY2(met.startsWith(QStringLiteral("Goal met: movements from 5 µm are seen at 95.0 per cent")), qPrintable(met));
        const QString missed = measurementGoalReport(five(), pointsOf(94, 6, 0), 12, 0.02).join(QLatin1Char(' '));
        QVERIFY2(missed.startsWith(QStringLiteral("Goal missed: movements from 5 µm are seen at only 94.0 per cent")), qPrintable(missed));
        // and what is seen instead: three times 0.1 px at 0.02 mm to the pixel
        QVERIFY2(missed.contains(QStringLiteral("see movements from 6 µm")), qPrintable(missed));
        QVERIFY2(missed.contains(QStringLiteral("promised noise of 0.004 px")), qPrintable(missed));
        QVERIFY2(missed.contains(QStringLiteral("Reached: 0.1 px, with 12 px.")), qPrintable(missed));
    }

    // Found unguarded by breaking lines at random, 2027-01-01.
    void the_share_is_said_without_needless_digits_and_few_points_are_enough()
    {
        const auto first = [](int good, int poor) { return measurementGoalReport(five(), pointsOf(good, poor, 0), 12, 0.02).first(); };
        QVERIFY2(first(100, 0).contains(QStringLiteral("seen at 100 per cent")), qPrintable(first(100, 0)));
        QVERIFY2(first(0, 30).contains(QStringLiteral("only 0 per cent")), qPrintable(first(0, 30)));
        QVERIFY2(first(1999, 1).contains(QStringLiteral("seen at 100 per cent")), qPrintable(first(1999, 1)));
        QVERIFY2(first(1, 1999).contains(QStringLiteral("only 0.1 per cent")), qPrintable(first(1, 1999)));
        // 95 of 100 of 21 points is the 20th, the last but one
        const QString one = measurementGoalReport(five(), pointsOf(20, 1, 0), 30, 0.02).join(QLatin1Char(' '));
        QVERIFY2(one.contains(QStringLiteral("Reached: 0.01 px")), qPrintable(one));
        QVERIFY(measurementGoalReport(five(), pointsOf(0, 1, 0), 12, 0.02).join(QLatin1Char(' ')).contains(QStringLiteral("Reached: 0.1 px")));
    }

    void a_point_that_was_not_found_sees_nothing()
    {
        QVERIFY(measurementGoalReport(five(), pointsOf(94, 0, 6), 12, 0.02).first().startsWith(QStringLiteral("Goal missed")));
    }

    void the_scale_of_the_photographs_counts_and_not_the_one_planned()
    {
        // At 0.05 mm to the pixel 0.1 px is 5 µm and may be 1.7; 0.01 px is 0.5 µm and will do.
        QVERIFY(measurementGoalReport(five(), pointsOf(100, 0, 0), 12, 0.05).first().startsWith(QStringLiteral("Goal met")));
        QVERIFY(measurementGoalReport(five(), pointsOf(100, 0, 0), 12, 0.2).first().startsWith(QStringLiteral("Goal missed")));
        // with none, the one planned, and that is said
        const QStringList without = measurementGoalReport(five(), pointsOf(100, 0, 0), 12, 0.0);
        QVERIFY(without.first().startsWith(QStringLiteral("Goal met")));
        QVERIFY2(without.last().contains(QStringLiteral("no scale")), qPrintable(without.last()));
        QVERIFY(!measurementGoalReport(five(), pointsOf(100, 0, 0), 12, 0.02).join(QString()).contains(QStringLiteral("no scale")));
    }

    void two_cameras_are_held_to_it_in_millimeters()
    {
        CorrelationResult result = pointsOf(100, 0, 0);
        result.twoCameras.used = true;
        for (CorrelationPoint &point : result.points) {
            point.expectedError = 9.f;
            point.space.errorX = 0.0003f;
            point.space.errorY = 0.0004f;
            point.space.errorZ = 0.0012f;   // 1.3 µm in all, under 1.67
        }
        const QStringList met = measurementGoalReport(five(), result, 12, 0.0);
        QVERIFY2(met.first().startsWith(QStringLiteral("Goal met")), qPrintable(met.first()));
        QVERIFY(!met.join(QString()).contains(QStringLiteral("px")));
        for (CorrelationPoint &point : result.points)
            point.space.errorZ = 0.0016f;
        QVERIFY(measurementGoalReport(five(), result, 12, 0.0).first().startsWith(QStringLiteral("Goal missed")));
    }

    void no_goal_is_not_mentioned()
    {
        QVERIFY(measurementGoalReport(MeasurementGoal(), pointsOf(9, 0, 0), 12, 0.02).isEmpty());
        QVERIFY(measurementGoalNote(MeasurementGoal(), 12, 0.02).isEmpty());
    }

    void the_note_says_where_the_plan_and_the_measurement_part()
    {
        const QString plain = measurementGoalNote(five(), 12, 0.0);
        QCOMPARE(plain, QStringLiteral("Goal: to see movements from 5 µm (plate.json)."));
        QCOMPARE(measurementGoalNote(five(), 12, 0.0205), plain);
        QVERIFY(measurementGoalNote(five(), 20, 0.02).contains(QStringLiteral("a subset radius of 12 px")));
        QVERIFY(measurementGoalNote(five(), 12, 0.04).contains(QStringLiteral("planned for 50 px to the millimeter, and this photograph has 25")));
    }
};

QTEST_GUILESS_MAIN(TestMeasurementGoal)
#include "test_measurement_goal.moc"
