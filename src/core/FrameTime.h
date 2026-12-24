#pragma once

#include "core/ImageRecord.h"

#include <QString>
#include <QVector>

// When each frame of a sequence was taken, in seconds, and where that came from.
//
// ⚑ SurView does not know when a frame was taken; a file or a person tells it.
// So the source is the user's choice, it is written beside every time, and a
// frame the source says nothing about has NO time rather than a guessed one.
//
// Not a run setting: it changes nothing that is measured, so it can be given,
// or corrected, after a run and before exporting.
enum class FrameTimeSource
{
    None,
    ImageMetadata,   // the date taken recorded in each image file
    FileName,        // read out of the name by a pattern
    FrameRate,       // evenly spaced, so many a second
    FrameInterval,   // evenly spaced, so many seconds apart
};

struct FrameTimeSettings
{
    FrameTimeSource source = FrameTimeSource::None;

    // For FileName: the name without its extension, where * stands for anything
    // and {h}, {min}, {s}, {ms}, {us} for the numbers that add up to the time.
    // {hh}, {mm}, {ss} are the same two digits wide, for a clock time written
    // without separators.
    QString pattern = QStringLiteral("*_{s}s");

    double framesPerSecond = 1.0;
    double secondsBetween = 1.0;

    // For ImageMetadata: count from when the load went on, as creep is read,
    // rather than from the reference image. The user's to say: no file knows
    // when a weight was hung. Read on the camera's own clock, in seconds since
    // 1970 as if it were UTC, like CaptureTime::wallSeconds.
    bool fromLoading = false;
    qint64 loadedAt = 0;
};

// Single source for the panel's list, the project file and the exported files.
struct FrameTimeSourceChoice
{
    FrameTimeSource source;
    QString key;    // fixed: written to files, matched by programs
    QString name;   // what the panel shows
};
QVector<FrameTimeSourceChoice> offeredFrameTimeSources();
QString frameTimeSourceKey(FrameTimeSource source);

struct FrameTime
{
    bool known = false;
    double seconds = 0.0;
};

struct FrameTimes
{
    FrameTimeSource source = FrameTimeSource::None;
    QVector<FrameTime> frames;   // one per image asked about, in their order
    // The reference image's own, on the same clock: often zero, but not where
    // the names carry a clock that was running before it.
    FrameTime reference;
    // Zero is when the load went on, so an image before it carries none.
    bool fromLoading = false;

    // What the times are and what zero is, as one sentence for the file.
    QString statement;
    // Why some or all frames have none. Empty when nothing is wrong.
    QString problem;

    int known() const;
    // Whether the frames can stand on a time axis: every one has a time, and
    // each is later than the one before.
    bool usableAsAxis() const;
};

// One frame: its image, and its place among the imported target images, from 1.
// The place, not the frame number, because a target that could not be measured
// still took up its interval.
struct TimedFrame
{
    ImageRecord image;
    int place = 0;
};

FrameTimes frameTimes(const FrameTimeSettings &settings, const ImageRecord &reference,
                      const QVector<TimedFrame> &frames);

// What the panel says about the choice, following it live.
QString frameTimesNote(const FrameTimes &times);
// The same in the few words a folded section has room for.
QString frameTimesSummary(const FrameTimes &times);
