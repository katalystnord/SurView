#include "core/RadiographFile.h"

#include <QObject>
#include <QtEndian>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kWhole = 5, kFloating = 10;       // the two kinds of pixel, by the file's numbers
constexpr int kInFolder = 100;

// "08/02/2022 18:11:05.299" or "03/20/14 14:05:09": the month first.
QDateTime moment(QByteArray text)
{
    text = text.left(std::max<qsizetype>(0, text.indexOf('\0')));
    const QString said = QString::fromLatin1(text).section(QLatin1Char('.'), 0, 0);
    QDateTime at = QDateTime::fromString(said, QStringLiteral("MM/dd/yyyy HH:mm:ss"));
    if (!at.isValid()) {
        at = QDateTime::fromString(said, QStringLiteral("MM/dd/yy HH:mm:ss"));
        if (at.isValid() && at.date().year() < 1970)
            at = at.addYears(100);
    }
    const QString rest = QString::fromLatin1(text).section(QLatin1Char('.'), 1);
    return at.isValid() && !rest.isEmpty() ? at.addMSecs(qRound((QStringLiteral("0.") + rest).toDouble() * 1000)) : at;
}

} // namespace

std::vector<float> attenuation(const std::vector<float> &picture, const std::vector<float> &empty, QString *why)
{
    if (picture.empty() || picture.size() != empty.size()) {
        *why = QObject::tr("The picture without a specimen is missing or of another size.");
        return {};
    }
    std::vector<float> all(picture.size());
    for (size_t i = 0; i < all.size(); i++) {
        // a dead pixel, or one nothing came through to, is given the most that can be told and not infinity
        const float through = picture[i] / empty[i];
        all[i] = std::isfinite(through) ? -std::log(std::max(through, 1e-5f)) : 0.f;
    }
    return all;
}

QString RadiographFile::open(const QString &path)
{
    if (const QString why = m_file.open(path); !why.isEmpty())
        return why;
    const auto info = [](const char *name) { return QStringLiteral("ImageInfo/") + QLatin1String(name); };
    const auto whole = [&](const QString &name) {
        const QByteArray raw = m_file.read(name);
        return raw.size() >= 4 ? qFromLittleEndian<qint32>(raw.constData()) : 0;
    };
    const auto many = [&](const QString &name) {
        const QByteArray raw = m_file.read(name);
        std::vector<double> all;
        for (qsizetype i = 0; i + 4 <= raw.size(); i += 4)
            all.push_back(double(qFromLittleEndian<float>(raw.constData() + i)));
        return all;
    };
    // one scanner's files have 1e-43 where nothing was entered
    const auto one = [&](const QString &name) {
        const std::vector<double> all = many(name);
        return !all.empty() && std::isfinite(all[0]) && all[0] > 1e-6 ? all[0] : 0.0;
    };

    m_width = whole(info("ImageWidth"));
    m_height = whole(info("ImageHeight"));
    m_type = whole(info("DataType"));
    int count = whole(info("NoOfImages"));
    // a run that was stopped has fewer than were asked for
    if (const int taken = whole(info("ImagesTaken")); taken > 0)
        count = std::min(count, taken);
    if (m_width < 1 || m_height < 1 || count < 1 || m_width > 65536 || m_height > 65536)
        return QObject::tr("The file does not say how large its pictures are, or holds none.");
    if (m_type != kWhole && m_type != kFloating)
        return QObject::tr("Its pictures are of a kind that is not known here (number %1).").arg(m_type);

    const std::vector<double> angles = many(info("Angles")), sources = many(info("StoRADistance")), detectors = many(info("DtoRADistance"));
    const auto known = [&](const std::vector<double> &all) {
        return all.size() >= size_t(count) && std::all_of(all.begin(), all.begin() + count, [](double v) { return std::isfinite(v); });
    };
    if (!known(angles))
        return QObject::tr("The file does not say from which direction each picture was taken.");
    if (!known(sources) || !known(detectors))
        return QObject::tr("The file does not say how far the source and the detector stood from the specimen.");
    // ⚑ The source stands on the far side of the axis, a negative distance, in every radiograph. In a scan
    // worked out from them both are positive, and in micrometers.
    if (std::all_of(sources.begin(), sources.begin() + count, [](double v) { return v > 0; }))
        return QObject::tr("This is a scan worked out from radiographs, not the radiographs themselves; those are in the .txrm file beside it.");
    if (!std::all_of(sources.begin(), sources.begin() + count, [](double v) { return v < 0; })
        || !std::all_of(detectors.begin(), detectors.begin() + count, [](double v) { return v > 0; }))
        return QObject::tr("The distances of the source and the detector that the file states cannot be right.");

    const std::vector<double> x = many(QStringLiteral("Alignment/X-Shifts")), y = many(QStringLiteral("Alignment/Y-Shifts"));
    const QByteArray dates = m_file.read(info("Date"));
    const qsizetype each = dates.size() / std::max<qsizetype>(1, qsizetype(angles.size()));
    m_all.resize(size_t(count));
    for (size_t i = 0; i < m_all.size(); i++) {
        m_all[i] = {angles[i], -sources[i], detectors[i], known(x) ? x[i] : 0, known(y) ? y[i] : 0,
                    each >= 17 ? moment(dates.mid(qsizetype(i) * each, each)) : QDateTime()};
    }
    m_pixelUm = one(info("PixelSize"));
    m_magnification = one(info("OpticalMagnification"));
    m_voltage = one(info("Voltage"));
    m_hasEmpty = m_file.size(QStringLiteral("ReferenceData/Image")) > 0;
    return {};
}

std::vector<float> RadiographFile::pixels(const QString &name, int type, QString *why)
{
    const qint64 count = qint64(m_width) * m_height;
    if (type != kWhole && type != kFloating) {
        *why = QObject::tr("The picture is of a kind that is not known here (number %1).").arg(type);
        return {};
    }
    const QByteArray raw = m_file.read(name);
    if (raw.size() != count * (type == kWhole ? 2 : 4)) {
        *why = QObject::tr("The picture is missing, cut short, or of another size than the file states.");
        return {};
    }
    std::vector<float> all(static_cast<size_t>(count));
    for (size_t i = 0; i < all.size(); i++)
        all[i] = type == kWhole ? float(qFromLittleEndian<quint16>(raw.constData() + 2 * i)) : qFromLittleEndian<float>(raw.constData() + 4 * i);
    return all;
}

std::vector<float> RadiographFile::picture(int i, QString *why)
{
    return pixels(QStringLiteral("ImageData%1/Image%2").arg(i / kInFolder + 1).arg(i + 1), m_type, why);
}

std::vector<float> RadiographFile::empty(QString *why)
{
    const QByteArray type = m_file.read(QStringLiteral("ReferenceData/DataType"));
    return pixels(QStringLiteral("ReferenceData/Image"), type.size() == 4 ? qFromLittleEndian<qint32>(type.constData()) : 0, why);
}
