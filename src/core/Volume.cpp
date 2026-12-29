#include "core/Volume.h"

#include "core/EmdFile.h"
#include "core/ScanFile.h"
#include "core/Sequence.h"

#include "oc_image.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#if defined(Q_OS_WIN)
#define NOMINMAX
#include <windows.h>
#elif !defined(Q_OS_LINUX)
#include <unistd.h>
#endif

namespace {

QString typeName(int depth)
{
    switch (depth) {
    case CV_8U: return QObject::tr("8-bit");
    case CV_8S: return QObject::tr("8-bit signed");
    case CV_16U: return QObject::tr("16-bit");
    case CV_16S: return QObject::tr("16-bit signed");
    case CV_32S: return QObject::tr("32-bit signed");
    case CV_32F: return QObject::tr("32-bit float");
    case CV_64F: return QObject::tr("64-bit float");
    }
    return QObject::tr("unknown");
}

std::string native(const QString &path)
{
    return QFile::encodeName(path).toStdString();
}

// How each page of a TIFF asks to be turned before it is shown, 1 being not at all. Empty for what is no TIFF.
std::vector<int> turnsAsked(const QString &path, int pages)
{
    QFile file(path);
    const QByteArray head = file.open(QIODevice::ReadOnly) ? file.read(16) : QByteArray();
    if (head.size() < 16 || !(head.startsWith("II") || head.startsWith("MM")))
        return {};
    const bool big = head[0] == 'M';
    const auto number = [&](const QByteArray &of, qsizetype at, int bytes) {
        quint64 v = 0;
        for (int i = 0; i < bytes; i++)
            v |= quint64(uchar(of[at + (big ? bytes - 1 - i : i)])) << (8 * i);
        return v;
    };
    const quint64 kind = number(head, 2, 2);
    if (kind != 42 && kind != 43)
        return {};
    const int wide = kind == 43 ? 8 : 4, entry = kind == 43 ? 20 : 12, counted = kind == 43 ? 8 : 2;
    quint64 at = number(head, kind == 43 ? 8 : 4, wide);
    std::vector<int> turns;
    while (at > 0 && int(turns.size()) < pages) {
        QByteArray part = file.seek(qint64(at)) ? file.read(counted) : QByteArray();
        if (part.size() < counted)
            break;
        const qint64 count = qint64(std::min<quint64>(number(part, 0, counted), 65535));
        part = file.read(count * entry + wide);
        if (part.size() < count * entry + wide)
            break;
        turns.push_back(1);
        for (qint64 i = 0; i < count; i++)
            if (number(part, i * entry, 2) == 274)
                turns.back() = int(number(part, i * entry + entry - wide, 2));
        at = number(part, count * entry, wide);
    }
    return turns;
}

// The page as the file has it. ⚑ OpenCV turns a TIFF's pages even when asked not to, and then the same scan would lie one
// way out of one file and another out of a folder of slices.
cv::Mat asStored(const cv::Mat &shown, int turn)
{
    cv::Mat stored = shown;
    switch (turn) {
    case 2: cv::flip(shown, stored, 1); break;
    case 3: cv::flip(shown, stored, -1); break;
    case 4: cv::flip(shown, stored, 0); break;
    case 5: cv::transpose(shown, stored); break;
    case 6: cv::rotate(shown, stored, cv::ROTATE_90_COUNTERCLOCKWISE); break;
    case 7: cv::flip(shown, stored, -1); cv::transpose(cv::Mat(stored), stored); break;
    case 8: cv::rotate(shown, stored, cv::ROTATE_90_CLOCKWISE); break;
    }
    return stored;
}

} // namespace

QString VolumeRecord::describe() const
{
    QString said = QObject::tr("%1 x %2 x %3 voxels: x along a row, y down the rows, z from slice to slice")
                       .arg(x).arg(y).arg(z);
    const auto side = [&](int d) { return QString::number(voxelMm * voxelShape[size_t(d)], 'g', 6); };
    if (voxelMm > 0 && cubes())
        said += QObject::tr("; each %1 mm a side").arg(side(0));
    else if (voxelMm > 0)
        said += QObject::tr("; each %1 x %2 x %3 mm").arg(side(0), side(1), side(2));
    else if ((files.size() == 1 && isEmdPath(files.first())) || (!files.isEmpty() && isScanFile(files.first())))
        said += QObject::tr("; the file does not say how large a voxel is");
    if (voxelMm <= 0 && !cubes())
        said += QObject::tr(", only that its sides are as 1 to %1 to %2").arg(voxelShape[1], 0, 'g', 4).arg(voxelShape[2], 0, 'g', 4);
    return said;
}

bool VolumeRecord::cubes() const
{
    // the lengths come from single precision
    return std::abs(voxelShape[1] - 1) < 1e-4 && std::abs(voxelShape[2] - 1) < 1e-4;
}

void Volume::setVoxel(double millimeters, std::array<double, 3> shape)
{
    m_record.voxelMm = millimeters;
    m_record.voxelShape = shape;
    if (m_record.cubes())
        m_record.voxelShape = {1, 1, 1};
}

static qint64 s_memoryLeft = 0;

void setMemoryLeftForTesting(qint64 bytes) { s_memoryLeft = bytes; }

qint64 memoryLeft()
{
    if (s_memoryLeft > 0)
        return s_memoryLeft;
#if defined(Q_OS_WIN)
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? qint64(status.ullAvailPhys) : 0;
#elif defined(Q_OS_LINUX)
    QFile info(QStringLiteral("/proc/meminfo"));
    if (!info.open(QIODevice::ReadOnly))
        return 0;
    for (const QByteArray &line : info.readAll().split('\n'))
        if (line.startsWith("MemAvailable:"))
            return line.simplified().split(' ').value(1).toLongLong() * 1024;
    return 0;
#else
    // half of what the computer has: what is free is not told in one call
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && size > 0 ? qint64(pages) * size / 2 : 0;
#endif
}

void Volume::make(int x, int y, int z, Kind kind)
{
    m_record.x = x;
    m_record.y = y;
    m_record.z = z;
    m_kind = kind;
    m_record.bytesEach = kind == Kind::F32 ? 4 : kind == Kind::U16 || kind == Kind::S16 ? 2 : 1;
    const qint64 bytes = qint64(x) * y * z * m_record.bytesEach;
    // ⚑ On disk, and not in the folder for temporary files: that is itself in memory on
    // many a Linux. The system reads what is asked for and forgets it when it must.
    const qint64 left = memoryLeft();
    if (left > 0 && bytes > left / 4) {
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        auto file = QDir().mkpath(folder) ? std::make_shared<QTemporaryFile>(folder + QStringLiteral("/volume-XXXXXX")) : nullptr;
        if (file && file->open() && QStorageInfo(folder).bytesAvailable() > bytes + bytes / 10 && file->resize(bytes)) {
            if (uchar *mapped = file->map(0, bytes)) {
                m_values = mapped;
                m_kept = std::move(file);
                m_onDisk = true;
                return;
            }
        }
    }
    std::shared_ptr<uint8_t[]> memory(new uint8_t[size_t(bytes)]());
    m_values = memory.get();
    m_kept = std::shared_ptr<void>(memory, memory.get());
}

void Volume::take(int z, const void *mat)
{
    const cv::Mat &from = *static_cast<const cv::Mat *>(mat);
    const int depth = m_kind == Kind::U8 ? CV_8U : m_kind == Kind::S8 ? CV_8S : m_kind == Kind::U16 ? CV_16U
                      : m_kind == Kind::S16 ? CV_16S : CV_32F;
    const size_t slice = size_t(m_record.x) * size_t(m_record.y) * size_t(m_record.bytesEach);
    cv::Mat into(m_record.y, m_record.x, depth, static_cast<uint8_t *>(m_values) + size_t(z) * slice);
    from.convertTo(into, depth);
}

std::shared_ptr<opencorr::Image3D> Volume::floats(std::array<int, 3> from, std::array<int, 3> size) const
{
    auto image = std::make_shared<opencorr::Image3D>(size[0], size[1], size[2]);
#pragma omp parallel for
    for (int z = 0; z < size[2]; z++)
        for (int y = 0; y < size[1]; y++)
            for (int x = 0; x < size[0]; x++)
                image->vol_mat[z][y][x] = at(from[0] + x, from[1] + y, from[2] + z);
    return image;
}

Volume Volume::of(int x, int y, int z, const QString &name)
{
    Volume volume;
    volume.make(x, y, z, Kind::F32);
    volume.m_record.name = name;
    volume.m_record.valueType = typeName(CV_32F);
    return volume;
}

void Volume::set(int x, int y, int z, float value)
{
    const size_t i = (size_t(z) * size_t(m_record.y) + size_t(y)) * size_t(m_record.x) + size_t(x);
    switch (m_kind) {
    case Kind::U8: static_cast<uint8_t *>(m_values)[i] = uint8_t(value); return;
    case Kind::S8: static_cast<int8_t *>(m_values)[i] = int8_t(value); return;
    case Kind::U16: static_cast<uint16_t *>(m_values)[i] = uint16_t(value); return;
    case Kind::S16: static_cast<int16_t *>(m_values)[i] = int16_t(value); return;
    case Kind::F32: static_cast<float *>(m_values)[i] = value; return;
    }
}

QVector<QStringList> Volume::intoScans(const QStringList &paths, QString *why)
{
    const QStringList files = sortIntoSequenceOrder(paths);
    const auto whole = [](const QString &file) {
        if (isEmdPath(file) || isScanFile(file) || file.endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive))
            return true;
        try {
            return cv::imcount(native(file)) > 1;
        } catch (const cv::Exception &) {
            return false;       // reading it says what is wrong with it
        }
    };
    // DICOM slices say themselves which of them belong together
    if (files.size() > 1 && std::all_of(files.begin(), files.end(), isDicom)) {
        QStringList series;
        QVector<QStringList> scans;
        for (const QString &file : files) {
            const QString its = dicomSeries(file);
            qsizetype at = series.indexOf(its);
            if (at < 0) {
                at = series.size();
                series << its;
                scans << QStringList();
            }
            scans[at] << file;
        }
        return scans;
    }
    QStringList volumes, slices;
    for (const QString &file : files)
        (files.size() > 1 && whole(file) ? volumes : slices) << file;
    if (volumes.isEmpty())
        return files.isEmpty() ? QVector<QStringList>() : QVector<QStringList>{slices};
    if (!slices.isEmpty()) {
        if (why)
            *why = QObject::tr("%1 holds a whole volume and %2 a single slice. Choose files of one kind at a time.")
                       .arg(QFileInfo(volumes.first()).fileName(), QFileInfo(slices.first()).fileName());
        return {};
    }
    QVector<QStringList> scans;
    for (const QString &file : volumes)
        scans << QStringList{file};
    return scans;
}

Volume Volume::read(const QStringList &paths, QString *why)
{
    const auto refuse = [&](const QString &reason) {
        if (why)
            *why = reason;
        return Volume();
    };
    if (paths.isEmpty())
        return refuse(QObject::tr("No file was given."));
    const QStringList files = sortIntoSequenceOrder(paths);
    for (const QString &file : files) {
        if (!QFileInfo(file).isFile())
            return refuse(QObject::tr("%1 is not there.").arg(QFileInfo(file).fileName()));
    }

    Volume volume;
    VolumeRecord &record = volume.m_record;
    QString quantity;
    if (files.size() > 1 && std::any_of(files.begin(), files.end(), isEmdPath))
        return refuse(QObject::tr("An .emd file holds a whole volume, so choose them one at a time."));
    const auto kindOf = [](int depth) {
        return depth == CV_8U ? Kind::U8 : depth == CV_8S ? Kind::S8 : depth == CV_16U ? Kind::U16 : depth == CV_16S ? Kind::S16 : Kind::F32;
    };
    try {
        if (isEmdPath(files.first())) {
            EmdVolume held;
            // x is the slowest in the file and the fastest here, so some planes at a time: one
            // by one, a volume kept on disk would be gone through once for each.
            constexpr int kPlanes = 32;
            std::vector<float> planes;
            size_t each = 0;
            int first = 0, have = 0;
            const auto store = [&] {
#pragma omp parallel for
                for (int z = 0; z < held.z; z++)
                    for (int y = 0; y < held.y; y++)
                        for (int i = 0; i < have; i++)
                            volume.set(first + i, y, z, planes[size_t(i) * each + size_t(y) * size_t(held.z) + size_t(z)]);
                first += have;
                have = 0;
            };
            const QString trouble = readEmdVolume(files.first(), &held,
                [&] {
                    volume.make(held.x, held.y, held.z, held.isFloat || held.bits > 16 ? Kind::F32
                                : held.bits > 8 ? (held.isSigned ? Kind::S16 : Kind::U16) : (held.isSigned ? Kind::S8 : Kind::U8));
                    each = size_t(held.y) * size_t(held.z);
                    planes.resize(each * kPlanes);
                },
                [&](int, const float *plane) {
                    std::copy(plane, plane + each, planes.begin() + qint64(size_t(have) * each));
                    if (++have == kPlanes)
                        store();
                });
            if (!trouble.isEmpty())
                return refuse(trouble);
            store();
            volume.setVoxel(held.step[0] * held.millimeters,
                            {1, held.step[1] / held.step[0], held.step[2] / held.step[0]});
            record.valueType = (held.isFloat ? QObject::tr("%1-bit float")
                                : held.isSigned ? QObject::tr("%1-bit signed") : QObject::tr("%1-bit")).arg(held.bits);
            quantity = held.quantity;
        } else if (std::any_of(files.begin(), files.end(), isScanFile)) {
            ScanFile held;
            const QString trouble = readScanFile(files, &held, [&] { volume.make(held.x, held.y, held.z, kindOf(held.depth)); },
                [&](int z, const void *values) {
                    const cv::Mat slice(held.y, held.x, held.depth, const_cast<void *>(values));
                    volume.take(z, &slice);
                });
            if (!trouble.isEmpty())
                return refuse(trouble);
            volume.setVoxel(held.step[0] * held.millimeters, {1, held.step[1] / held.step[0], held.step[2] / held.step[0]});
            record.valueType = held.valueType;
        } else if (files.size() == 1 && files.first().endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive)) {
            QFile file(files.first());
            qint32 size[3] = {};
            if (!file.open(QIODevice::ReadOnly) || file.read(reinterpret_cast<char *>(size), sizeof(size)) != sizeof(size)
                || size[0] < 1 || size[1] < 1 || size[2] < 1
                || (file.size() - qint64(sizeof(size))) / 4 / size[0] / size[1] < size[2])
                return refuse(QObject::tr("%1 could not be read as a volume: it does not hold the voxels it says it does.")
                                  .arg(QFileInfo(files.first()).fileName()));
            volume.make(size[0], size[1], size[2], Kind::F32);
            const qint64 slice = qint64(size[0]) * size[1] * 4;
            for (int z = 0; z < size[2]; z++)
                if (file.read(static_cast<char *>(volume.m_values) + z * slice, slice) != slice)
                    return refuse(QObject::tr("%1 could not be read.").arg(QFileInfo(files.first()).fileName()));
            record.valueType = typeName(CV_32F);
        } else if (files.size() == 1) {
            const std::string path = native(files.first());
            const int pages = int(cv::imcount(path));
            const std::vector<int> turns = turnsAsked(files.first(), pages);
            // some at a time, so that the file is never in memory twice
            constexpr int kPages = 32;
            for (int z = 0; z < pages; z += kPages) {
                std::vector<cv::Mat> some;
                const int count = std::min(kPages, pages - z);
                if (!cv::imreadmulti(path, some, z, count, cv::IMREAD_ANYCOLOR | cv::IMREAD_ANYDEPTH) || int(some.size()) != count)
                    return refuse(QObject::tr("%1 could not be read as a volume.").arg(QFileInfo(files.first()).fileName()));
                for (int i = 0; i < count && z + i < int(turns.size()); i++)
                    some[size_t(i)] = asStored(some[size_t(i)], turns[size_t(z + i)]);
                if (z == 0) {
                    volume.make(some[0].cols, some[0].rows, pages, kindOf(some[0].depth()));
                    record.valueType = typeName(some[0].depth());
                }
                for (int i = 0; i < count; i++) {
                    if (some[size_t(i)].channels() != 1)
                        return refuse(QObject::tr("%1 is in color. A slice holds one gray value for each voxel.")
                                          .arg(QFileInfo(files.first()).fileName()));
                    if (some[size_t(i)].size() != cv::Size(volume.m_record.x, volume.m_record.y) || kindOf(some[size_t(i)].depth()) != volume.m_kind)
                        return refuse(QObject::tr("The pages of %1 differ in size or kind, so they are not slices of one volume.")
                                          .arg(QFileInfo(files.first()).fileName()));
                    volume.take(z + i, &some[size_t(i)]);
                }
            }
            if (pages < 1)
                return refuse(QObject::tr("%1 could not be read as a volume.").arg(QFileInfo(files.first()).fileName()));
        } else {
            const cv::Mat first = opencorr::readStored(native(files.first()));
            if (first.empty())
                return refuse(QObject::tr("%1 could not be read.").arg(QFileInfo(files.first()).fileName()));
            volume.make(first.cols, first.rows, int(files.size()), kindOf(first.depth()));
            for (int z = 0; z < files.size(); z++) {
                const QString name = QFileInfo(files.at(z)).fileName();
                cv::Mat slice = opencorr::readStored(native(files.at(z)));
                if (slice.empty())
                    return refuse(QObject::tr("%1 could not be read.").arg(name));
                if (slice.size() != first.size() || slice.type() != first.type()) {
                    return refuse(QObject::tr("%1 is not of the same size and kind as %2, so they are not "
                                              "slices of one volume.").arg(name, QFileInfo(files.first()).fileName()));
                }
                if (slice.channels() != 1)
                    return refuse(QObject::tr("%1 is in color. A slice holds one gray value for each voxel.").arg(name));
                volume.take(z, &slice);
            }
            record.valueType = typeName(first.depth());
        }
    } catch (const std::string &reason) {
        return refuse(QObject::tr("%1 could not be read as a volume: %2")
                          .arg(QFileInfo(files.first()).fileName(), QString::fromStdString(reason)));
    } catch (const std::bad_alloc &) {
        return refuse(QObject::tr("There is not enough memory for this volume."));
    } catch (const cv::Exception &) {
        return refuse(QObject::tr("%1 could not be read as a volume.").arg(QFileInfo(files.first()).fileName()));
    }

    // ⚑ One slice is a photograph. Taken for a volume it would be refused later,
    // for reasons that have nothing to do with the mistake.
    if (record.z < 2) {
        return refuse(QObject::tr("%1 holds one slice only. Choose every slice of the volume, or one file "
                                  "that holds them all.").arg(QFileInfo(files.first()).fileName()));
    }

    record.files = files;
    record.name = files.size() == 1 ? QFileInfo(files.first()).fileName()
                                    : QObject::tr("%1 to %2").arg(QFileInfo(files.first()).fileName(),
                                                                  QFileInfo(files.last()).fileName());
    if (!quantity.isEmpty())
        record.name += QStringLiteral(" (%1)").arg(quantity);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QString &path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return refuse(QObject::tr("%1 could not be read.").arg(QFileInfo(path).fileName()));
        record.bytes += file.size();
    }
    record.sha256 = QString::fromLatin1(hash.result().toHex());

    float least = volume.at(0, 0, 0);
    float most = least;
    bool numbers = true;
#pragma omp parallel for reduction(min : least) reduction(max : most) reduction(&& : numbers)
    for (int z = 0; z < record.z; z++) {
        for (int y = 0; y < record.y; y++) {
            for (int x = 0; x < record.x; x++) {
                const float v = volume.at(x, y, z);
                numbers = numbers && std::isfinite(v);
                least = std::min(least, v);
                most = std::max(most, v);
            }
        }
    }
    if (!numbers)
        return refuse(QObject::tr("%1 holds values that are not numbers.").arg(record.name));
    record.least = least;
    record.most = most;
    return volume;
}
