#include "core/MeasurementGoal.h"

#include "core/Correlation.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace {

QString say(const char *text)
{
    return QCoreApplication::translate("MeasurementGoal", text);
}

} // namespace

QString movementText(double millimeters)
{
    return millimeters < 0.1 ? say("%1 µm").arg(millimeters * 1000.0, 0, 'g', 2)
                             : say("%1 mm").arg(millimeters, 0, 'g', 3);
}

QString readMeasurementGoal(const QString &path, MeasurementGoal &goal)
{
    const QString name = QFileInfo(path).fileName();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return say("%1 could not be read.").arg(name);
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (!root.contains(QStringLiteral("physicalParameters")))
        return say("%1 is not a pattern file. PatternFab writes one under Make > Plan a Measurement.").arg(name);
    if (!root.contains(QStringLiteral("measurementGoal")))
        return say("%1 does not say what it was made to measure. PatternFab writes that under Make > Plan a Measurement.").arg(name);
    const QJsonObject written = root[QStringLiteral("measurementGoal")].toObject();
    if (written[QStringLiteral("formatVersion")].toInt() != 1)
        return say("%1 was written by a newer PatternFab than this SurView knows.").arg(name);
    MeasurementGoal read;
    read.smallestMovementMm = written[QStringLiteral("smallestMovementMm")].toDouble();
    read.subsetRadius = written[QStringLiteral("subsetRadiusPx")].toInt();
    read.promisedNoisePx = written[QStringLiteral("promisedNoiseFloorPx")].toDouble();
    read.plannedPxPerMm = root[QStringLiteral("physicalParameters")].toObject()[QStringLiteral("imagingResolutionPxPerMm")].toDouble();
    read.name = name;
    if (!read.isSet())
        return say("The goal in %1 lacks the movement, the subset radius or the scale.").arg(name);
    goal = read;
    return QString();
}

QString measurementGoalNote(const MeasurementGoal &goal, int subsetRadius, double mmPerPixel)
{
    if (!goal.isSet())
        return QString();
    QString note = say("Goal: to see movements from %1 (%2).").arg(movementText(goal.smallestMovementMm), goal.name);
    if (subsetRadius != goal.subsetRadius)
        note += QLatin1Char(' ') + say("It was planned for a subset radius of %1 px.").arg(goal.subsetRadius);
    // A tenth is what somebody can set a camera up to; past it the plan was for another picture.
    if (const double now = mmPerPixel > 0.0 ? 1.0 / mmPerPixel : 0.0; now > 0.0 && std::abs(now / goal.plannedPxPerMm - 1.0) > 0.1)
        note += QLatin1Char(' ') + say("It was planned for %1 px to the millimeter, and this photograph has %2.")
                                       .arg(goal.plannedPxPerMm, 0, 'g', 3).arg(now, 0, 'g', 3);
    return note;
}

QStringList measurementGoalReport(const MeasurementGoal &goal, const CorrelationResult &result, int subsetRadius, double mmPerPixel)
{
    if (!goal.isSet() || result.points.isEmpty())
        return {};
    const bool inMm = result.twoCameras.used;
    const double scale = mmPerPixel > 0.0 ? mmPerPixel : 1.0 / goal.plannedPxPerMm;
    QVector<double> errors;
    for (const CorrelationPoint &point : result.points) {
        const double error = inMm ? point.space.error() : point.expectedError;
        if (point.converged && error >= 0.0)
            errors << error * (inMm ? 1.0 : scale);
    }
    if (errors.isEmpty())
        return {say("Goal: nothing can be said of it, since no point has an expected error.")};
    std::sort(errors.begin(), errors.end());
    const auto seen = std::upper_bound(errors.cbegin(), errors.cend(), goal.smallestMovementMm / kSeenAbove) - errors.cbegin();
    // ⚑ Of all points asked, not of those found: where nothing was found, nothing is seen.
    const double share = 100.0 * double(seen) / double(std::max(result.total(), 1));
    const double reached = errors.at(int(std::lround(0.95 * double(errors.size() - 1))));

    QStringList report;
    report << (share >= 95.0
                   ? say("Goal met: movements from %1 are seen at %2 per cent of the points, standing out three times from what each may be off.")
                   : say("Goal missed: movements from %1 are seen at only %2 per cent of the points, standing out three times from what each may be off."))
                  .arg(movementText(goal.smallestMovementMm)).arg(share, 0, 'f', share >= 99.95 || share < 0.05 ? 0 : 1);
    if (share < 95.0)
        report << say("95 of 100 points that were found see movements from %1.").arg(movementText(kSeenAbove * reached));
    if (!inMm) {
        report << say("The pattern promised noise of %1 px at 95 of 100 points, with a subset radius of %2 px. Reached: %3 px, with %4 px.")
                      .arg(goal.promisedNoisePx, 0, 'g', 2).arg(goal.subsetRadius).arg(reached / scale, 0, 'g', 2).arg(subsetRadius);
        if (mmPerPixel <= 0.0)
            report << say("The photographs have no scale, so the one planned for was used, %1 px to the millimeter. Mark a known length to be sure.")
                          .arg(goal.plannedPxPerMm, 0, 'g', 3);
    }
    return report;
}
