#include "core/VolumeExport.h"

#include <QFileInfo>
#include <QObject>

#include <vtkCellType.h>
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

namespace {

void state(vtkUnstructuredGrid *grid, const char *name, const QString &value)
{
    vtkNew<vtkStringArray> array;
    array->SetName(name);
    array->InsertNextValue(value.toStdString());
    grid->GetFieldData()->AddArray(array);
}

template <typename Array, typename Value>
void number(vtkUnstructuredGrid *grid, const char *name, std::initializer_list<Value> values)
{
    vtkNew<Array> array;
    array->SetName(name);
    for (Value value : values)
        array->InsertNextValue(value);
    grid->GetFieldData()->AddArray(array);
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
        {"displacement_noise_floor", VolumeChannel::Noise}, {"strain_exx", VolumeChannel::Exx},
        {"strain_eyy", VolumeChannel::Eyy}, {"strain_ezz", VolumeChannel::Ezz}, {"strain_exy", VolumeChannel::Exy},
        {"strain_eyz", VolumeChannel::Eyz}, {"strain_ezx", VolumeChannel::Ezx}};
    std::vector<std::pair<vtkDataArray *, VolumeChannel>> maps;
    for (const auto &[title, channel] : names) {
        const bool strain = channel >= VolumeChannel::Exx && channel <= VolumeChannel::Ezx;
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
    state(grid, "reliability",
          QObject::tr("displacement_noise_floor is the spread to expect from noise alone, in voxels. It is not a "
                      "total error."));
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
