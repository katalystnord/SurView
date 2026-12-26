#pragma once

#include "core/FieldLayout.h"
#include "core/FieldMesh.h"

#include <QString>
#include <QVector>

struct CorrelationResult;

// A strain map as a relief: the more strain, the higher the place stands. The eye tells a
// plateau from a slow ramp by it, which a map of colors makes look alike.
//
// ⚑ A GRAPH, NOT A SHAPE. It makes a convincing likeness of a specimen that bulged, which
// is what one camera cannot see and two really measure (core/SurfaceShape.h). So what
// is said of it here never calls it a surface or a height, and gui/ReliefWindow draws
// it as nothing measured is drawn.
struct Relief
{
    QVector<int> pointSource;       // into CorrelationResult::points
    QVector<double> value;          // the strain there

    // Only where all four corners have a value: one without has nowhere to stand.
    QVector<FieldMeshQuad> quads;
    int without = 0;                // points of the field that have none

    bool isEmpty() const { return quads.isEmpty(); }
};

// Empty for a map that is not of strain.
Relief strainRelief(const CorrelationResult &result, FieldChannel channel);

// How many px of the picture a strain of 0.01 stands tall, so that it shows well: a third as
// tall as the field is wide, to a round number, and less where the strain is hardly more than
// its own expected error. 0 when there is nothing to show.
double reliefTallness(const CorrelationResult &result, const Relief &relief);

// Round values from least to most, zero among them, to mark the axis with: two to seven.
QVector<double> reliefTicks(double least, double most);

// The scale, which nobody could guess from the picture: "0.01 of strain stands 200 px tall".
QString reliefScale(double tallness);

QString reliefNote(const CorrelationResult &result, FieldChannel channel, const Relief &relief);
