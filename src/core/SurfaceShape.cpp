#include "core/SurfaceShape.h"

#include "core/Correlation.h"

#include <QObject>

#include <algorithm>

namespace {

bool drawn(const CorrelationPoint &point)
{
    return point.converged && point.space.located && point.space.measured;
}

// Along the first side's axes; a movement is turned and not shifted.
std::array<double, 3> turned(const std::array<double, 12> &to, const std::array<double, 3> &v, bool place)
{
    std::array<double, 3> out;
    for (size_t k = 0; k < 3; k++)
        out[k] = to[3 * k] * v[0] + to[3 * k + 1] * v[1] + to[3 * k + 2] * v[2] + (place ? to[9 + k] : 0.0);
    return out;
}

} // namespace

QVector<SurfaceShape> surfaceShapes(const QVector<CorrelationResult> &sides, double exaggeration)
{
    std::array<double, 3> average{};
    int measured = 0;
    for (const CorrelationResult &side : sides) {
        for (const CorrelationPoint &point : side.points) {
            if (!drawn(point))
                continue;
            const auto by = turned(side.twoCameras.toFirst, {point.space.dx, point.space.dy, point.space.dz}, false);
            for (size_t k = 0; k < 3; k++)
                average[k] += by[k];
            measured++;
        }
    }
    for (double &one : average)
        one /= std::max(1, measured);

    QVector<SurfaceShape> shapes;
    for (const CorrelationResult &side : sides) {
        SurfaceShape shape;
        const FieldMesh mesh = buildFieldMesh(side);
        QVector<int> place(mesh.pointSource.size(), -1);
        for (int i = 0; i < mesh.pointSource.size(); i++) {
            const CorrelationPoint &point = side.points.at(mesh.pointSource.at(i));
            if (!drawn(point))
                continue;
            const SpaceReading &s = point.space;
            auto at = turned(side.twoCameras.toFirst, {s.x, s.y, s.z}, true);
            const auto by = turned(side.twoCameras.toFirst, {s.dx, s.dy, s.dz}, false);
            for (size_t k = 0; k < 3; k++)
                at[k] += average[k] + exaggeration * (by[k] - average[k]);
            place[i] = int(shape.at.size());
            shape.pointSource.append(mesh.pointSource.at(i));
            shape.at.append(at);
        }
        for (const FieldMeshQuad &quad : mesh.quads) {
            const FieldMeshQuad kept{place.at(quad.a), place.at(quad.b), place.at(quad.c), place.at(quad.d)};
            if (kept.a >= 0 && kept.b >= 0 && kept.c >= 0 && kept.d >= 0)
                shape.quads.append(kept);
        }
        shapes.append(shape);
    }
    return shapes;
}

SurfaceShape surfaceShape(const CorrelationResult &result, double exaggeration)
{
    return surfaceShapes({result}, exaggeration).first();
}

QString surfaceNote(const CorrelationResult &result, const SurfaceShape &shape, double exaggeration)
{
    return surfaceNote(QVector<CorrelationResult>{result}, QVector<SurfaceShape>{shape}, exaggeration);
}

QString surfaceNote(const QVector<CorrelationResult> &sides, const QVector<SurfaceShape> &shapes, double exaggeration)
{
    if (!std::all_of(sides.cbegin(), sides.cend(), [](const CorrelationResult &side) { return side.twoCameras.used; }))
        return QObject::tr("One camera measures no depth, so there is no surface to show.");
    if (std::all_of(shapes.cbegin(), shapes.cend(), [](const SurfaceShape &shape) { return shape.isEmpty(); }))
        return QObject::tr("Too few points were found in this frame to make a surface.");
    QString text = sides.size() > 1
                       ? QObject::tr("The surface as it was measured in this frame, %1 sides of it, in mm along the first side's axes. "
                                     "The sides lie where the camera's places put them, not fitted to each other. In the maps along y "
                                     "and z, each side has its own.").arg(sides.size())
                       : QObject::tr("The surface as it was measured in this frame, in mm along the specimen.");
    if (exaggeration != 1.0) {
        text += QLatin1Char(' ')
                + QObject::tr("NOT its true shape: differences in movement are drawn %1 times as large. The "
                              "average movement is drawn as it is.")
                      .arg(exaggeration, 0, 'g', 4);
    } else {
        text += QLatin1Char(' ') + QObject::tr("Shape and movement are at their true size.");
    }
    int all = 0, missing = 0;
    for (int i = 0; i < sides.size(); i++) {
        all += int(sides.at(i).points.size());
        missing += int(sides.at(i).points.size() - shapes.at(i).pointSource.size());
    }
    if (missing > 0)
        text += QLatin1Char(' ') + QObject::tr("%1 of %2 points were not measured, and are holes.").arg(missing).arg(all);
    return text;
}
