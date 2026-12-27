#pragma once

#include "core/FrameForce.h"
#include "core/FrameTime.h"
#include "core/Series.h"
#include "core/StereoSurface.h"

#include <QPointF>
#include <QSize>
#include <QString>
#include <QVector>

#include <memory>

// Following separate marks: dots, code markers, and patches of pattern such as the
// islands of a cut sticker. Beside the dense field and not in it: marks need no
// speckle between them, may move independently, and are few enough to name.
//
// ⚑ THREE KINDS, THREE WAYS, and which is measured, not chosen (2026-12-24, on
// simulated photographs). A plain dot looks the same however it is turned, and
// correlating a subset on one failed two times out of three; an ellipse fitted to
// its outline found every one, to about 0.01 px, also in other light. A patch of
// speckle correlates to 0.003 px and has no outline to fit.
struct Mark
{
    enum Kind { Dot, Code, Patch };

    QString name;
    Kind kind = Dot;
    QPointF at;             // reference px
    double radius = 0.0;    // px: a dot's mean one, half a marker's side, a patch's subset
    int number = 0;         // a code marker's own

    // Stands on something that does not move with the specimen. Two or more of
    // these take the camera's own movement out.
    bool still = false;
};

QString markKindName(Mark::Kind kind);

// A photograph opened for this: its gray values, its dots and its code markers,
// found once.
class MarkPhoto
{
public:
    explicit MarkPhoto(const QString &path);
    bool isValid() const;
    QString path() const;
    QSize size() const;

    struct Data;
    const Data &data() const { return *m_data; }

private:
    std::shared_ptr<const Data> m_data;
};

// Every dot that stands alone and every code marker, named from the top left:
// M1, M2, ... and the markers by their own number, C7.
QVector<Mark> findMarks(const MarkPhoto &photo);

// The mark a click at `at` means: the dot or marker there, else a patch of
// `patchRadius` around it. No name when neither can be: `why` says so.
Mark markAt(const MarkPhoto &photo, const QPointF &at, int patchRadius, QString *why);

// "M4": the first not taken.
QString nextMarkName(const QVector<Mark> &marks);

struct MarkReading
{
    bool found = false;
    QPointF at;             // where it is in this photograph
    QPointF moved;          // from the reference, in its px, with the camera's movement out
    // One standard deviation of `at`, px, from how well the outline or the pattern
    // fits. It knows nothing of a lens or of light that fell from another side.
    double noise = 0.0;
    double correlation = 0.0;   // a patch's
    QString why;            // when not found

    // With two cameras (core/StereoMarks.h). `at` is where the left one has it, and
    // `found` means that both do and that they agree.
    bool inLeft = false, inRight = false;
    QPointF right;          // px
    SpacePoint from, place; // on the reference and now, in the left camera's frame, mm, with a movement of the cameras out
    SpacePoint movement;    // mm, along the axes of the marks
};

struct MarkFrame
{
    QString path;
    QString problem;        // the whole photograph could not be read
    QVector<MarkReading> readings;      // one for each mark

    // The camera's movement, from the marks that stand still.
    int stillUsed = 0;
    bool cameraOut = false;
    // ⚑ It should have been taken out and could not: too few of the marks that stand still
    // were found. No movement is given then, for it would be the camera's as well.
    bool cameraMissed = false;
    bool tilt = false;
    double cameraRms = 0.0;     // px, of the still marks about it
    double cameraShift = 0.0;   // px, the farthest any mark was moved by it

    // With two cameras: those three are of both together, in space and in mm.
    bool twoCameras = false;
    QString rightPath;
    double mismatch = SpacePoint::kNone;    // px, the middle one of the marks'

    int found() const;
};

// `before` is the frame before, or null for the first: where the marks are looked
// for first.
//
// ⚑ WHICH DOT IS WHICH is told by the pattern they make together, not by which is
// nearest: a row of dots moved by most of its own spacing would be read as moved
// back by the rest. Where the pattern fits in two ways, no dot is read.
// With `alone` false it is one of two cameras, whose movement is found in space:
// the marks that stand still are known as such and take nothing out here.
MarkFrame followMarks(const MarkPhoto &reference, const QVector<Mark> &marks, const MarkPhoto &photo,
                      const MarkFrame *before = nullptr, bool alone = true);

// A length between two marks, as an extensometer over the field is between two
// places on it.
struct MarkGauge
{
    int a = 0, b = 0;
};

Series markGaugeSeries(const QVector<Mark> &marks, const MarkGauge &gauge, const QVector<MarkFrame> &frames,
                       ExtensometerQuantity quantity);
Series markMovementSeries(const QVector<Mark> &marks, int mark, const QVector<MarkFrame> &frames);
// Toward the cameras; only with two of them.
Series markApproachSeries(const QVector<Mark> &marks, int mark, const QVector<MarkFrame> &frames);

QString cameraMissedSentence(int frame);

// What a run found, in a few sentences.
QString marksReport(const QVector<Mark> &marks, const QVector<MarkFrame> &frames);

// One row for each mark in each frame. A mark that was not found has empty cells.
QString marksCsv(const QVector<Mark> &marks, const QVector<MarkFrame> &frames, const FrameTimes &times,
                 const FrameForces &forces);
