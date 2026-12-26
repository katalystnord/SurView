#include "core/Relief.h"

#include "core/Correlation.h"

#include <QLocale>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <vector>

Relief strainRelief(const CorrelationResult &result, FieldChannel channel)
{
    Relief relief;
    if (!fieldChannelIsStrain(channel))
        return relief;
    const QVector<float> laid = layoutField(result, channel);
    const FieldMesh mesh = buildFieldMesh(result);
    QVector<int> place(mesh.pointSource.size(), -1);
    for (int i = 0; i < mesh.pointSource.size(); i++) {
        const float value = laid.value(result.points.at(mesh.pointSource.at(i)).gridIndex, NAN);
        if (!std::isfinite(value))
            continue;
        place[i] = int(relief.value.size());
        relief.pointSource.append(mesh.pointSource.at(i));
        relief.value.append(value);
    }
    relief.without = int(result.points.size() - relief.value.size());
    for (const FieldMeshQuad &quad : mesh.quads) {
        const FieldMeshQuad kept{place.at(quad.a), place.at(quad.b), place.at(quad.c), place.at(quad.d)};
        if (kept.a >= 0 && kept.b >= 0 && kept.c >= 0 && kept.d >= 0)
            relief.quads.append(kept);
    }
    return relief;
}

double reliefTallness(const CorrelationResult &result, const Relief &relief)
{
    if (relief.isEmpty())
        return 0.0;
    // From zero, which is where it stands on.
    double least = 0, most = 0, left = 1e30, right = -1e30, top = 1e30, bottom = -1e30;
    for (int i = 0; i < relief.value.size(); i++) {
        const CorrelationPoint &p = result.points.at(relief.pointSource.at(i));
        least = std::min(least, relief.value.at(i));
        most = std::max(most, relief.value.at(i));
        left = std::min<double>(left, p.x);
        right = std::max<double>(right, p.x);
        top = std::min<double>(top, p.y);
        bottom = std::max<double>(bottom, p.y);
    }
    if (!(most > least))
        return 0.0;
    // A specimen that did not strain has only its errors to show, and is not made a mountain of.
    std::vector<double> errors;
    for (int source : relief.pointSource)
        if (result.points.at(source).strainError > 0)
            errors.push_back(result.points.at(source).strainError);
    if (!errors.empty()) {
        std::nth_element(errors.begin(), errors.begin() + long(errors.size() / 2), errors.end());
        most = std::max(most, least + 20 * errors[errors.size() / 2]);
    }
    const double exact = 0.01 * std::max(right - left, bottom - top) / 3 / (most - least);
    const double ten = std::pow(10.0, std::floor(std::log10(exact)));
    return exact >= 5 * ten ? 5 * ten : exact >= 2 * ten ? 2 * ten : ten;
}

QVector<double> reliefTicks(double least, double most)
{
    QVector<double> ticks;
    const double range = std::max(most, 0.0) - std::min(least, 0.0);
    if (!(range > 0))
        return {0.0};
    const double ten = std::pow(10.0, std::floor(std::log10(range)));
    double step = 2 * ten;
    for (double part : {1.0, 0.5, 0.2})
        if (range / (part * ten) <= 6)
            step = part * ten;
    for (int i = int(std::ceil(std::min(least, 0.0) / step - 1e-9)); i * step <= std::max(most, 0.0) + 1e-9 * step; i++)
        ticks.append(i * step);
    return ticks;
}

QString reliefScale(double tallness)
{
    return QObject::tr("0.01 of strain stands %1 px tall").arg(QLocale::c().toString(tallness, 'g', 4));
}

QString reliefNote(const CorrelationResult &result, FieldChannel channel, const Relief &relief)
{
    if (!fieldChannelIsStrain(channel))
        return QObject::tr("Only strain is shown this way. Choose a map of strain in the main window.");
    if (relief.isEmpty())
        return QObject::tr("Too few points have strain in this frame.");
    QString text = QObject::tr("%1 as a graph over the picture: the more strain, the taller. It is NOT the shape of the specimen, "
                               "which may be quite flat.").arg(fieldChannelName(channel));
    if (relief.without > 0)
        text += QLatin1Char(' ') + QObject::tr("%1 of %2 points have no strain, and are holes.").arg(relief.without).arg(result.points.size());
    return text + QLatin1Char(' ') + QObject::tr("A peak hides what is behind it: From Above shows all of it, as the flat map does.");
}
