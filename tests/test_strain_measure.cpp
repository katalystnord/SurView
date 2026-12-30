// Strain, measured against a case whose answer is known from physics rather
// than from the code: a rigid translation.
//
// WHY THIS FIXTURE. The pair is the reference displaced by exactly +3 px in x
// and 0 in y. Every point moves by the same amount, so the displacement
// GRADIENT is zero everywhere, so the strain is zero everywhere -- in both the
// Cauchy and the Green-Lagrange form, which agree exactly when the gradients
// are zero. Nothing about that answer comes from SurView or from the engine, so
// a fit that transposes exx with eyy, loses a factor of two on the shear, or
// quietly reports the displacement itself as a strain, is caught here.
//
// It is deliberately the same fixture the solver suite uses. A strain field is
// built on top of a displacement field, and pinning both to one pair means a
// strain failure can be told apart from a displacement failure by running the
// other suite.
//
// NEGATIVE CHECK (2026-08-19), both watched red before being trusted:
//   - the fit made to report the displacement instead of its gradient:
//     `a_rigid_translation_is_not_a_strain` failed with "exx reached 3", which
//     is the mean u in px. Exactly the confusion the fixture exists to catch.
//   - the not-a-number sentinel replaced by zero, so an unfitted point reads as
//     unstrained: `a_point_the_fit_could_not_reach_is_marked_not_zeroed` failed.
//     The sentinel is load-bearing, not decoration.
// The measures are walked from offeredStrainMeasures() rather than listed, so a
// measure cannot be offered to a user without arriving here.

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/Roi.h"
#include "core/StrainFit.h"

#include <QTest>

#include <cmath>

namespace {

QString fixture(const QString &name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + name;
}

CorrelationSettings baseSettings()
{
    CorrelationSettings settings;
    settings.solver = CorrelationSettings::ICGN;
    settings.shapeOrder = 1;
    settings.subsetRadius = 16;
    settings.gridStep = 12;
    settings.maxIterations = 15;
    settings.convergence = 0.001;

    settings.strainEnabled = true;
    // Three grid steps across, which holds 25 points at this spacing -- an
    // ordinary choice, not one tuned until the test passed.
    settings.strainRadius = 36.0;
    settings.strainMinPoints = 6;
    return settings;
}

CorrelationResult runOn(const QString &reference, const QString &target,
                        const CorrelationSettings &settings)
{
    CorrelationRunner runner(settings, RegionOfInterest(), reference, target);

    CorrelationResult result;
    QString failure;
    QObject::connect(&runner, &CorrelationRunner::finished,
                     [&result](const CorrelationResult &r) { result = r; });
    QObject::connect(&runner, &CorrelationRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    runner.run();

    if (!failure.isEmpty())
        qWarning("%s", qPrintable(failure));
    return result;
}

CorrelationResult runOnce(const CorrelationSettings &settings)
{
    return runOn(fixture(QStringLiteral("shift_reference.tif")),
                 fixture(QStringLiteral("shift_target.tif")), settings);
}

// The same pair with part of the target occluded, for cases that need some
// points to fail and some to correlate poorly. See the fixture's own note.
CorrelationResult runOccluded(const CorrelationSettings &settings)
{
    return runOn(fixture(QStringLiteral("shift_reference.tif")),
                 fixture(QStringLiteral("shift_target_occluded.tif")), settings);
}

// Largest absolute value of a channel over every point that carries one.
double worst(const CorrelationResult &result, FieldChannel channel)
{
    double lowest = 0.0;
    double highest = 0.0;
    if (!fieldValueRange(result, channel, lowest, highest))
        return std::numeric_limits<double>::quiet_NaN();
    return std::max(std::abs(lowest), std::abs(highest));
}

}  // namespace

class TestStrainMeasure : public QObject
{
    Q_OBJECT

private slots:
    void a_rigid_translation_is_not_a_strain();
    void the_translation_it_is_not_a_strain_of_was_measured_all_the_same();
    void turning_strain_off_leaves_no_strain_field_rather_than_a_field_of_zeros();
    void a_point_the_fit_could_not_reach_is_marked_not_zeroed();
    void the_run_reports_the_subregion_and_measure_it_actually_used();
    void no_strain_is_reported_where_the_displacement_it_describes_was_not();
    void the_points_left_out_of_every_fit_are_the_ones_that_correlated_too_poorly();
    void the_reach_of_an_interior_fit_is_the_farthest_point_the_panel_counts();
    void a_fit_the_engine_took_outside_the_subregion_says_how_far_it_reached();
};

void TestStrainMeasure::a_rigid_translation_is_not_a_strain()
{
    // WHAT THIS DOES NOT CATCH: with the engine's approximation left at its
    // default instead of following the chosen measure, this still passes. Both
    // forms give zero over a rigid translation -- which is the property that
    // makes one fixture serve both, and the reason the measure a run used is
    // pinned separately, in the_run_reports_the_subregion_and_measure_it_
    // actually_used below.
    for (const StrainMeasureChoice &choice : offeredStrainMeasures()) {
        CorrelationSettings settings = baseSettings();
        settings.strainMeasure = choice.measure;

        const CorrelationResult result = runOnce(settings);
        QVERIFY2(result.hasStrain(),
                 qPrintable(QStringLiteral("%1 fitted no strain at all")
                                .arg(choice.name)));

        // 1e-4 is 100 microstrain. The bound was set by measurement, not by
        // taste: tightened until it failed, the fit reaches 6.4e-8 here, so
        // this leaves three orders of margin for a float solve that lands
        // slightly differently on another compiler while still being 50 times
        // finer than the smallest strain anyone would report.
        for (FieldChannel channel : {FieldChannel::StrainXX,
                                     FieldChannel::StrainYY,
                                     FieldChannel::StrainXY}) {
            const double reach = worst(result, channel);
            QVERIFY2(reach < 1e-4,
                     qPrintable(QStringLiteral("%1: %2 reached %3 over a rigid "
                                               "translation, which has none")
                                    .arg(choice.name)
                                    .arg(fieldChannelName(channel))
                                    .arg(reach)));
        }
    }
}

void TestStrainMeasure::the_translation_it_is_not_a_strain_of_was_measured_all_the_same()
{
    // Guards the way this test could pass while measuring nothing: a run that
    // solved no displacement would also report no strain, and every bound
    // above would hold vacuously.
    const CorrelationResult result = runOnce(baseSettings());

    QVERIFY2(result.converged > 100,
             qPrintable(QStringLiteral("only %1 points solved").arg(result.converged)));
    QVERIFY2(result.strainFitted > 100,
             qPrintable(QStringLiteral("only %1 points got a strain fit")
                            .arg(result.strainFitted)));

    double lowest = 0.0;
    double highest = 0.0;
    QVERIFY(fieldValueRange(result, FieldChannel::DisplacementX, lowest, highest));
    QVERIFY2(lowest > 2.9 && highest < 3.1,
             qPrintable(QStringLiteral("u ran from %1 to %2, expected 3 throughout")
                            .arg(lowest)
                            .arg(highest)));
}

void TestStrainMeasure::turning_strain_off_leaves_no_strain_field_rather_than_a_field_of_zeros()
{
    // NEGATIVE CHECK: watched fail against an earlier version that ran the fit
    // unconditionally -- hasStrain() came back true with the setting off.
    CorrelationSettings settings = baseSettings();
    settings.strainEnabled = false;

    const CorrelationResult result = runOnce(settings);

    QVERIFY(result.converged > 100);          // the displacement still happened
    QVERIFY(!result.hasStrain());
    QVERIFY(!result.strainRequested);
    QCOMPARE(result.strainFitted, 0);

    // And the channel reads as absent, not as a measurement of no strain.
    for (const CorrelationPoint &point : result.points)
        QVERIFY(!point.strainFitted);
    const QVector<float> values = layoutField(result, FieldChannel::StrainXX);
    for (float value : values)
        QVERIFY(std::isnan(value));
}

void TestStrainMeasure::a_point_the_fit_could_not_reach_is_marked_not_zeroed()
{
    // A subregion far too small for the minimum forces the engine's own
    // fallback, and a minimum larger than the whole grid defeats even that --
    // which is the case that must come back marked rather than zeroed.
    CorrelationSettings settings = baseSettings();
    settings.strainRadius = 1.0;
    settings.strainMinPoints = 100000;

    // The condition is visible before the run, which is the point of the
    // warning existing at all.
    QVERIFY(!settings.strainWarning().isEmpty());

    const CorrelationResult result = runOnce(settings);

    QVERIFY(result.strainRequested);
    QCOMPARE(result.strainFitted, 0);
    QVERIFY(!result.hasStrain());
    for (const CorrelationPoint &point : result.points) {
        QVERIFY(!point.strainFitted);
        // Not merely unfitted: it must not have been left holding a value that
        // would read as a measurement if the flag were ever dropped.
        QVERIFY(point.exx == 0.f);
    }
}

void TestStrainMeasure::the_points_left_out_of_every_fit_are_the_ones_that_correlated_too_poorly()
{
    // A solved point that correlated below 0.9 is excluded from every fit it
    // falls inside -- the engine's own default, adopted rather than invented --
    // and the run says how many were excluded, because a sparse strain map over
    // a dense displacement map otherwise reads as a fault.
    //
    // The count had no test. The sweep of 2026-09-09 found the comparison could
    // be turned around entirely, so that a run over a perfectly correlated
    // specimen reported EVERY point as too poor to fit, and nothing noticed.
    //
    // The number is checked against the points themselves rather than against
    // an expected figure: the report and the field are two accounts of one
    // fact, and it is their agreement that is worth holding.
    // ⚑ The clean fixture cannot ask this question: its points either solve
    // near a correlation of one or fail outright, so the floor never falls
    // between two solved points. A specimen turned seven degrees does populate
    // both sides -- the subsets away from the centre of rotation are matched
    // by a first-order shape function that cannot quite describe what happened
    // to them, and they converge poorly rather than failing.
    // ⚑ The failures come from tests/fixtures/shift_target_occluded.tif: the
    // shift target with a 48 x 48 block (x 96-143, y 56-103) painted flat at
    // 128, so a subset inside it has nothing to correlate and one straddling
    // its edge correlates poorly. Until 2026-10-09 this case found its poorly
    // correlated points on the tension specimen, and every one of them turned
    // out to sit in the grid's unmeasurable edge row and column: once the grid
    // was fixed, that pair had none below the floor.
    CorrelationSettings settings = baseSettings();
    settings.leaveOutChanged = false;   // or none of them correlates poorly
    settings.followLight = false;
    settings.subsetRadius = 16;
    settings.gridStep = 8;
    const CorrelationResult result = runOccluded(settings);

    int below = 0;
    int above = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged)
            continue;
        if (point.zncc < double(kStrainFitCorrelationFloor))
            below++;
        else
            above++;
    }

    QVERIFY2(below > 0 && above > 0,
             qPrintable(QStringLiteral("%1 solved points below the floor and %2 "
                                       "above it: this case needs both")
                            .arg(below).arg(above)));
    QCOMPARE(result.belowStrainFloor, below);

    // And a run that correlates cleanly leaves nobody out, which is the other
    // half of the same claim: the count reports the specimen, not the code.
    const CorrelationResult clean = runOnce(baseSettings());
    QVERIFY(clean.converged > 0);
    QCOMPARE(clean.belowStrainFloor, 0);
}

void TestStrainMeasure::the_run_reports_the_subregion_and_measure_it_actually_used()
{
    // The neighbourhood a strain was fitted over is part of what the number
    // means. A result that carried the field but not the fit that produced it
    // could not be reported honestly, let alone exported.
    CorrelationSettings settings = baseSettings();
    settings.strainMeasure = StrainMeasure::GreenLagrange;
    settings.strainRadius = 30.0;

    const CorrelationResult result = runOnce(settings);

    QVERIFY(result.strainRequested);
    QCOMPARE(result.strainRadius, 30.0);
    QVERIFY(result.strainMeasure == StrainMeasure::GreenLagrange);
}


void TestStrainMeasure::no_strain_is_reported_where_the_displacement_it_describes_was_not()
{
    // FOUND BY EXPORTING, 2026-08-19. The engine fits a strain at every point
    // it is given, whether or not that point's OWN displacement solved: the fit
    // reads the neighbours, and a rejected centre simply excludes itself from
    // its own regression. The result was a run reporting "strain fitted at 1092
    // of the 1025 solved points", and an exported file carrying a confident
    // strain at 67 places where the displacement was not-a-number.
    //
    // A strain there is an extrapolation from elsewhere, not a measurement of
    // that point, and nothing downstream can tell the two apart. Tenet 9: the
    // conservative reading is the substantiable one, so strain lives only where
    // the displacement it describes does.
    // ⚑ The failures come from tests/fixtures/shift_target_occluded.tif: the
    // shift target with a 48 x 48 block (x 96-143, y 56-103) painted flat at
    // 128, so a subset inside it has nothing to correlate and one straddling
    // its edge correlates poorly. Until 2026-10-09 this case leaned on the
    // grid's own unmeasurable edge row and column for its failures, while a
    // comment here credited a one-iteration setting that, once the grid was
    // fixed, failed nothing at all.
    CorrelationSettings settings = baseSettings();
    const CorrelationResult result = runOccluded(settings);

    int rejected = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged)
            rejected++;
        QVERIFY2(!(point.strainFitted && !point.converged),
                 "a strain was reported at a point whose displacement was not");
    }
    QVERIFY2(rejected > 0,
             "these settings solved everything, so the case was never exercised");

    // And the count the run reports can no longer exceed the count it is
    // reported against, which is what made the defect visible.
    QVERIFY(result.strainFitted <= result.converged);
}

namespace {

// Farthest lattice point strictly closer than `radius`: worked out here, not
// asked of core/StrainFit.h, so the two are independent accounts of one rule.
double farthestInside(double radius, int step)
{
    double farthest = 0.0;
    for (int i = 0; i * step < radius; i++) {
        for (int j = 0; j * step < radius; j++) {
            const double distance = std::hypot(double(i * step), double(j * step));
            if (distance < radius)
                farthest = std::max(farthest, distance);
        }
    }
    return farthest;
}

}  // namespace

void TestStrainMeasure::the_reach_of_an_interior_fit_is_the_farthest_point_the_panel_counts()
{
    // ⚑ THE CASE THAT HOLDS OUR COUNT TO THE ENGINE'S. 36 px on a 12 px step
    // puts lattice points exactly on the radius, which is where the panel and
    // the engine disagreed until 2026-12-23: the panel counted them, the engine
    // never used them, and at the defaults that was 81 points stated for 69
    // fitted. 37 px takes them in, so the same case sees both sides.
    //
    // NEGATIVE CHECKS (2026-12-23), each red: the engine made to report the
    // radius as its reach, and our count put back to including the boundary.
    for (double radius : {36.0, 37.0}) {
        CorrelationSettings settings = baseSettings();
        settings.strainRadius = radius;
        const CorrelationResult result = runOnce(settings);

        const double expected = farthestInside(radius, settings.gridStep);
        double farthest = 0.0;
        int atFullReach = 0;
        for (const CorrelationPoint &point : result.points) {
            if (!point.strainFitted) {
                QVERIFY2(std::isnan(point.strainReach),
                         "a point with no fit states how far its fit reached");
                continue;
            }
            farthest = std::max(farthest, double(point.strainReach));
            if (std::abs(double(point.strainReach) - expected) < 1e-3)
                atFullReach++;
        }
        QVERIFY2(std::abs(farthest - expected) < 1e-3,
                 qPrintable(QStringLiteral("radius %1: a fit reached %2 px, expected %3")
                                .arg(radius).arg(farthest).arg(expected)));
        QVERIFY(atFullReach > 50);
        // And the gauge the panel states runs along an axis to the same edge.
        QCOMPARE(gridPointsInSubregion(radius, settings.gridStep), radius > 36.0 ? 29 : 25);
    }
}

void TestStrainMeasure::a_fit_the_engine_took_outside_the_subregion_says_how_far_it_reached()
{
    // A subregion holding one point, and a fit that needs five: the engine
    // fetches the nearest five instead. The strain it returns looks like any
    // other, and the reach is the only thing in the result that says it was
    // averaged over more ground than the radius beside it.
    CorrelationSettings settings = baseSettings();
    settings.strainRadius = 6.0;
    settings.strainMinPoints = 5;
    const CorrelationResult result = runOnce(settings);

    QVERIFY(result.strainFitted > 100);
    int fitted = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!point.strainFitted)
            continue;
        fitted++;
        QVERIFY2(double(point.strainReach) >= double(settings.gridStep),
                 qPrintable(QStringLiteral("reach %1 px").arg(point.strainReach)));
    }
    QCOMPARE(fitted, result.strainFitted);
}

QTEST_MAIN(TestStrainMeasure)
#include "test_strain_measure.moc"
