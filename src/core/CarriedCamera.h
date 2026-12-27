#pragma once

#include "core/CalibrationBoard.h"
#include "core/ImageRecord.h"
#include "core/OneCamera.h"
#include "core/SequenceRunner.h"

// A project measured in space with ONE camera, carried around a specimen that stands still
// (docs/specs/one-camera-3d-design.md; the measuring is core/OneCamera.h): which photographs belong
// together, and every sentence said about it.

// The photographs taken at one time, in the order of their names, which is how a camera numbers them.
struct CarriedState
{
    QString name;               // the folder's
    QString folder;
    QVector<ImageRecord> photos;    // hash and time only: they are not decoded until they are measured

    QStringList paths() const;
};

// A folder with photographs in it is one state; one with only folders in it is a state for each of those
// that has photographs. In the order of their names.
QVector<CarriedState> statesIn(const QString &folder);

struct CarriedPlan
{
    QString refusal;            // why nothing can be measured; empty when it can
    int referencePhoto = -1;    // of the first state
    QVector<int> order;         // the later states that can be measured
    QMap<int, QString> skipped; // and those that cannot, with why
    bool isEmpty() const { return order.isEmpty(); }
};

CarriedPlan planCarried(const CalibrationBoard &board, const QVector<CarriedState> &states, const ImageRecord &reference);

QString carriedCameraLabel();
QString carriedCameraNote(bool on, const CarriedPlan &plan, const QVector<CarriedState> &states, const ImageRecord &reference);
QString carriedCameraSettingsNote();
QString boardNote(const CalibrationBoard &board);
// ⚑ What no photograph can show. Stated wherever a result is.
QString carriedCameraLimitation();

// How far it moved while it was photographed, and how sure that is.
QString driftStatement(const StateDrift &drift);

// Whether the board stood where it did in the first state, as told by the markers beside it.
QString boardStatement(const BoardStill &board);

// For the log and the files. Nothing unless the result is of one camera carried around.
QStringList carriedCameraReport(const CorrelationResult &result);

// The same signals as any other sequence, a frame for each state after the first. ⚑ All of them at the end: where the
// camera stood is one solution over all photographs.
class CarriedRunner : public SequenceRunner
{
    Q_OBJECT

public:
    // `job` without points and settings, which come from the region and from `settings`.
    CarriedRunner(CorrelationSettings settings, RegionOfInterest roi, OneCameraJob job, QSize photograph,
                  QObject *parent = nullptr);

    void run() override;

private:
    OneCameraJob m_job;
    QSize m_photograph;
};
