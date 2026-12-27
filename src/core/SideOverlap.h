#pragma once

#include <QVector>

#include <Eigen/Core>

#include <optional>
#include <vector>

// Two sides of one specimen, each measured from a reference photograph of its own (core/OneCamera.h). They are in one
// frame because the camera's places are, and are never laid over each other. So where both show the same
// spot, how far they disagree is a check of all of it.

struct MeasuredSide
{
    Eigen::Vector3d camera = Eigen::Vector3d::Zero();   // where its reference photograph was taken from
    // Of a state, the reference first, and of a point, the same in each; empty where not located. mm.
    std::vector<std::vector<std::optional<Eigen::Vector3d>>> places;
};

struct SideOverlap
{
    int first = 0, second = 0;      // which sides; the caller's to say
    int points = 0;                 // of the first that the second shows too
    double apart = 0.0;             // mm, the middle one, on the reference state, straight out of the surface
    QVector<double> movedApart;     // mm, the middle difference in movement, for each later state; may be not-a-number
};

// ⚑ No point of one is a point of the other, so the second's surface is laid through its points right around, curved as
// it is. Nothing where they share fewer than ten points.
std::optional<SideOverlap> overlapOf(const MeasuredSide &first, const MeasuredSide &second);
