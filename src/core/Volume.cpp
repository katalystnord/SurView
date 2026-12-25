#include "core/Volume.h"

#include "core/EmdFile.h"
#include "core/Sequence.h"

#include "oc_image.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cmath>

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
    else if (files.size() == 1 && isEmdPath(files.first()))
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

void Volume::adopt(std::shared_ptr<opencorr::Image3D> image)
{
    m_image = std::move(image);
    m_values = **m_image->vol_mat;
    m_record.x = m_image->dim_x;
    m_record.y = m_image->dim_y;
    m_record.z = m_image->dim_z;
}

namespace {

std::shared_ptr<opencorr::Image3D> kept(opencorr::Image3D *image)
{
    // The engine's class does not free its voxels itself.
    return {image, [](opencorr::Image3D *it) {
                it->release();
                delete it;
            }};
}

} // namespace

Volume Volume::of(int x, int y, int z, const QString &name)
{
    Volume volume;
    volume.adopt(kept(new opencorr::Image3D(x, y, z)));
    volume.m_record.name = name;
    volume.m_record.valueType = typeName(CV_32F);
    return volume;
}

void Volume::set(int x, int y, int z, float value)
{
    m_values[(size_t(z) * size_t(m_record.y) + size_t(y)) * size_t(m_record.x) + size_t(x)] = value;
}

QVector<QStringList> Volume::intoScans(const QStringList &paths, QString *why)
{
    const QStringList files = sortIntoSequenceOrder(paths);
    const auto whole = [](const QString &file) {
        if (isEmdPath(file) || file.endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive))
            return true;
        try {
            return cv::imcount(native(file)) > 1;
        } catch (const cv::Exception &) {
            return false;       // reading it says what is wrong with it
        }
    };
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
    try {
        if (isEmdPath(files.first())) {
            EmdVolume held;
            const QString trouble = readEmdVolume(files.first(), &held,
                [&] { volume.adopt(kept(new opencorr::Image3D(held.x, held.y, held.z))); },
                [&](int x, const float *plane) {
                    for (int y = 0; y < held.y; y++)
                        for (int z = 0; z < held.z; z++)
                            volume.set(x, y, z, plane[size_t(y) * size_t(held.z) + size_t(z)]);
                });
            if (!trouble.isEmpty())
                return refuse(trouble);
            volume.setVoxel(held.step[0] * held.millimeters,
                            {1, held.step[1] / held.step[0], held.step[2] / held.step[0]});
            record.valueType = (held.isFloat ? QObject::tr("%1-bit float")
                                : held.isSigned ? QObject::tr("%1-bit signed") : QObject::tr("%1-bit")).arg(held.bits);
            quantity = held.quantity;
        } else if (files.size() == 1) {
            volume.adopt(kept(new opencorr::Image3D(native(files.first()))));
            const bool plain = files.first().endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive);
            record.valueType = typeName(plain ? CV_32F : opencorr::readStored(native(files.first())).depth());
        } else {
            const cv::Mat first = opencorr::readStored(native(files.first()));
            if (first.empty())
                return refuse(QObject::tr("%1 could not be read.").arg(QFileInfo(files.first()).fileName()));
            volume.adopt(kept(new opencorr::Image3D(first.cols, first.rows, int(files.size()))));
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
                cv::Mat into(slice.rows, slice.cols, CV_32F, volume.m_image->vol_mat[z][0]);
                slice.convertTo(into, CV_32F);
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

    const size_t count = size_t(record.x) * size_t(record.y) * size_t(record.z);
    float least = volume.m_values[0];
    float most = least;
    for (size_t i = 0; i < count; i++) {
        if (!std::isfinite(volume.m_values[i]))
            return refuse(QObject::tr("%1 holds values that are not numbers.").arg(record.name));
        least = std::min(least, volume.m_values[i]);
        most = std::max(most, volume.m_values[i]);
    }
    record.least = least;
    record.most = most;
    return volume;
}
