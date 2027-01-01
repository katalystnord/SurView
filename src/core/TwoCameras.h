#pragma once

#include "core/Correlation.h"
#include "core/ImageRecord.h"
#include "core/StereoCalibration.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

// A project measured with two cameras: which photographs belong together, and
// what of the settings such a run uses. No engine and no window.

// Which left targets are measured, each with the right one taken at the same
// moment. ⚑ Two photographs of different moments give a plausible and entirely
// wrong shape, so nothing is paired by its place in a list: by the number in
// the names, and what has no partner is left out with the reason.
struct TwoCameraPlan
{
    QString refusal;            // why nothing can be measured; empty when it can
    QVector<int> order;         // left targets, in frame order
    QVector<int> partner;       // the right target of each
    QMap<int, QString> skipped; // left target -> why not
    QStringList rightAlone;     // right photographs with no left partner

    bool isEmpty() const { return order.isEmpty(); }
    // The right target of a left one, or -1.
    int partnerOf(int leftTarget) const;
};

TwoCameraPlan planTwoCameras(const ImageRecord &leftReference, const QVector<ImageRecord> &leftTargets,
                             const ImageRecord &rightReference, const QVector<ImageRecord> &rightTargets,
                             const StereoCalibration &calibration);

// The panel's settings as a run with two cameras uses them: what it does not
// use is set to what it does instead, so a file never states a setting that
// measured nothing.
CorrelationSettings twoCameraSettings(CorrelationSettings settings);

// Those, for the reader who sees the controls greyed.
QString twoCameraSettingsNote();

// What was measured with, and how well the cameras agreed: for the report and
// for both files. Empty lines for a run with one camera.
QStringList twoCameraReport(const CorrelationResult &result);

// The Analysis panel's words.
QString twoCamerasLabel();
QString twoCamerasNote(bool on, const TwoCameraPlan &plan);

// Cameras that may have turned, with no still ground in the picture.
QString camerasTurnedLabel();
QString camerasTurnedNote(bool on, bool ground, bool length = false);
// Why an end of that length does not belong in the region measured.
QString lengthInsideTurnedNote();
// Beside every map of such a frame; empty for any other.
QString togetherNotKnownNote(const CorrelationResult &result);

// ⚑ What no number of such a run can show.
QString twoCameraLimitation();
