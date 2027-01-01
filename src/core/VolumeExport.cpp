#include "core/VolumeExport.h"

#include "core/FieldExport.h"
#include "core/VolumeCracks.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>

#include <vtkCellType.h>
#include <vtkDoubleArray.h>
#include <vtkErrorCode.h>
#include <vtkFieldData.h>
#include <vtkFloatArray.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkStringArray.h>
#include <vtkUnsignedCharArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridWriter.h>

#include <limits>

namespace {

void state(vtkUnstructuredGrid *grid, const char *name, const QString &value)
{
    vtkNew<vtkStringArray> array;
    array->SetName(name);
    array->InsertNextValue(value.toStdString());
    grid->GetFieldData()->AddArray(array);
}

template <typename Array, typename Values>
void numbers(vtkUnstructuredGrid *grid, const char *name, const Values &values)
{
    vtkNew<Array> array;
    array->SetName(name);
    for (auto value : values)
        array->InsertNextValue(value);
    grid->GetFieldData()->AddArray(array);
}
template <typename Array, typename Value>
void number(vtkUnstructuredGrid *grid, const char *name, std::initializer_list<Value> values)
{
    numbers<Array>(grid, name, values);
}

} // namespace

QString writeVolumeResult(const QString &path, const VolumeResult &result, const VolumeProvenance &provenance)
{
    const QString name = QFileInfo(path).fileName();
    if (result.points.isEmpty())
        return QObject::tr("There is no measurement to write.");

    vtkNew<vtkUnstructuredGrid> grid;
    vtkNew<vtkPoints> places;
    vtkNew<vtkFloatArray> movement;
    movement->SetName("displacement");
    movement->SetNumberOfComponents(3);
    const auto map = [&](const char *title) {
        vtkNew<vtkFloatArray> array;
        array->SetName(title);
        grid->GetPointData()->AddArray(array);
        return grid->GetPointData()->GetArray(title);
    };
    grid->GetPointData()->AddArray(movement);
    const std::pair<const char *, VolumeChannel> names[] = {
        {"displacement_magnitude", VolumeChannel::Movement}, {"zncc", VolumeChannel::Correlation},
        {"displacement_noise_floor", VolumeChannel::Noise},
        {"displacement_expected_error", VolumeChannel::Error}, {"strain_exx", VolumeChannel::Exx},
        {"strain_eyy", VolumeChannel::Eyy}, {"strain_ezz", VolumeChannel::Ezz}, {"strain_exy", VolumeChannel::Exy},
        {"strain_eyz", VolumeChannel::Eyz}, {"strain_ezx", VolumeChannel::Ezx},
        {"strain_expected_error", VolumeChannel::StrainError}, {"strain_flattened", VolumeChannel::StrainFlattened}};
    std::vector<std::pair<vtkDataArray *, VolumeChannel>> maps;
    for (const auto &[title, channel] : names) {
        const bool strain = (channel >= VolumeChannel::Exx && channel <= VolumeChannel::Ezx) || channel == VolumeChannel::StrainError
                            || channel == VolumeChannel::StrainFlattened;
        if (!strain || result.settings.strain)
            maps.emplace_back(map(title), channel);
    }
    vtkNew<vtkUnsignedCharArray> solved, recovered;
    solved->SetName("solved");
    recovered->SetName("recovered_on_second_pass");
    for (const VolumePoint &p : result.points) {
        places->InsertNextPoint(p.x, p.y, p.z);
        const double u[3] = {volumeValue(p, VolumeChannel::U), volumeValue(p, VolumeChannel::V),
                             volumeValue(p, VolumeChannel::W)};
        movement->InsertNextTuple(u);
        for (const auto &[array, channel] : maps)
            array->InsertNextTuple1(volumeValue(p, channel, {}, result.reference.voxelShape));
        solved->InsertNextValue(p.solved);
        recovered->InsertNextValue(p.recovered);
    }
    grid->SetPoints(places);
    grid->GetPointData()->AddArray(solved);
    grid->GetPointData()->AddArray(recovered);
    if (result.settings.material.isChosen()) {
        vtkNew<vtkUnsignedCharArray> in;
        in->SetName("in_specimen");
        vtkNew<vtkFloatArray> share;
        share->SetName("cube_share");
        for (const VolumePoint &p : result.points) {
            in->InsertNextValue(!p.outside);
            share->InsertNextValue(p.share);
        }
        grid->GetPointData()->AddArray(in);
        grid->GetPointData()->AddArray(share);
    }
    if (result.settings.leaveOutChanged) {
        vtkNew<vtkFloatArray> without;
        without->SetName("changed_share");
        for (const VolumePoint &p : result.points)
            without->InsertNextValue(p.without);
        grid->GetPointData()->AddArray(without);
        number<vtkDoubleArray>(grid, "changed_material", {result.changedShare});
    }
    if (result.cracksLookedFor) {
        vtkNew<vtkFloatArray> jump;
        jump->SetName("crack_jump");
        for (const VolumePoint &p : result.points)
            jump->InsertNextValue(p.solved ? p.crackJump : std::numeric_limits<float>::quiet_NaN());
        grid->GetPointData()->AddArray(jump);
        state(grid, "cracks", result.cracks.isEmpty() ? QObject::tr("none found") : volumeCrackReport(result));
        number<vtkIntArray>(grid, "crack_count", {int(result.cracks.size())});
        vtkNew<vtkUnsignedCharArray> own;
        own->SetName("own_side_of_crack");
        for (const VolumePoint &p : result.points)
            own->InsertNextValue(p.ownSide);
        grid->GetPointData()->AddArray(own);
    }
    if (result.inSeries) {
        vtkNew<vtkIntArray> steps;
        steps->SetName("scans_between");
        for (const VolumePoint &p : result.points)
            steps->InsertNextValue(p.steps);
        grid->GetPointData()->AddArray(steps);
    }

    const auto &n = result.grid.count;
    for (int k = 0; k + 1 < n[2]; k++) {
        for (int j = 0; j + 1 < n[1]; j++) {
            for (int i = 0; i + 1 < n[0]; i++) {
                // round the bottom, then round the top in the same order
                const vtkIdType corners[8] = {
                    result.index(i, j, k), result.index(i + 1, j, k), result.index(i + 1, j + 1, k),
                    result.index(i, j + 1, k), result.index(i, j, k + 1), result.index(i + 1, j, k + 1),
                    result.index(i + 1, j + 1, k + 1), result.index(i, j + 1, k + 1)};
                grid->InsertNextCell(VTK_HEXAHEDRON, 8, corners);
            }
        }
    }

    const VolumeSettings &s = result.settings;
    state(grid, "producer", QObject::tr("SurView DIC %1").arg(provenance.applicationVersion));
    state(grid, "engine", QObject::tr("OpenCorr, katalystnord fork, pinned at %1").arg(provenance.enginePin));
    state(grid, "coordinate_frame",
          QObject::tr("Voxels of the reference volume, the first voxel's center at 0, 0, 0: x along a row, y down "
                      "the rows, z from slice to slice. Movements are along the same three."));
    state(grid, "reference_volume", result.reference.files.join(QLatin1Char('\n')));
    state(grid, "reference_volume_sha256", result.reference.sha256);
    state(grid, "target_volume", result.target.files.join(QLatin1Char('\n')));
    state(grid, "target_volume_sha256", result.target.sha256);
    state(grid, "correlation",
          QObject::tr("ICGN, first order, on cubes of %1 voxels a side, %2 voxels apart. Not measured where the "
                      "correlation is under %3.")
              .arg(2 * s.subsetRadius + 1).arg(s.step).arg(s.leastCorrelation));
    if (!result.card.isEmpty())
        state(grid, "graphics_card", result.card);
    state(grid, "specimen", s.material.describe());
    switch (s.material.rule) {
    case VolumeMaterial::Rule::Everything:
        state(grid, "specimen_rule", QStringLiteral("everything"));
        break;
    case VolumeMaterial::Rule::GrayValues:
        state(grid, "specimen_rule", QStringLiteral("gray_values"));
        number<vtkDoubleArray>(grid, "specimen_gray_values", {s.material.least, s.material.most});
        number<vtkIntArray>(grid, "specimen_gaps_voxels", {s.material.pores});
        break;
    case VolumeMaterial::Rule::File:
        state(grid, "specimen_rule", QStringLiteral("file"));
        state(grid, "specimen_file", s.material.file.files.join(QLatin1Char('\n')));
        state(grid, "specimen_file_sha256", s.material.file.sha256);
        if (s.material.mark != 0)
            number<vtkIntArray>(grid, "specimen_mark", {s.material.mark});
        break;
    }
    if (const ScannerDrift &drift = result.drift; drift.isValid()) {
        state(grid, "scanner_drift", drift.describe());
        std::vector<int> boxes;
        for (const VolumeBox &b : s.ground)
            boxes.insert(boxes.end(), {b.from[0], b.from[1], b.from[2], b.to[0], b.to[1], b.to[2]});
        numbers<vtkIntArray>(grid, "still_ground_voxels", boxes);
        number<vtkDoubleArray>(grid, "scanner_scale", {drift.scale});
        number<vtkDoubleArray>(grid, "scanner_scale_error", {drift.scaleError});
        std::vector<double> map;
        for (size_t a = 0; a < 3; a++)
            map.insert(map.end(), {drift.by[a][0], drift.by[a][1], drift.by[a][2], drift.shift[a]});
        numbers<vtkDoubleArray>(grid, "scanner_movement", map);
    }
    state(grid, "reliability",
          QObject::tr("displacement_noise_floor is the spread to expect from noise alone, in voxels. "
                      "displacement_expected_error is one standard deviation along the worst direction, from how "
                      "far the 27 parts of a cube disagree, so it also sees material that changed. Neither knows "
                      "anything of the scanner's geometry. strain_expected_error is the same for the least certain part of "
                      "the strain, from the movements it was fitted to; strain flattened by the fit is not in it. "
                      "strain_flattened is about how much was lost that way at least, 0 where none stands out of the noise."));
    state(grid, "result", volumeReport(result));
    number<vtkIntArray>(grid, "volume_format_version", {1});
    state(grid, "coordinates", QStringLiteral("reference_voxels"));
    number<vtkIntArray>(grid, "subset_radius_voxels", {s.subsetRadius});
    number<vtkIntArray>(grid, "grid_step_voxels", {s.step});
    number<vtkIntArray>(grid, "volume_size_voxels", {result.reference.x, result.reference.y, result.reference.z});
    if (provenance.voxelMm > 0)
        number<vtkFloatArray>(grid, "mm_per_voxel", {float(provenance.voxelMm)});
    if (const auto &shape = result.reference.voxelShape; !result.reference.cubes())
        number<vtkFloatArray>(grid, "voxel_shape", {float(shape[0]), float(shape[1]), float(shape[2])});
    if (!provenance.landmarks.isEmpty()) {
        vtkNew<vtkStringArray> names;
        names->SetName("landmark_names");
        vtkNew<vtkDoubleArray> at;
        at->SetName("landmark_voxels");
        at->SetNumberOfComponents(3);
        for (const VolumeLandmark &mark : provenance.landmarks) {
            names->InsertNextValue(mark.name.toStdString());
            at->InsertNextTuple(mark.at.data());
        }
        grid->GetFieldData()->AddArray(names);
        grid->GetFieldData()->AddArray(at);
    }
    if (provenance.scan > 0) {
        number<vtkIntArray>(grid, "scan_number", {provenance.scan});
        state(grid, "followed_through",
              s.throughScans ? QObject::tr("scans_between counts the scans a point was followed through: 0 is measured "
                                           "against the first scan itself. Above 0 the movements were added, and "
                                           "displacement_noise_floor and displacement_expected_error count the errors of each.")
                             : QObject::tr("Every point was measured against the first scan itself."));
        if (provenance.time.known) {
            number<vtkDoubleArray>(grid, "frame_time_s", {provenance.time.seconds});
            state(grid, "frame_time_source", QStringLiteral("typed"));
        }
        if (provenance.force.known) {
            number<vtkDoubleArray>(grid, "frame_force_N", {provenance.force.newtons});
            state(grid, "frame_force_source", QStringLiteral("typed"));
        }
        if (provenance.referenceForce.known) {
            number<vtkDoubleArray>(grid, "reference_force_N", {provenance.referenceForce.newtons});
            state(grid, "reference_force_source", QStringLiteral("typed"));
        }
    }
    if (s.strain) {
        state(grid, "strain_measure", s.strainMeasure == StrainMeasure::GreenLagrange
                                          ? QStringLiteral("green_lagrange") : QStringLiteral("cauchy"));
        state(grid, "strain_shear", QStringLiteral("tensor"));
        state(grid, "strain_fit", QStringLiteral("plane"));
        number<vtkFloatArray>(grid, "strain_fit_radius_voxels", {float(s.strainRadius)});
    }

    vtkNew<vtkXMLUnstructuredGridWriter> writer;
    writer->SetFileName(path.toLocal8Bit().constData());
    writer->SetInputData(grid);
    writer->SetDataModeToBinary();
    writer->Write();
    // ⚑ Its return value says success for a folder that is not there (FieldExport.cpp).
    if (writer->GetErrorCode() != vtkErrorCode::NoError || !QFileInfo::exists(path)) {
        return QObject::tr("Could not write %1: %2.").arg(
            name, QString::fromLatin1(vtkErrorCode::GetStringFromErrorCode(writer->GetErrorCode())));
    }
    return {};
}

QString writeVolumeSeries(const QString &path, const QVector<VolumeResult> &results, const FrameTimes &times,
                          const FrameForces &forces, const VolumeProvenance &provenance, QString *said)
{
    const QFileInfo whole(path);
    QVector<int> which;
    for (int i = 0; i < results.size(); i++)
        if (results.at(i).solved > 0)
            which << i;
    if (which.isEmpty())
        return QObject::tr("There is no measurement to write.");
    const bool inSeconds = times.frames.size() == results.size() && times.usableAsAxis();
    const int digits = std::max(2, int(QString::number(results.size()).size()));
    QVector<SeriesFile> files;
    for (int i : which) {
        VolumeProvenance own = provenance;
        own.scan = i + 1;
        own.time = times.frames.value(i);
        own.force = forces.frames.value(i);
        own.referenceForce = forces.reference;
        // padded, or a program that sorts by name puts 10 before 2
        const QString name = QStringLiteral("%1_%2.vtu").arg(whole.completeBaseName()).arg(i + 1, digits, 10, QLatin1Char('0'));
        const QString why = writeVolumeResult(whole.dir().filePath(name), results.at(i), own);
        if (!why.isEmpty())
            return why;
        files << SeriesFile{name, inSeconds ? times.frames.at(i).seconds : double(i + 1)};
    }
    const QString axis = inSeconds ? QObject::tr("Its time axis is in seconds. %1").arg(times.statement)
                                   : QObject::tr("Its time axis is the scan's number, since not every scan has a time that "
                                                 "is later than the last.");
    if (said) {
        *said = QObject::tr("Saved %1 scans, %2 to %3. %4 opens them in ParaView as one film. %5")
                    .arg(files.size()).arg(files.first().fileName, files.last().fileName, whole.fileName(), axis);
    }
    return writeSeriesPvd(path, files, axis);
}
