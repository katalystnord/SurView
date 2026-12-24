#include "core/SurfaceShape.h"

#include "core/Correlation.h"

#include <QObject>

SurfaceShape surfaceShape(const CorrelationResult &result, double exaggeration)
{
    SurfaceShape shape;
    const auto drawn = [](const CorrelationPoint &point) {
        return point.converged && point.space.located && point.space.measured;
    };

    std::array<double, 3> average{};
    int measured = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!drawn(point))
            continue;
        average[0] += point.space.dx;
        average[1] += point.space.dy;
        average[2] += point.space.dz;
        measured++;
    }
    if (measured == 0)
        return shape;
    for (double &one : average)
        one /= measured;

    const auto moved = [&](double from, double by, double mean) {
        return from + mean + exaggeration * (by - mean);
    };
    const FieldMesh mesh = buildFieldMesh(result);
    QVector<int> place(mesh.pointSource.size(), -1);
    for (int i = 0; i < mesh.pointSource.size(); i++) {
        const CorrelationPoint &point = result.points.at(mesh.pointSource.at(i));
        if (!drawn(point))
            continue;
        const SpaceReading &s = point.space;
        place[i] = int(shape.at.size());
        shape.pointSource.append(mesh.pointSource.at(i));
        shape.at.append({moved(s.x, s.dx, average[0]), moved(s.y, s.dy, average[1]), moved(s.z, s.dz, average[2])});
    }
    for (const FieldMeshQuad &quad : mesh.quads) {
        const FieldMeshQuad kept{place.at(quad.a), place.at(quad.b), place.at(quad.c), place.at(quad.d)};
        if (kept.a >= 0 && kept.b >= 0 && kept.c >= 0 && kept.d >= 0)
            shape.quads.append(kept);
    }
    return shape;
}

QString surfaceNote(const CorrelationResult &result, const SurfaceShape &shape, double exaggeration)
{
    if (!result.twoCameras.used)
        return QObject::tr("One camera measures no depth, so there is no surface to show.");
    if (shape.isEmpty())
        return QObject::tr("Too few points were found in this frame to make a surface.");
    QString text = QObject::tr("The surface as two cameras measured it in this frame, in mm along the specimen.");
    if (exaggeration != 1.0) {
        text += QLatin1Char(' ')
                + QObject::tr("NOT its true shape: differences in movement are drawn %1 times as large. The "
                              "average movement is drawn as it is.")
                      .arg(exaggeration, 0, 'g', 4);
    } else {
        text += QLatin1Char(' ') + QObject::tr("Shape and movement are at their true size.");
    }
    const int missing = int(result.points.size() - shape.pointSource.size());
    if (missing > 0) {
        text += QLatin1Char(' ')
                + QObject::tr("%1 of %2 points were not measured, and are holes.").arg(missing).arg(result.points.size());
    }
    return text;
}
