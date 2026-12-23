#include "core/TestRecord.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kNothing = std::numeric_limits<double>::quiet_NaN();

QString sha256Of(const QByteArray &bytes)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QStringList cellsOf(const QString &line)
{
    QStringList cells;
    QString cell;
    bool quoted = false;
    for (int i = 0; i < line.size(); i++) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('"')) {
            if (quoted && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"'))
                cell += line.at(++i);
            else
                quoted = !quoted;
        } else if (c == QLatin1Char(',') && !quoted) {
            cells << cell;
            cell.clear();
        } else {
            cell += c;
        }
    }
    return cells << cell;
}

// One header row, no comments: the record's own CSV rule. Columns are found by
// name, so a later release may add its own.
struct Table
{
    QStringList header;
    QVector<QStringList> rows;

    explicit Table(const QByteArray &bytes)
    {
        const QStringList lines = QString::fromUtf8(bytes).split(QLatin1Char('\n'));
        for (QString line : lines) {
            if (line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            if (line.isEmpty())
                continue;
            if (header.isEmpty())
                header = cellsOf(line);
            else
                rows << cellsOf(line);
        }
    }

    // NaN where the cell is empty or no number: empty means not measured.
    double number(int row, const QString &column) const
    {
        bool ok = false;
        const double value = rows.at(row).value(header.indexOf(column)).toDouble(&ok);
        return ok && std::isfinite(value) ? value : kNothing;
    }
};

}  // namespace

double TestRecord::forceAt(double seconds) const
{
    if (time.isEmpty() || !(seconds >= time.first()) || !(seconds <= time.last()))
        return kNothing;
    const qsizetype after =
        std::lower_bound(time.cbegin(), time.cend(), seconds) - time.cbegin();
    if (time.at(after) == seconds)
        return force.at(after);
    const double share =
        (seconds - time.at(after - 1)) / (time.at(after) - time.at(after - 1));
    return force.at(after - 1) + share * (force.at(after) - force.at(after - 1));
}

QString openTestRecord(const QString &path, TestRecord &record)
{
    record = TestRecord();
    const QFileInfo info(path);
    const QString label = info.absoluteDir().dirName() + QLatin1Char('/') + info.fileName();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QObject::tr("Could not open %1: %2.").arg(label, file.errorString());
    const QByteArray bytes = file.readAll();
    const QJsonObject manifest = QJsonDocument::fromJson(bytes).object();
    // "tenforge" is what TenSense was called before 2026-11-15.
    const QString format = manifest[QStringLiteral("format")].toString();
    if (format != QLatin1String("tensense-record") && format != QLatin1String("tenforge-record"))
        return QObject::tr("%1 is not a TenSense test record.").arg(label);
    const QString version = manifest[QStringLiteral("version")].toString();
    if (version.section(QLatin1Char('.'), 0, 0) != QLatin1String("1")) {
        return QObject::tr("%1 is version %2 of the test record; this SurView reads version 1.")
            .arg(label, version);
    }

    QHash<QString, QString> hashes;
    for (const QJsonValue &value : manifest[QStringLiteral("files")].toArray()) {
        const QJsonObject entry = value.toObject();
        hashes.insert(entry[QStringLiteral("path")].toString(),
                      entry[QStringLiteral("sha256")].toString().toLower());
    }
    // The file's bytes, once they are the ones the manifest names.
    QString problem;
    const auto listed = [&](const QString &name) {
        if (!hashes.contains(name))
            return QByteArray();
        QFile part(info.absoluteDir().filePath(name));
        if (!part.open(QIODevice::ReadOnly)) {
            problem = QObject::tr("%1 names %2, which could not be opened: %3.")
                          .arg(label, name, part.errorString());
            return QByteArray();
        }
        const QByteArray content = part.readAll();
        if (sha256Of(content) != hashes.value(name)) {
            problem = QObject::tr("%2 has changed since %1 was written, so its forces cannot "
                                  "be taken as that record's.").arg(label, name);
            return QByteArray();
        }
        return content;
    };

    const QString forceFile = QStringLiteral("channels/force.csv");
    const QJsonObject channel =
        QJsonDocument::fromJson(listed(QStringLiteral("test.json"))).object()
            [QStringLiteral("channels")].toObject()[QStringLiteral("force")].toObject();
    const Table samples(listed(forceFile));
    const Table frames(listed(QStringLiteral("frames.csv")));
    if (!problem.isEmpty())
        return problem;
    // A force the machine was told to apply is not one it measured.
    if (channel[QStringLiteral("kind")].toString() == QLatin1String("commanded"))
        return QObject::tr("The force in %1 was commanded, not measured.").arg(label);

    TestRecord out;
    out.path = info.absoluteFilePath();
    out.label = label;
    out.sha256 = sha256Of(bytes);

    const QString forceColumn = QStringLiteral("force_N");
    const QString capture = QStringLiteral("force_at_capture_N");
    for (int row = 0; row < frames.rows.size(); row++) {
        const QString image =
            frames.rows.at(row).value(frames.header.indexOf(QStringLiteral("sha256"))).toLower();
        const double newtons = frames.number(row, capture);
        if (image.isEmpty() || std::isnan(newtons))
            continue;
        const auto known = out.forceByImage.constFind(image);
        out.forceByImage.insert(
            image, known == out.forceByImage.cend() || *known == newtons ? newtons : kNothing);
    }
    if (out.forceByImage.isEmpty())
        out.noImages = QObject::tr("this record lists no images with a force");

    // The clock closest to the measurement that every sample has.
    for (const char *name : {"t_device_s", "t_host_s", "t_source_s"}) {
        const QString column = QLatin1String(name);
        QVector<double> at;
        for (int row = 0; row < samples.rows.size(); row++) {
            const double seconds = samples.number(row, column);
            if (std::isnan(seconds))
                break;
            at << seconds;
        }
        if (at.isEmpty() || at.size() != samples.rows.size())
            continue;
        if (!std::is_sorted(at.cbegin(), at.cend())) {
            out.noTime = QObject::tr("this record's time does not run forward");
            continue;
        }
        out.time = at;
        out.timeColumn = column;
        out.noTime.clear();
        break;
    }
    if (out.time.isEmpty() && out.noTime.isEmpty())
        out.noTime = QObject::tr("this record keeps no time");
    if (!out.time.isEmpty()) {
        bool any = false;
        for (int row = 0; row < samples.rows.size(); row++) {
            out.force << samples.number(row, forceColumn);
            any = any || !std::isnan(out.force.last());
        }
        if (!any) {
            out.time.clear();
            out.force.clear();
            out.noTime = QObject::tr("this record holds no force");
        }
    }
    if (!out.noTime.isEmpty() && !out.noImages.isEmpty()) {
        return QObject::tr("Nothing in %1 can give a frame its force: %2, and %3.")
            .arg(label, out.noImages, out.noTime);
    }
    record = out;
    return QString();
}
