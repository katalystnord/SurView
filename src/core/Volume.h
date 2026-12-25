#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <cstdint>
#include <memory>

namespace opencorr {
class Image3D;
}

// A picture of the inside of a specimen, usually a CT reconstruction: gray values
// on a lattice of voxels.
//
// ⚑ WHICH WAY IS WHICH. x runs along a row, y down the rows and z from slice to
// slice, in the order the file or the file names give them. A volume read with
// two axes swapped gives a field that is entirely plausible and turned, so the
// record states the order, and the window shows all three slices by name.

struct VolumeRecord
{
    QStringList files;      // one, or a slice in each, in order
    QString name;           // for the screen
    qint64 bytes = 0;
    QString sha256;         // over the files' bytes, in that order
    int x = 0, y = 0, z = 0;
    QString valueType;      // as stored
    double least = 0.0, most = 0.0;
    // How large a voxel is along x, 0 where the file does not say, and its sides along
    // x, y and z against that. Most scans have cubes, and most files say nothing.
    double voxelMm = 0.0;
    std::array<double, 3> voxelShape{1, 1, 1};

    bool isValid() const { return x > 0 && y > 0 && z > 0; }
    bool cubes() const;
    // "400 x 300 x 250 voxels, x along a row, y down, z by slice"
    QString describe() const;
};

class Volume
{
public:
    const VolumeRecord &record() const { return m_record; }
    bool isValid() const { return m_record.isValid(); }
    float at(int x, int y, int z) const
    {
        return m_values[(size_t(z) * size_t(m_record.y) + size_t(y)) * size_t(m_record.x) + size_t(x)];
    }
    opencorr::Image3D &image() const { return *m_image; }

    // The file's own values, unchanged; float in memory. One file is a TIFF with a
    // page for each slice, an .emd from tomviz, or the engine's .bin; several are one slice each, and
    // are put in the order of the numbers in their names. Not valid, with `why`
    // saying so, when anything is missing, unreadable or of another size.
    static Volume read(const QStringList &paths, QString *why);
    // Files chosen together, taken apart into scans, in the order of the numbers in their
    // names: files that hold a volume each are a scan each, slices are one scan together.
    // Empty, with `why`, where some are the one and some the other.
    static QVector<QStringList> intoScans(const QStringList &paths, QString *why);
    // For volumes made here.
    static Volume of(int x, int y, int z, const QString &name);
    void set(int x, int y, int z, float value);
    void setVoxel(double millimeters, std::array<double, 3> shape);

private:
    void adopt(std::shared_ptr<opencorr::Image3D> image);

    VolumeRecord m_record;
    std::shared_ptr<opencorr::Image3D> m_image;
    float *m_values = nullptr;
};
