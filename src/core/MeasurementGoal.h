#pragma once

#include <QString>
#include <QStringList>

struct CorrelationResult;

// What a pattern was drawn to let a camera see, from its own file
// (PatternFab's docs/specs/measurement-goal-v1.md), and after a run what of it was reached.
//
// ⚑ Held against the EXPECTED ERROR, never the noise floor: on speckles four pixels wide the floor reads half
// as much again as the true scatter, since some of the pattern is taken for noise (0.0105 px where points
// scattered by 0.005 to 0.007), and a goal that was met would be called missed.
struct MeasurementGoal
{
    double smallestMovementMm = 0.0;
    int subsetRadius = 0;
    double promisedNoisePx = 0.0;
    double plannedPxPerMm = 0.0;
    QString name;       // of the file it came from

    bool isSet() const { return smallestMovementMm > 0.0 && subsetRadius > 0 && plannedPxPerMm > 0.0; }
};

// A movement is seen where it is this many times what the point may be off.
constexpr double kSeenAbove = 3.0;

// `goal` is left as it was where there is a reason, which is what is returned.
QString readMeasurementGoal(const QString &path, MeasurementGoal &goal);

// A length on a specimen as a person would say it: micrometers below a tenth of a millimeter.
QString movementText(double millimeters);

// What the panel says: the goal, and whether the radius on it is the one planned for.
QString measurementGoalNote(const MeasurementGoal &goal, int subsetRadius, double mmPerPixel);

// What was reached, for the report of a run. `mmPerPixel` 0 where the photographs have no scale; the one planned
// for is then used, and said. With two cameras it is not needed.
QStringList measurementGoalReport(const MeasurementGoal &goal, const CorrelationResult &result, int subsetRadius, double mmPerPixel);
