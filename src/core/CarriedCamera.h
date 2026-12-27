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
    QVector<int> sidePhotos;    // the reference photograph of each side, in the first state
    QVector<int> order;         // the later states that can be measured
    QMap<int, QString> skipped; // and those that cannot, with why
    bool isEmpty() const { return order.isEmpty(); }
};

// `sides` are the reference photographs: one, or for a specimen seen from all round, one for each side.
CarriedPlan planCarried(const CalibrationBoard &board, const QVector<CarriedState> &states, const QVector<ImageRecord> &sides);

QString carriedCameraLabel();
QString carriedCameraNote(bool on, const CarriedPlan &plan, const QVector<CarriedState> &states, const ImageRecord &reference);
// ⚑ Without leaving out a changed pattern: seen from the side, every pattern looks changed.
CorrelationSettings carriedCameraSettings(CorrelationSettings settings);
QString carriedCameraSettingsNote();
QString boardNote(const CalibrationBoard &board);
// ⚑ What no photograph can show. Stated wherever a result is.
QString carriedCameraLimitation();

// How far it moved while it was photographed, and how sure that is.
QString driftStatement(const StateDrift &drift);

// Whether the board stood where it did in the first state, as told by the markers beside it.
QString boardStatement(const BoardStill &board);

// Another side that shows the same spots as `side` does, in later state `state` (from 0).
QString overlapStatement(const SideOverlap &overlap, int side, int state);

// For the log and the files. Nothing unless the result is of one camera carried around.
QStringList carriedCameraReport(const CorrelationResult &result);

// The same signals as any other sequence, a frame for each state after the first. ⚑ All of them at the end: where the
// camera stood is one solution over all photographs. With several sides, every state of the first comes first, and
// TwoCameraRecord::side says whose a result is.
class CarriedRunner : public SequenceRunner
{
    Q_OBJECT

public:
    struct Side
    {
        int referencePhoto = 0;     // of the first state
        QSize photograph;
        RegionOfInterest roi;
    };
    // `job` without sides, points and settings, which come from `sides` and from `settings`.
    CarriedRunner(CorrelationSettings settings, QVector<Side> sides, OneCameraJob job, QObject *parent = nullptr);

    void run() override;

private:
    OneCameraJob m_job;
    QVector<Side> m_sides;
};
