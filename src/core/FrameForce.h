#pragma once

#include "core/FrameTime.h"
#include "core/TestRecord.h"

#include <QHash>
#include <QString>
#include <QVector>

// The force on the specimen when each frame was taken, and where that came from
// (docs/specs/field-export-v1.md, section 5).
//
// Like a frame's time (core/FrameTime.h): told to SurView, not known to it;
// written with its source; absent where the source says nothing; and no run
// setting, so it can be given after a run.
enum class FrameForceSource
{
    None,
    RecordByImage,   // the test record lists this very image, by SHA-256
    RecordByTime,    // the frame's time against the record's force channel
    Typed,
    HungMass,        // one weight, hanging for the whole test
};

struct FrameForceSettings
{
    FrameForceSource source = FrameForceSource::None;
    QString recordPath;

    // For RecordByTime: what the record's clock read when the frames' reads
    // zero. The two were started by different hands, so only the user knows.
    double recordTimeAtZero = 0.0;

    // For Typed: in newtons, by the image's SHA-256, so a force stays with its
    // picture when targets are added, removed or moved.
    QHash<QString, double> typed;
    // For HungMass. Whether it was already hanging in the reference image is
    // asked only while the frame times do not say.
    double massKg = 0.0;
    bool massOnReference = false;
};

// Standard gravity, m/s2. The local value differs by up to about 0.3 %.
inline constexpr double kGravity = 9.80665;

struct FrameForceSourceChoice
{
    FrameForceSource source;
    QString key;    // fixed, for the project file
    QString name;
};
QVector<FrameForceSourceChoice> offeredFrameForceSources();

// Why `record`, once open, cannot serve a source; empty when it can.
QString frameForceUnavailable(FrameForceSource source, const TestRecord &record);

struct FrameForce
{
    bool known = false;
    double newtons = 0.0;
};

struct FrameForces
{
    FrameForceSource source = FrameForceSource::None;
    QVector<FrameForce> frames;

    // The force on the specimen in the reference image. Every displacement is
    // counted from there, so a preloaded specimen's field is the change since
    // the preload and not since zero. Not known is not zero.
    FrameForce reference;

    // The exported file's fixed words; empty where they do not apply.
    QString sourceKey;   // test_record, typed, hung_mass
    QString joinKey;     // sha256, time
    QString record;      // which record, and its SHA-256
    QString statement;   // the same for a person
    QString problem;     // why some or all frames have none

    int known() const;
};

// `times` are the frames' own, one each, in the same order.
FrameForces frameForces(const FrameForceSettings &settings, const TestRecord &record,
                        const FrameTimes &times, const ImageRecord &reference,
                        const QVector<TimedFrame> &frames);

QString frameForcesNote(const FrameForces &forces);
QString frameForcesSummary(const FrameForces &forces);

// Numbers pasted from a spreadsheet's column, one to a line, in the user's own
// decimal sign or with a point. An empty line is a frame with none (NaN). Empty
// with a reason in `problem` when a line is no number.
QVector<double> pastedForces(const QString &text, QString &problem);

// One number as a person writes it; false when it is none.
bool readNumber(const QString &text, double &value);
