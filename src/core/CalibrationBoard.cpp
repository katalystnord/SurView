#include "core/CalibrationBoard.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

#include <cmath>

namespace {

QString said(const char *text) { return QObject::tr(text); }

// The text the specification hashes: every number that decides where a dot is.
QString idOf(const CalibrationBoard &b)
{
    const auto mm = [](double value) { return QString::number(value, 'f', 6); };
    const auto cell = [](const QPoint &p) {
        return QStringLiteral("%1,%2").arg(p.x()).arg(p.y());
    };
    const QStringList parts{
        QStringLiteral("calibration-board-1"), QString::number(b.columns),
        QString::number(b.rows), mm(b.spacing), mm(b.dotDiameter), mm(b.ringHole),
        cell(b.originRing), cell(b.xRing), cell(b.yRing),
        mm(b.firstDot.x()) + QLatin1Char(',') + mm(b.firstDot.y()),
        mm(b.size.width()) + QLatin1Char(',') + mm(b.size.height())};
    return QString::fromLatin1(
               QCryptographicHash::hash(parts.join(QLatin1Char(';')).toUtf8(),
                                        QCryptographicHash::Sha256).toHex())
        .left(8).toUpper();
}

} // namespace

QString readCalibrationBoard(const QString &path, CalibrationBoard &board)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QObject::tr("The board file could not be opened: %1").arg(file.errorString());
    return calibrationBoardFromJson(QJsonDocument::fromJson(file.readAll()).object(), board);
}

QString calibrationBoardFromJson(const QJsonObject &o, CalibrationBoard &board)
{
    if (o.value(QLatin1String("format")).toString() != QLatin1String("calibration-board"))
        return said("This is not a calibration board file.");
    if (o.value(QLatin1String("format_version")).toInt() != 1)
        return QObject::tr("This board file is version %1, and this SurView reads version 1.")
            .arg(o.value(QLatin1String("format_version")).toVariant().toString());

    QStringList missing;
    const auto number = [&](const char *name) {
        const QJsonValue v = o.value(QLatin1String(name));
        if (!v.isDouble())
            missing << QLatin1String(name);
        return v.toDouble();
    };
    const auto pair = [&](const char *name) {
        const QJsonArray a = o.value(QLatin1String(name)).toArray();
        if (a.size() != 2 || !a.at(0).isDouble() || !a.at(1).isDouble()) {
            missing << QLatin1String(name);
            return QPointF();
        }
        return QPointF(a.at(0).toDouble(), a.at(1).toDouble());
    };
    const auto cell = [&](const char *name) { return pair(name).toPoint(); };

    CalibrationBoard b;
    b.id = o.value(QLatin1String("id")).toString();
    b.columns = int(number("columns"));
    b.rows = int(number("rows"));
    b.spacing = number("spacing_mm");
    b.dotDiameter = number("dot_diameter_mm");
    b.ringHole = number("ring_hole_diameter_mm");
    b.originRing = cell("origin_ring");
    b.xRing = cell("x_ring");
    b.yRing = cell("y_ring");
    b.firstDot = pair("first_dot_mm");
    const QPointF size = pair("board_size_mm");
    b.size = QSizeF(size.x(), size.y());
    const QPointF lengths = pair("check_lengths_mm");
    b.checkLengthX = lengths.x();
    b.checkLengthY = lengths.y();
    if (!missing.isEmpty())
        return QObject::tr("The board file does not say: %1.").arg(missing.join(QStringLiteral(", ")));

    if (b.id != idOf(b))
        return QObject::tr("The numbers in this board file do not belong to the board %1: they "
                           "were changed after it was made. Export the board again.").arg(b.id);

    // Its own numbers can still describe no board that could be read.
    const auto on = [&](const QPoint &p) {
        return p.x() >= 0 && p.x() < b.columns && p.y() >= 0 && p.y() < b.rows;
    };
    if (!(b.rows > 1 && b.columns > b.rows && b.spacing > 0.0 && b.dotDiameter > 0.0
          && b.dotDiameter < b.spacing && b.ringHole > 0.0 && b.ringHole < b.dotDiameter)
        || !on(b.originRing) || !on(b.xRing) || !on(b.yRing)
        || b.xRing.y() != b.originRing.y() || b.xRing.x() <= b.originRing.x()
        || b.yRing.x() != b.originRing.x() || b.yRing.y() <= b.originRing.y())
        return said("The board file describes a board that cannot be read.");
    board = b;
    return {};
}

QJsonObject calibrationBoardToJson(const CalibrationBoard &b)
{
    const auto cell = [](const QPoint &p) { return QJsonArray{p.x(), p.y()}; };
    return {{QStringLiteral("format"), QStringLiteral("calibration-board")},
            {QStringLiteral("format_version"), 1},
            {QStringLiteral("id"), b.id},
            {QStringLiteral("columns"), b.columns},
            {QStringLiteral("rows"), b.rows},
            {QStringLiteral("spacing_mm"), b.spacing},
            {QStringLiteral("dot_diameter_mm"), b.dotDiameter},
            {QStringLiteral("ring_hole_diameter_mm"), b.ringHole},
            {QStringLiteral("origin_ring"), cell(b.originRing)},
            {QStringLiteral("x_ring"), cell(b.xRing)},
            {QStringLiteral("y_ring"), cell(b.yRing)},
            {QStringLiteral("first_dot_mm"), QJsonArray{b.firstDot.x(), b.firstDot.y()}},
            {QStringLiteral("board_size_mm"), QJsonArray{b.size.width(), b.size.height()}},
            {QStringLiteral("check_lengths_mm"), QJsonArray{b.checkLengthX, b.checkLengthY}}};
}
