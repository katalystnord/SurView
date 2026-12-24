#pragma once

#include "core/FieldMesh.h"

#include <QString>
#include <QVector>

#include <array>

struct CorrelationResult;

// The surface two cameras measured, as the solid it is: where each point stands
// in one frame, in mm along the specimen, and what lies between them. No
// drawing here; gui/SurfaceWindow draws it.
struct SurfaceShape
{
    QVector<int> pointSource;               // into CorrelationResult::points
    QVector<std::array<double, 3>> at;      // mm, one for each of those

    // Only where all four corners were measured in this frame. ⚑ Unlike the
    // exported file, which keeps every cell that was attempted: a corner that
    // was not found has no place to be drawn at, and a surface stretched over
    // the gap would be one nobody measured.
    QVector<FieldMeshQuad> quads;

    bool isEmpty() const { return quads.isEmpty(); }
};

// `exaggeration` multiplies how each point's movement differs from the average
// one, which is drawn as it is: enlarged as well, a specimen that was only
// carried along would leave the picture. 1 is the shape as measured.
SurfaceShape surfaceShape(const CorrelationResult &result, double exaggeration = 1.0);

// What is on screen, in words: that it is measured shape, by how much the
// movement is enlarged, and what is missing.
QString surfaceNote(const CorrelationResult &result, const SurfaceShape &shape, double exaggeration);
