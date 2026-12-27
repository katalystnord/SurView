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
    int bytesEach = 4;      // that a voxel takes in memory: 1, 2 or 4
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
    // Whether its voxels are in a file on disk rather than in memory.
    bool onDisk() const { return m_onDisk; }
    float at(int x, int y, int z) const
    {
        const size_t i = (size_t(z) * size_t(m_record.y) + size_t(y)) * size_t(m_record.x) + size_t(x);
        switch (m_kind) {
        case Kind::U8: return static_cast<const uint8_t *>(m_values)[i];
        case Kind::S8: return static_cast<const int8_t *>(m_values)[i];
        case Kind::U16: return static_cast<const uint16_t *>(m_values)[i];
        case Kind::S16: return static_cast<const int16_t *>(m_values)[i];
        case Kind::F32: break;
        }
        return static_cast<const float *>(m_values)[i];
    }
    // A part of it as the engine wants it: a copy in floats, x to y to z from `from`.
    std::shared_ptr<opencorr::Image3D> floats(std::array<int, 3> from, std::array<int, 3> size) const;
    bool isShared() const { return m_kept.use_count() > 1; }    // a copy of it is held somewhere, over the same voxels
    std::shared_ptr<opencorr::Image3D> floats() const { return floats({0, 0, 0}, {m_record.x, m_record.y, m_record.z}); }

    // The file's own values, unchanged, and kept in as many bytes as the file has.
    // A volume that would take much of the memory left is kept in a file on disk that is
    // gone when it is. One file is a TIFF with a
    // page for each slice, an .emd from tomviz, an NRRD or NIfTI file, or the engine's .bin; several are
    // one slice each, and are put in the order of the numbers in their names, or DICOM slices, which
    // say where they lie. Not valid, with `why`
    // saying so, when anything is missing, unreadable or of another size.
    static Volume read(const QStringList &paths, QString *why);
    // Files chosen together, taken apart into scans, in the order of the numbers in their
    // names: files that hold a volume each are a scan each, slices are one scan together.
    // Empty, with `why`, where some are the one and some the other.
    static QVector<QStringList> intoScans(const QStringList &paths, QString *why);
    // For volumes made here, in floats.
    static Volume of(int x, int y, int z, const QString &name);
    void set(int x, int y, int z, float value);
    void setVoxel(double millimeters, std::array<double, 3> shape);

private:
    enum class Kind { U8, S8, U16, S16, F32 };
    void make(int x, int y, int z, Kind kind);
    // `values` as cv::Mat's type says, into slice z
    void take(int z, const void *mat);

    VolumeRecord m_record;
    Kind m_kind = Kind::F32;
    std::shared_ptr<void> m_kept;       // memory, or the file it is mapped from
    void *m_values = nullptr;
    bool m_onDisk = false;
};

// Memory that programs can still be given, in bytes. 0 where the system does not say.
qint64 memoryLeft();
// What memoryLeft() says from now on; 0 asks the system again.
void setMemoryLeftForTesting(qint64 bytes);
