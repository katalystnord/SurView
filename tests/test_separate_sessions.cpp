// A reference and a target photographed in separate sessions.
//
// The camera was moved between the two, so the target sees the scene larger,
// turned and shifted, in an image of a different size. The run estimates that
// move as a similarity (the engine's SessionAlignment2D), starts every point
// from it, measures on the target AS RECORDED, and carries each answer back
// into the reference frame. No image is resampled at any step.
//
// The fixture (tools/make-session-fixture.py) is a speckled rig with a specimen
// disc on it, radius 60 about (120, 100). Between sessions the specimen moves
// by d0 = (1.3, -0.7) and deforms by the gradient
//
//     [ 0.012   0.004 ]
//     [ 0.002  -0.005 ]
//
// and the camera scales by 1.07, turns 3.5 degrees and shifts so the specimen's
// centre lands at (140, 120) in a 280 x 240 target, against a 240 x 200
// reference. Four different non-zero gradient terms, a scale and a rotation
// together, so nothing the code could swap happens to agree.
//
// ⚑ What the alignment is fitted on decides what can be measured, and the
// result says which. Fitted on GROUND marked as stationary, nothing about the
// specimen is absorbed. Fitted on the measured region itself, the similarity
// takes up the specimen's own rigid motion and its uniform dilatation, here
// about (0.012 - 0.005) / 2 = 0.0035, which is a real strain lost. The cases
// below require both the loss and the sentence admitting it.
//
// Negative checks, each run and reverted (core/Correlation.cpp):
// - No carry-back into the reference frame: the three aligned measurement cases
//   red (28 px out on the ground case, the full 3 px shift on the rigid one).
// - The fit region built with the whole image added first (engineRegion() with
//   an image size, the masking convention): the dilatation case red, the fit
//   having used the rig and measured everything. ⚑ This was the first version,
//   and the ground case passed against it, because that ground region happens
//   to start with the whole image. Only the specimen case could see it.
// - FFTCC as the starting guess instead of the camera move: two cases red.
// - The ground ignored: the ground case red.
// - The refusal of a followed sequence removed: that case red.
// - The refusal of a failed fit removed: that case red.
// - A point refused at an edge judged against the REFERENCE's size instead of
//   the target's: NOT caught. No point in these fixtures is refused at an edge.
// - The sequence's refusal of re-anchoring across sessions removed: that case
//   red, a frame measured before anything refused.
// - The size refusal without the switch's name: the first case red.
//
// Ground as a shape of the region (2026-10-15), each run and reverted:
// - The run ignoring the ground: the ground case red, fitted on the region.
// - groundOf() returning the region's additions: the dilatation case red.
// - A region of nothing but ground counted as a region: the one-session case
//   red, the run refusing a region the whole image does not hold.
// - The engine counting ground as an addition: NOT caught here, because every
//   ground band lies outside the specimen's box and no point is placed there.
//   The pixel-by-pixel case in test_roi_engine_boundary catches it.
//
// The report and the files (2026-10-16), each run and reverted:
// - The ground left unrecorded by the run: the report case red, and the
//   walkthrough's log assertion with it.
// - The ground recorded but never named in the report: the report case red.
// - The frame sentence dropped: the report case red.
// - The files' statement reduced to the report's first line: the report case
//   red (test_field_csv catches it too, by the limitation going missing).
// - The ordinary run's statement left empty: the one-session case red.
//
// The known length (2026-10-16), each run and reverted:
// - Never handed to the engine: the known-length case red, knownLengthUsed false.
// - Handed to it with ground marked as well: the not-used case red.
// - Its length measured as |dx| + |dy|: the known-length case red on the length.
// - The limitation, the used line or the not-used line left as before: the
//   case naming each red.
// - The refusal without the tool's name: the refusal case red.
// - A sequence handing a separate session the points followed from the frame
//   before (the defect found by writing the sequence case): the sequence case
//   red at frame 2, as it was before the fix.
//
// Ground that moved, and ground or a known length over the specimen
// (2026-10-17), each run and reverted, each red here: the moved subsets never
// recorded; recorded with the kept ones among them; the farthest taken as the
// first; the overlap, or the known length's ends inside, never recorded; each
// of the three report lines removed.
//
// A tilt found without being asked for (2026-12-24), each red here: never looked
// for, taken from the check instead of fitted afresh, and any fit that follows
// the ground better at all, not twice as closely, taken for a tilt.
//
// A camera that also tilted (2026-10-17), each run and reverted, each red here:
// the setting never handed to the engine; the similarity used though the
// homography was fitted (4.4 px out); no refusal without ground; the scale
// range taken from one point; the departure never recorded, or its line
// removed; the first-order caution always given, never given, or given for
// want of the run's shape order. The walkthrough and test_defaults /
// test_project record their own.
//
// ⚑ Mutation sweep of this file's half of Correlation.cpp (2026-10-18,
// `tools/mutants.py --files src/core/Correlation.cpp --lines 150-385`, then the
// survivors against the complete suite): 32 of 56 killed, all 24 survivors
// standing against the complete suite too. Strengthened here: the known-length
// refusal now names the END by position (and doing so found a defect: a second
// end refused at the image edge blamed the first, fixed with the engine's
// known_length_failed_end), the featureless refusal its own words, the
// homography and the scale range pinned against the fixture's true matrix, and
// no perspective check on a specimen fit. 10 of the 15 replayable killed. The
// rest, each closed by argument:
// - `ref_img.width <= 0 || ...` (three mutants): unreachable. The engine's
//   Image2D throws on a file it cannot decode, before the guard, and a decoded
//   image is never empty.
// - `refined_points < kMinGroundSubsets` at `<=`: the boundary of exactly six
//   subsets on ground that then fails to agree, which no committed fixture
//   reaches; and `&&` to `||` on the line above, which gives the size refusal to
//   a failure the size explains equally well.
// - `k < 9` at `<=` when copying the homography: a write one past the array,
//   into the next member, which is assigned afterwards. Undefined, and
//   invisible in every output.
// - The 33 x 33 sampling lattice reaching one sample more or less at the
//   region's edge (six mutants): the range moves by less than the 0.0007 the
//   case holds it to against a dense walk of the true matrix, which is the
//   property that matters; the lattice's exact reach is not.

#include "core/CodeMarkers.h"
#include "core/Correlation.h"
#include "core/Roi.h"
#include "core/SequenceRunner.h"
#include "core/SessionAlignment.h"

#include <QTemporaryDir>
#include <QTest>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <cmath>

namespace {

constexpr double kU0 = 1.3, kV0 = -0.7;
constexpr double kE11 = 0.012, kE12 = 0.004, kE21 = 0.002, kE22 = -0.005;
constexpr double kCX = 120.0, kCY = 100.0;

QString fixture(const QString &name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + name;
}

RegionShape box(RegionShape::Kind kind, int x0, int y0, int x1, int y1, bool cut = false)
{
    RegionShape shape;
    shape.kind = kind;
    shape.role = cut ? RegionShape::Cut : RegionShape::Add;
    shape.points = {QPoint(x0, y0), QPoint(x1, y1)};
    return shape;
}

// The specimen, kept 20 px inside its edge so no subset reaches the rig.
RegionOfInterest specimenRegion()
{
    RegionOfInterest roi;
    roi.shapes = {box(RegionShape::Ellipse, 80, 60, 160, 140)};
    return roi;
}

// The specimen region with the rig marked as ground around it: four bands,
// the whole reference less a box 10 px clear of the disc. Ground is a shape of
// the region (core/Roi.h), so it travels wherever the region does.
RegionOfInterest withGround(RegionOfInterest roi)
{
    for (const RegionShape &band : {box(RegionShape::Rectangle, 0, 0, 239, 29),
                                    box(RegionShape::Rectangle, 0, 171, 239, 199),
                                    box(RegionShape::Rectangle, 0, 30, 49, 170),
                                    box(RegionShape::Rectangle, 191, 30, 239, 170)}) {
        RegionShape ground = band;
        ground.role = RegionShape::Ground;
        roi.shapes.append(ground);
    }
    return roi;
}

// Two points on the rig, either side of the specimen, whose distance the move
// between sessions did not change. 246.1 px apart, so a length a reader could
// well mark on a scale bar.
RegionOfInterest withKnownLength(RegionOfInterest roi, QPoint a = QPoint(22, 24),
                                 QPoint b = QPoint(214, 178))
{
    roi.knownLength.marked = true;
    roi.knownLength.a = a;
    roi.knownLength.b = b;
    return roi;
}

CorrelationSettings settings()
{
    CorrelationSettings s;
    s.subsetRadius = 16;
    s.gridStep = 8;
    s.maxIterations = 20;
    s.strainEnabled = true;
    s.strainRadius = 25.0;
    return s;
}

struct Outcome
{
    CorrelationResult result;
    QString failure;
};

Outcome run(const RegionOfInterest &roi, const QString &reference, const QString &target,
            bool align)
{
    // The switch is a run setting, saved with the project; the ground is part
    // of the region drawn on the reference.
    CorrelationSettings s = settings();
    s.separateSessions = align;
    CorrelationRunner runner(s, roi, fixture(reference), fixture(target));

    Outcome outcome;
    QObject::connect(&runner, &CorrelationRunner::finished,
                     [&outcome](const CorrelationResult &r) { outcome.result = r; });
    QObject::connect(&runner, &CorrelationRunner::failed,
                     [&outcome](const QString &reason) { outcome.failure = reason; });
    runner.run();
    return outcome;
}

// As run(), with the settings given: the perspective cases need the switch,
// the perspective fit and the shape function each set apart.
Outcome runWith(const CorrelationSettings &s, const RegionOfInterest &roi,
                const QString &reference, const QString &target)
{
    CorrelationRunner runner(s, roi, fixture(reference), fixture(target));
    Outcome outcome;
    QObject::connect(&runner, &CorrelationRunner::finished,
                     [&outcome](const CorrelationResult &r) { outcome.result = r; });
    QObject::connect(&runner, &CorrelationRunner::failed,
                     [&outcome](const QString &reason) { outcome.failure = reason; });
    runner.run();
    return outcome;
}

CorrelationSettings tilted(bool perspective, int shapeOrder)
{
    CorrelationSettings s = settings();
    s.separateSessions = true;
    s.perspective = perspective;
    s.tiltAutomatic = false;   // what is asked for, and nothing found
    s.shapeOrder = shapeOrder;
    return s;
}

struct Means
{
    int solved = 0;
    double displacementError = 0;   // mean distance from the stated movement, px
    double exx = 0, eyy = 0, exy = 0;
    int strained = 0;
};

Means measure(const CorrelationResult &result)
{
    Means m;
    for (const CorrelationPoint &p : result.points) {
        if (!p.converged)
            continue;
        const double dx = p.x - kCX, dy = p.y - kCY;
        const double u = kU0 + kE11 * dx + kE12 * dy;
        const double v = kV0 + kE21 * dx + kE22 * dy;
        m.displacementError += std::hypot(p.u - u, p.v - v);
        m.solved++;
        if (p.strainFitted) {
            m.exx += p.exx;
            m.eyy += p.eyy;
            m.exy += p.exy;
            m.strained++;
        }
    }
    if (m.solved)
        m.displacementError /= m.solved;
    if (m.strained) {
        m.exx /= m.strained;
        m.eyy /= m.strained;
        m.exy /= m.strained;
    }
    return m;
}

}  // namespace

class TestSeparateSessions : public QObject
{
    Q_OBJECT

private slots:
    void a_target_of_another_size_is_refused_unless_aligned();
    void aligned_on_the_ground_the_specimen_reads_its_own_deformation();
    void aligned_on_the_specimen_the_uniform_dilatation_is_lost_and_said_so();
    void aligned_on_the_specimen_a_rigid_shift_reads_as_none_and_is_said_so();
    void an_alignment_that_finds_nothing_is_refused_in_its_own_words();
    void a_run_without_alignment_records_none();
    void a_followed_point_cannot_be_measured_across_sessions();
    void a_sequence_across_sessions_refuses_reference_updating_before_measuring();
    void a_sequence_aligns_every_frame_on_the_ground_marked();
    void ground_marked_in_one_session_changes_nothing_measured();
    void the_report_names_the_ground_it_was_aligned_on();
    void a_run_in_one_session_states_that_nothing_was_aligned();
    void aligned_on_the_specimen_with_a_known_length_the_dilatation_is_measured();
    void a_known_length_is_not_used_where_ground_is_marked();
    void a_known_length_whose_end_cannot_be_found_refuses_the_run();
    void a_sequence_carries_the_known_length_to_every_frame();
    void a_sequence_across_sessions_measures_every_frame_not_only_the_first();
    void ground_that_moved_is_reported_by_where_it_is_and_how_far();
    void ground_clear_of_the_specimen_reports_nothing_moved_and_no_overlap();
    void the_noise_of_still_ground_is_not_marked_as_boldly_as_movement();
    void a_known_length_end_on_the_specimen_is_said();
    void ground_too_narrow_for_a_subset_is_refused_saying_why();
    void a_tilted_camera_is_measured_through_the_perspective_fit_on_ground();
    void a_tilted_camera_fitted_as_a_similarity_is_said_in_pixels();
    void a_tilt_is_found_and_corrected_without_being_asked_for();
    void a_level_camera_is_not_called_tilted_from_a_narrow_strip_of_ground();
    void first_order_subsets_under_a_tilt_are_cautioned();
    void perspective_without_ground_is_refused_saying_why();
    void on_a_bare_bench_the_target_is_aligned_on_its_code_markers();
    void a_tilt_is_found_from_four_code_markers();
    void a_backdrop_that_moved_is_told_by_the_markers_that_did_not();
    void sessions_photographed_in_twelve_bits_are_measured_as_well_as_in_eight();
    void one_marker_that_was_knocked_does_not_overturn_the_ground();
    void speckled_ground_is_not_given_up_for_markers();
};

void TestSeparateSessions::a_target_of_another_size_is_refused_unless_aligned()
{
    const Outcome o = run(specimenRegion(), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), false);
    QVERIFY2(o.failure.contains(QStringLiteral("differ in size")), qPrintable(o.failure));
    // and names the control that measures such a pair
    QVERIFY2(o.failure.contains(separateSessionsLabel()), qPrintable(o.failure));
    QCOMPARE(o.result.total(), 0);
}

void TestSeparateSessions::aligned_on_the_ground_the_specimen_reads_its_own_deformation()
{
    const Outcome o = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));

    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.fittedOn, SessionAlignmentRecord::Ground);
    QVERIFY2(std::abs(a.scale - 1.07) < 1e-4, qPrintable(QString::number(a.scale, 'f', 6)));
    QVERIFY2(std::abs(a.angleDegrees - 3.5) < 0.01, qPrintable(QString::number(a.angleDegrees, 'f', 5)));
    QVERIFY(a.groundPointsUsed >= 20);
    QVERIFY(a.residualRms < 0.01);
    QVERIFY2(alignmentLimitation(a).isEmpty(), qPrintable(alignmentLimitation(a)));

    // Reported on the reference's own grid, in reference pixels.
    const Means m = measure(o.result);
    QCOMPARE(m.solved, o.result.total());
    QVERIFY(m.solved > 50);
    QVERIFY2(m.displacementError < 0.01, qPrintable(QString::number(m.displacementError, 'f', 5)));

    // Small-strain measure: exx = E11, eyy = E22, exy = (E12 + E21) / 2.
    QVERIFY(m.strained > 50);
    const QString strain = QStringLiteral("exx %1 eyy %2 exy %3")
                               .arg(m.exx, 0, 'f', 5).arg(m.eyy, 0, 'f', 5).arg(m.exy, 0, 'f', 5);
    QVERIFY2(std::abs(m.exx - kE11) < 3e-4, qPrintable(strain));
    QVERIFY2(std::abs(m.eyy - kE22) < 3e-4, qPrintable(strain));
    QVERIFY2(std::abs(m.exy - (kE12 + kE21) / 2) < 3e-4, qPrintable(strain));
}

void TestSeparateSessions::aligned_on_the_specimen_the_uniform_dilatation_is_lost_and_said_so()
{
    // No ground marked: the alignment can only be fitted on what is measured.
    const Outcome o = run(specimenRegion(), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));

    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.fittedOn, SessionAlignmentRecord::MeasuredRegion);
    // The perspective check is a check against GROUND: fitted on the specimen
    // it would be taken up by the specimen's own strain, so it is not stated.
    QCOMPARE(a.perspectiveDeparture, -1.0);
    QVERIFY(!alignmentReport(a).join(QLatin1Char(' ')).contains(QStringLiteral("A perspective fit")));
    const QString limitation = alignmentLimitation(a);
    QVERIFY2(limitation.contains(QStringLiteral("uniform dilatation")), qPrintable(limitation));
    QVERIFY2(limitation.contains(QStringLiteral("rigid")), qPrintable(limitation));

    const Means m = measure(o.result);
    const QString strain = QStringLiteral("exx %1 eyy %2 exy %3")
                               .arg(m.exx, 0, 'f', 5).arg(m.eyy, 0, 'f', 5).arg(m.exy, 0, 'f', 5);

    // The loss the sentence admits is real, and it is the kind it names: both
    // normal strains fall short by the SAME amount, which is what a dilatation
    // is. About the size of the true one, 0.0035, but not exactly it: a
    // least-squares similarity takes up exactly the dilatation only from points
    // spread evenly in every direction, and the 17 subsets that fit inside this
    // region are not, so a little of the directional strain goes with it.
    // Measured: 0.0040 short in both.
    const double shortX = kE11 - m.exx;
    const double shortY = kE22 - m.eyy;
    QVERIFY2(std::abs(shortX - shortY) < 3e-4, qPrintable(strain));
    QVERIFY2(shortX > 0.002 && shortX < 0.005, qPrintable(strain));
    // ... and nothing else is lost: the difference and the shear survive.
    QVERIFY2(std::abs((m.exx - m.eyy) - (kE11 - kE22)) < 3e-4, qPrintable(strain));
    QVERIFY2(std::abs(m.exy - (kE12 + kE21) / 2) < 3e-4, qPrintable(strain));
}

void TestSeparateSessions::aligned_on_the_specimen_a_rigid_shift_reads_as_none_and_is_said_so()
{
    // The same camera, the target the reference moved +3 px in x. Fitted on the
    // image being measured, that movement IS the camera as far as the alignment
    // can tell, and the field reads zero. Correct, and only honest because the
    // result says so.
    const Outcome o = run(RegionOfInterest(), QStringLiteral("shift_reference.tif"),
                          QStringLiteral("shift_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    QCOMPARE(o.result.alignment.fittedOn, SessionAlignmentRecord::WholeImage);
    QVERIFY2(std::abs(o.result.alignment.shiftX - 3.0) < 0.01,
             qPrintable(QString::number(o.result.alignment.shiftX, 'f', 4)));
    QVERIFY(alignmentLimitation(o.result.alignment).contains(QStringLiteral("rigid")));

    double worst = 0;
    int solved = 0;
    for (const CorrelationPoint &p : o.result.points) {
        if (!p.converged)
            continue;
        worst = std::max(worst, std::hypot(double(p.u), double(p.v)));
        solved++;
    }
    QVERIFY(solved > 50);
    QVERIFY2(worst < 0.02, qPrintable(QString::number(worst, 'f', 4)));
}

void TestSeparateSessions::an_alignment_that_finds_nothing_is_refused_in_its_own_words()
{
    const Outcome o = run(RegionOfInterest(), QStringLiteral("shift_reference.tif"),
                          QStringLiteral("blank_frame.tif"), true);
    QVERIFY2(o.failure.contains(QStringLiteral("could not be aligned")), qPrintable(o.failure));
    // In its own words: features, not subsets, since it never got that far.
    QVERIFY2(o.failure.contains(QStringLiteral("features were found in common")), qPrintable(o.failure));
    QCOMPARE(o.result.total(), 0);
}

void TestSeparateSessions::a_run_without_alignment_records_none()
{
    const Outcome o = run(RegionOfInterest(), QStringLiteral("shift_reference.tif"),
                          QStringLiteral("shift_target.tif"), false);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    QCOMPARE(o.result.alignment.fittedOn, SessionAlignmentRecord::NotAligned);
    QVERIFY(!o.result.alignment.isAligned());
    QVERIFY(alignmentLimitation(o.result.alignment).isEmpty());
}

void TestSeparateSessions::a_followed_point_cannot_be_measured_across_sessions()
{
    // A point followed from an earlier frame sits in that frame's camera, which
    // is not the one the alignment describes. Pair by pair only, said so.
    CorrelationSettings aligned = settings();
    aligned.separateSessions = true;
    CorrelationRunner runner(aligned, withGround(RegionOfInterest()),
                             fixture(QStringLiteral("session_reference.tif")),
                             fixture(QStringLiteral("session_target.tif")));
    PoiSeeding seeding;
    PoiSeeding::Seed seed;
    seed.x = seed.x0 = 120.f;
    seed.y = seed.y0 = 100.f;
    seeding.points = {seed};
    seeding.gridColumns = seeding.gridRows = 1;
    runner.setSeeding(seeding);

    QString failure;
    bool finished = false;
    QObject::connect(&runner, &CorrelationRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    QObject::connect(&runner, &CorrelationRunner::finished,
                     [&finished](const CorrelationResult &) { finished = true; });
    runner.run();
    QVERIFY(!finished);
    QVERIFY2(failure.contains(QStringLiteral("one pair at a time")), qPrintable(failure));
}

void TestSeparateSessions::a_sequence_across_sessions_refuses_reference_updating_before_measuring()
{
    // Re-anchoring would follow points into a later frame's camera, which the
    // pair-by-pair refusal above catches only once it has happened: after the
    // first frames were measured, at whatever frame tracking first degraded.
    // Refused before anything is measured instead, naming both switches.
    CorrelationSettings aligned = settings();
    aligned.separateSessions = true;
    ReferenceUpdatePolicy policy;
    policy.enabled = true;
    SequenceRunner runner(aligned, specimenRegion(), fixture(QStringLiteral("session_reference.tif")),
                          {fixture(QStringLiteral("session_target.tif"))}, policy);

    QString failure;
    int frames = 0;
    QObject::connect(&runner, &SequenceRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    QObject::connect(&runner, &SequenceRunner::frameFinished,
                     [&frames](int, const CorrelationResult &) { frames++; });
    runner.run();
    QCOMPARE(frames, 0);
    QVERIFY2(failure.contains(separateSessionsLabel()), qPrintable(failure));
    QVERIFY2(failure.contains(QStringLiteral("Re-anchor the reference")), qPrintable(failure));
}

void TestSeparateSessions::a_sequence_aligns_every_frame_on_the_ground_marked()
{
    // What the application runs is a sequence, so the ground has to reach every
    // frame through it, and not only a pair measured directly.
    CorrelationSettings aligned = settings();
    aligned.separateSessions = true;
    SequenceRunner runner(aligned, withGround(specimenRegion()),
                          fixture(QStringLiteral("session_reference.tif")),
                          {fixture(QStringLiteral("session_target.tif"))}, ReferenceUpdatePolicy());

    QString failure;
    QVector<CorrelationResult> frames;
    QObject::connect(&runner, &SequenceRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    QObject::connect(&runner, &SequenceRunner::frameFinished,
                     [&frames](int, const CorrelationResult &r) { frames << r; });
    runner.run();
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    QCOMPARE(frames.size(), 1);
    QCOMPARE(frames.first().alignment.fittedOn, SessionAlignmentRecord::Ground);
    const Means m = measure(frames.first());
    QVERIFY2(std::abs(m.exx - kE11) < 3e-4, qPrintable(QString::number(m.exx, 'f', 5)));
}

void TestSeparateSessions::ground_marked_in_one_session_changes_nothing_measured()
{
    // Ground is not part of the region measured: with the switch off it does
    // nothing at all, and a region of nothing but ground measures the whole
    // image exactly as no region does. On the shift pair, lopsided ground in a
    // corner where a point would land if it were read as an addition.
    RegionOfInterest onlyGround;
    RegionShape corner = box(RegionShape::Rectangle, 3, 5, 61, 40);
    corner.role = RegionShape::Ground;
    onlyGround.shapes = {corner};

    const Outcome plain = run(RegionOfInterest(), QStringLiteral("shift_reference.tif"),
                              QStringLiteral("shift_target.tif"), false);
    const Outcome grounded = run(onlyGround, QStringLiteral("shift_reference.tif"),
                                 QStringLiteral("shift_target.tif"), false);
    QVERIFY2(grounded.failure.isEmpty(), qPrintable(grounded.failure));
    QCOMPARE(grounded.result.total(), plain.result.total());
    QCOMPARE(grounded.result.alignment.fittedOn, SessionAlignmentRecord::NotAligned);
    for (int i = 0; i < plain.result.points.size(); i++) {
        QCOMPARE(grounded.result.points.at(i).x, plain.result.points.at(i).x);
        QCOMPARE(grounded.result.points.at(i).u, plain.result.points.at(i).u);
    }

    // And beside a specimen region it measures the specimen only.
    const Outcome specimen = run(specimenRegion(), QStringLiteral("session_reference.tif"),
                                 QStringLiteral("session_reference.tif"), false);
    const Outcome beside = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                               QStringLiteral("session_reference.tif"), false);
    QCOMPARE(beside.result.total(), specimen.result.total());
}

void TestSeparateSessions::the_report_names_the_ground_it_was_aligned_on()
{
    // The report is the run's account of itself: which ground the camera move
    // was fitted on, as drawn, and the frame the answers are given in. Four
    // bands, two of them 240 x 30 px, so a summary of one shape cannot pass.
    const Outcome o = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const QString report = alignmentReport(o.result.alignment).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("aligned on the ground marked as stationary"))
                 && report.contains(QStringLiteral("4 shapes, rectangle 240 x 30 px")),
             qPrintable(report));
    QVERIFY2(report.contains(QStringLiteral("reference image's pixels")), qPrintable(report));
    // The files say all of it, in one statement.
    const QString statement = alignmentStatement(o.result.alignment);
    for (const QString &line : alignmentReport(o.result.alignment))
        QVERIFY2(statement.contains(line), qPrintable(statement));
}

void TestSeparateSessions::a_run_in_one_session_states_that_nothing_was_aligned()
{
    // The files state the alignment whether or not there was one: a file that
    // says nothing about it reads the same from a run that aligned and from a
    // SurView that predates the switch.
    const Outcome o = run(RegionOfInterest(), QStringLiteral("shift_reference.tif"),
                          QStringLiteral("shift_target.tif"), false);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    QVERIFY(alignmentReport(o.result.alignment).isEmpty());
    const QString statement = alignmentStatement(o.result.alignment);
    QVERIFY2(statement.contains(QStringLiteral("one camera")), qPrintable(statement));
}

void TestSeparateSessions::aligned_on_the_specimen_with_a_known_length_the_dilatation_is_measured()
{
    // No ground: the fit is on the specimen, as in the dilatation case above,
    // but the camera's scale is taken from a length that did not change. Only
    // the specimen's rigid motion is then taken for the camera, and every
    // strain term comes back, the uniform dilatation the other case loses
    // among them.
    const Outcome o = run(withKnownLength(specimenRegion()), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.fittedOn, SessionAlignmentRecord::MeasuredRegion);
    QVERIFY(a.knownLengthUsed);
    QVERIFY2(std::abs(a.scale - 1.07) < 1e-4, qPrintable(QString::number(a.scale, 'f', 6)));
    QVERIFY2(std::abs(a.knownLengthReference - 246.13) < 0.01,
             qPrintable(QString::number(a.knownLengthReference, 'f', 3)));
    QVERIFY2(std::abs(a.knownLengthTarget / a.knownLengthReference - 1.07) < 1e-4,
             qPrintable(QString::number(a.knownLengthTarget, 'f', 3)));

    const Means m = measure(o.result);
    const QString strain = QStringLiteral("exx %1 eyy %2 exy %3")
                               .arg(m.exx, 0, 'f', 5).arg(m.eyy, 0, 'f', 5).arg(m.exy, 0, 'f', 5);
    QVERIFY(m.strained > 10);
    QVERIFY2(std::abs(m.exx - kE11) < 3e-4, qPrintable(strain));
    QVERIFY2(std::abs(m.eyy - kE22) < 3e-4, qPrintable(strain));
    QVERIFY2(std::abs(m.exy - (kE12 + kE21) / 2) < 3e-4, qPrintable(strain));

    // What is said: the rigid motion is still the camera's, the strain is not.
    const QString limitation = alignmentLimitation(a);
    QVERIFY2(limitation.contains(QStringLiteral("rigid motion"))
                 && limitation.contains(QStringLiteral("known length"))
                 && !limitation.contains(QStringLiteral("are not measured: both")),
             qPrintable(limitation));
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("(22, 24) to (214, 178)"))
                 && report.contains(QStringLiteral("246.1 px in the reference")),
             qPrintable(report));
}

void TestSeparateSessions::a_known_length_is_not_used_where_ground_is_marked()
{
    // Ground measures the scale itself, from far more of the picture than two
    // points. The length is left out, and the report says it was.
    const Outcome o = run(withKnownLength(withGround(specimenRegion())),
                          QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.fittedOn, SessionAlignmentRecord::Ground);
    QVERIFY(a.knownLengthMarked);
    QVERIFY(!a.knownLengthUsed);
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("known length")) && report.contains(QStringLiteral("not used")),
             qPrintable(report));
}

void TestSeparateSessions::a_known_length_whose_end_cannot_be_found_refuses_the_run()
{
    // An end too near the edge for its subset: refused, in words that name the
    // tool that moves it, never measured as though it had not been marked.
    const Outcome o = run(withKnownLength(specimenRegion(), QPoint(3, 3)),
                          QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.contains(QStringLiteral("known length"))
                 && o.failure.contains(markKnownLengthLabel()),
             qPrintable(o.failure));
    QCOMPARE(o.result.total(), 0);
    // ⚑ And the end refused is the one at fault, by position (2026-10-18, from a
    // mutation sweep: nothing checked WHICH end was named). The first end at
    // the edge:
    QVERIFY2(o.failure.contains(QStringLiteral("its end at (3, 3) could not be correlated there")),
             qPrintable(o.failure));
    // and the SECOND end at the edge, the first one fine. Found by writing this:
    // the engine stopped at the second end before correlating either, both
    // read zero, and the refusal blamed the first end, which was fine.
    const Outcome second = run(withKnownLength(specimenRegion(), QPoint(22, 24), QPoint(236, 196)),
                               QStringLiteral("session_reference.tif"),
                               QStringLiteral("session_target.tif"), true);
    QVERIFY2(second.failure.contains(QStringLiteral("its end at (236, 196)")),
             qPrintable(second.failure));
}

void TestSeparateSessions::a_sequence_carries_the_known_length_to_every_frame()
{
    CorrelationSettings s = settings();
    s.separateSessions = true;
    SequenceRunner runner(s, withKnownLength(specimenRegion()),
                          fixture(QStringLiteral("session_reference.tif")),
                          {fixture(QStringLiteral("session_target.tif")),
                           fixture(QStringLiteral("session_target.tif"))},
                          ReferenceUpdatePolicy());
    QVector<CorrelationResult> frames;
    QString failure;
    QObject::connect(&runner, &SequenceRunner::frameFinished,
                     [&frames](int, const CorrelationResult &r) { frames.append(r); });
    QObject::connect(&runner, &SequenceRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    runner.run();
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    QCOMPARE(frames.size(), 2);
    for (const CorrelationResult &frame : frames)
        QVERIFY(frame.alignment.knownLengthUsed);
}

void TestSeparateSessions::a_sequence_across_sessions_measures_every_frame_not_only_the_first()
{
    // ⚑ Found 2026-10-16 by the known-length sequence case: from the second
    // frame on, a sequence handed the run the points as followed from the
    // frame before, and a run across sessions refuses a followed point, so
    // every sequence of more than one target stopped at frame 2 telling the
    // reader to turn off reference updating that was already off. Every case
    // before this one ran a single target.
    CorrelationSettings s = settings();
    s.separateSessions = true;
    SequenceRunner runner(s, withGround(specimenRegion()),
                          fixture(QStringLiteral("session_reference.tif")),
                          {fixture(QStringLiteral("session_target.tif")),
                           fixture(QStringLiteral("session_target.tif")),
                           fixture(QStringLiteral("session_target.tif"))},
                          ReferenceUpdatePolicy());
    QVector<CorrelationResult> frames;
    QString failure;
    QObject::connect(&runner, &SequenceRunner::frameFinished,
                     [&frames](int, const CorrelationResult &r) { frames.append(r); });
    QObject::connect(&runner, &SequenceRunner::failed,
                     [&failure](const QString &reason) { failure = reason; });
    runner.run();
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    QCOMPARE(frames.size(), 3);
    for (const CorrelationResult &frame : frames) {
        QCOMPARE(frame.alignment.fittedOn, SessionAlignmentRecord::Ground);
        const Means m = measure(frame);
        QVERIFY2(m.displacementError < 0.01, qPrintable(QString::number(m.displacementError, 'f', 5)));
    }
}

void TestSeparateSessions::ground_that_moved_is_reported_by_where_it_is_and_how_far()
{
    // Ground marked over the specimen as well as the rig: a box on the disc,
    // which moved 1.3 px and stretched between the sessions. The fit still
    // rests on the rig, since the refinement leaves out what the camera move
    // does not describe, but the reader marked moving ground as stationary
    // and is told so, with WHERE: the run names the subsets left out, how far
    // from the fit each was found, and the farthest by its position.
    RegionOfInterest roi = withGround(specimenRegion());
    const QRect onDisc(QPoint(84, 66), QPoint(136, 134));
    RegionShape moved = box(RegionShape::Rectangle, onDisc.left(), onDisc.top(),
                            onDisc.right(), onDisc.bottom());
    moved.role = RegionShape::Ground;
    roi.shapes.append(moved);

    const Outcome o = run(roi, QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.fittedOn, SessionAlignmentRecord::Ground);
    const Means m = measure(o.result);
    QVERIFY2(std::abs(m.exx - kE11) < 3e-4 && std::abs(m.eyy - kE22) < 3e-4,
             qPrintable(QStringLiteral("%1 %2").arg(m.exx).arg(m.eyy)));

    int far = 0;
    MovedGround farthest;
    for (const MovedGround &g : a.groundMoved) {
        if (g.offset > farthest.offset)
            farthest = g;
        if (g.offset <= 0.1)
            continue;
        far++;
        QVERIFY2(onDisc.contains(g.at),
                 qPrintable(QStringLiteral("(%1, %2) reported %3 px off, on the rig")
                                .arg(g.at.x()).arg(g.at.y()).arg(g.offset)));
    }
    QVERIFY2(far >= 4, qPrintable(QString::number(far)));
    // Only what the fit left out: none of the subsets it kept.
    QVERIFY(a.groundMoved.size() + a.groundPointsUsed <= a.groundPoints);
    // The specimen moved 1.3 px and the target camera magnifies by 1.07.
    QVERIFY2(farthest.offset > 1.0 && onDisc.contains(farthest.at),
             qPrintable(QString::number(farthest.offset)));

    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("%1 ground subsets were left out of the fit")
                                 .arg(a.groundMoved.size())),
             qPrintable(report));
    QVERIFY2(report.contains(QStringLiteral("the farthest, %1 px from it, at (%2, %3)")
                                 .arg(farthest.offset, 0, 'f', 2)
                                 .arg(farthest.at.x()).arg(farthest.at.y())),
             qPrintable(report));
    QVERIFY2(report.contains(markGroundLabel()), qPrintable(report));

    // Marked where they are, the ones that moved at full size.
    const QVector<GroundMark> marks = groundMarks(a);
    QCOMPARE(marks.size(), a.groundMoved.size());
    for (qsizetype i = 0; i < marks.size(); i++) {
        QCOMPARE(marks.at(i).at, a.groundMoved.at(i).at);
        QVERIFY(marks.at(i).size <= 1.0);
        if (a.groundMoved.at(i).offset > 1.0)
            QCOMPARE(marks.at(i).size, 1.0);
    }
    QVERIFY2(groundMarksNote(a).contains(QStringLiteral("the farthest %1 px").arg(farthest.offset, 0, 'f', 2)),
             qPrintable(groundMarksNote(a)));

    // And it overlaps the region measured, counted before anything correlated.
    QVERIFY2(a.groundInsideRegion > 0 && a.groundInsideRegion < a.groundPixels,
             qPrintable(QStringLiteral("%1 of %2").arg(a.groundInsideRegion).arg(a.groundPixels)));
    QVERIFY2(report.contains(QStringLiteral("%1 px of the ground marked lies inside the region measured")
                                 .arg(a.groundInsideRegion)),
             qPrintable(report));
}

void TestSeparateSessions::ground_clear_of_the_specimen_reports_nothing_moved_and_no_overlap()
{
    // The rig alone: whatever the refinement leaves out sits within a
    // hundredth of a pixel or so of the fit, nothing overlaps, and the report
    // has nothing to warn about.
    const Outcome o = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    for (const MovedGround &g : a.groundMoved)
        QVERIFY2(g.offset < 0.1, qPrintable(QString::number(g.offset)));
    QVERIFY(a.groundMoved.size() + a.groundPointsUsed <= a.groundPoints);
    QCOMPARE(a.groundInsideRegion, qint64(0));
    QVERIFY(a.groundPixels > 0);
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(!report.contains(QStringLiteral("inside the region measured")), qPrintable(report));
}

void TestSeparateSessions::the_noise_of_still_ground_is_not_marked_as_boldly_as_movement()
{
    // Three patches a few hundredths of a pixel off, on ground that did not
    // move: marked small, though one of them is the farthest there is.
    SessionAlignmentRecord a;
    a.fittedOn = SessionAlignmentRecord::Ground;
    a.groundMoved = {{QPoint(10, 20), 0.03}, {QPoint(15, 20), 0.06}, {QPoint(20, 20), 0.01}};
    const QVector<GroundMark> marks = groundMarks(a);
    QCOMPARE(marks.size(), 3);
    for (const GroundMark &mark : marks)
        QVERIFY2(mark.size < 0.1, qPrintable(QString::number(mark.size)));
    QVERIFY(marks.at(1).size > marks.at(0).size);
    QVERIFY(groundMarksNote(a).contains(QStringLiteral("3 patches of ground")));
    QVERIFY(groundMarksNote(SessionAlignmentRecord()).isEmpty());
}

void TestSeparateSessions::a_known_length_end_on_the_specimen_is_said()
{
    // A known length is taken as unchanged, so an end on the specimen hands
    // the specimen's stretch along it to the camera's zoom. One end on the rig,
    // one inside the region measured.
    const Outcome o = run(withKnownLength(specimenRegion(), QPoint(22, 24), QPoint(130, 104)),
                          QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    QVERIFY(o.result.alignment.knownLengthUsed);
    QCOMPARE(o.result.alignment.knownLengthEndsInside, 1);
    const QString report = alignmentReport(o.result.alignment).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("An end of the known length lies inside the region measured")),
             qPrintable(report));

    const Outcome clear = run(withKnownLength(specimenRegion()), QStringLiteral("session_reference.tif"),
                              QStringLiteral("session_target.tif"), true);
    QCOMPARE(clear.result.alignment.knownLengthEndsInside, 0);
    QVERIFY(!alignmentReport(clear.result.alignment).join(QLatin1Char('\n'))
                 .contains(QStringLiteral("of the known length lies inside")));
}

void TestSeparateSessions::ground_too_narrow_for_a_subset_is_refused_saying_why()
{
    // Ground 30 x 40 px, under 33 px subsets: no subset lies wholly on it, so
    // the alignment has nothing to correlate. Found by screenshot, where the
    // refusal read "only 0 of 0 subsets correlated and agreed", which is true
    // and says nothing about why. Negative check: the size branch removed, red
    // here on the wording.
    RegionOfInterest roi = specimenRegion();
    RegionShape narrow = box(RegionShape::Rectangle, 10, 10, 39, 49);
    narrow.role = RegionShape::Ground;
    roi.shapes.append(narrow);
    const Outcome o = run(roi, QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY2(o.failure.contains(QStringLiteral("only subsets lying wholly on the ground"))
                 && o.failure.contains(QStringLiteral("each 33 px across"))
                 && o.failure.contains(QStringLiteral("the ground marked holds 0")),
             qPrintable(o.failure));
    QCOMPARE(groundSubsetCount(roi, settings().subsetRadius,
                               alignmentStep(settings().gridStep, narrow.bounds()), QSize(240, 200)),
             0);
}

// session_tilted_target.tif (tools/make-session-fixture.py) is the same
// deformed scene seen by a camera that also TILTED: the similarity of the
// other target plus perspective terms (2.0e-4, -1.5e-4), so its scale runs
// about 5 % across the picture.

void TestSeparateSessions::a_tilted_camera_is_measured_through_the_perspective_fit_on_ground()
{
    // Fitted as a homography on the rig, with second-order subsets, the
    // specimen reads its own deformation, as on the untilted pair.
    const Outcome o = runWith(tilted(true, 2), withGround(specimenRegion()),
                              QStringLiteral("session_reference.tif"),
                              QStringLiteral("session_tilted_target.tif"));
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    QVERIFY(a.perspective);
    const Means m = measure(o.result);
    qInfo("tilted, perspective, second order: %d solved, error %.5f px, exx %.5f eyy %.5f exy %.5f",
          m.solved, m.displacementError, m.exx, m.eyy, m.exy);
    QVERIFY2(m.displacementError < 0.01, qPrintable(QString::number(m.displacementError)));
    QVERIFY2(std::abs(m.exx - kE11) < 3e-4 && std::abs(m.eyy - kE22) < 3e-4
                 && std::abs(m.exy - 0.5 * (kE12 + kE21)) < 3e-4,
             qPrintable(QStringLiteral("%1 %2 %3").arg(m.exx).arg(m.eyy).arg(m.exy)));
    // The scale is no longer one number: across the region measured it runs
    // over a range, and the report gives the range and the homography itself.
    QVERIFY2(a.scaleLeast > 1.0 && a.scaleMost > a.scaleLeast + 0.005,
             qPrintable(QStringLiteral("%1 to %2").arg(a.scaleLeast).arg(a.scaleMost)));

    // ⚑ And the numbers themselves, against the fixture's own camera (2026-10-18,
    // from a mutation sweep: the homography in the record and the scale range
    // were held only to being plausible). The true matrix from the generator's
    // constants: 1.07 R(3.5 deg), perspective row (2e-4, -1.5e-4, 1), shifted to
    // put (120, 100) at (140, 120).
    const double c = std::cos(3.5 * M_PI / 180.0), sn = std::sin(3.5 * M_PI / 180.0);
    double t[9] = {1.07 * c, -1.07 * sn, 0, 1.07 * sn, 1.07 * c, 0, 2.0e-4, -1.5e-4, 1};
    const double w0 = t[6] * kCX + t[7] * kCY + 1;
    t[2] = 140 * w0 - (t[0] * kCX + t[1] * kCY);
    t[5] = 120 * w0 - (t[3] * kCX + t[4] * kCY);
    for (int k = 0; k < 8; k++) {
        const double tolerance = k == 2 || k == 5 ? 0.05 : k >= 6 ? 3e-6 : 5e-4;
        QVERIFY2(std::abs(a.homography[k] - t[k]) < tolerance,
                 qPrintable(QStringLiteral("h[%1] %2 against %3").arg(k).arg(a.homography[k]).arg(t[k])));
    }
    // The local scale, sqrt(det J), least and most over the measured ellipse,
    // walked densely here from the true matrix.
    double least = 1e9, most = 0;
    for (int y = 60; y <= 140; y++) {
        for (int x = 80; x <= 160; x++) {
            if (!regionContains(specimenRegion(), x, y))
                continue;
            const double w = t[6] * x + t[7] * y + 1;
            const double px = (t[0] * x + t[1] * y + t[2]) / w, py = (t[3] * x + t[4] * y + t[5]) / w;
            const double j0 = (t[0] - px * t[6]) / w, j1 = (t[1] - px * t[7]) / w;
            const double j2 = (t[3] - py * t[6]) / w, j3 = (t[4] - py * t[7]) / w;
            const double local = std::sqrt(j0 * j3 - j1 * j2);
            least = std::min(least, local);
            most = std::max(most, local);
        }
    }
    qInfo("scale %.5f to %.5f, truth %.5f to %.5f", a.scaleLeast, a.scaleMost, least, most);
    QVERIFY2(std::abs(a.scaleLeast - least) < 0.0007 && std::abs(a.scaleMost - most) < 0.0007,
             qPrintable(QStringLiteral("%1 to %2, truth %3 to %4")
                            .arg(a.scaleLeast).arg(a.scaleMost).arg(least).arg(most)));
    // The turn at the region's centre, the true homography's there being
    // 2.307 degrees (worked from the fixture's matrix; the camera's own 3.5
    // degrees is not one number once it also tilted). Negative check: the
    // similarity's angle reported instead, 2.36, red here.
    QVERIFY2(std::abs(a.angleDegrees - 2.307) < 0.02, qPrintable(QString::number(a.angleDegrees)));
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("as a camera tilted between the sessions"))
                 && report.contains(QStringLiteral("Homography from reference to target pixels")),
             qPrintable(report));
}

void TestSeparateSessions::a_tilted_camera_fitted_as_a_similarity_is_said_in_pixels()
{
    // Not asked for perspective, the run still fits a homography through the
    // same ground as a check, and the report says how far it departs from the
    // similarity over the region measured: pixels on the tilted pair, nothing
    // to speak of on the untilted one. The reader sees the tilt from one run,
    // and the report names the setting that fits it.
    const Outcome flat = runWith(tilted(false, 1), withGround(specimenRegion()),
                                 QStringLiteral("session_reference.tif"),
                                 QStringLiteral("session_tilted_target.tif"));
    QVERIFY2(flat.failure.isEmpty(), qPrintable(flat.failure));
    const SessionAlignmentRecord &a = flat.result.alignment;
    QVERIFY(!a.perspective);
    qInfo("tilted, similarity: departure %.3f px", a.perspectiveDeparture);
    QVERIFY2(a.perspectiveDeparture > 0.3, qPrintable(QString::number(a.perspectiveDeparture)));
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("A perspective fit through the same ground departs from "
                                            "this one by up to %1 px")
                                 .arg(a.perspectiveDeparture, 0, 'f', 3))
                 && report.contains(perspectiveLabel()),
             qPrintable(report));

    const Outcome level = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                              QStringLiteral("session_target.tif"), true);
    QVERIFY2(level.failure.isEmpty(), qPrintable(level.failure));
    qInfo("untilted, similarity: departure %.4f px", level.result.alignment.perspectiveDeparture);
    QVERIFY2(level.result.alignment.perspectiveDeparture >= 0
                 && level.result.alignment.perspectiveDeparture < 0.01,
             qPrintable(QString::number(level.result.alignment.perspectiveDeparture)));
}

void TestSeparateSessions::a_tilt_is_found_and_corrected_without_being_asked_for()
{
    CorrelationSettings s = tilted(false, 2);
    s.tiltAutomatic = true;
    const auto on = [&](const char *target) {
        return runWith(s, withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                       QString::fromLatin1(target));
    };
    const Outcome found = on("session_tilted_target.tif");
    QVERIFY2(found.failure.isEmpty(), qPrintable(found.failure));
    const SessionAlignmentRecord &a = found.result.alignment;
    QVERIFY(a.perspective && a.tiltFound);
    QVERIFY(groundShowsTilt(a.plainRms, a.tiltedRms));
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("SurView found the tilt from the ground")),
             qPrintable(report));

    // Again, and nothing in the report has moved.
    QCOMPARE(alignmentReport(on("session_tilted_target.tif").result.alignment),
             alignmentReport(a));

    // Exactly the run that asks for it.
    const Outcome asked = runWith(tilted(true, 2), withGround(specimenRegion()),
                                  QStringLiteral("session_reference.tif"),
                                  QStringLiteral("session_tilted_target.tif"));
    QVERIFY(!asked.result.alignment.tiltFound);
    for (int k = 0; k < 9; k++)
        QVERIFY(std::abs(a.homography[k] - asked.result.alignment.homography[k])
                < 1e-3 * std::max(1.0, std::abs(a.homography[k])));

    const Outcome level = on("session_target.tif");
    QVERIFY2(level.failure.isEmpty(), qPrintable(level.failure));
    QVERIFY(!level.result.alignment.perspective && !level.result.alignment.tiltFound);
    QVERIFY(alignmentReport(level.result.alignment).join(QLatin1Char(' ')).contains(
        QStringLiteral("they show no tilt")));

    // With no ground there is nothing to find it from, and nothing to refuse.
    const Outcome bare = runWith(s, specimenRegion(), QStringLiteral("session_reference.tif"),
                                 QStringLiteral("session_target.tif"));
    QVERIFY2(bare.failure.isEmpty(), qPrintable(bare.failure));
    QVERIFY(!bare.result.alignment.perspective);
}

void TestSeparateSessions::a_level_camera_is_not_called_tilted_from_a_narrow_strip_of_ground()
{
    // The figures of a camera that never tilted, on a strip 90 px wide at the
    // side of a 720 px picture: 0.18 px of departure, and no better a fit.
    SessionAlignmentRecord record;
    record.fittedOn = SessionAlignmentRecord::Ground;
    record.targetWidth = 720;
    record.targetHeight = 560;
    record.perspectiveDeparture = 0.1823;
    record.plainRms = 0.0068;
    record.tiltedRms = 0.0066;
    const QString report = alignmentReport(record).join(QLatin1Char(' '));
    QVERIFY2(report.contains(QStringLiteral("they show no tilt"))
                 && !report.contains(QStringLiteral("The camera tilted")), qPrintable(report));

    QVERIFY(!groundShowsTilt(0.0108, 0.0059));   // 0.05 degrees: not yet worth it
    QVERIFY(groundShowsTilt(0.0186, 0.0078));    // 0.2 degrees on the strip
}

void TestSeparateSessions::first_order_subsets_under_a_tilt_are_cautioned()
{
    // Under a tilt the camera's own warp curves across each subset, which a
    // first-order subset cannot follow: measured through a correct fit, it is
    // off by an amount the second order is not. Said, with the setting.
    const Outcome first = runWith(tilted(true, 1), withGround(specimenRegion()),
                                  QStringLiteral("session_reference.tif"),
                                  QStringLiteral("session_tilted_target.tif"));
    const Outcome second = runWith(tilted(true, 2), withGround(specimenRegion()),
                                   QStringLiteral("session_reference.tif"),
                                   QStringLiteral("session_tilted_target.tif"));
    QVERIFY2(first.failure.isEmpty() && second.failure.isEmpty(),
             qPrintable(first.failure + second.failure));
    const Means m1 = measure(first.result), m2 = measure(second.result);
    qInfo("tilted, first order: error %.5f px; second order: %.5f px",
          m1.displacementError, m2.displacementError);
    // The report quotes these two figures, 0.024 and 0.005 px: held here so
    // the sentence cannot drift from what the pair measures.
    QVERIFY2(std::abs(m1.displacementError - 0.024) < 0.003
                 && std::abs(m2.displacementError - 0.005) < 0.002,
             qPrintable(QStringLiteral("%1 against %2").arg(m1.displacementError).arg(m2.displacementError)));
    const QString caution = QStringLiteral("cannot follow the camera's tilt across a subset");
    QVERIFY2(alignmentReport(first.result.alignment).join(QLatin1Char(' ')).contains(caution),
             qPrintable(alignmentReport(first.result.alignment).join(QLatin1Char('\n'))));
    QVERIFY(!alignmentReport(second.result.alignment).join(QLatin1Char(' ')).contains(caution));
}

void TestSeparateSessions::perspective_without_ground_is_refused_saying_why()
{
    // Fitted on the specimen, a homography would take up every uniform
    // strain, so it is fitted on ground only, and a run asking for it with
    // none marked is refused rather than quietly fitting a similarity.
    const Outcome o = runWith(tilted(true, 2), specimenRegion(),
                              QStringLiteral("session_reference.tif"),
                              QStringLiteral("session_tilted_target.tif"));
    QVERIFY2(o.failure.contains(perspectiveLabel()) && o.failure.contains(markGroundLabel()),
             qPrintable(o.failure));
}

// The bench of the marker fixtures is plain: nothing on it but four markers and
// the camera's noise.
void TestSeparateSessions::on_a_bare_bench_the_target_is_aligned_on_its_code_markers()
{
    // Marked by the command, so the ground is the markers and nothing else: too
    // small, turned as two of them are, for the run's own 33 px subset.
    RegionOfInterest roi = specimenRegion();
    for (const CodeMarker &m : readCodeMarkers(fixture("marker_reference.tif")).found)
        roi.shapes.append(groundOfMarker(m, QSize(240, 200)));
    const Outcome o = run(roi, QStringLiteral("marker_reference.tif"),
                          QStringLiteral("marker_target.tif"), true);
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    QCOMPARE(a.markers, QStringLiteral("3, 7, 11 and 19"));
    QVERIFY(!a.perspective);
    const Means m = measure(o.result);
    qInfo("on markers: scale %.5f, angle %.4f, error %.4f px, exx %.5f eyy %.5f, %d of %d subsets",
          a.scale, a.angleDegrees, m.displacementError, m.exx, m.eyy, a.groundPointsUsed, a.groundPoints);
    QVERIFY(std::abs(a.scale - 1.07) < 3e-4 && std::abs(a.angleDegrees - 3.5) < 0.02);
    QCOMPARE(m.solved, o.result.total());
    QVERIFY2(m.displacementError < 0.03, qPrintable(QString::number(m.displacementError)));
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    QVERIFY2(report.contains(QStringLiteral("Aligned on code markers 3, 7, 11 and 19"))
                 && report.contains(QStringLiteral("16 marker corners")),
             qPrintable(report));
}

// ⚑ Without the markers this run reports success and is 4.1 px wrong: features
// match on two of the four, and nothing in the fit says the other two disagree.
void TestSeparateSessions::a_tilt_is_found_from_four_code_markers()
{
    CorrelationSettings s = tilted(false, 2);
    s.tiltAutomatic = true;
    const Outcome o = runWith(s, withGround(specimenRegion()), QStringLiteral("marker_reference.tif"),
                              QStringLiteral("marker_tilted_target.tif"));
    QVERIFY2(o.failure.isEmpty(), qPrintable(o.failure));
    const SessionAlignmentRecord &a = o.result.alignment;
    const Means m = measure(o.result);
    qInfo("tilted, on markers: %s, error %.4f px, %d of %d subsets", qPrintable(a.markers),
          m.displacementError, a.groundPointsUsed, a.groundPoints);
    QVERIFY(a.perspective && a.tiltFound && !a.markers.isEmpty());
    QVERIFY2(m.displacementError < 0.05, qPrintable(QString::number(m.displacementError)));
}

namespace {

// The speckled rig with the bench's four markers fixed before it: the sheet the
// speckle is on slid by `sheet` px, and marker 3 alone by `marker`.
cv::Mat rigWithMarkers(int sheet, int marker)
{
    const cv::Mat bench = cv::imread(fixture("marker_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    const cv::Mat rig = cv::imread(fixture("session_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    cv::Mat out;
    const cv::Mat move = cv::Mat(cv::Matx<double, 2, 3>(1, 0, sheet, 0, 1, 0));
    cv::warpAffine(rig, out, move, rig.size(), cv::INTER_NEAREST, cv::BORDER_REFLECT);
    const cv::Rect specimen(55, 35, 130, 130);
    rig(specimen).copyTo(out(specimen));
    for (const cv::Point &at : {cv::Point(28, 27), cv::Point(212, 30), cv::Point(27, 172), cv::Point(211, 170)}) {
        const cv::Rect paper(at.x - 19, at.y - 19, 38, 38);
        bench(paper).copyTo(out(paper + cv::Point(at.x == 28 ? marker : 0, 0)));
    }
    return out;
}

// What a run reads between the two, both on disk.
CorrelationResult between(const cv::Mat &before, const cv::Mat &after)
{
    QTemporaryDir dir;
    const QString a = dir.filePath(QStringLiteral("before.png")), b = dir.filePath(QStringLiteral("after.png"));
    cv::imwrite(a.toStdString(), before);
    cv::imwrite(b.toStdString(), after);
    CorrelationSettings s = settings();
    s.separateSessions = true;
    CorrelationRunner runner(s, withGround(specimenRegion()), a, b);
    CorrelationResult result;
    QObject::connect(&runner, &CorrelationRunner::finished, [&](const CorrelationResult &r) { result = r; });
    runner.run();
    return result;
}

} // namespace

// A sheet of paper behind the specimen, marked as ground, that slid 9 px between
// the sessions, and four markers fixed to the bench. The sheet matches itself
// perfectly, which is why it takes the markers to say it moved.
void TestSeparateSessions::a_backdrop_that_moved_is_told_by_the_markers_that_did_not()
{
    const CorrelationResult result = between(rigWithMarkers(0, 0), rigWithMarkers(9, 0));
    QVERIFY(result.total() > 0);
    const SessionAlignmentRecord &a = result.alignment;
    const QString report = alignmentReport(a).join(QLatin1Char('\n'));
    // at the sheet's edge the picture runs out, and a corner there reads farther
    QVERIFY2(a.markersDisagreed > 8.7 && a.markersDisagreed < 11, qPrintable(report));
    QVERIFY2(report.contains(QStringLiteral("so it was not used")), qPrintable(report));
    // and the specimen, which did not move, is found not to have
    double worst = 0;
    for (const CorrelationPoint &p : result.points)
        if (p.converged)
            worst = std::max(worst, double(std::hypot(p.u, p.v)));
    QVERIFY2(worst < 0.05, qPrintable(QString::number(worst)));
}

// 12 bits in a 16-bit file, as scientific cameras write it. Read down to 8 by its
// type, as the engine did until 2026-12-24, it kept 14 levels, no feature was
// found and the run was refused.
void TestSeparateSessions::sessions_photographed_in_twelve_bits_are_measured_as_well_as_in_eight()
{
    const auto deep = [](const char *name) {
        cv::Mat image = cv::imread(fixture(QString::fromLatin1(name)).toStdString(), cv::IMREAD_GRAYSCALE);
        image.convertTo(image, CV_16U, 16.0);
        return image;
    };
    const CorrelationResult result =
        between(deep("session_reference.tif"), deep("session_target.tif"));
    QVERIFY(result.total() > 0);
    const Means m = measure(result);
    QCOMPARE(m.solved, result.total());
    QVERIFY2(m.displacementError < 0.01, qPrintable(QString::number(m.displacementError)));
}

void TestSeparateSessions::one_marker_that_was_knocked_does_not_overturn_the_ground()
{
    const CorrelationResult result = between(rigWithMarkers(0, 0), rigWithMarkers(0, 9));
    QVERIFY(result.total() > 0);
    QVERIFY2(result.alignment.markers.isEmpty() && result.alignment.markersDisagreed == 0.0,
             qPrintable(alignmentReport(result.alignment).join(QLatin1Char('\n'))));
}

void TestSeparateSessions::speckled_ground_is_not_given_up_for_markers()
{
    const Outcome o = run(withGround(specimenRegion()), QStringLiteral("session_reference.tif"),
                          QStringLiteral("session_target.tif"), true);
    QVERIFY(o.failure.isEmpty() && o.result.alignment.markers.isEmpty());
    QVERIFY(alignmentReport(o.result.alignment).join(QLatin1Char('\n')).contains(QStringLiteral("feature matches")));
}

QTEST_MAIN(TestSeparateSessions)
#include "test_separate_sessions.moc"
