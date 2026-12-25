// Reading a quantity across the frames of a sequence, and the virtual
// extensometer that is the usual way of doing it.
//
// WHY THIS EXISTS. A DIC test is a loading series, and the thing an
// experimentalist actually wants out of one is a CURVE: strain against load
// step, or elongation against frame. Until now every frame's field could be
// looked at one at a time and nothing put them on the same axes, which is the
// single largest thing every commercial tool has that we did not.
//
// A virtual extensometer is the digital form of the clip gauge it is named
// after: two points on the specimen, and the change in the distance between
// them. It is a derived quantity twice over -- from displacements that were
// themselves fitted at grid points either side of it -- so most of this file is
// about the ways it can quietly report a number it has no business reporting.
//
// ⚑ ENGINE-FREE, like core/ReferenceUpdate.h and core/Recovery.h, and for the
// same reason: it is arithmetic over measured fields, it is where the mistakes
// live, and here it can be exercised exhaustively in microseconds against
// fields written by hand with known answers.
//
// Three rules, each with cases below:
//
//   1. An anchor between grid points is INTERPOLATED, and only where the four
//      grid points around it were all measured. Anywhere else the frame has no
//      reading -- not a zero, and not a value borrowed from further away.
//   2. A frame with no reading breaks the curve; it does not join the points
//      either side of it into a straight line through territory nobody
//      measured.
//   3. Strain along the extensometer is measured against the length in the
//      REFERENCE frame, which is the frame the whole series is reported in.
//
// NEGATIVE CHECK (2026-09-02). Each rule removed in turn, the suite re-run,
// then put back. Every one turned at least one case red:
//
//   accept a cell with unmeasured corners -> a_reading_with_any_of_its_four_...
//   read one anchor's displacement        -> a_uniform_translation_moves_an_...
//                                            and three more
//   drop unmeasured frames from a series  -> a_frame_the_extensometer_could_...
//   average unmeasured points into a mean -> a_field_series_averages_only_...
//   allow a zero-length gauge             -> an_extensometer_of_no_length_...
//   plot an empty frame as zero           -> a_frame_where_nothing_solved_...
//
// The second is worth reading twice: substituting one anchor's displacement for
// the change in distance broke four cases, but the case that names the fault is
// a_uniform_translation_moves_an_extensometer_without_straining_it, and it
// exists precisely because a stretch test alone would NOT catch it -- under a
// pure stretch about the origin the two happen to agree.

//
// Times and forces (2026-12-24), nine more, each red: the force along the
// bottom; a frame without a force, or without a time, drawn at zero, or written
// as zero; the gap it leaves bridged; another run's forces used; a line across
// one frame moved onto a force axis; the reference image's force lost.

#include "core/Correlation.h"
#include "core/Series.h"

#include <QTest>

#include <cmath>
#include <limits>

namespace {

// A field on a `columns` x `rows` grid at `step` px spacing, every point
// measured, displaced by the function given. Written this way so a case states
// the deformation it wants and the expected answer follows from arithmetic the
// test does not have to repeat.
CorrelationResult uniformField(int columns, int rows, int step,
                               float du, float dv)
{
    CorrelationResult result;
    result.gridColumns = columns;
    result.gridRows = rows;
    result.step = step;
    result.originX = 0.f;
    result.originY = 0.f;

    for (int row = 0; row < rows; row++) {
        for (int column = 0; column < columns; column++) {
            CorrelationPoint point;
            point.gridIndex = row * columns + column;
            point.x = float(column * step);
            point.y = float(row * step);
            point.u = du;
            point.v = dv;
            point.zncc = 0.95f;
            point.converged = true;
            result.points.append(point);
            result.converged++;
        }
    }
    return result;
}

// The same, stretched along x about the origin: a point at x moves by x * strain.
CorrelationResult stretchedField(int columns, int rows, int step, double strain)
{
    CorrelationResult result = uniformField(columns, rows, step, 0.f, 0.f);
    for (CorrelationPoint &point : result.points)
        point.u = float(double(point.x) * strain);
    return result;
}

void takeOutPointAt(CorrelationResult &field, float x, float y)
{
    for (CorrelationPoint &point : field.points) {
        if (qFuzzyCompare(point.x, x) && qFuzzyCompare(point.y, y)) {
            point.converged = false;
            point.zncc = -3.f;
            point.u = 0.f;
            point.v = 0.f;
        }
    }
}

// A field that varies differently along x and y, in u and in v, so a profile
// that swapped axes, components or the direction of travel reads different
// numbers: u = 0.1 x + 0.02 y, v = -0.03 x.
CorrelationResult slopedField()
{
    CorrelationResult result = uniformField(4, 3, 10, 0.f, 0.f);
    for (CorrelationPoint &point : result.points) {
        point.u = 0.1f * point.x + 0.02f * point.y;
        point.v = -0.03f * point.x;
    }
    return result;
}

LineProbe probeFrom(double ax, double ay, double bx, double by)
{
    LineProbe probe;
    probe.name = QStringLiteral("P");
    probe.ax = ax;
    probe.ay = ay;
    probe.bx = bx;
    probe.by = by;
    return probe;
}

}  // namespace

class TestSeries : public QObject
{
    Q_OBJECT

private slots:
    // sampling the field where no point sits
    void a_reading_at_a_grid_point_is_that_point_s_own_displacement();
    void a_reading_between_grid_points_is_interpolated_from_the_four_around_it();
    void a_reading_with_any_of_its_four_corners_unmeasured_is_no_reading();
    void a_reading_outside_the_measured_grid_is_no_reading();
    void each_of_a_cells_four_corners_is_required_on_its_own();

    // the line probe
    void a_profile_reads_the_field_where_the_line_runs();
    void a_profile_along_a_diagonal_is_spaced_along_its_own_length();
    void a_hole_under_the_line_is_a_gap_not_a_zero();
    void every_corner_of_a_cell_is_required_for_any_channel();
    void a_strain_profile_reads_only_where_strain_was_fitted();
    void a_flag_is_not_read_along_a_line();
    void a_probe_of_no_length_is_refused();
    void a_series_leaves_as_a_table_with_its_gaps_and_its_own_axis();
    void a_loading_curve_has_the_force_upright_and_comes_back_when_unloaded();
    void a_frame_with_no_force_breaks_the_loading_curve();
    void a_curve_against_time_has_the_time_along_the_bottom();
    void a_creep_test_of_a_month_is_read_in_days_and_on_a_logarithmic_axis();
    void the_saved_curve_carries_times_and_forces_whatever_it_is_drawn_against();

    // the extensometer
    void an_extensometer_on_an_undeformed_field_reads_no_strain();
    void a_uniform_translation_moves_an_extensometer_without_straining_it();
    void a_known_stretch_is_read_as_the_engineering_strain_it_is();
    void an_extensometer_reports_length_and_elongation_as_well_as_strain();
    void an_extensometer_of_no_length_is_refused_rather_than_dividing_by_zero();

    // the series across frames
    void a_series_carries_one_reading_per_frame_in_frame_order();
    void a_frame_the_extensometer_could_not_read_breaks_the_curve();
    void a_series_says_how_many_of_its_frames_were_read();

    // whole-field series
    void a_field_series_averages_only_the_points_that_were_measured();
    void a_frame_where_nothing_solved_has_no_field_reading_rather_than_zero();
    void every_series_the_screen_offers_can_be_produced();

    // Written against the mutation sweep of 2026-09-09, which found 35 mutants
    // in this file surviving every case above. Each one below is a mutation
    // that changed what a reader would be shown, negative-checked at the time
    // it was written.
    //
    // ⚑ Three of them survived their first attempt HERE too, and always for
    // the same reason: a fixture symmetric in the thing under test. The grid
    // sat at the origin, so `x - originX` and `x + originX` agreed. The cell
    // was row zero, so `cy - row` and `cy + row` agreed. The sample sat at
    // fx == fy, so the blend's two axes could be exchanged wholesale. All
    // three put a wrong displacement into an extensometer reading that looks
    // entirely ordinary on screen, which is the failure this tool can least
    // afford.
    //
    // One mutation is caught by a SEGFAULT rather than an assertion: relaxing
    // the all-four-corners rule to an AND dereferences a null corner. The
    // suite fails, so it is caught, but the harness reports it as a crash and
    // it is recorded here so the next reader knows why.
    //
    // ⚑ AND THAT IS A KILL THAT TRAVELS, checked on 2026-09-10 rather than
    // assumed, because the same morning found one that does not: the chunking
    // family in Correlation.cpp was "killed" by a small out-of-bounds WRITE,
    // which in a build with no CMAKE_BUILD_TYPE corrupts the heap quietly, lets
    // every case report PASS, and exits ZERO. This one is a null DEREFERENCE,
    // which is a fault the moment it happens: exit 139 in both builds, checked
    // in each. The distinction is the whole lesson - a crash is only evidence
    // when it is the kind of crash that cannot be swallowed.
    //
    // ⚑ WHAT STILL SURVIVES IN Series.cpp, AND WHY NO CASE IS COMING. 35
    // mutants became 15, and every one of the 15 was chased to a reason:
    //
    //   the degenerate-field guard (5)   Two conditions unreachable, one
    //                                    preventing undefined behaviour that
    //                                    is refused downstream anyway. Argued
    //                                    at the case below.
    //   measuredAtCell's own bounds (5)  Defensive behind sampleFieldAt's
    //                                    clamp, which cannot hand it a column
    //                                    outside [0, gridColumns - 2] or a row
    //                                    outside [0, gridRows - 2]. Nothing
    //                                    can call it out of range, so nothing
    //                                    can observe the check.
    //   `cx < 0 || cy < 0` as an AND (1) A position outside on one axis alone
    //                                    then reaches the clamp, which hands
    //                                    measuredAtCell a negative column, and
    //                                    that refuses it. Same answer by a
    //                                    longer road.
    //   the clamp's ternary (4)          `x >= 0 ? x : 0` and `x > 0 ? x : 0`
    //                                    differ only at x == 0, where both
    //                                    give 0. Equivalent by construction,
    //                                    not merely unobserved.
    //   the four-corner rule (1)         The segfault above -- and NOT the
    //                                      whole story. The sweep of
    //                                      2026-09-10 showed a SINGLE `||`
    //                                      turned into `&&` groups one
    //                                      condition with its neighbour and
    //                                      lets a cell missing exactly that
    //                                      corner through, where the wholesale
    //                                      swap crashes on any of them. The
    //                                      case here removed one corner of the
    //                                      four; each_of_a_cells_four_corners_
    //                                      is_required_on_its_own removes all
    //                                      four in turn, and each dies at exit
    //                                      139 -- a null dereference, which is
    //                                      a kill that travels between builds.
    //
    // Recorded at this length because the alternative is the next person
    // running the sweep, seeing 15 survivors, and doing all of it again.
    void a_field_series_numbers_its_frames_the_way_the_rest_of_the_window_does();
    void the_largest_aggregate_takes_the_largest_MAGNITUDE_signs_included();
    void the_mean_is_a_mean_and_the_largest_is_not();
    void the_solved_share_is_a_percentage_of_the_points_attempted();
    void a_reading_exactly_on_the_far_edge_of_the_grid_belongs_to_the_last_cell();
    void a_reading_just_outside_the_grid_is_refused_on_each_side_in_turn();
    void an_interpolated_reading_weights_the_corner_it_is_nearest_to();
    void strain_is_the_one_quantity_without_a_unit_in_pixels();
    void a_grid_exactly_two_points_across_still_has_one_cell();
    void two_movements_of_equal_size_and_opposite_sign_resolve_the_same_way();
};

// --- sampling ---------------------------------------------------------------

void TestSeries::a_reading_at_a_grid_point_is_that_point_s_own_displacement()
{
    const CorrelationResult field = uniformField(4, 4, 10, 2.f, -3.f);

    FieldSample sample = sampleFieldAt(field, 20.0, 10.0);
    QVERIFY(sample.measured);
    QCOMPARE(sample.u, 2.0);
    QCOMPARE(sample.v, -3.0);
}

void TestSeries::a_reading_between_grid_points_is_interpolated_from_the_four_around_it()
{
    // A stretch of 0.01 puts u = 0.01 * x. Halfway between x = 10 and x = 20
    // the answer is 0.15, which no measured point holds: it can only come from
    // interpolating, and it is exact for a field that is linear in x.
    const CorrelationResult field = stretchedField(4, 4, 10, 0.01);

    FieldSample sample = sampleFieldAt(field, 15.0, 15.0);
    QVERIFY(sample.measured);
    QVERIFY2(std::abs(sample.u - 0.15) < 1e-6,
             qPrintable(QStringLiteral("interpolated u = %1, expected 0.15")
                            .arg(sample.u)));
}

void TestSeries::a_reading_with_any_of_its_four_corners_unmeasured_is_no_reading()
{
    // ⚑ THE RULE THAT KEEPS AN EXTENSOMETER HONEST. An anchor sits between grid
    // points, so its reading is always borrowed from its neighbours -- and if
    // one of those neighbours is a hole, the obvious repairs are all lies. Using
    // the three that remain silently changes what is being averaged; reaching
    // further out reports a displacement from somewhere the anchor is not;
    // filling the hole with zero drags the reading toward no movement, which is
    // the most plausible-looking wrong answer available.
    //
    // So: no reading. The curve breaks, visibly, and the user moves the anchor.
    CorrelationResult field = stretchedField(4, 4, 10, 0.01);
    takeOutPointAt(field, 20.f, 20.f);

    QVERIFY2(!sampleFieldAt(field, 15.0, 15.0).measured,
             "a sample was returned from a cell with an unmeasured corner");

    // ...and a cell away from the hole still reads perfectly well, so the rule
    // costs only what it must.
    QVERIFY(sampleFieldAt(field, 5.0, 5.0).measured);
}

void TestSeries::a_reading_outside_the_measured_grid_is_no_reading()
{
    const CorrelationResult field = uniformField(4, 4, 10, 2.f, -3.f);

    QVERIFY(!sampleFieldAt(field, -1.0, 5.0).measured);
    QVERIFY(!sampleFieldAt(field, 5.0, 400.0).measured);
    // The far edge is measured AT the last point but has no cell beyond it.
    QVERIFY(sampleFieldAt(field, 30.0, 30.0).measured);
    QVERIFY(!sampleFieldAt(field, 30.1, 30.0).measured);
}

// --- the extensometer -------------------------------------------------------

void TestSeries::an_extensometer_on_an_undeformed_field_reads_no_strain()
{
    const CorrelationResult field = uniformField(6, 6, 10, 0.f, 0.f);

    Extensometer gauge;
    gauge.name = QStringLiteral("E1");
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const ExtensometerReading reading = readExtensometer(gauge, field);
    QVERIFY(reading.measured);
    QCOMPARE(reading.referenceLength, 40.0);
    QCOMPARE(reading.length, 40.0);
    QCOMPARE(reading.elongation, 0.0);
    QCOMPARE(reading.strain, 0.0);
}

void TestSeries::a_uniform_translation_moves_an_extensometer_without_straining_it()
{
    // ⚑ The case worth having most, and the one a careless implementation fails:
    // an extensometer must measure the change in the distance between two
    // points, not the movement of either. A specimen carried bodily across the
    // frame has strained by nothing at all, and an implementation that took the
    // displacement of one anchor as its answer would report a huge strain from
    // a rigid-body motion -- which looks entirely plausible on a curve.
    const CorrelationResult field = uniformField(6, 6, 10, 7.f, -4.f);

    Extensometer gauge;
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const ExtensometerReading reading = readExtensometer(gauge, field);
    QVERIFY(reading.measured);
    QVERIFY2(std::abs(reading.strain) < 1e-9,
             qPrintable(QStringLiteral("a rigid translation read as strain %1")
                            .arg(reading.strain)));
    QVERIFY2(std::abs(reading.length - 40.0) < 1e-9,
             "a rigid translation changed the gauge length");
}

void TestSeries::a_known_stretch_is_read_as_the_engineering_strain_it_is()
{
    // u = 0.01 * x, so a gauge from x = 5 to x = 45 becomes 40 * 1.01 long.
    const CorrelationResult field = stretchedField(6, 6, 10, 0.01);

    Extensometer gauge;
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const ExtensometerReading reading = readExtensometer(gauge, field);
    QVERIFY(reading.measured);
    QVERIFY2(std::abs(reading.strain - 0.01) < 1e-6,
             qPrintable(QStringLiteral("read %1, expected 0.01")
                            .arg(reading.strain)));
}

void TestSeries::an_extensometer_reports_length_and_elongation_as_well_as_strain()
{
    // Three quantities, because they answer different questions and a reader
    // should not have to multiply. Elongation in px is what a clip gauge would
    // have shown; strain is what goes on the axis of a stress-strain curve.
    const CorrelationResult field = stretchedField(6, 6, 10, 0.01);

    Extensometer gauge;
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const ExtensometerReading reading = readExtensometer(gauge, field);
    QVERIFY2(std::abs(reading.referenceLength - 40.0) < 1e-9, "reference length");
    QVERIFY2(std::abs(reading.elongation - 0.4) < 1e-6,
             qPrintable(QStringLiteral("elongation %1, expected 0.4")
                            .arg(reading.elongation)));
    QVERIFY2(std::abs(reading.length - 40.4) < 1e-6, "deformed length");
}

void TestSeries::an_extensometer_of_no_length_is_refused_rather_than_dividing_by_zero()
{
    // Two clicks in the same place. Strain is elongation over reference length,
    // so a zero-length gauge produces an infinity or a not-a-number and puts it
    // on a chart, where an axis silently rescales to it and every real reading
    // collapses onto the baseline.
    const CorrelationResult field = uniformField(6, 6, 10, 1.f, 1.f);

    Extensometer gauge;
    gauge.ax = 15.0;
    gauge.ay = 15.0;
    gauge.bx = 15.0;
    gauge.by = 15.0;

    QVERIFY(!gauge.isValid());
    QVERIFY(!readExtensometer(gauge, field).measured);
}

// --- the series -------------------------------------------------------------

void TestSeries::a_series_carries_one_reading_per_frame_in_frame_order()
{
    QVector<CorrelationResult> frames;
    for (int i = 0; i < 4; i++)
        frames.append(stretchedField(6, 6, 10, 0.005 * i));

    Extensometer gauge;
    gauge.name = QStringLiteral("E1");
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const Series series = extensometerSeries(gauge, frames, ExtensometerQuantity::Strain);
    QCOMPARE(series.points.size(), 4);
    for (int i = 0; i < 4; i++) {
        // One-based, as the project tree and the log number frames.
        QCOMPARE(series.points[i].frame, i + 1);
        QVERIFY(series.points[i].measured);
        QVERIFY2(std::abs(series.points[i].value - 0.005 * i) < 1e-6,
                 qPrintable(QStringLiteral("frame %1 read %2")
                                .arg(i).arg(series.points[i].value)));
    }
    QVERIFY2(!series.name.isEmpty(), "a series with no name cannot be put on a legend");
    QVERIFY2(series.name.contains(gauge.name),
             "the series does not name the extensometer it came from, so two "
             "gauges on one chart cannot be told apart");
}

void TestSeries::a_frame_the_extensometer_could_not_read_breaks_the_curve()
{
    // ⚑ A gap must stay a gap. Dropping the point instead would join the frames
    // either side into a straight segment through a region nobody measured, and
    // that segment is indistinguishable from data. Writing a zero would be
    // worse still, since on a rising loading curve it reads as the specimen
    // springing back.
    QVector<CorrelationResult> frames;
    frames.append(stretchedField(6, 6, 10, 0.00));
    frames.append(stretchedField(6, 6, 10, 0.01));
    frames.append(stretchedField(6, 6, 10, 0.02));
    takeOutPointAt(frames[1], 0.f, 0.f);
    takeOutPointAt(frames[1], 10.f, 0.f);
    takeOutPointAt(frames[1], 0.f, 10.f);
    takeOutPointAt(frames[1], 10.f, 10.f);

    Extensometer gauge;
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const Series series = extensometerSeries(gauge, frames, ExtensometerQuantity::Strain);
    QCOMPARE(series.points.size(), 3);
    QVERIFY(series.points[0].measured);
    QVERIFY2(!series.points[1].measured,
             "a frame the gauge could not read was given a value anyway");
    QVERIFY(series.points[2].measured);

    // And the frame is still THERE, at its own index, so the two readings that
    // exist stay on the frames they belong to.
    QCOMPARE(series.points[2].frame, 3);
}

void TestSeries::a_series_says_how_many_of_its_frames_were_read()
{
    QVector<CorrelationResult> frames;
    frames.append(stretchedField(6, 6, 10, 0.00));
    frames.append(stretchedField(6, 6, 10, 0.01));
    takeOutPointAt(frames[1], 0.f, 0.f);

    Extensometer gauge;
    gauge.ax = 5.0;
    gauge.ay = 5.0;
    gauge.bx = 45.0;
    gauge.by = 5.0;

    const Series series = extensometerSeries(gauge, frames, ExtensometerQuantity::Strain);
    QCOMPARE(series.measuredCount(), 1);
    QCOMPARE(series.points.size(), 2);
}

// --- whole-field series -----------------------------------------------------

void TestSeries::a_field_series_averages_only_the_points_that_were_measured()
{
    // A rejected point holds a leftover guess, not a displacement, so averaging
    // it in would let the solver's abandoned scratch values into a curve
    // somebody reads a material property off.
    CorrelationResult field = uniformField(4, 4, 10, 4.f, 0.f);
    for (CorrelationPoint &point : field.points) {
        if (point.gridIndex % 2 == 0) {
            point.converged = false;
            point.u = 1000.f;   // the leftover guess
        }
    }

    const Series series = fieldSeries({field}, FieldChannel::DisplacementX,
                                      FieldAggregate::Mean);
    QCOMPARE(series.points.size(), 1);
    QVERIFY(series.points[0].measured);
    QVERIFY2(std::abs(series.points[0].value - 4.0) < 1e-6,
             qPrintable(QStringLiteral("mean came out %1, so unmeasured points "
                                       "were averaged in")
                            .arg(series.points[0].value)));
}

void TestSeries::a_frame_where_nothing_solved_has_no_field_reading_rather_than_zero()
{
    CorrelationResult empty = uniformField(4, 4, 10, 0.f, 0.f);
    for (CorrelationPoint &point : empty.points)
        point.converged = false;
    empty.converged = 0;

    const Series series = fieldSeries({uniformField(4, 4, 10, 2.f, 0.f), empty},
                                      FieldChannel::DisplacementX,
                                      FieldAggregate::Mean);
    QCOMPARE(series.points.size(), 2);
    QVERIFY(series.points[0].measured);
    QVERIFY2(!series.points[1].measured,
             "a frame that measured nothing was plotted as a displacement of "
             "zero, which reads as a specimen that stopped moving");
}

void TestSeries::every_series_the_screen_offers_can_be_produced()
{
    // Single source of truth, in the same sense as offeredSolverChoices() and
    // offeredFieldChannels(): the plot panel builds its selector from this list
    // and this case walks it, so a series cannot be offered without something
    // checking that it comes out.
    const CorrelationResult field = stretchedField(6, 6, 10, 0.01);
    const QVector<CorrelationResult> frames{field, field};

    const QVector<FieldSeriesChoice> offered = offeredFieldSeries();
    QVERIFY2(offered.size() >= 3, "the plot panel offers almost nothing");

    QStringList names;
    for (const FieldSeriesChoice &choice : offered) {
        QVERIFY2(!choice.name.isEmpty(), "a series on offer has no name");
        QVERIFY2(!names.contains(choice.name), "two series share a name");
        names << choice.name;

        const Series series = fieldSeries(frames, choice.channel, choice.aggregate);
        QCOMPARE(series.points.size(), 2);
        QVERIFY2(series.name.contains(choice.name),
                 qPrintable(QStringLiteral("series %1 came out named %2")
                                .arg(choice.name, series.name)));
    }
}


void TestSeries::a_field_series_numbers_its_frames_the_way_the_rest_of_the_window_does()
{
    // ⚑ One-based, because that is what the project tree and the run log call
    // the same frame. The extensometer series is checked for this; the FIELD
    // series numbers its frames in its own loop and nothing checked that one,
    // so it could have started at zero -- putting the first target at "frame
    // 0" on a chart while the rest of the window called it Frame 1 -- or at
    // two, or anywhere.
    QVector<CorrelationResult> frames;
    for (int i = 0; i < 3; i++)
        frames.append(uniformField(4, 4, 10, float(i), 0.f));

    const Series series =
        fieldSeries(frames, FieldChannel::DisplacementMagnitude, FieldAggregate::Mean);
    QCOMPARE(series.points.size(), 3);
    QCOMPARE(series.points[0].frame, 1);
    QCOMPARE(series.points[1].frame, 2);
    QCOMPARE(series.points[2].frame, 3);
}

void TestSeries::the_largest_aggregate_takes_the_largest_MAGNITUDE_signs_included()
{
    // ⚑ A field that moved 5 px one way and 9 px the other has a largest
    // displacement of 9, not 5, and the answer keeps its SIGN. Compared
    // without the absolute values a field whose extreme is negative reports
    // its smallest movement as its largest, which on a specimen in
    // compression is every frame of the test.
    CorrelationResult field = uniformField(3, 1, 10, 0.f, 0.f);
    field.points[0].u = 5.f;
    field.points[1].u = -9.f;
    field.points[2].u = 2.f;

    const Series largest =
        fieldSeries({field}, FieldChannel::DisplacementX, FieldAggregate::Largest);
    QCOMPARE(largest.points.size(), 1);
    QVERIFY(largest.points[0].measured);
    QVERIFY2(std::abs(largest.points[0].value + 9.0) < 1e-9,
             qPrintable(QStringLiteral("largest read %1, expected -9")
                            .arg(largest.points[0].value)));

    // And the first point is not privileged: the same field with the extreme
    // first must still find it.
    CorrelationResult reordered = field;
    reordered.points[0].u = -9.f;
    reordered.points[1].u = 5.f;
    const Series again =
        fieldSeries({reordered}, FieldChannel::DisplacementX, FieldAggregate::Largest);
    QVERIFY2(std::abs(again.points[0].value + 9.0) < 1e-9,
             "the largest value is found wherever in the list it sits");
}

void TestSeries::the_mean_is_a_mean_and_the_largest_is_not()
{
    // The two aggregates must not collapse into one another: on a field whose
    // mean and extreme differ, each has to give its own answer. With the same
    // value for both, either could be computing the other.
    CorrelationResult field = uniformField(3, 1, 10, 0.f, 0.f);
    field.points[0].u = 1.f;
    field.points[1].u = 2.f;
    field.points[2].u = 6.f;   // mean 3, largest 6

    const Series mean =
        fieldSeries({field}, FieldChannel::DisplacementX, FieldAggregate::Mean);
    const Series largest =
        fieldSeries({field}, FieldChannel::DisplacementX, FieldAggregate::Largest);

    QVERIFY2(std::abs(mean.points[0].value - 3.0) < 1e-9,
             qPrintable(QStringLiteral("mean read %1, expected 3").arg(mean.points[0].value)));
    QVERIFY2(std::abs(largest.points[0].value - 6.0) < 1e-9,
             qPrintable(QStringLiteral("largest read %1, expected 6").arg(largest.points[0].value)));
}

void TestSeries::the_solved_share_is_a_percentage_of_the_points_attempted()
{
    // Three of four solved is 75 per cent, and the denominator is what was
    // ATTEMPTED rather than what succeeded -- otherwise every frame reads 100.
    CorrelationResult field = uniformField(2, 2, 10, 1.f, 0.f);
    field.points[3].converged = false;
    field.converged = 3;

    const Series share =
        fieldSeries({field}, FieldChannel::DisplacementMagnitude,
                    FieldAggregate::SolvedShare);
    QCOMPARE(share.points.size(), 1);
    QVERIFY(share.points[0].measured);
    QVERIFY2(std::abs(share.points[0].value - 75.0) < 1e-9,
             qPrintable(QStringLiteral("solved share read %1, expected 75")
                            .arg(share.points[0].value)));
    QVERIFY2(share.unit.contains(QStringLiteral("%")),
             "a share of the field is a percentage and says so");

    // ⚑ An empty field has no share, not a share of zero: nothing was
    // attempted, so there is no proportion to report.
    const CorrelationResult nothing;
    const Series empty =
        fieldSeries({nothing}, FieldChannel::DisplacementMagnitude,
                    FieldAggregate::SolvedShare);
    QCOMPARE(empty.points.size(), 1);
    QVERIFY2(!empty.points[0].measured,
             "a frame with no points attempted has no share to report");
}

void TestSeries::a_reading_exactly_on_the_far_edge_of_the_grid_belongs_to_the_last_cell()
{
    // ⚑ The far edge is the boundary the clamp exists for, and no case landed
    // on it. A 4 by 4 grid at 10 px spans 0 to 30: a position at exactly 30
    // sits on the last grid line, which belongs to the last CELL (columns 2
    // and 3) rather than to a cell starting at column 3, which does not exist
    // and whose corners cannot be read.
    const CorrelationResult field = uniformField(4, 4, 10, 2.f, -1.f);

    const FieldSample onEdge = sampleFieldAt(field, 30.0, 30.0);
    QVERIFY2(onEdge.measured, "a position exactly on the far edge is inside the field");
    QVERIFY2(std::abs(onEdge.u - 2.0) < 1e-9 && std::abs(onEdge.v + 1.0) < 1e-9,
             "and reads the displacement the field holds there");

    const FieldSample onOrigin = sampleFieldAt(field, 0.0, 0.0);
    QVERIFY2(onOrigin.measured, "and so is one exactly on the near edge");
}

void TestSeries::a_reading_just_outside_the_grid_is_refused_on_each_side_in_turn()
{
    // Each side on its own, because the four comparisons are one OR: a fixture
    // outside on every side at once is refused by any one of them, and the
    // other three could be anything at all.
    const CorrelationResult field = uniformField(4, 4, 10, 2.f, -1.f);

    QVERIFY2(!sampleFieldAt(field, -0.5, 15.0).measured, "left of the grid is outside it");
    QVERIFY2(!sampleFieldAt(field, 30.5, 15.0).measured, "right of the grid is outside it");
    QVERIFY2(!sampleFieldAt(field, 15.0, -0.5).measured, "above the grid is outside it");
    QVERIFY2(!sampleFieldAt(field, 15.0, 30.5).measured, "below the grid is outside it");

    // ⚑ A FIELD WITH NO STEP, SAMPLED AT ITS OWN ORIGIN, and the reading below
    // is the one that matters even though NO TEST CAN PROVE THE GUARD IS DOING
    // IT. Worth writing down in full, because the next reader will otherwise
    // spend an evening on the same mutant.
    //
    // Away from the origin, (x - originX) / 0 is an infinity, which the bounds
    // test below refuses on its own. AT the origin it is 0 / 0, a NaN, and
    // every comparison against a NaN is false -- so the bounds test waves it
    // through. Verified rather than reasoned: a standalone program printed
    // cx = -nan with `cx < 0.0` and `cx > 3.0` both false.
    //
    // What follows the guard is then int(floor(NaN)), which is UNDEFINED. On
    // this build it lands outside the grid and measuredAtCell refuses it, so
    // removing the step condition changes nothing observable and its mutant
    // survives -- checked, not assumed. The guard stays anyway: what it buys
    // is that the undefined conversion is never REACHED, and "the compiler
    // happens to land somewhere harmless today" is not a property this tool
    // can be built on. That difference is invisible to any assertion, which is
    // why this case asserts the outcome and this comment carries the reason.
    CorrelationResult noStep = uniformField(4, 4, 10, 2.f, -1.f);
    noStep.step = 0;
    QVERIFY2(!sampleFieldAt(noStep, 0.0, 0.0).measured,
             "a field with no step is refused at its own origin, where the "
             "position works out to a NaN that every bounds test lets past");
    QVERIFY2(!sampleFieldAt(noStep, 15.0, 15.0).measured,
             "and anywhere else, where it works out to an infinity");

    // ⚑ The other two conditions of that guard are UNREACHABLE, and are
    // recorded here rather than tested so that nobody writes a case for them
    // and nobody deletes them either. With gridColumns at zero the upper bound
    // becomes double(0 - 1), so the bounds test asks whether 0 <= cx <= -1,
    // which nothing satisfies: every position is already refused before the
    // guard is consulted. Their mutants survive and always will. They stay in
    // the code because a guard that states its precondition where the
    // precondition is used is worth more than two lines of saved work.
    CorrelationResult noColumns = uniformField(4, 4, 10, 2.f, -1.f);
    noColumns.gridColumns = 0;
    QVERIFY2(!sampleFieldAt(noColumns, 15.0, 15.0).measured,
             "a field with no columns is refused, whichever test does it");

    CorrelationResult noRows = uniformField(4, 4, 10, 2.f, -1.f);
    noRows.gridRows = 0;
    QVERIFY2(!sampleFieldAt(noRows, 15.0, 15.0).measured,
             "a field with no rows is refused, whichever test does it");

    // A single-point grid has no CELL to interpolate across, only a corner.
    CorrelationResult single = uniformField(1, 1, 10, 2.f, -1.f);
    QVERIFY2(!sampleFieldAt(single, 0.0, 0.0).measured,
             "one point is not a cell, so there is nothing to read between");
}

void TestSeries::an_interpolated_reading_weights_the_corner_it_is_nearest_to()
{
    // ⚑ THE FIXTURE IS OFFSET AND THE CELL IS NOT THE FIRST ONE, and both of
    // those are load-bearing. The existing interpolation case varies along x
    // alone, on a grid at the origin, in cell (0, 0) -- so it cannot tell fx
    // from fy, it cannot tell `x - originX` from `x + originX` because the
    // origin is zero, and it cannot tell `cy - row` from `cy + row` because
    // the row is zero. All three survived the sweep, and all three put a wrong
    // displacement into an extensometer reading that looks perfectly ordinary.
    //
    // So: origin at (100, 200), a 3 by 3 grid, and the reading taken inside
    // the FAR cell, where every one of those pairs differs.
    CorrelationResult field = uniformField(3, 3, 10, 0.f, 0.f);
    field.originX = 100.f;
    field.originY = 200.f;
    for (CorrelationPoint &point : field.points) {
        point.x = 100.f + point.x;
        point.y = 200.f + point.y;
    }
    // Cell (1, 1) spans grid points 4, 5, 7, 8. Give its four corners values
    // that differ in both directions, so no weight can be swapped for another.
    field.points[4].u = 0.f;     // (110, 210)
    field.points[5].u = 4.f;     // (120, 210)
    field.points[7].u = 8.f;     // (110, 220)
    field.points[8].u = 12.f;    // (120, 220)

    // A quarter across and a quarter down that cell: cx = 1.25, cy = 1.25,
    // so fx = fy = 0.25 and the blend is
    //   0*0.75*0.75 + 4*0.25*0.75 + 8*0.75*0.25 + 12*0.25*0.25 = 3.0
    const FieldSample quarter = sampleFieldAt(field, 112.5, 212.5);
    QVERIFY2(quarter.measured, "a position inside the far cell is inside the field");
    QVERIFY2(std::abs(quarter.u - 3.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected 3").arg(quarter.u)));

    // Three quarters across and down the same cell: 9.0 by the same arithmetic.
    const FieldSample threeQuarters = sampleFieldAt(field, 117.5, 217.5);
    QVERIFY2(threeQuarters.u > quarter.u,
             "a position nearer the larger corner reads larger");
    QVERIFY2(std::abs(threeQuarters.u - 9.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected 9").arg(threeQuarters.u)));

    // ⚑ AND A POSITION WHERE THE TWO FRACTIONS DIFFER. At fx == fy the blend
    // is symmetric in its two axes, so the x weights and the y weights can be
    // exchanged wholesale and every reading above still comes out right. A
    // quarter across and three quarters down:
    //   0*0.75*0.25 + 4*0.25*0.25 + 8*0.75*0.75 + 12*0.25*0.75 = 7.0
    // where the exchanged version reads 5.0.
    const FieldSample lopsided = sampleFieldAt(field, 112.5, 217.5);
    QVERIFY(lopsided.measured);
    QVERIFY2(std::abs(lopsided.u - 7.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected 7 -- the x and y weights "
                                       "of the blend are interchangeable at this "
                                       "reading unless the two fractions differ")
                            .arg(lopsided.u)));

    // ⚑ And the position is measured FROM the origin: the same coordinates on
    // a field that starts at zero are a different place entirely, and asking
    // this field about them is asking about somewhere it does not cover.
    QVERIFY2(!sampleFieldAt(field, 2.5, 2.5).measured,
             "a position before the grid's origin is outside the field, not inside its first cell");
}

void TestSeries::strain_is_the_one_quantity_without_a_unit_in_pixels()
{
    // A ratio has no unit, and saying "dimensionless" beats both a blank -
    // which reads as an oversight - and inventing one. Length and elongation
    // are pixels. Nothing checked which was which, so the two could swap.
    QCOMPARE(extensometerQuantityUnit(ExtensometerQuantity::Strain),
             QStringLiteral("dimensionless"));
    QCOMPARE(extensometerQuantityUnit(ExtensometerQuantity::Length),
             QStringLiteral("px"));
    QCOMPARE(extensometerQuantityUnit(ExtensometerQuantity::Elongation),
             QStringLiteral("px"));
}


void TestSeries::a_grid_exactly_two_points_across_still_has_one_cell()
{
    // ⚑ Two columns is the smallest grid that HAS a cell, and it is where the
    // clamp's own guard lives: `gridColumns - 2 >= 0` picks the last cell's
    // left column, and at exactly two columns that expression is zero. One
    // either side of it -- a strict `> 0`, or a `- 1` -- and the only cell in
    // the grid is either unreachable or indexed one past its right-hand
    // corner. Every other case here uses a comfortable 3 or 4 columns, where
    // the same mistakes are invisible.
    CorrelationResult narrow = uniformField(2, 2, 10, 0.f, 0.f);
    narrow.points[0].u = 0.f;
    narrow.points[1].u = 4.f;
    narrow.points[2].u = 8.f;
    narrow.points[3].u = 12.f;

    const FieldSample middle = sampleFieldAt(narrow, 5.0, 5.0);
    QVERIFY2(middle.measured, "the one cell of a two-by-two grid can be read");
    QVERIFY2(std::abs(middle.u - 6.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected 6 (the mean of all four corners)")
                            .arg(middle.u)));

    const FieldSample corner = sampleFieldAt(narrow, 10.0, 10.0);
    QVERIFY2(corner.measured, "and its far corner is inside it");
    QVERIFY2(std::abs(corner.u - 12.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected the far corner's own 12").arg(corner.u)));
}

void TestSeries::two_movements_of_equal_size_and_opposite_sign_resolve_the_same_way()
{
    // ⚑ The tie. Two points that moved the same DISTANCE in opposite
    // directions have the same claim to being the largest, so which one is
    // reported has to be settled by the rule rather than by the order the
    // points happen to sit in. Strictly greater keeps the first; not-worse
    // keeps the last, and the same field then reports +5 or -5 depending on
    // nothing a reader can see.
    CorrelationResult field = uniformField(2, 1, 10, 0.f, 0.f);
    field.points[0].u = 5.f;
    field.points[1].u = -5.f;

    const Series largest =
        fieldSeries({field}, FieldChannel::DisplacementX, FieldAggregate::Largest);
    QVERIFY2(std::abs(largest.points[0].value - 5.0) < 1e-9,
             qPrintable(QStringLiteral("read %1, expected +5: the first of two equal "
                                       "magnitudes wins, so the answer does not depend "
                                       "on the order the points are stored in")
                            .arg(largest.points[0].value)));
}

void TestSeries::each_of_a_cells_four_corners_is_required_on_its_own()
{
    // ⚑ THE CASE ABOVE REMOVES ONE CORNER, so three of the rule's four
    // conditions are never asked anything. The rule is that ALL FOUR corners of
    // a cell must have been measured, and a rule about four things needs four
    // cases: the sweep of 2026-09-10 turned any single one of those conditions
    // into an AND - which groups it with its neighbour and lets a cell missing
    // that one corner through - and the suite stayed green.
    //
    // What gets through is not a wrong reading but a null pointer taken for a
    // measured point, which is the same shape of defect FieldMesh carries a
    // case for, one map along.
    const int step = 10;
    const struct { const char *corner; float x; float y; } corners[] = {
        {"top-left", 10.f, 10.f},
        {"top-right", 20.f, 10.f},
        {"bottom-left", 10.f, 20.f},
        {"bottom-right", 20.f, 20.f},
    };

    for (const auto &corner : corners) {
        // Six by six so there is a cell far from the one under test: the
        // corner taken out belongs to four cells at once, and a neighbour of
        // the cell being broken is not evidence that the loss stayed local.
        CorrelationResult field = stretchedField(6, 6, step, 0.01);
        // The cell is whole before the corner is taken out, or the case proves
        // nothing about the corner.
        QVERIFY2(sampleFieldAt(field, 15.0, 15.0).measured, corner.corner);

        takeOutPointAt(field, corner.x, corner.y);

        QVERIFY2(!sampleFieldAt(field, 15.0, 15.0).measured,
                 qPrintable(QStringLiteral("a cell whose %1 corner was never "
                                           "measured still gave a reading")
                                .arg(QString::fromLatin1(corner.corner))));

        // And the loss is local: a cell well clear of the missing corner still
        // reads perfectly well, so the rule costs only what it must.
        QVERIFY2(sampleFieldAt(field, 45.0, 45.0).measured, corner.corner);
    }
}

// The line probe. NEGATIVE CHECKS (2026-10-10), each red: corners judged on
// convergence alone, so strain read where it was never fitted; three corners
// checked instead of four (red only once every corner was taken out in turn);
// x and y swapped along the line; samples sparser than a grid step; the far
// end dropped; a gap dropped rather than kept; a flag interpolated.
void TestSeries::a_profile_reads_the_field_where_the_line_runs()
{
    // Along y = 5 from x 0 to 30: one sample per grid step, both ends included.
    const Series profile = probeProfile(probeFrom(0, 5, 30, 5), slopedField(),
                                        FieldChannel::DisplacementX, 2);
    QCOMPARE(profile.axis, SeriesAxis::Distance);
    QCOMPARE(profile.points.size(), 4);
    const double expected[] = {0.1, 1.1, 2.1, 3.1};
    for (int i = 0; i < 4; i++) {
        QVERIFY(profile.points[i].measured);
        QCOMPARE(profile.points[i].distance, 10.0 * i);
        QVERIFY2(std::abs(profile.points[i].value - expected[i]) < 1e-5,
                 qPrintable(QStringLiteral("at %1 px read %2, expected %3")
                                .arg(10 * i).arg(profile.points[i].value).arg(expected[i])));
    }
    QCOMPARE(profile.name, QStringLiteral("Displacement u (x) along P, frame 2"));
    QCOMPARE(profile.unit, QStringLiteral("px"));
}

void TestSeries::a_profile_along_a_diagonal_is_spaced_along_its_own_length()
{
    // (0, 0) to (30, 20): 36.06 px long, so five samples 9.01 px apart -- never
    // further apart than a grid step, and the last exactly at the far end.
    const Series profile = probeFrom(0, 0, 30, 20).isValid()
                               ? probeProfile(probeFrom(0, 0, 30, 20), slopedField(),
                                              FieldChannel::DisplacementY, 1)
                               : Series();
    const double length = std::hypot(30.0, 20.0);
    QCOMPARE(profile.points.size(), 5);
    for (int i = 0; i < 5; i++) {
        const double along = length * i / 4.0;
        QVERIFY(std::abs(profile.points[i].distance - along) < 1e-9);
        // v = -0.03 x, and x runs from 0 to 30 along the line.
        const double x = 30.0 * i / 4.0;
        QVERIFY2(std::abs(profile.points[i].value - (-0.03 * x)) < 1e-5,
                 qPrintable(QStringLiteral("sample %1 read %2").arg(i).arg(profile.points[i].value)));
    }
}

void TestSeries::a_hole_under_the_line_is_a_gap_not_a_zero()
{
    // The point at (10, 0) is gone, so the two cells beside it along y = 5 have
    // no reading; the samples at x 0, 10 and 20 sit in or on those cells.
    CorrelationResult field = slopedField();
    takeOutPointAt(field, 10.f, 0.f);
    const Series profile = probeProfile(probeFrom(0, 5, 30, 5), field,
                                        FieldChannel::DisplacementX, 1);
    QCOMPARE(profile.points.size(), 4);
    QVERIFY(!profile.points[0].measured);
    QVERIFY(!profile.points[1].measured);
    QVERIFY2(profile.points[2].measured && profile.points[3].measured,
             "a sample clear of the hole lost its reading");
    QCOMPARE(profile.measuredCount(), 2);
}

void TestSeries::every_corner_of_a_cell_is_required_for_any_channel()
{
    // The cell from (10, 0) to (20, 10), read at its middle. Each of its four
    // corners taken out in turn must cost the reading, for a strain channel as
    // much as for displacement -- a rule that checked three would pass a hole
    // in the fourth.
    for (const QPointF corner : {QPointF(10, 0), QPointF(20, 0), QPointF(10, 10),
                                 QPointF(20, 10)}) {
        CorrelationResult field = slopedField();
        for (CorrelationPoint &point : field.points) {
            point.strainFitted = true;
            if (qFuzzyCompare(point.x, float(corner.x()))
                && qFuzzyCompare(point.y + 1.f, float(corner.y()) + 1.f))
                point.strainFitted = false;
        }
        double value = 0.0;
        QVERIFY2(!sampleChannelAt(field, FieldChannel::StrainXX, 15.0, 5.0, value),
                 qPrintable(QStringLiteral("strain read with its corner at (%1, %2) unfitted")
                                .arg(corner.x()).arg(corner.y())));
        QVERIFY(sampleChannelAt(field, FieldChannel::DisplacementX, 15.0, 5.0, value));
        // just off the grid on each of its four sides, the other coordinate well on it
        const double right = field.originX + (field.gridColumns - 1) * field.step;
        const double bottom = field.originY + (field.gridRows - 1) * field.step;
        for (const QPointF &off : {QPointF(right + 0.5, 5.0), QPointF(15.0, bottom + 0.5),
                                   QPointF(field.originX - 0.5, 5.0), QPointF(15.0, field.originY - 0.5)})
            QVERIFY(!sampleChannelAt(field, FieldChannel::DisplacementX, off.x(), off.y(), value));
    }
}

void TestSeries::a_strain_profile_reads_only_where_strain_was_fitted()
{
    // Strain is fitted separately and declines on its own terms: a point whose
    // displacement was measured but whose strain was not breaks the strain
    // profile and leaves the displacement profile whole.
    CorrelationResult field = slopedField();
    for (CorrelationPoint &point : field.points) {
        point.exx = 0.005f;
        point.strainFitted = true;
    }
    for (CorrelationPoint &point : field.points)
        if (qFuzzyCompare(point.x, 30.f) && qFuzzyIsNull(point.y))
            point.strainFitted = false;

    const LineProbe probe = probeFrom(0, 5, 30, 5);
    const Series strain = probeProfile(probe, field, FieldChannel::StrainXX, 1);
    const Series moved = probeProfile(probe, field, FieldChannel::DisplacementX, 1);
    QVERIFY(strain.points[0].measured);
    QVERIFY(std::abs(strain.points[0].value - 0.005) < 1e-7);   // stored as a float
    QVERIFY2(!strain.points[3].measured, "strain read where it was never fitted");
    QVERIFY(moved.points[3].measured);
}

void TestSeries::a_flag_is_not_read_along_a_line()
{
    // Halfway between a repaired point and a first-solve one is not "half
    // repaired". A two-state channel has nothing to interpolate.
    const Series profile = probeProfile(probeFrom(0, 5, 30, 5), slopedField(),
                                        FieldChannel::RecoveredOnSecondPass, 1);
    QVERIFY(profile.points.isEmpty());
}

void TestSeries::a_probe_of_no_length_is_refused()
{
    QVERIFY(!probeFrom(12, 7, 12, 7).isValid());
    QVERIFY(probeProfile(probeFrom(12, 7, 12, 7), slopedField(),
                         FieldChannel::DisplacementX, 1).points.isEmpty());
}

void TestSeries::a_series_leaves_as_a_table_with_its_gaps_and_its_own_axis()
{
    // A profile is written against distance, a series against frame; and a
    // sample with no reading is an empty cell, never a zero.
    CorrelationResult field = slopedField();
    takeOutPointAt(field, 10.f, 0.f);
    const QString profile = seriesCsv(probeProfile(probeFrom(0, 5, 30, 5), field,
                                                   FieldChannel::DisplacementX, 1));
    const QStringList lines = profile.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QVERIFY2(lines.contains(QStringLiteral("distance_px,value")), qPrintable(profile));
    QVERIFY2(lines.contains(QStringLiteral("0,")), qPrintable(profile));
    // The last row is the far end, 30 px along, reading u = 3.1 (as a float).
    QVERIFY2(lines.last().startsWith(QStringLiteral("30,3.")), qPrintable(profile));
    QVERIFY2(std::abs(lines.last().section(QLatin1Char(','), 1).toDouble() - 3.1) < 1e-5,
             qPrintable(profile));

    Extensometer gauge;
    gauge.name = QStringLiteral("E1");
    gauge.bx = 20.0;
    const QString series = seriesCsv(extensometerSeries(gauge, {uniformField(4, 3, 10, 0.f, 0.f)},
                                                        ExtensometerQuantity::Strain));
    QVERIFY2(series.contains(QStringLiteral("frame,value")), qPrintable(series));
}

namespace {

// Five frames: loaded to 200 N and brought back to 100, one of them unread and
// another without a force.
Series loadedAndUnloaded()
{
    Series series;
    series.name = QStringLiteral("E1, Engineering strain");
    const double values[] = {0.001, 0.002, 0.003, 0.0025, 0.002};
    for (int i = 0; i < 5; i++) {
        SeriesPoint point;
        point.frame = i + 1;
        point.value = values[i];
        point.measured = true;
        series.points.append(point);
    }
    return series;
}

FrameForces forcesOf(const QVector<double> &newtons)
{
    FrameForces forces;
    forces.statement = QStringLiteral("As the user typed it.");
    for (double one : newtons)
        forces.frames.append(FrameForce{!std::isnan(one), std::isnan(one) ? 0.0 : one});
    return forces;
}

}  // namespace

void TestSeries::a_loading_curve_has_the_force_upright_and_comes_back_when_unloaded()
{
    Series series = loadedAndUnloaded();
    placeSeries(series, SeriesAxis::Force, FrameTimes(), forcesOf({100, 150, 200, 160, 110}));
    const auto runs = seriesRuns(series);
    QCOMPARE(runs.size(), 1);
    QCOMPARE(runs.first().size(), 5);
    QCOMPARE(runs.first().at(1), QPointF(0.002, 150));
    QCOMPARE(runs.first().at(2), QPointF(0.003, 200));
    // The same strain as frame 2, on the way back, and last.
    QCOMPARE(runs.first().at(4), QPointF(0.002, 110));
}

void TestSeries::a_frame_with_no_force_breaks_the_loading_curve()
{
    const double none = std::numeric_limits<double>::quiet_NaN();
    Series series = loadedAndUnloaded();
    placeSeries(series, SeriesAxis::Force, FrameTimes(), forcesOf({100, 150, none, 160, 110}));
    const auto runs = seriesRuns(series);
    QCOMPARE(runs.size(), 2);
    QCOMPARE(runs.first().size(), 2);
    QCOMPARE(series.measuredCount(), 5);
    QCOMPARE(series.drawnCount(), 4);

    // Against the frame number it is all there.
    series.axis = SeriesAxis::Frame;
    QCOMPARE(series.drawnCount(), 5);
    series.points[3].measured = false;
    QCOMPARE(seriesRuns(series).size(), 2);

    // Forces of some other run's frames are nobody's.
    placeSeries(series, SeriesAxis::Force, FrameTimes(), forcesOf({100, 150}));
    QCOMPARE(series.drawnCount(), 0);
    QVERIFY(series.forceSource.isEmpty());
}

void TestSeries::a_curve_against_time_has_the_time_along_the_bottom()
{
    Series series = loadedAndUnloaded();
    FrameTimes times;
    for (int i = 0; i < 5; i++)
        times.frames.append(FrameTime{true, 2.5 * i});
    placeSeries(series, SeriesAxis::Time, times, FrameForces());
    QCOMPARE(seriesRuns(series).first().at(4), QPointF(10.0, 0.002));
}

void TestSeries::a_creep_test_of_a_month_is_read_in_days_and_on_a_logarithmic_axis()
{
    Series series = loadedAndUnloaded();
    FrameTimes times;
    times.statement = QStringLiteral("As told.");
    for (double seconds : {0.0, 3600.0, 86400.0, 864000.0, 2592000.0})
        times.frames.append(FrameTime{true, seconds});
    placeSeries(series, SeriesAxis::Time, times, FrameForces());
    QCOMPARE(timeUnit(series).name, QStringLiteral("days"));
    QCOMPARE(seriesRuns(series).first().size(), 5);
    QCOMPARE(seriesRuns(series).first().last(), QPointF(30.0, 0.002));
    // The table is for other programs, and keeps one unit.
    QVERIFY(seriesCsv(series).contains(QStringLiteral("5,2592000,0.002")));

    // Time zero is infinitely far to the left.
    series.axis = SeriesAxis::LogTime;
    QCOMPARE(series.drawnCount(), 4);
    QCOMPARE(seriesRuns(series).first().first().x(), 1.0 / 24.0);

    const auto unitAt = [&](double seconds) {
        times.frames.last().seconds = seconds;
        for (int i = 0; i < 4; i++)
            times.frames[i].seconds = 0.1 * i;
        placeSeries(series, SeriesAxis::Time, times, FrameForces());
        return timeUnit(series).name;
    };
    QCOMPARE(unitAt(100), QStringLiteral("s"));
    QCOMPARE(unitAt(600), QStringLiteral("min"));
    QCOMPARE(unitAt(36000), QStringLiteral("h"));
}

void TestSeries::the_saved_curve_carries_times_and_forces_whatever_it_is_drawn_against()
{
    const double none = std::numeric_limits<double>::quiet_NaN();
    Series series = loadedAndUnloaded();
    series.points[1].measured = false;
    FrameTimes times;
    times.statement = QStringLiteral("Out of the names.");
    for (int i = 0; i < 5; i++)
        times.frames.append(FrameTime{i != 2, 2.5 * i});
    FrameForces forces = forcesOf({100, 150, 200, none, 110});
    forces.reference = FrameForce{true, 20};
    placeSeries(series, SeriesAxis::Frame, times, forces);
    const QStringList lines = seriesCsv(series).split(QLatin1Char('\n'));
    QVERIFY(lines.contains(QStringLiteral("frame,time_s,force_N,value")));
    QVERIFY(lines.contains(QStringLiteral("1,0,100,0.001")));
    QVERIFY(lines.contains(QStringLiteral("2,2.5,150,")));
    QVERIFY(lines.contains(QStringLiteral("3,,200,0.003")));
    QVERIFY(lines.contains(QStringLiteral("4,7.5,,0.0025")));
    QVERIFY(lines.contains(QStringLiteral("# time_s: Out of the names.")));
    QVERIFY(lines.contains(QStringLiteral("# force_N: As the user typed it.")));
    QVERIFY(lines.contains(
        QStringLiteral("# force on the reference image, which every movement is counted from: 20 N")));

    // A line across one frame has neither.
    Series along = probeProfile(probeFrom(0, 5, 30, 5), slopedField(), FieldChannel::DisplacementX, 1);
    placeSeries(along, SeriesAxis::Force, times, forces);
    QVERIFY(along.axis == SeriesAxis::Distance);
}

QTEST_MAIN(TestSeries)
#include "test_series.moc"
