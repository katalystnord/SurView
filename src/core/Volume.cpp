#include "core/Volume.h"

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
    return QObject::tr("%1 x %2 x %3 voxels: x along a row, y down the rows, z from slice to slice")
        .arg(x).arg(y).arg(z);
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
    try {
        if (files.size() == 1) {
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
