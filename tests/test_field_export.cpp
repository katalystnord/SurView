// The measurement leaving the application.
//
// WHY THESE CASES. An export is the one operation whose output nobody in this
// codebase ever looks at again, so every defect in it is found by a stranger,
// in another program, weeks later, with no way to tell a bug from a result.
// Two failures matter more than the rest and both are asserted below by reading
// the file back rather than by trusting the writer:
//
//   - a value that was never measured arriving as 0. In ParaView a field of
//     zeros is a perfectly good blue region, indistinguishable from a real
//     measurement of no movement. Not-a-number is the only value that cannot
//     be mistaken for one.
//   - the file arriving with no account of how it was made. A displacement
//     field with no reference image, no solver and no settings is a picture,
//     not a measurement, and tenet 10 puts provenance with the record.
//
// The frame is asserted too. SurView works in image pixel coordinates with y
// DOWNWARD, which is not what a mesh viewer assumes, so the file has to say so
// in its own field data rather than leave the reader to discover it.
//
// NEGATIVE CHECK (2026-08-19): three, all watched red.
//   - provenance suppressed: the two cases that read it back both failed.
//   - the solver's leftover u and v exported in place of not-a-number: the two
//     "exports as nothing not as zero" cases failed.
//   - the last case, a_path_that_cannot_be_written..., failed against the FIRST
//     implementation and found a real trap. vtkXMLUnstructuredGridWriter::
//     Write() returns 1 -- success -- for a path in a directory that does not
//     exist, while GetErrorCode() reports CannotOpenFileError and no file
//     appears. Confirmed against VTK 9.5 directly, in a standalone program, not
//     inferred from this test. A writer trusted on its return value tells a
//     user their measurement is saved when it is not.
//
// NEGATIVE CHECK (2026-10-16), the session alignment: the statement left out of
// the file, the ground left out of it, and an ordinary run's statement left
// empty, each red. NOT caught here: the statement cut to the report's first
// line, since everything this case asks for is in that line; test_field_csv and
// test_separate_sessions catch it.
//
// NEGATIVE CHECK (2026-12-23), the values a program reads, each red: the fit
// radius taken from the panel's settings instead of the run's; the strain fit
// stated for a run that fitted none; the reach written where there was no fit.
// The frame number is held by the walkthrough's sequence export, red when
// counted from zero.
//
// NEGATIVE CHECK (2026-12-28), red: the scatter of a visit read by the run's list and not the file's.

#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/FieldMesh.h"
#include "core/ImageRecord.h"
#include "core/SessionAlignment.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

#include <vtkCellData.h>
#include <vtkDataArray.h>
#include <vtkDoubleArray.h>
#include <vtkFieldData.h>
#include <vtkFloatArray.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <cmath>

namespace {

CorrelationResult twoByTwo()
{
    CorrelationResult result;
    result.gridColumns = 2;
    result.gridRows = 2;
    result.originX = 30.f;
    result.originY = 40.f;
    result.step = 6;

    for (int i = 0; i < 4; i++) {
        CorrelationPoint point;
        point.gridIndex = i;
        point.x = result.originX + float((i % 2) * result.step);
        point.y = result.originY + float((i / 2) * result.step);
        point.u = 1.5f + i;
        point.v = -0.5f;
        point.zncc = 0.98f;
        point.converged = true;
        point.exx = 0.001f * (i + 1);
        point.eyy = -0.002f;
        point.exy = 0.0005f;
        point.strainFitted = true;
        point.strainReach = 20.f + i;
        result.points.append(point);
    }
    for (int i = 0; i < 4; i++) {
        result.points[i].noiseFloor = 0.004f + 0.001f * i;
        result.points[i].noiseFloorMeasured = true;
        result.points[i].conditioning = 0.15f + 0.01f * i;
        result.points[i].conditioningMeasured = true;
    }
    result.noiseFloorMeasured = 4;
    result.referenceNoise = 1.75;
    result.converged = 4;
    result.strainRequested = true;
    result.strainFitted = 4;
    result.strainRadius = 25.0;
    result.strainMeasure = StrainMeasure::Cauchy;
    result.secondsElapsed = 1.25;
    return result;
}

FieldProvenance provenanceFor()
{
    FieldProvenance provenance;
    provenance.reference.fileName = QStringLiteral("ref.tif");
    provenance.reference.filePath = QStringLiteral("/somewhere/ref.tif");
    provenance.reference.sha256 = QStringLiteral("aaaabbbbccccdddd");
    provenance.target.fileName = QStringLiteral("tar.tif");
    provenance.target.filePath = QStringLiteral("/somewhere/tar.tif");
    provenance.target.sha256 = QStringLiteral("1111222233334444");
    provenance.settings.subsetRadius = 16;
    provenance.settings.gridStep = 6;
    provenance.applicationVersion = QStringLiteral("0.1.0");
    provenance.enginePin = QStringLiteral("abcdef1234567890");
    return provenance;
}

// Reads a written file back the way another program would.
vtkSmartPointer<vtkUnstructuredGrid> readBack(const QString &path)
{
    vtkNew<vtkXMLUnstructuredGridReader> reader;
    reader->SetFileName(path.toLocal8Bit().constData());
    reader->Update();
    return reader->GetOutput();
}

QString fieldText(vtkUnstructuredGrid *grid, const char *name)
{
    auto *array = vtkStringArray::SafeDownCast(
        grid->GetFieldData()->GetAbstractArray(name));
    if (!array || array->GetNumberOfValues() < 1)
        return QString();
    return QString::fromStdString(array->GetValue(0));
}

// One value a program reads, or not-a-number when the file does not carry it.
template <typename Array>
double fieldNumber(vtkUnstructuredGrid *grid, const char *name)
{
    auto *array = Array::SafeDownCast(grid->GetFieldData()->GetAbstractArray(name));
    if (!array || array->GetNumberOfValues() != 1)
        return std::nan("");
    return double(array->GetValue(0));
}

// Everything the file says, as one string. Used where the assertion is that a
// fact is stated SOMEWHERE in the provenance rather than under a particular key.
QString allFieldText(vtkUnstructuredGrid *grid)
{
    QString all;
    vtkFieldData *data = grid->GetFieldData();
    for (int i = 0; i < data->GetNumberOfArrays(); i++) {
        auto *array = vtkStringArray::SafeDownCast(data->GetAbstractArray(i));
        if (!array)
            continue;
        for (vtkIdType v = 0; v < array->GetNumberOfValues(); v++)
            all += QString::fromStdString(array->GetValue(v)) + QLatin1Char('\n');
    }
    return all;
}

}  // namespace

class TestFieldExport : public QObject
{
    Q_OBJECT

private slots:
    void a_written_field_reads_back_as_the_points_and_cells_it_was_made_of();
    void the_clipped_share_travels_with_the_field();
    void the_share_each_point_was_measured_on_travels_with_the_field();
    void the_points_land_where_they_were_measured();
    void a_point_the_solver_rejected_exports_as_nothing_not_as_zero();
    void a_strain_the_fit_declined_exports_as_nothing_not_as_zero();
    void a_run_without_strain_writes_no_strain_arrays_at_all();
    void the_file_says_which_images_and_which_settings_produced_it();
    void the_file_states_the_frame_its_coordinates_are_in();
    void the_file_carries_how_far_each_point_can_be_trusted();
    void the_file_says_how_far_its_values_are_averaged();
    void a_result_with_nothing_in_it_is_refused_with_a_reason();
    void a_path_that_cannot_be_written_is_reported_rather_than_swallowed();
    void the_file_says_how_the_target_was_aligned_to_the_reference();
    void a_program_can_read_the_settings_a_comparison_must_reproduce();
    void the_values_and_the_sentences_say_the_same_thing();
    void a_run_without_strain_states_no_strain_fit_to_a_program();
    void a_field_that_is_no_frame_of_a_sequence_claims_no_frame_number();
    void how_far_each_strain_fit_reached_travels_with_the_field();
    void a_frame_says_when_it_was_taken_only_when_that_is_known();
    void a_scale_and_landmarks_are_written_only_when_there_are_any();
    void a_frame_carries_its_force_and_how_it_was_joined_only_when_known();
    void a_series_file_lists_its_frames_in_order_with_their_times();
    void a_point_with_no_place_moves_no_other_points_values();
};

// With two cameras a point never located on the reference is not in the file, and what stands after it
// in the run's list stands one place earlier in the file. The scatter of a visit was read by the list.
void TestFieldExport::a_point_with_no_place_moves_no_other_points_values()
{
    QTemporaryDir dir;
    CorrelationResult result = twoByTwo();
    result.twoCameras.used = true;
    result.visit.photographs = result.visit.ofReference = 4;
    for (int i = 0; i < result.points.size(); i++) {
        CorrelationPoint &p = result.points[i];
        p.space.located = p.space.measured = i != 0;
        p.converged = i != 0;
        p.space.x = float(10 + i);
        p.repeatScatter = 0.001f * float(i + 1);
        p.zncc = 0.9f + 0.01f * float(i);
    }
    const QString path = dir.filePath(QStringLiteral("visit.vtu"));
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);
    QCOMPARE(grid->GetNumberOfPoints(), vtkIdType(result.points.size() - 1));
    for (vtkIdType i = 0; i < grid->GetNumberOfPoints(); i++) {
        const int from = int(std::lround(grid->GetPoint(i)[0])) - 10;
        QVERIFY(std::abs(grid->GetPointData()->GetArray("repeat_scatter")->GetComponent(i, 0) - 0.001 * (from + 1)) < 1e-7);
        QVERIFY(std::abs(grid->GetPointData()->GetArray("zncc")->GetComponent(i, 0) - 0.9 - 0.01 * from) < 1e-6);
    }
}

void TestFieldExport::a_written_field_reads_back_as_the_points_and_cells_it_was_made_of()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("field.vtu"));

    const CorrelationResult result = twoByTwo();
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    QVERIFY(QFile::exists(path));

    auto grid = readBack(path);
    QVERIFY(grid);

    const FieldMesh mesh = buildFieldMesh(result);
    QCOMPARE(int(grid->GetNumberOfPoints()), mesh.pointSource.size());
    QCOMPARE(int(grid->GetNumberOfCells()), mesh.quads.size());
}

void TestFieldExport::the_points_land_where_they_were_measured()
{
    // Reference-image pixel coordinates, unaltered. A field whose geometry has
    // been shifted or scaled on the way out cannot be laid back over the
    // photograph it came from, which is most of what the file is for.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    const CorrelationResult result = twoByTwo();
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());

    auto grid = readBack(path);
    double first[3] = {0, 0, 0};
    grid->GetPoint(0, first);

    QCOMPARE(first[0], double(result.points.at(0).x));
    QCOMPARE(first[1], double(result.points.at(0).y));
    QCOMPARE(first[2], 0.0);
}

void TestFieldExport::a_point_the_solver_rejected_exports_as_nothing_not_as_zero()
{
    // NEGATIVE CHECK (2026-08-19): with the writer emitting the raw u and v of
    // every point, this failed on the displacement of the rejected point being
    // 99, and with them zeroed instead it failed on "0 is a measurement".
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));

    CorrelationResult result = twoByTwo();
    result.points[2].converged = false;
    result.points[2].u = 99.f;   // the solver's leftover guess, not a measurement
    result.points[2].v = 99.f;
    result.converged = 3;

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);

    auto *displacement = grid->GetPointData()->GetArray("displacement");
    QVERIFY2(displacement, "the file carries no displacement array");
    QCOMPARE(displacement->GetNumberOfComponents(), 3);

    QVERIFY(std::isnan(displacement->GetComponent(2, 0)));
    QVERIFY(std::isnan(displacement->GetComponent(2, 1)));
    QVERIFY(displacement->GetComponent(2, 0) != 0.0);

    // The neighbours are untouched by it.
    QCOMPARE(float(displacement->GetComponent(1, 0)), result.points.at(1).u);

    // And the rejection itself is recorded, not merely implied by the holes.
    auto *solved = grid->GetPointData()->GetArray("solved");
    QVERIFY2(solved, "the file does not say which points were solved");
    QCOMPARE(solved->GetComponent(2, 0), 0.0);
    QCOMPARE(solved->GetComponent(1, 0), 1.0);
}

void TestFieldExport::a_strain_the_fit_declined_exports_as_nothing_not_as_zero()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));

    CorrelationResult result = twoByTwo();
    result.points[1].strainFitted = false;
    result.strainFitted = 3;

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);

    auto *exx = grid->GetPointData()->GetArray("strain_exx");
    QVERIFY2(exx, "the file carries no strain array for a run that fitted strain");
    QVERIFY(std::isnan(exx->GetComponent(1, 0)));
    QCOMPARE(float(exx->GetComponent(0, 0)), result.points.at(0).exx);

    // Its displacement survives, because that part WAS measured.
    auto *displacement = grid->GetPointData()->GetArray("displacement");
    QCOMPARE(float(displacement->GetComponent(1, 0)), result.points.at(1).u);
}

void TestFieldExport::a_run_without_strain_writes_no_strain_arrays_at_all()
{
    // Absent, not present-and-empty. An all-not-a-number strain array reads as
    // a strain measurement that failed everywhere, which is a different and
    // much more alarming statement than "strain was never asked for".
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));

    CorrelationResult result = twoByTwo();
    result.strainRequested = false;
    result.strainFitted = 0;
    for (CorrelationPoint &point : result.points)
        point.strainFitted = false;

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);

    QVERIFY(!grid->GetPointData()->GetArray("strain_exx"));
    QVERIFY(!grid->GetPointData()->GetArray("strain_eyy"));
    QVERIFY(!grid->GetPointData()->GetArray("strain_exy"));
    QVERIFY(grid->GetPointData()->GetArray("displacement"));
}

void TestFieldExport::the_file_says_which_images_and_which_settings_produced_it()
{
    // NEGATIVE CHECK (2026-08-19): watched red before the provenance block was
    // written, when the file carried geometry and arrays and nothing else.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, twoByTwo(), provenanceFor()), QString());

    auto grid = readBack(path);
    const QString stated = allFieldText(grid);

    QVERIFY2(stated.contains(QStringLiteral("ref.tif")), "no reference image named");
    QVERIFY2(stated.contains(QStringLiteral("tar.tif")), "no target image named");
    QVERIFY2(stated.contains(QStringLiteral("aaaabbbbccccdddd")),
             "the reference image is named but not identified");
    QVERIFY2(stated.contains(QStringLiteral("1111222233334444")),
             "the target image is named but not identified");
    QVERIFY2(stated.contains(QStringLiteral("ICGN")), "no solver stated");
    QVERIFY2(stated.contains(QStringLiteral("16")), "no subset radius stated");
    QVERIFY2(stated.contains(QStringLiteral("Cauchy")), "no strain measure stated");
    QVERIFY2(stated.contains(QStringLiteral("abcdef1234567890")),
             "the engine that measured this is not identified");
    QVERIFY2(stated.contains(QStringLiteral("SurView")), "no producer stated");
}

void TestFieldExport::the_file_states_the_frame_its_coordinates_are_in()
{
    // SurView's y runs DOWNWARD, which no mesh viewer assumes. Unstated, a
    // reader draws the field mirrored against the photograph and has no way to
    // know: the picture is plausible either way. This is the same trap that
    // produced a real bug in the viewport, one file format further out.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, twoByTwo(), provenanceFor()), QString());

    auto grid = readBack(path);
    const QString frame = fieldText(grid, "coordinate_frame");

    QVERIFY2(!frame.isEmpty(), "the file does not state its coordinate frame");
    QVERIFY(frame.contains(QStringLiteral("pixel"), Qt::CaseInsensitive));
    QVERIFY2(frame.contains(QStringLiteral("down"), Qt::CaseInsensitive),
             "the file does not say which way y runs");
}


void TestFieldExport::the_file_says_how_far_its_values_are_averaged()
{
    // The screen states the averaging lengths beside the noise floor; a file
    // opened in ParaView would otherwise state only the noise floor, the half
    // of the trade that flatters. Subset radius 16 is a 33 px subset; a 25 px
    // subregion at a 6 px step reaches four steps out, 48 px, plus one subset.
    //
    // Written red first (2026-10-08). NEGATIVE CHECK: with the strain half left
    // out of the statement, this failed on "average over 81 px".
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, twoByTwo(), provenanceFor()), QString());
    const QString stated = allFieldText(readBack(path));
    QVERIFY2(stated.contains(QStringLiteral("33 px subset")), qPrintable(stated));
    QVERIFY2(stated.contains(QStringLiteral("average over 81 px")), qPrintable(stated));
    QVERIFY2(stated.contains(QStringLiteral("not the smallest feature")), qPrintable(stated));
}

void TestFieldExport::the_file_carries_how_far_each_point_can_be_trusted()
{
    // A field exported without its reliability is a field that will be trusted
    // absolutely by whoever opens it, since nothing in the file argues
    // otherwise. Tenet 9 does not stop at the application's own window.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));

    CorrelationResult result = twoByTwo();
    result.points[2].conditioningMeasured = false;   // the probe found it unusable

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);

    auto *floor = grid->GetPointData()->GetArray("displacement_noise_floor");
    QVERIFY2(floor, "the file carries no noise floor");
    QCOMPARE(float(floor->GetComponent(0, 0)), result.points.at(0).noiseFloor);

    auto *conditioning = grid->GetPointData()->GetArray("match_conditioning");
    QVERIFY2(conditioning, "the file carries no conditioning");
    QCOMPARE(float(conditioning->GetComponent(1, 0)), result.points.at(1).conditioning);

    // Unestablished conditioning is not-a-number, for the same reason every
    // other unmeasured value is: zero would read as a perfectly sharp cost,
    // which is the best possible score rather than the warning it really is.
    QVERIFY(std::isnan(conditioning->GetComponent(2, 0)));
    QVERIFY(conditioning->GetComponent(2, 0) != 0.0);

    // And the file names what these are, in the terms the literature uses, so
    // a stranger can look them up rather than guess from an array name.
    const QString stated = allFieldText(grid);
    QVERIFY2(stated.contains(QStringLiteral("sigma")),
             "the file does not connect the noise floor to DIC's sigma");
    QVERIFY2(stated.contains(QStringLiteral("beta")),
             "the file does not connect the conditioning to DIC's beta");
    QVERIFY2(stated.contains(QStringLiteral("1.75")),
             "the file omits the image noise that scaled every noise floor");
}

void TestFieldExport::a_result_with_nothing_in_it_is_refused_with_a_reason()
{
    // Writing an empty file would be the worst of the options: it succeeds,
    // and the emptiness is discovered somewhere else entirely.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("empty.vtu"));

    const QString refusal = writeFieldVtu(path, CorrelationResult(), provenanceFor());

    QVERIFY2(!refusal.isEmpty(), "an empty result was exported without complaint");
    QVERIFY2(!QFile::exists(path), "an empty result left a file behind");
}

void TestFieldExport::a_path_that_cannot_be_written_is_reported_rather_than_swallowed()
{
    // VTK's writers report failure through a return code that is easy not to
    // look at, and a silent failure here means a user believes they have a
    // file they do not have.
    const QString refusal = writeFieldVtu(
        QStringLiteral("/definitely/not/a/directory/field.vtu"), twoByTwo(),
        provenanceFor());

    QVERIFY2(!refusal.isEmpty(), "an unwritable path reported success");
    QVERIFY2(refusal.contains(QStringLiteral("field.vtu")),
             "the refusal does not name the file it could not write");
}

void TestFieldExport::the_clipped_share_travels_with_the_field()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    CorrelationResult result = twoByTwo();
    result.points[0].clippedShare = 0.125f;
    result.points[0].clippedShareMeasured = true;
    result.points[1].converged = false;      // rejected, and still has a share
    result.points[1].clippedShare = 0.75f;
    result.points[1].clippedShareMeasured = true;
    result.points[3].clippedShare = 0.5f;
    result.points[3].clippedShareMeasured = true;

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);
    auto *clipped = grid->GetPointData()->GetArray("subset_clipped_share");
    QVERIFY2(clipped, "the file carries no clipped share");
    QCOMPARE(float(clipped->GetComponent(0, 0)), 0.125f);
    QCOMPARE(float(clipped->GetComponent(1, 0)), 0.75f);
    QVERIFY2(std::isnan(clipped->GetComponent(2, 0)),
             "a share nobody established was written as a number");
    QCOMPARE(float(clipped->GetComponent(3, 0)), 0.5f);
    QVERIFY2(allFieldText(grid).contains(QStringLiteral("subset_clipped_share is the share")),
             "the file does not say what subset_clipped_share is");
}

void TestFieldExport::the_share_each_point_was_measured_on_travels_with_the_field()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    CorrelationResult result = twoByTwo();
    result.maskingApplied = true;
    result.maskPullIn = 2;
    result.minValidShare = 0.3;
    result.points[0].validShare = 0.625f;
    result.points[0].masked = true;
    result.points[1].converged = false;      // refused, and its share says why
    result.points[1].validShare = 0.125f;
    result.points[1].masked = true;
    result.maskedPoints = 1;

    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);
    auto *share = grid->GetPointData()->GetArray("measured_share");
    QVERIFY2(share, "the file carries no measured share");
    QCOMPARE(float(share->GetComponent(0, 0)), 0.625f);
    QCOMPARE(float(share->GetComponent(1, 0)), 0.125f);
    QCOMPARE(float(share->GetComponent(2, 0)), 1.f);
    const QString text = allFieldText(grid);
    QVERIFY2(text.contains(QStringLiteral("pulled back 2 px"))
                 && text.contains(QStringLiteral("30 %"))
                 && text.contains(QStringLiteral("outer edge was not masked")),
             qPrintable(text));

    // The same of what was left out because the pattern there had changed, where that was looked for.
    QVERIFY(!grid->GetPointData()->GetArray("changed_share"));
    result.changeLookedFor = true;
    result.changedPattern = 0.03;
    result.changedPoints = 1;
    result.points[2].changedShare = 0.375f;
    result.points[2].validShare = 0.625f;
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    grid = readBack(path);
    auto *changed = grid->GetPointData()->GetArray("changed_share");
    QVERIFY(changed);
    QCOMPARE(float(changed->GetComponent(2, 0)), 0.375f);
    QVERIFY2(allFieldText(grid).contains(QStringLiteral("3 % of what was measured")), qPrintable(allFieldText(grid)));
}

void TestFieldExport::the_file_says_how_the_target_was_aligned_to_the_reference()
{
    // A field from two sessions is in the reference's pixels with the camera
    // move taken out, and a reader in ParaView has no other way to learn that,
    // or which ground the move was fitted on. Stated for an ordinary run too.
    QTemporaryDir dir;
    const QString plain = dir.filePath(QStringLiteral("plain.vtu"));
    QCOMPARE(writeFieldVtu(plain, twoByTwo(), provenanceFor()), QString());
    const QString none = fieldText(readBack(plain), "session_alignment");
    QVERIFY2(none.contains(QStringLiteral("one camera")), qPrintable(none));

    CorrelationResult result = twoByTwo();
    SessionAlignmentRecord &a = result.alignment;
    a.fittedOn = SessionAlignmentRecord::Ground;
    a.ground = QStringLiteral("1 shape, rectangle 40 x 30 px");
    a.scale = 1.07;
    a.angleDegrees = 3.5;
    a.shiftX = 12.25;
    a.shiftY = -4.5;
    a.targetWidth = 280;
    a.targetHeight = 240;
    const QString path = dir.filePath(QStringLiteral("aligned.vtu"));
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    const QString stated = fieldText(readBack(path), "session_alignment");
    QCOMPARE(stated, alignmentStatement(a));
    QVERIFY2(stated.contains(QStringLiteral("rectangle 40 x 30 px"))
                 && stated.contains(QStringLiteral("1.07000"))
                 && stated.contains(QStringLiteral("280 x 240")),
             qPrintable(stated));
}

// --- the values a program reads: docs/specs/field-export-v1.md, section 2 ----

namespace {

// Every setting different from its default and from every other, so a value
// written from the wrong setting, or from a constant, cannot pass.
FieldProvenance lopsidedProvenance()
{
    FieldProvenance provenance = provenanceFor();
    provenance.settings.subsetRadius = 19;
    provenance.settings.gridStep = 7;
    provenance.settings.strainMinPoints = 11;
    provenance.settings.strainRadius = 99.0;   // the panel's, NOT the run's
    provenance.frame = 3;
    return provenance;
}

CorrelationResult lopsidedResult()
{
    CorrelationResult result = twoByTwo();
    result.strainRadius = 31.5;
    result.strainMeasure = StrainMeasure::GreenLagrange;
    return result;
}

}  // namespace

void TestFieldExport::a_program_can_read_the_settings_a_comparison_must_reproduce()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, lopsidedResult(), lopsidedProvenance()), QString());
    auto grid = readBack(path);

    QCOMPARE(fieldNumber<vtkIntArray>(grid, "format_version"), 1.0);
    QCOMPARE(fieldText(grid, "coordinates"), QStringLiteral("reference_px_y_down"));
    QCOMPARE(fieldNumber<vtkIntArray>(grid, "subset_radius_px"), 19.0);
    QCOMPARE(fieldNumber<vtkIntArray>(grid, "grid_step_px"), 7.0);
    QCOMPARE(fieldNumber<vtkIntArray>(grid, "frame"), 3.0);
    QCOMPARE(fieldText(grid, "strain_measure"), QStringLiteral("green_lagrange"));
    QCOMPARE(fieldText(grid, "strain_shear"), QStringLiteral("tensor"));
    QCOMPARE(fieldText(grid, "strain_fit"), QStringLiteral("plane"));
    QCOMPARE(fieldNumber<vtkFloatArray>(grid, "strain_fit_radius_px"), 31.5);
    QCOMPARE(fieldNumber<vtkIntArray>(grid, "strain_fit_min_points"), 11.0);
    QCOMPARE(float(fieldNumber<vtkFloatArray>(grid, "strain_fit_zncc_floor")),
             kStrainFitCorrelationFloor);

    CorrelationResult cauchy = lopsidedResult();
    cauchy.strainMeasure = StrainMeasure::Cauchy;
    QCOMPARE(writeFieldVtu(path, cauchy, lopsidedProvenance()), QString());
    QCOMPARE(fieldText(readBack(path), "strain_measure"), QStringLiteral("cauchy"));
}

void TestFieldExport::the_values_and_the_sentences_say_the_same_thing()
{
    // The same facts twice, once for a person and once for a program. Two
    // statements of one number that can disagree are worse than one.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, lopsidedResult(), lopsidedProvenance()), QString());
    auto grid = readBack(path);

    const auto number = [&grid](double value) { return QString::number(value, 'g', 4); };
    const QString correlation = fieldText(grid, "correlation");
    QVERIFY2(correlation.contains(QStringLiteral("subset radius %1 px").arg(
                 number(fieldNumber<vtkIntArray>(grid, "subset_radius_px")))),
             qPrintable(correlation));
    QVERIFY2(correlation.contains(QStringLiteral("grid step %1 px").arg(
                 number(fieldNumber<vtkIntArray>(grid, "grid_step_px")))),
             qPrintable(correlation));

    const QString strain = fieldText(grid, "strain");
    QVERIFY2(strain.contains(QStringLiteral("over a %1 px subregion").arg(
                 number(fieldNumber<vtkFloatArray>(grid, "strain_fit_radius_px")))),
             qPrintable(strain));
    QVERIFY2(strain.contains(QStringLiteral("at least %1 points").arg(
                 number(fieldNumber<vtkIntArray>(grid, "strain_fit_min_points")))),
             qPrintable(strain));
    QVERIFY2(strain.contains(QStringLiteral("correlating below %1").arg(
                 QString::number(fieldNumber<vtkFloatArray>(grid, "strain_fit_zncc_floor"),
                                 'g', 2))),
             qPrintable(strain));
    QVERIFY2(strain.contains(QStringLiteral("Green-Lagrange")), qPrintable(strain));
    const QString frame = fieldText(grid, "coordinate_frame");
    QVERIFY2(frame.contains(QStringLiteral("y down")), qPrintable(frame));
}

void TestFieldExport::a_run_without_strain_states_no_strain_fit_to_a_program()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    CorrelationResult result = lopsidedResult();
    result.strainRequested = false;
    QCOMPARE(writeFieldVtu(path, result, lopsidedProvenance()), QString());
    auto grid = readBack(path);

    for (const char *name : {"strain_measure", "strain_shear", "strain_fit",
                             "strain_fit_radius_px", "strain_fit_min_points",
                             "strain_fit_zncc_floor"})
        QVERIFY2(!grid->GetFieldData()->GetAbstractArray(name), name);
    QVERIFY(!grid->GetPointData()->GetArray("strain_fit_reach_px"));
    // What does not depend on strain is still there.
    QCOMPARE(fieldNumber<vtkIntArray>(grid, "subset_radius_px"), 19.0);
}

void TestFieldExport::a_field_that_is_no_frame_of_a_sequence_claims_no_frame_number()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    QCOMPARE(writeFieldVtu(path, twoByTwo(), provenanceFor()), QString());
    QVERIFY(!readBack(path)->GetFieldData()->GetAbstractArray("frame"));
}

void TestFieldExport::how_far_each_strain_fit_reached_travels_with_the_field()
{
    // Where the subregion held too few points the engine fits over the nearest
    // ones however far away, so the stated radius is not what was averaged
    // over, and only this says so.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("field.vtu"));
    CorrelationResult result = twoByTwo();
    result.points[1].strainFitted = false;
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    auto grid = readBack(path);

    auto *reach = grid->GetPointData()->GetArray("strain_fit_reach_px");
    QVERIFY2(reach, "the file does not say how far each strain fit reached");
    QCOMPARE(reach->GetComponent(0, 0), 20.0);
    QVERIFY(std::isnan(reach->GetComponent(1, 0)));
    QCOMPARE(reach->GetComponent(3, 0), 23.0);

    // And how far off it may be, where that is known.
    result.points[0].strainError = 0.25f;
    result.points[1].strainError = 0.5f;
    result.points[2].strainError = -1.f;
    result.points[0].strainFlattened = 0.125f;
    result.points[1].strainFlattened = 0.75f;
    QVERIFY(!grid->GetPointData()->GetArray("strain_flattened"));       // not looked for
    QCOMPARE(writeFieldVtu(path, result, provenanceFor()), QString());
    grid = readBack(path);
    auto *error = grid->GetPointData()->GetArray("strain_expected_error");
    QVERIFY(error);
    QCOMPARE(error->GetComponent(0, 0), 0.25);
    QVERIFY(std::isnan(error->GetComponent(1, 0)) && std::isnan(error->GetComponent(2, 0)));
    QVERIFY(fieldText(grid, "reliability").contains(QStringLiteral("strain_expected_error")));
    auto *lost = grid->GetPointData()->GetArray("strain_flattened");
    QVERIFY(lost);
    QCOMPARE(lost->GetComponent(0, 0), 0.125);
    QVERIFY(std::isnan(lost->GetComponent(1, 0)) && std::isnan(lost->GetComponent(2, 0)));
    QVERIFY2(fieldText(grid, "strain").contains(QStringLiteral("strain_fit_reach_px")),
             "the file does not say what strain_fit_reach_px is");
}

void TestFieldExport::a_frame_says_when_it_was_taken_only_when_that_is_known()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("f.vtu"));
    FieldProvenance provenance = provenanceFor();
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    auto grid = readBack(path);
    // Absent, never a zero: zero seconds is a time.
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("frame_time_s"));
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("frame_time_source"));
    QCOMPARE(fieldText(grid, "frame_time"), QStringLiteral("Not known."));

    // More digits than a float holds: a millisecond, eleven days in.
    provenance.time = FrameTime{true, 1000000.125};
    provenance.timeSource = FrameTimeSource::ImageMetadata;
    provenance.timeStatement = QStringLiteral("As the files say.");
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QCOMPARE(fieldNumber<vtkDoubleArray>(grid, "frame_time_s"), 1000000.125);
    QCOMPARE(fieldText(grid, "frame_time_source"), QStringLiteral("image_metadata"));
    QCOMPARE(fieldText(grid, "frame_time"),
             QStringLiteral("1000000.125 s. As the files say."));
}

void TestFieldExport::a_series_file_lists_its_frames_in_order_with_their_times()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("run.pvd"));
    // A name with what XML escapes, and a note with what an XML comment forbids.
    const QVector<SeriesFile> files{{QStringLiteral("a&b_0001.vtu"), 0.125},
                                    {QStringLiteral("a&b_0002.vtu"), 1000000.125}};
    QCOMPARE(writeSeriesPvd(path, files, QStringLiteral("read by t---{s}")), QString());

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader xml(&file);
    QStringList names;
    QVector<double> steps;
    QString comment;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isComment())
            comment = xml.text().toString();
        if (xml.isStartElement() && xml.name() == QLatin1String("VTKFile"))
            QCOMPARE(xml.attributes().value(QLatin1String("type")).toString(),
                     QStringLiteral("Collection"));
        if (xml.isStartElement() && xml.name() == QLatin1String("DataSet")) {
            names << xml.attributes().value(QLatin1String("file")).toString();
            steps << xml.attributes().value(QLatin1String("timestep")).toDouble();
        }
    }
    QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
    QCOMPARE(names, (QStringList{files.at(0).fileName, files.at(1).fileName}));
    QCOMPARE(steps, (QVector<double>{0.125, 1000000.125}));
    QVERIFY(comment.contains(QStringLiteral("{s}")));

    QVERIFY(!writeSeriesPvd(dir.filePath(QStringLiteral("no/such/run.pvd")), files, QString())
                 .isEmpty());
}

void TestFieldExport::a_scale_and_landmarks_are_written_only_when_there_are_any()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("f.vtu"));
    FieldProvenance provenance = provenanceFor();
    provenance.scale.marked = true;
    provenance.scale.a = QPoint(13, 17);
    provenance.scale.b = QPoint(43, 57);
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    auto grid = readBack(path);
    for (const char *name : {"mm_per_px", "scale_source", "landmark_names", "landmark_px"})
        QVERIFY2(!grid->GetFieldData()->GetAbstractArray(name), name);
    const double u = grid->GetPointData()->GetArray("displacement")->GetComponent(0, 0);

    provenance.scale.millimeters = 12.5;
    provenance.landmarks = {{QStringLiteral("left hole"), 31.25, 118.5},
                            {QString::fromUtf8("h\xc3\xb6rn"), 170.0, 4.0}};
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QCOMPARE(fieldNumber<vtkFloatArray>(grid, "mm_per_px"), 0.25);
    QVERIFY(fieldText(grid, "scale_source").contains(QStringLiteral("12.5 mm")));
    auto *names = vtkStringArray::SafeDownCast(
        grid->GetFieldData()->GetAbstractArray("landmark_names"));
    auto *places = grid->GetFieldData()->GetArray("landmark_px");
    QVERIFY(names && places);
    QCOMPARE(int(names->GetNumberOfValues()), 2);
    QCOMPARE(int(places->GetNumberOfTuples()), 2);
    QCOMPARE(int(places->GetNumberOfComponents()), 2);
    QCOMPARE(QString::fromStdString(names->GetValue(1)), provenance.landmarks.at(1).name);
    QCOMPARE(places->GetComponent(0, 0), 31.25);
    QCOMPARE(places->GetComponent(0, 1), 118.5);
    QCOMPARE(places->GetComponent(1, 0), 170.0);
    // From code markers instead, under the same names.
    provenance.scale = KnownLength();
    CodeMarker marker;
    marker.number = 9;
    marker.corner[0] = {10, 10};
    marker.corner[1] = {30, 10};
    marker.corner[2] = {30, 30};
    marker.corner[3] = {10, 30};
    provenance.markerScale = markerScale({QStringLiteral("ArUco 4 x 4"), {marker}, {}}, {}, 2.5);
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QCOMPARE(fieldNumber<vtkFloatArray>(grid, "mm_per_px"), 0.125);
    QVERIFY(fieldText(grid, "scale_source").contains(QStringLiteral("code marker 9")));
    // ⚑ The field itself is untouched: the scale stands beside it.
    QCOMPARE(grid->GetPointData()->GetArray("displacement")->GetComponent(0, 0), u);
}

void TestFieldExport::a_frame_carries_its_force_and_how_it_was_joined_only_when_known()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("f.vtu"));
    FieldProvenance provenance = provenanceFor();
    // A record that did not reach this frame: named nowhere in its file.
    provenance.forceSourceKey = QStringLiteral("test_record");
    provenance.forceJoinKey = QStringLiteral("time");
    provenance.forceRecord = QStringLiteral("r/manifest.tsrec, SHA-256 ab");
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    auto grid = readBack(path);
    for (const char *name : {"frame_force_N", "frame_force_source", "frame_force_join",
                             "frame_force_record"})
        QVERIFY2(!grid->GetFieldData()->GetAbstractArray(name), name);
    QCOMPARE(fieldText(grid, "frame_force"), QStringLiteral("Not known."));
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("reference_force_N"));
    QCOMPARE(fieldText(grid, "reference_force"), QStringLiteral("Not known."));

    // The reference's can be known where the frame's is not, and says from where.
    provenance.referenceForce = FrameForce{true, 75.5};
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("frame_force_N"));
    QCOMPARE(fieldNumber<vtkFloatArray>(grid, "reference_force_N"), 75.5);
    QCOMPARE(fieldText(grid, "reference_force_source"), QStringLiteral("test_record"));
    QCOMPARE(fieldText(grid, "reference_force_join"), QStringLiteral("time"));
    QCOMPARE(fieldText(grid, "reference_force_record"), provenance.forceRecord);

    provenance.force = FrameForce{true, -1250.5};
    provenance.forceStatement = QStringLiteral("From there.");
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QCOMPARE(fieldNumber<vtkFloatArray>(grid, "frame_force_N"), -1250.5);
    QCOMPARE(fieldText(grid, "frame_force_source"), QStringLiteral("test_record"));
    QCOMPARE(fieldText(grid, "frame_force_join"), QStringLiteral("time"));
    QCOMPARE(fieldText(grid, "frame_force_record"), provenance.forceRecord);
    QCOMPARE(fieldText(grid, "frame_force"), QStringLiteral("-1250.5 N. From there."));

    // Typed: joined to nothing, and it says so by saying nothing.
    provenance.forceSourceKey = QStringLiteral("typed");
    provenance.forceJoinKey.clear();
    provenance.forceRecord.clear();
    QVERIFY(writeFieldVtu(path, twoByTwo(), provenance).isEmpty());
    grid = readBack(path);
    QCOMPARE(fieldText(grid, "frame_force_source"), QStringLiteral("typed"));
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("frame_force_join"));
    QVERIFY(!grid->GetFieldData()->GetAbstractArray("frame_force_record"));
}

QTEST_MAIN(TestFieldExport)
#include "test_field_export.moc"
