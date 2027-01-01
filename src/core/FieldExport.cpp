#include "core/FieldExport.h"

#include "core/StrainError.h"
#include "core/Masking.h"

#include "core/FieldMesh.h"
#include "core/SessionAlignment.h"
#include "core/SpatialResolution.h"
#include "core/Series.h"
#include "core/StrainFit.h"
#include "core/TwoCameras.h"

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QObject>
#include <QSaveFile>
#include <QTextStream>
#include <QXmlStreamWriter>

#include <string>
#include <utility>

#include <vtkCellArray.h>
#include <vtkDoubleArray.h>
#include <vtkErrorCode.h>
#include <vtkFieldData.h>
#include <vtkFloatArray.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkQuad.h>
#include <vtkStringArray.h>
#include <vtkUnsignedCharArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridWriter.h>

#include <cmath>
#include <limits>

namespace {

QString expectedErrorStatement(const QString &name)
{
    return QObject::tr("%1 is how far off a point may be, in pixels along its worse direction, one standard "
                       "deviation, from how far the parts of its subset disagree. Unlike the noise floor it "
                       "examines the target image, so it also sees a pattern that changed; it does not see "
                       "out-of-plane motion or lens distortion.").arg(name);
}

QString movementErrorStatement(const QString &names)
{
    return QObject::tr("%1: how far off the movement along each axis may be, in mm, one standard deviation, from how "
                       "far the parts of the subsets disagree in the photographs, so it also sees a pattern that "
                       "changed. With two cameras, nothing of the calibration's error is in it.").arg(names);
}

QString strainErrorStatement()
{
    return QObject::tr("strain_expected_error is how far off the least certain of the three strains may be, one standard "
                       "deviation, from the expected error of the movements it was fitted to. Strain that changes within "
                       "the radius of the fit is flattened by it, and that is not in this figure. strain_flattened is about "
                       "how much was lost that way at least, of the strain that lost most, and 0 where none stands out of "
                       "the noise.");
}


// The averaging lengths, as the Analysis panel states them, for a file that
// will be read without the panel beside it.
QString averagingStatement(const CorrelationResult &result,
                           const CorrelationSettings &settings)
{
    QString statement = displacementResolutionNote(settings.subsetRadius);
    if (result.strainRequested) {
        statement += QLatin1Char(' ')
                     + strainResolutionNote(result.strainRadius, settings.gridStep,
                                            settings.subsetRadius,
                                            settings.strainMinPoints);
    }
    return statement;
}

// One line of stated fact, as its own named field-data array. Named arrays
// rather than one blob of text, so a reader can ask for the piece it wants.
void state(vtkUnstructuredGrid *grid, const char *name, const QString &value)
{
    vtkNew<vtkStringArray> array;
    array->SetName(name);
    array->InsertNextValue(value.toStdString());
    grid->GetFieldData()->AddArray(array);
}

// The same facts for a program: one value under its own name, with its type.
// The names and meanings are docs/specs/field-export-v1.md, section 2.
constexpr int kFormatVersion = 1;

// Several values under one name, one for each photograph.
void stateAll(vtkUnstructuredGrid *grid, const char *name, const QVector<ImageRecord> &photographs, QString ImageRecord::*what)
{
    vtkNew<vtkStringArray> array;
    array->SetName(name);
    for (const ImageRecord &photo : photographs)
        array->InsertNextValue((photo.*what).toStdString());
    grid->GetFieldData()->AddArray(array);
}

void stateInt(vtkUnstructuredGrid *grid, const char *name, int value)
{
    vtkNew<vtkIntArray> array;
    array->SetName(name);
    array->InsertNextValue(value);
    grid->GetFieldData()->AddArray(array);
}

void stateFloat(vtkUnstructuredGrid *grid, const char *name, double value)
{
    vtkNew<vtkFloatArray> array;
    array->SetName(name);
    array->InsertNextValue(float(value));
    grid->GetFieldData()->AddArray(array);
}

// The time of a frame, for a person.
QString frameTimeStatement(const FieldProvenance &provenance)
{
    if (!provenance.time.known)
        return QObject::tr("Not known.");
    return QObject::tr("%1 s. %2")
        .arg(provenance.time.seconds, 0, 'g', 12)
        .arg(provenance.timeStatement);
}

// The force on a frame, or on the reference image, for a person.
QString forceStatement(const FrameForce &force, const FieldProvenance &provenance)
{
    if (!force.known)
        return QObject::tr("Not known.");
    return QObject::tr("%1 N. %2")
        .arg(force.newtons, 0, 'g', 9)
        .arg(provenance.forceStatement);
}

struct ScaleGiven
{
    double mmPerPixel = 0.0;
    QString statement;
};

ScaleGiven scaleGiven(const FieldProvenance &provenance)
{
    if (const double known = mmPerPixel(provenance.scale); known > 0.0)
        return {known, scaleStatement(provenance.scale)};
    return {mmPerPixel(provenance.markerScale), scaleStatement(provenance.markerScale)};
}

// Every landmark, for a person.
QString landmarkStatement(const FieldProvenance &provenance)
{
    QStringList marks;
    for (const Landmark &mark : provenance.landmarks) {
        marks << QObject::tr("%1 (%2, %3)")
                     .arg(mark.name)
                     .arg(mark.x, 0, 'g', 9)
                     .arg(mark.y, 0, 'g', 9);
    }
    return marks.join(QStringLiteral("; "));
}

// Never translated, unlike strainMeasureName(): a program matches on it.
QString strainMeasureKey(StrainMeasure measure)
{
    switch (measure) {
    case StrainMeasure::Cauchy:
        return QStringLiteral("cauchy");
    case StrainMeasure::GreenLagrange:
        return QStringLiteral("green_lagrange");
    }
    return QString();
}

// What the reach array is, for both files.
QString strainReachStatement()
{
    return QObject::tr("strain_fit_reach_px is the distance from each point to "
                       "the farthest point its strain was fitted from. Where it "
                       "is beyond the subregion radius, the subregion held too "
                       "few points and the nearest ones were used instead.");
}

// The frame of a file from two cameras, for both files.
QString spaceStatement()
{
    return QObject::tr("Millimeters along the specimen, from its middle on the reference: x along its "
                       "length (or the reference picture's horizontal when it is not clearly longer one way), "
                       "z out of it toward the camera, y square to both. Positions are on the reference; "
                       "displacements are in the same axes, which are kept for every frame.");
}

vtkSmartPointer<vtkFloatArray> namedArray(const char *name, int components,
                                          vtkIdType tuples)
{
    vtkNew<vtkFloatArray> array;
    array->SetName(name);
    array->SetNumberOfComponents(components);
    array->SetNumberOfTuples(tuples);
    return array;
}

// --- the comma-separated half ----------------------------------------------

// A measured value, or an empty cell. Six significant digits: enough that two
// neighbouring points differ, few enough that a float's own noise stays out of
// the file.
QString csvValue(bool measured, double value)
{
    return measured ? QString::number(value, 'g', 6) : QString();
}

// A field that may contain a comma, a quote or a newline, quoted the way RFC
// 4180 asks. The engine's failure descriptions are prose and go in a column, so
// this is not hypothetical.
QString csvQuoted(const QString &text)
{
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"'))
        && !text.contains(QLatin1Char('\n'))) {
        return text;
    }
    QString escaped = text;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

// One line of the commented header block. '#' is what every spreadsheet import
// and every CSV reader can be told to skip, and it leaves the provenance
// greppable, which is half the reason this format is worth having beside the
// .vtu at all.
void csvNote(QTextStream &out, const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines)
        out << "# " << line << '\n';
}

QString writeGrid(const QString &path, vtkUnstructuredGrid *grid)
{
    const QString name = QFileInfo(path).fileName();
    vtkNew<vtkXMLUnstructuredGridWriter> writer;
    writer->SetFileName(path.toLocal8Bit().constData());
    writer->SetInputData(grid);
    writer->SetDataModeToBinary();

    // ⚑ Write()'s RETURN VALUE IS NOT THE ANSWER. Checked against VTK 9.5
    // directly rather than assumed: given a path in a directory that does not
    // exist, vtkXMLUnstructuredGridWriter::Write() returns 1 -- success -- while
    // GetErrorCode() reports 2 (CannotOpenFileError) and no file appears. A
    // writer trusted on its return value therefore tells a user their
    // measurement has been saved when it has not. The error code is the signal,
    // and the file's existence is checked behind it, because "no file" is the
    // outcome the user cares about however VTK chose to describe it.
    writer->Write();

    const unsigned long error = writer->GetErrorCode();
    if (error != vtkErrorCode::NoError) {
        return QObject::tr("Could not write %1: %2.")
            .arg(name)
            .arg(QString::fromLatin1(vtkErrorCode::GetStringFromErrorCode(error)));
    }
    if (!QFileInfo::exists(path)) {
        return QObject::tr("Could not write %1. The writer reported no error and "
                           "produced no file.")
            .arg(name);
    }

    return QString();
}

}  // namespace

QString writeFieldVtu(const QString &path, const CorrelationResult &result,
                      const FieldProvenance &provenance)
{
    const QString name = QFileInfo(path).fileName();

    const bool twoCameras = result.twoCameras.used;
    const FieldMesh mesh = buildFieldMesh(result);
    if (mesh.pointSource.isEmpty()) {
        return QObject::tr("There is no measured field to write to %1. Run a "
                           "correlation first.")
            .arg(name);
    }

    const auto count = vtkIdType(mesh.pointSource.size());
    const float nothing = std::numeric_limits<float>::quiet_NaN();

    vtkNew<vtkUnstructuredGrid> grid;

    // --- geometry -----------------------------------------------------------
    vtkNew<vtkPoints> points;
    points->SetNumberOfPoints(count);
    for (vtkIdType i = 0; i < count; i++) {
        const CorrelationPoint &point = result.points.at(mesh.pointSource.at(int(i)));
        if (twoCameras) {
            points->SetPoint(i, point.space.x, point.space.y, point.space.z);
            continue;
        }
        // Reference-image pixel coordinates, unaltered, so the field can be
        // laid straight back over the photograph it was measured from. The
        // frame is stated below rather than converted to suit a viewer.
        points->SetPoint(i, point.x, point.y, 0.0);
    }
    grid->SetPoints(points);

    vtkNew<vtkCellArray> cells;
    for (const FieldMeshQuad &quad : mesh.quads) {
        vtkNew<vtkQuad> cell;
        cell->GetPointIds()->SetId(0, quad.a);
        cell->GetPointIds()->SetId(1, quad.b);
        cell->GetPointIds()->SetId(2, quad.c);
        cell->GetPointIds()->SetId(3, quad.d);
        cells->InsertNextCell(cell);
    }
    grid->SetCells(VTK_QUAD, cells);

    // --- what was measured --------------------------------------------------
    auto displacement = namedArray("displacement", 3, count);
    displacement->SetComponentName(0, "u");
    displacement->SetComponentName(1, "v");
    displacement->SetComponentName(2, "w");
    auto magnitude = namedArray("displacement_magnitude", 1, count);
    auto zncc = namedArray("zncc", 1, count);

    vtkNew<vtkUnsignedCharArray> solved;
    solved->SetName("solved");
    solved->SetNumberOfComponents(1);
    solved->SetNumberOfTuples(count);

    // Beside `solved`, and for the same reason: a downstream reader should not
    // have to infer how a point reached its answer. A recovered point is a real
    // measurement with its own correlation, and this says which route it took.
    vtkNew<vtkUnsignedCharArray> recovered;
    recovered->SetName("recovered_on_second_pass");
    recovered->SetNumberOfComponents(1);
    recovered->SetNumberOfTuples(count);

    // In pixels of a match, which with two cameras is not a displacement.
    auto noiseFloor = namedArray(twoCameras ? "match_noise_floor_px" : "displacement_noise_floor", 1, count);
    auto conditioning = namedArray("match_conditioning", 1, count);
    auto clipped = namedArray("subset_clipped_share", 1, count);
    auto measuredShare = namedArray("measured_share", 1, count);
    auto changedShare = namedArray("changed_share", 1, count);

    const bool withStrain = result.strainRequested;
    auto exx = namedArray("strain_exx", 1, count);
    auto eyy = namedArray("strain_eyy", 1, count);
    auto exy = namedArray("strain_exy", 1, count);
    auto reach = namedArray("strain_fit_reach_px", 1, count);

    // Two cameras: how sure each component is, how well the sights met, and the
    // pixel of the left reference photograph, to lay the field back over it.
    auto sigma = namedArray("displacement_sigma", 3, count);
    auto mismatch = namedArray("camera_mismatch_px", 1, count);
    auto leftPixel = namedArray("reference_px", 2, count);

    for (vtkIdType i = 0; i < count; i++) {
        const CorrelationPoint &point = result.points.at(mesh.pointSource.at(int(i)));

        // Not-a-number where nothing was measured, never zero. A field of
        // zeros is a perfectly good blue region in any viewer, and there is no
        // way for a reader to tell it from a real measurement of no movement.
        const bool has = point.converged;
        displacement->SetTuple3(i, has ? point.u : nothing,
                                has ? point.v : nothing, 0.f);
        magnitude->SetTuple1(i, has ? float(std::hypot(point.u, point.v)) : nothing);
        if (twoCameras) {
            const SpaceReading &space = point.space;
            const bool sure = has && space.sigma() > 0.f;
            displacement->SetTuple3(i, has ? space.dx : nothing, has ? space.dy : nothing,
                                    has ? space.dz : nothing);
            magnitude->SetTuple1(i, has ? space.movement() : nothing);
            sigma->SetTuple3(i, sure ? space.sigmaX : nothing, sure ? space.sigmaY : nothing,
                             sure ? space.sigmaZ : nothing);
            mismatch->SetTuple1(i, has ? space.mismatch : nothing);
            leftPixel->SetTuple2(i, point.x, point.y);
        }
        // The engine reports a failure as a negative code in this same field,
        // so a rejected point's zncc is a status rather than a correlation.
        zncc->SetTuple1(i, has ? point.zncc : nothing);
        solved->SetTuple1(i, has ? 1 : 0);
        recovered->SetTuple1(i, point.recovered ? 1 : 0);

        // Zero is the flattering reading for both of these -- a perfect
        // measurement, a perfectly sharp cost -- so an unestablished one is
        // not-a-number like every other value nobody measured.
        noiseFloor->SetTuple1(i, point.noiseFloorMeasured ? point.noiseFloor : nothing);
        conditioning->SetTuple1(i,
                                point.conditioningMeasured ? point.conditioning : nothing);
        // A property of the reference subset, so it is there for every point
        // attempted, failed ones included: a hole over glare is explained by it.
        clipped->SetTuple1(i, point.clippedShareMeasured ? point.clippedShare : nothing);
        // Of every point attempted: a point refused for too little ground beside
        // a cut is explained by it.
        measuredShare->SetTuple1(i, point.validShare);
        changedShare->SetTuple1(i, point.changedShare);

        if (withStrain) {
            const bool fitted = point.strainFitted;
            exx->SetTuple1(i, fitted ? point.exx : nothing);
            eyy->SetTuple1(i, fitted ? point.eyy : nothing);
            exy->SetTuple1(i, fitted ? point.exy : nothing);
            reach->SetTuple1(i, fitted ? point.strainReach : nothing);
        }
    }

    grid->GetPointData()->AddArray(displacement);
    grid->GetPointData()->AddArray(magnitude);
    grid->GetPointData()->AddArray(zncc);
    grid->GetPointData()->AddArray(solved);
    grid->GetPointData()->AddArray(recovered);
    grid->GetPointData()->AddArray(noiseFloor);
    if (!twoCameras) {
        auto expected = namedArray("displacement_expected_error", 1, count);
        for (int i = 0; i < count; i++) {
            const CorrelationPoint &point = result.points.at(mesh.pointSource.at(i));
            expected->SetTuple1(i, point.converged && point.expectedError >= 0.f ? point.expectedError : nothing);
        }
        grid->GetPointData()->AddArray(expected);
    } else {
        auto expected = namedArray("displacement_expected_error", 3, count);
        for (int i = 0; i < count; i++) {
            const CorrelationPoint &point = result.points.at(mesh.pointSource.at(i));
            const SpaceReading &space = point.space;
            const bool known = point.converged && space.error() >= 0.f;
            expected->SetTuple3(i, known ? space.errorX : nothing, known ? space.errorY : nothing,
                                known ? space.errorZ : nothing);
        }
        grid->GetPointData()->AddArray(expected);
    }
    grid->GetPointData()->AddArray(conditioning);
    grid->GetPointData()->AddArray(clipped);
    grid->GetPointData()->AddArray(measuredShare);
    if (result.changeLookedFor)
        grid->GetPointData()->AddArray(changedShare);
    if (twoCameras) {
        grid->GetPointData()->AddArray(sigma);
        grid->GetPointData()->AddArray(mismatch);
        grid->GetPointData()->AddArray(leftPixel);
    }
    grid->GetPointData()->SetVectors(displacement);
    grid->GetPointData()->SetScalars(magnitude);

    // Absent rather than present and empty when strain was never asked for. An
    // all-not-a-number strain array reads as a measurement that failed
    // everywhere, which is a far more alarming statement than "not attempted".
    if (withStrain) {
        grid->GetPointData()->AddArray(exx);
        grid->GetPointData()->AddArray(eyy);
        grid->GetPointData()->AddArray(exy);
        grid->GetPointData()->AddArray(reach);
        auto expected = namedArray("strain_expected_error", 1, count);
        for (int i = 0; i < count; i++) {
            const CorrelationPoint &point = result.points.at(mesh.pointSource.at(i));
            expected->SetTuple1(i, point.strainFitted && point.strainError >= 0.f ? point.strainError : nothing);
        }
        grid->GetPointData()->AddArray(expected);
        if (flattening(result).looked > 0) {
            auto lost = namedArray("strain_flattened", 1, count);
            for (int i = 0; i < count; i++) {
                const CorrelationPoint &point = result.points.at(mesh.pointSource.at(i));
                lost->SetTuple1(i, point.strainFitted && point.strainFlattened >= 0.f ? point.strainFlattened : nothing);
            }
            grid->GetPointData()->AddArray(lost);
        }
    }

    // --- how it was made ----------------------------------------------------
    state(grid, "producer",
          QObject::tr("SurView DIC %1").arg(provenance.applicationVersion));
    state(grid, "engine",
          QObject::tr("OpenCorr, katalystnord fork, pinned at %1")
              .arg(provenance.enginePin));

    // ⚑ The frame, stated because no mesh viewer assumes it. SurView's y runs
    // DOWNWARD, matching the image's own row order; a reader that assumes y up
    // draws the field mirrored against the photograph and cannot tell, because
    // the picture is plausible either way.
    state(grid, "coordinate_frame",
          twoCameras ? spaceStatement()
                     : QObject::tr("Reference image pixels: x right, y down, origin at the "
                                   "top-left pixel center. Displacement u and v are in the "
                                   "same frame, so a positive v is movement DOWN the image."));

    state(grid, "reference_image", provenance.reference.filePath);
    state(grid, "reference_image_sha256", provenance.reference.sha256);
    state(grid, "target_image", provenance.target.filePath);
    state(grid, "target_image_sha256", provenance.target.sha256);
    if (result.visit.isUsed()) {
        state(grid, "visit", visitReport(result).join(QLatin1Char(' ')));
        for (const auto &[name, all] : {std::pair("reference_visit_images", &provenance.referencePhotographs),
                                        std::pair("visit_images", &provenance.photographs),
                                        std::pair("right_reference_visit_images", &provenance.rightReferencePhotographs),
                                        std::pair("right_visit_images", &provenance.rightPhotographs)}) {
            if (all->isEmpty())
                continue;
            stateAll(grid, name, *all, &ImageRecord::filePath);
            stateAll(grid, (std::string(name) + "_sha256").c_str(), *all, &ImageRecord::sha256);
        }
        auto scatter = namedArray("repeat_scatter", 1, count);
        for (int i = 0; i < count; i++) {
            const float its = result.points.at(mesh.pointSource.at(i)).repeatScatter;
            scatter->SetTuple1(i, its >= 0.f ? its : nothing);
        }
        grid->GetPointData()->AddArray(scatter);
    }
    if (result.twoCameras.carried) {
        stateAll(grid, "reference_state_images", provenance.referencePhotographs, &ImageRecord::filePath);
        stateAll(grid, "reference_state_images_sha256", provenance.referencePhotographs, &ImageRecord::sha256);
        stateAll(grid, "state_images", provenance.photographs, &ImageRecord::filePath);
        stateAll(grid, "state_images_sha256", provenance.photographs, &ImageRecord::sha256);
        state(grid, "calibration_board", provenance.boardPath);
        state(grid, "calibration_board_sha256", provenance.boardSha256);
        state(grid, "calibration_board_check_lengths_mm",
              QObject::tr("%1 and %2, as measured on it").arg(provenance.checkLengthX, 0, 'g', 9).arg(provenance.checkLengthY, 0, 'g', 9));
        state(grid, "one_camera", twoCameraReport(result).join(QLatin1Char(' ')));
        if (result.twoCameras.sides > 1) {
            stateInt(grid, "side", result.twoCameras.side + 1);
            stateInt(grid, "sides", result.twoCameras.sides);
            vtkNew<vtkDoubleArray> to;
            to->SetName("side_to_first_side");
            to->SetNumberOfComponents(12);
            to->InsertNextTuple(result.twoCameras.toFirst.data());
            grid->GetFieldData()->AddArray(to);
        }
    } else if (twoCameras) {
        state(grid, "right_reference_image", provenance.rightReference.filePath);
        state(grid, "right_reference_image_sha256", provenance.rightReference.sha256);
        state(grid, "right_target_image", provenance.rightTarget.filePath);
        state(grid, "right_target_image_sha256", provenance.rightTarget.sha256);
        state(grid, "camera_calibration", provenance.calibrationPath);
        state(grid, "camera_calibration_sha256", provenance.calibrationSha256);
        state(grid, "two_cameras", twoCameraReport(result).join(QLatin1Char(' ')));
        if (const CamerasMoved &now = result.twoCameras.cameras; now.isValid()) {
            if (now.bySpeckle) {
                stateFloat(grid, "cameras_turned_strain_uncertain", result.twoCameras.stretchUncertain);
                if (now.apart > 0)
                    stateFloat(grid, "cameras_apart", now.apart);
            } else
                stateInt(grid, "still_ground_places", now.used);
            vtkNew<vtkDoubleArray> places;
            places->SetName("cameras_now");
            places->SetNumberOfComponents(6);
            for (const CameraPlace *place : {&now.left, &now.right}) {
                double six[6];
                std::copy_n(place->turn, 3, six);
                std::copy_n(place->shift, 3, six + 3);
                places->InsertNextTuple(six);
            }
            grid->GetFieldData()->AddArray(places);
        }
    }
    if (twoCameras) {
        // Where the axes lie in the reference image's camera's frame: x right, y down, z away.
        const SpecimenAxes &axes = result.twoCameras.axes;
        for (const auto &[name, value] : {std::pair("specimen_origin_mm", axes.origin), std::pair("specimen_x", axes.x),
                                          std::pair("specimen_y", axes.y), std::pair("specimen_z", axes.z)}) {
            vtkNew<vtkDoubleArray> array;
            array->SetName(name);
            array->SetNumberOfComponents(3);
            array->InsertNextTuple(value);
            grid->GetFieldData()->AddArray(array);
        }
    }

    const CorrelationSettings &settings = provenance.settings;
    state(grid, "correlation",
          QObject::tr("%1, shape order %2, subset radius %3 px, grid step %4 px, "
                      "up to %5 iterations, convergence %6")
              .arg(solverDisplayName(settings.solver))
              .arg(settings.shapeOrder)
              .arg(settings.subsetRadius)
              .arg(settings.gridStep)
              .arg(settings.maxIterations)
              .arg(settings.convergence));

    state(grid, "region_of_interest",
          result.restrictedToRoi
              ? QObject::tr("%1. Points outside it were never measured.")
                    .arg(regionSummary(result.roi))
              : QObject::tr("None: the whole image was measured."));

    state(grid, "strain",
          withStrain
              ? QObject::tr("%1, fitted over a %2 px subregion from at least %3 "
                            "points, excluding any point correlating below %4. "
                            "Fitted at %5 of %6 points. ")
                        .arg(strainMeasureName(result.strainMeasure))
                        .arg(result.strainRadius, 0, 'g', 4)
                        .arg(settings.strainMinPoints)
                        .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2)
                        .arg(result.strainFitted)
                        .arg(result.total())
                    + strainReachStatement()
              : QObject::tr("Not fitted."));

    // How far the values are averaged across the specimen: the other half of
    // the trade the noise floor below reports, and the half a file read
    // outside the application would otherwise never mention.
    state(grid, "spatial_resolution", averagingStatement(result, settings));

    // Named in the terms the literature uses, so a stranger can look these up
    // rather than infer them from an array name, and qualified in the same
    // breath: an exported reliability figure read as a total error bar is worse
    // than none at all.
    state(grid, "reliability",
          QObject::tr(
              "%6 is DIC's sigma, in pixels: the finest "
              "displacement each subset's speckle can resolve against an "
              "estimated image noise of %1 gray levels. It is a lower bound on "
              "error, not a total error bar, and is computed from the reference "
              "image alone. match_conditioning is DIC's beta, dimensionless: "
              "how sharply the correlation cost rises around the solution "
              "found, relative within this run only. Larger is worse in both. "
              "Established at %2 of %3 solved points; %4 solved point(s) had a "
              "cost too flat to probe. subset_clipped_share is the share, 0 to "
              "1, of each subset's reference pixels at the darkest or brightest "
              "value the reference image holds, where the camera recorded "
              "nothing; %5 solved point(s) are more than half clipped.")
              .arg(result.referenceNoise, 0, 'g', 4)
              .arg(result.noiseFloorMeasured)
              .arg(result.converged)
              .arg(result.conditioningUnusable)
              .arg(result.mostlyClipped)
              .arg(twoCameras ? QStringLiteral("match_noise_floor_px") : QStringLiteral("displacement_noise_floor"))
              + QLatin1Char(' ')
              + (twoCameras ? movementErrorStatement(QStringLiteral("displacement_expected_error"))
                            : expectedErrorStatement(QStringLiteral("displacement_expected_error")))
              + (withStrain ? QLatin1Char(' ') + strainErrorStatement() : QString()));

    state(grid, "masking", maskingStatement(result));
    if (result.changeLookedFor)
        state(grid, "changed_pattern", changedPatternStatement(result));
    if (result.lightLookedFor)
        state(grid, "changed_light", changedLightStatement(result));
    if (result.cracksLookedFor)
        state(grid, "movement_jumps", crackStatement(result));
    state(grid, "frame_time", frameTimeStatement(provenance));
    // The same names for both, since either can be known without the other.
    for (const auto &[image, force] : {std::pair("frame", provenance.force),
                                       std::pair("reference", provenance.referenceForce)}) {
        const std::string name = std::string(image) + "_force";
        state(grid, name.c_str(), forceStatement(force, provenance));
        if (!force.known)
            continue;
        stateFloat(grid, (name + "_N").c_str(), force.newtons);
        state(grid, (name + "_source").c_str(), provenance.forceSourceKey);
        if (!provenance.forceJoinKey.isEmpty()) {
            state(grid, (name + "_join").c_str(), provenance.forceJoinKey);
            state(grid, (name + "_record").c_str(), provenance.forceRecord);
        }
    }
    // Absent rather than "none": a file with no scale is in pixels, which
    // coordinate_frame already says.
    if (const ScaleGiven given = scaleGiven(provenance); given.mmPerPixel > 0.0) {
        stateFloat(grid, "mm_per_px", given.mmPerPixel);
        state(grid, "scale_source", given.statement);
    }
    if (!provenance.landmarks.isEmpty()) {
        vtkNew<vtkStringArray> names;
        names->SetName("landmark_names");
        vtkNew<vtkFloatArray> places;
        places->SetName("landmark_px");
        places->SetNumberOfComponents(2);
        for (const Landmark &mark : provenance.landmarks) {
            names->InsertNextValue(mark.name.toUtf8().constData());
            places->InsertNextTuple2(mark.x, mark.y);
        }
        grid->GetFieldData()->AddArray(names);
        grid->GetFieldData()->AddArray(places);
        if (twoCameras) {
            // Where each lies on the specimen; nothing where the ground around
            // it was not measured, as at the middle of a hole.
            vtkNew<vtkFloatArray> inSpace;
            inSpace->SetName("landmark_mm");
            inSpace->SetNumberOfComponents(3);
            for (const Landmark &mark : provenance.landmarks) {
                const FieldSample at = sampleFieldAt(result, mark.x, mark.y);
                if (at.inSpace)
                    inSpace->InsertNextTuple3(at.x, at.y, at.z);
                else
                    inSpace->InsertNextTuple3(nothing, nothing, nothing);
            }
            grid->GetFieldData()->AddArray(inSpace);
        }
    }

    // How a target from a separate session was brought onto the reference, and
    // on what; or that it was not (core/SessionAlignment.h).
    state(grid, "session_alignment", alignmentStatement(result.alignment));

    state(grid, "result",
          QObject::tr("%1 of %2 points solved in %3 s%4. Values that were not "
                      "measured are written as not-a-number, never as zero.")
              .arg(result.converged)
              .arg(result.total())
              .arg(result.secondsElapsed, 0, 'f', 2)
              .arg(result.cancelled ? QObject::tr(", run stopped early")
                                    : QString())
              + (count < result.points.size()
                     ? QObject::tr(" %1 point(s) were never located on the reference and have no "
                                   "position, so they are not in this file.")
                           .arg(result.points.size() - count)
                     : QString()));

    // --- the same, for a program --------------------------------------------
    stateInt(grid, "format_version", kFormatVersion);
    state(grid, "coordinates", twoCameras ? QStringLiteral("specimen_mm") : QStringLiteral("reference_px_y_down"));
    stateInt(grid, "subset_radius_px", settings.subsetRadius);
    stateInt(grid, "grid_step_px", settings.gridStep);
    if (provenance.frame > 0)
        stateInt(grid, "frame", provenance.frame);
    if (provenance.time.known) {
        // Double, unlike the rest: a test of days timed to the millisecond is
        // more digits than a float holds.
        vtkNew<vtkDoubleArray> seconds;
        seconds->SetName("frame_time_s");
        seconds->InsertNextValue(provenance.time.seconds);
        grid->GetFieldData()->AddArray(seconds);
        state(grid, "frame_time_source", frameTimeSourceKey(provenance.timeSource));
    }
    // Absent when strain was not fitted, like the arrays they describe.
    if (withStrain) {
        state(grid, "strain_measure", strainMeasureKey(result.strainMeasure));
        state(grid, "strain_shear", QStringLiteral("tensor"));
        state(grid, "strain_fit", QStringLiteral("plane"));
        stateFloat(grid, "strain_fit_radius_px", result.strainRadius);
        stateInt(grid, "strain_fit_min_points", settings.strainMinPoints);
        stateFloat(grid, "strain_fit_zncc_floor", double(kStrainFitCorrelationFloor));
    }

    return writeGrid(path, grid);
}

QString writeSidesVtu(const QString &path, const QVector<CorrelationResult> &sides, const FieldProvenance &provenance)
{
    int count = 0;
    for (const CorrelationResult &side : sides)
        count += int(buildFieldMesh(side).pointSource.size());
    if (count == 0)
        return QObject::tr("There is no measured field to write to %1. Run a correlation first.").arg(QFileInfo(path).fileName());
    const float nothing = std::numeric_limits<float>::quiet_NaN();
    const bool withStrain = sides.first().strainRequested;

    vtkNew<vtkUnstructuredGrid> grid;
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    auto displacement = namedArray("displacement", 3, count), magnitude = namedArray("displacement_magnitude", 1, count);
    auto zncc = namedArray("zncc", 1, count);
    auto exx = namedArray("strain_exx", 1, count), eyy = namedArray("strain_eyy", 1, count), exy = namedArray("strain_exy", 1, count);
    vtkNew<vtkUnsignedCharArray> solved, whose;
    solved->SetName("solved");
    solved->SetNumberOfTuples(count);
    whose->SetName("side");
    whose->SetNumberOfTuples(count);

    vtkIdType i = 0;
    for (const CorrelationResult &side : sides) {
        const FieldMesh mesh = buildFieldMesh(side);
        const std::array<double, 12> &to = side.twoCameras.toFirst;
        // ⚑ One that looks along x has strain along an x of its own, which would stand here as if it were the others'.
        const bool strain = side.twoCameras.sharesX();
        const vtkIdType start = i;
        for (int source : mesh.pointSource) {
            const CorrelationPoint &point = side.points.at(source);
            const SpaceReading &s = point.space;
            const bool has = point.converged;
            double at[3], by[3];
            for (int k = 0; k < 3; k++) {
                by[k] = to[size_t(3 * k)] * s.dx + to[size_t(3 * k + 1)] * s.dy + to[size_t(3 * k + 2)] * s.dz;
                at[k] = to[size_t(3 * k)] * s.x + to[size_t(3 * k + 1)] * s.y + to[size_t(3 * k + 2)] * s.z + to[size_t(9 + k)];
            }
            points->InsertNextPoint(at);
            displacement->SetTuple3(i, has ? by[0] : nothing, has ? by[1] : nothing, has ? by[2] : nothing);
            magnitude->SetTuple1(i, has ? s.movement() : nothing);
            zncc->SetTuple1(i, has ? point.zncc : nothing);
            solved->SetValue(i, has ? 1 : 0);
            whose->SetValue(i, static_cast<unsigned char>(side.twoCameras.side + 1));
            exx->SetTuple1(i, strain && point.strainFitted ? point.exx : nothing);
            eyy->SetTuple1(i, strain && point.strainFitted ? point.eyy : nothing);
            exy->SetTuple1(i, strain && point.strainFitted ? point.exy : nothing);
            i++;
        }
        for (const FieldMeshQuad &quad : mesh.quads) {
            const vtkIdType corners[4] = {start + quad.a, start + quad.b, start + quad.c, start + quad.d};
            cells->InsertNextCell(4, corners);
        }
    }
    grid->SetPoints(points);
    grid->SetCells(VTK_QUAD, cells);
    for (vtkDataArray *array : std::initializer_list<vtkDataArray *>{displacement, magnitude, zncc, solved, whose})
        grid->GetPointData()->AddArray(array);
    if (withStrain)
        for (vtkDataArray *array : std::initializer_list<vtkDataArray *>{exx, eyy, exy})
            grid->GetPointData()->AddArray(array);
    grid->GetPointData()->SetVectors(displacement);
    grid->GetPointData()->SetScalars(magnitude);

    state(grid, "software", QObject::tr("SurView DIC %1").arg(provenance.applicationVersion));
    state(grid, "engine", QObject::tr("OpenCorr, katalystnord fork, pinned at %1").arg(provenance.enginePin));
    stateInt(grid, "format_version", kFormatVersion);
    stateInt(grid, "sides", sides.first().twoCameras.sides);
    stateInt(grid, "frame", provenance.frame);
    state(grid, "coordinates", QStringLiteral("first_side_mm"));
    state(grid, "coordinate_frame",
          QObject::tr("All sides together, places and displacements in millimeters along the first side's axes. Strain is of the surface "
                      "where each point lies, x being the same direction on all sides; a side that looks along x has none here. How sure it is, and how it was measured, is in "
                      "the file of each side."));
    state(grid, "target_image", provenance.target.filePath);
    state(grid, "target_image_sha256", provenance.target.sha256);
    if (provenance.time.known)
        state(grid, "frame_time", frameTimeStatement(provenance));
    if (provenance.force.known)
        state(grid, "force", forceStatement(provenance.force, provenance));
    return writeGrid(path, grid);
}

QString writeSeriesPvd(const QString &path, const QVector<SeriesFile> &files,
                       const QString &note)
{
    const QString name = QFileInfo(path).fileName();
    // Written whole or not at all: a collection cut short opens as a shorter test.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return QObject::tr("Could not write %1: %2.").arg(name, file.errorString());

    QXmlStreamWriter xml(&file);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    // An XML comment cannot hold two dashes in a row, and a file name can.
    QString safe = note;
    while (safe.contains(QStringLiteral("--")))
        safe.replace(QStringLiteral("--"), QStringLiteral("- -"));
    xml.writeComment(QLatin1Char(' ') + safe + QLatin1Char(' '));
    xml.writeStartElement(QStringLiteral("VTKFile"));
    xml.writeAttribute(QStringLiteral("type"), QStringLiteral("Collection"));
    xml.writeAttribute(QStringLiteral("version"), QStringLiteral("0.1"));
    xml.writeStartElement(QStringLiteral("Collection"));
    for (const SeriesFile &entry : files) {
        xml.writeEmptyElement(QStringLiteral("DataSet"));
        xml.writeAttribute(QStringLiteral("timestep"),
                           QString::number(entry.timestep, 'g', 15));
        xml.writeAttribute(QStringLiteral("part"), QStringLiteral("0"));
        xml.writeAttribute(QStringLiteral("file"), entry.fileName);
    }
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndDocument();

    if (xml.hasError() || !file.commit())
        return QObject::tr("Could not finish writing %1: %2.").arg(name, file.errorString());
    return QString();
}

QString writeFieldCsv(const QString &path, const CorrelationResult &result,
                      const FieldProvenance &provenance)
{
    const QString name = QFileInfo(path).fileName();

    // Refused rather than written empty, for the same reason the .vtu is: an
    // empty export succeeds, and the emptiness is discovered somewhere else.
    if (result.points.isEmpty()) {
        return QObject::tr("There is no measured field to write to %1. Run a "
                           "correlation first.")
            .arg(name);
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return QObject::tr("Could not write %1: %2.")
            .arg(name, file.errorString());
    }

    QTextStream out(&file);
    // A comma-separated file whose decimal separator is a comma is a file
    // nothing can read.
    out.setLocale(QLocale::c());

    const bool withStrain = result.strainRequested;

    // --- how it was made, and how to read it --------------------------------
    csvNote(out, QObject::tr("SurView DIC %1 - measured displacement field")
                     .arg(provenance.applicationVersion));
    csvNote(out, QObject::tr("An EMPTY cell means the quantity was not measured "
                             "at that point. It is never a zero: a zero here "
                             "would read as a real measurement of no movement, "
                             "and nothing downstream could tell the two apart."));
    csvNote(out, QObject::tr("Coordinates are reference image pixels: x right, "
                             "y down, origin at the top-left pixel center. "
                             "Displacement u and v are in the same frame, so a "
                             "positive v is movement DOWN the image."));
    const bool twoCameras = result.twoCameras.used;
    if (twoCameras) {
        csvNote(out, QObject::tr("The columns in mm: %1").arg(spaceStatement()));
        for (const QString &line : twoCameraReport(result))
            csvNote(out, line);
    }
    if (result.visit.isUsed()) {
        for (const QString &line : visitReport(result))
            csvNote(out, line);
        for (const auto &[what, all] : {std::pair(QObject::tr("photograph of the reference visit"), &provenance.referencePhotographs),
                                        std::pair(QObject::tr("photograph of this visit"), &provenance.photographs),
                                        std::pair(QObject::tr("right photograph of the reference visit"), &provenance.rightReferencePhotographs),
                                        std::pair(QObject::tr("right photograph of this visit"), &provenance.rightPhotographs)})
            for (const ImageRecord &photo : *all)
                csvNote(out, QObject::tr("%1: %2, sha256 %3").arg(what, photo.filePath, photo.sha256));
    }
    if (result.twoCameras.carried) {
        if (result.twoCameras.sides > 1) {
            QStringList to;
            for (double one : result.twoCameras.toFirst)
                to << QString::number(one, 'g', 9);
            csvNote(out, QObject::tr("from this side's axes to the first side's: turn, row by row, then shift in mm: %1").arg(to.join(QLatin1Char(' '))));
        }
        for (const auto &[what, all] : {std::pair(QObject::tr("the first state"), &provenance.referencePhotographs),
                                        std::pair(QObject::tr("this state"), &provenance.photographs)})
            for (const ImageRecord &photo : *all)
                csvNote(out, QObject::tr("photograph of %1: %2, sha256 %3").arg(what, photo.filePath, photo.sha256));
        csvNote(out, QObject::tr("calibration board: %1").arg(provenance.boardPath));
        csvNote(out, QObject::tr("calibration board sha256: %1").arg(provenance.boardSha256));
        csvNote(out, QObject::tr("its check lengths as measured, mm: %1 and %2").arg(provenance.checkLengthX, 0, 'g', 9).arg(provenance.checkLengthY, 0, 'g', 9));
    } else if (twoCameras) {
        csvNote(out, QObject::tr("camera calibration: %1").arg(provenance.calibrationPath));
        csvNote(out, QObject::tr("camera calibration sha256: %1").arg(provenance.calibrationSha256));
        csvNote(out, QObject::tr("right reference image: %1").arg(provenance.rightReference.filePath));
        csvNote(out, QObject::tr("right reference image sha256: %1").arg(provenance.rightReference.sha256));
        csvNote(out, QObject::tr("right target image: %1").arg(provenance.rightTarget.filePath));
        csvNote(out, QObject::tr("right target image sha256: %1").arg(provenance.rightTarget.sha256));
    }
    csvNote(out, QObject::tr("engine: OpenCorr, katalystnord fork, pinned at %1")
                     .arg(provenance.enginePin));
    csvNote(out, QObject::tr("reference image: %1")
                     .arg(provenance.reference.filePath));
    csvNote(out, QObject::tr("reference image sha256: %1")
                     .arg(provenance.reference.sha256));
    csvNote(out, QObject::tr("target image: %1").arg(provenance.target.filePath));
    csvNote(out, QObject::tr("target image sha256: %1")
                     .arg(provenance.target.sha256));

    const CorrelationSettings &settings = provenance.settings;
    csvNote(out, QObject::tr("correlation: %1, shape order %2, subset radius %3 "
                             "px, grid step %4 px, up to %5 iterations, "
                             "convergence %6")
                     .arg(solverDisplayName(settings.solver))
                     .arg(settings.shapeOrder)
                     .arg(settings.subsetRadius)
                     .arg(settings.gridStep)
                     .arg(settings.maxIterations)
                     .arg(settings.convergence));
    csvNote(out, result.restrictedToRoi
                     ? QObject::tr("region of interest: %1. Points outside it "
                                   "were never measured.")
                           .arg(regionSummary(result.roi))
                     : QObject::tr("region of interest: none, the whole image "
                                   "was measured."));
    csvNote(out, withStrain
                     ? QObject::tr("strain: %1, fitted over a %2 px subregion "
                                   "from at least %3 points, excluding any "
                                   "point correlating below %4. Fitted at %5 of "
                                   "%6 points. Strain is FITTED from the "
                                   "neighbors of a point, not measured at it. ")
                               .arg(strainMeasureName(result.strainMeasure))
                               .arg(result.strainRadius, 0, 'g', 4)
                               .arg(settings.strainMinPoints)
                               .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2)
                               .arg(result.strainFitted)
                               .arg(result.total())
                           + strainReachStatement()
                     : QObject::tr("strain: not fitted."));
    csvNote(out, QObject::tr("spatial resolution: %1")
                     .arg(averagingStatement(result, settings)));
    csvNote(out, QObject::tr("noise_floor_px is DIC's sigma: the finest "
                             "displacement each subset's speckle can resolve "
                             "against an estimated image noise of %1 gray "
                             "levels. A lower bound on error, not a total error "
                             "bar, computed from the reference image alone. "
                             "match_conditioning is DIC's beta, dimensionless: "
                             "how sharply the correlation cost rises around the "
                             "solution found, comparable within this run only. "
                             "Larger is worse in both. clipped_share is the "
                             "share, 0 to 1, of each subset's reference pixels "
                             "at the darkest or brightest value the reference "
                             "image holds, where the camera recorded nothing; "
                             "%2 solved point(s) are more than half clipped.")
                     .arg(result.referenceNoise, 0, 'g', 4)
                     .arg(result.mostlyClipped));
    csvNote(out, twoCameras ? movementErrorStatement(QStringLiteral("error_dx_mm, error_dy_mm and error_dz_mm"))
                            : expectedErrorStatement(QStringLiteral("expected_error_px")));
    if (withStrain)
        csvNote(out, strainErrorStatement());
    csvNote(out, QObject::tr("masking: %1").arg(maskingStatement(result)));
    if (result.changeLookedFor)
        csvNote(out, QObject::tr("changed pattern: %1").arg(changedPatternStatement(result)));
    if (result.lightLookedFor)
        csvNote(out, QObject::tr("changed light: %1").arg(changedLightStatement(result)));
    if (result.cracksLookedFor)
        csvNote(out, QObject::tr("movement jumps: %1").arg(crackStatement(result)));
    if (provenance.frame > 0)
        csvNote(out, QObject::tr("frame: %1").arg(provenance.frame));
    csvNote(out, QObject::tr("frame time: %1").arg(frameTimeStatement(provenance)));
    csvNote(out, QObject::tr("frame force: %1").arg(forceStatement(provenance.force, provenance)));
    csvNote(out, QObject::tr("reference image force: %1")
                     .arg(forceStatement(provenance.referenceForce, provenance)));
    if (const ScaleGiven given = scaleGiven(provenance); given.mmPerPixel > 0.0) {
        csvNote(out, QObject::tr("scale: %1 mm per px. %2")
                         .arg(given.mmPerPixel, 0, 'g', 9)
                         .arg(given.statement));
    }
    if (!provenance.landmarks.isEmpty())
        csvNote(out, QObject::tr("landmarks, x and y in px: %1").arg(landmarkStatement(provenance)));
    csvNote(out, QObject::tr("session alignment: %1")
                     .arg(alignmentStatement(result.alignment)));
    csvNote(out, QObject::tr("%1 of %2 attempted points solved.")
                     .arg(result.converged)
                     .arg(result.total()));

    // --- the columns --------------------------------------------------------
    QStringList columns{QStringLiteral("x_px"),
                        QStringLiteral("y_px"),
                        QStringLiteral("u_px"),
                        QStringLiteral("v_px"),
                        QStringLiteral("magnitude_px"),
                        QStringLiteral("zncc"),
                        QStringLiteral("solved"),
                        QStringLiteral("recovered_on_second_pass"),
                        QStringLiteral("rejection"),
                        QStringLiteral("noise_floor_px"),
                        QStringLiteral("match_conditioning"),
                        QStringLiteral("clipped_share"),
                        QStringLiteral("measured_share")};
    if (result.changeLookedFor)
        columns << QStringLiteral("changed_share");
    if (result.visit.isUsed())
        columns << QStringLiteral("repeat_scatter");
    // Absent rather than present and empty when strain was never asked for. A
    // column of empty strain cells reads as a fit that failed everywhere, which
    // is a far more alarming statement than "not attempted" -- the same
    // distinction the .vtu makes by omitting the arrays.
    if (withStrain) {
        columns << QStringLiteral("exx") << QStringLiteral("eyy")
                << QStringLiteral("exy") << QStringLiteral("strain_fit_reach_px")
                << QStringLiteral("strain_expected_error") << QStringLiteral("strain_flattened");
    }
    if (!twoCameras)
        columns << QStringLiteral("expected_error_px");
    if (twoCameras) {
        for (const char *name : {"x_mm", "y_mm", "z_mm", "dx_mm", "dy_mm", "dz_mm", "movement_mm", "sigma_dx_mm",
                                 "sigma_dy_mm", "sigma_dz_mm", "camera_mismatch_px", "error_dx_mm", "error_dy_mm",
                                 "error_dz_mm"})
            columns << QString::fromLatin1(name);
    }
    out << columns.join(QLatin1Char(',')) << '\n';

    // --- one row per point the run ATTEMPTED --------------------------------
    // Attempted, not solved: the grid the run set out to measure is part of
    // what happened, and a difficult specimen must not export as a smaller one.
    for (const CorrelationPoint &point : result.points) {
        const bool has = point.converged;
        QStringList row;
        row << csvValue(true, double(point.x))
            << csvValue(true, double(point.y))
            << csvValue(has, double(point.u))
            << csvValue(has, double(point.v))
            << csvValue(has, std::hypot(double(point.u), double(point.v)))
            // The engine reports a failure as a negative code in this same
            // field, so a rejected point's zncc is a status rather than a
            // correlation and must not land in a column anyone will average.
            << csvValue(has, double(point.zncc))
            << (has ? QStringLiteral("1") : QStringLiteral("0"))
            << (point.recovered ? QStringLiteral("1") : QStringLiteral("0"))
            // Stated outright rather than inferred from the holes: a row of
            // empty cells could as easily be a bug in this writer as a point
            // the solver refused.
            << csvQuoted(has ? QString() : point.failureReason)
            // Zero is the FLATTERING reading for both of these -- a perfect
            // measurement, a perfectly sharp cost -- so an unestablished one is
            // empty like everything else nobody measured.
            << csvValue(point.noiseFloorMeasured, double(point.noiseFloor))
            << csvValue(point.conditioningMeasured, double(point.conditioning))
            << csvValue(point.clippedShareMeasured, double(point.clippedShare))
            << csvValue(true, double(point.validShare));
        if (result.changeLookedFor)
            row << csvValue(true, double(point.changedShare));
        if (result.visit.isUsed())
            row << csvValue(point.repeatScatter >= 0.f, double(point.repeatScatter));

        if (withStrain) {
            row << csvValue(point.strainFitted, double(point.exx))
                << csvValue(point.strainFitted, double(point.eyy))
                << csvValue(point.strainFitted, double(point.exy))
                << csvValue(point.strainFitted, double(point.strainReach))
                << csvValue(point.strainFitted && point.strainError >= 0.f, double(point.strainError))
                << csvValue(point.strainFitted && point.strainFlattened >= 0.f, double(point.strainFlattened));
        }
        if (!twoCameras)
            row << csvValue(has && point.expectedError >= 0.f, double(point.expectedError));
        if (twoCameras) {
            const SpaceReading &space = point.space;
            for (float value : {space.x, space.y, space.z})
                row << csvValue(space.located, double(value));
            for (float value : {space.dx, space.dy, space.dz, space.movement()})
                row << csvValue(has, double(value));
            for (float value : {space.sigmaX, space.sigmaY, space.sigmaZ})
                row << csvValue(has && space.sigma() > 0.f, double(value));
            row << csvValue(has, double(space.mismatch));
            for (float value : {space.errorX, space.errorY, space.errorZ})
                row << csvValue(has && space.error() >= 0.f, double(value));
        }
        out << row.join(QLatin1Char(',')) << '\n';
    }

    out.flush();
    if (file.error() != QFileDevice::NoError) {
        return QObject::tr("Could not finish writing %1: %2.")
            .arg(name, file.errorString());
    }
    file.close();
    return QString();
}
