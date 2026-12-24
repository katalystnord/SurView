#include "core/FrameForce.h"

#include <QLocale>
#include <QObject>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <limits>

QVector<FrameForceSourceChoice> offeredFrameForceSources()
{
    return {
        {FrameForceSource::None, QStringLiteral("none"), QObject::tr("Not given")},
        {FrameForceSource::RecordByImage, QStringLiteral("record_by_image"),
         QObject::tr("Test record, by image")},
        {FrameForceSource::RecordByTime, QStringLiteral("record_by_time"),
         QObject::tr("Test record, by time")},
        {FrameForceSource::Typed, QStringLiteral("typed"), QObject::tr("Typed for each frame")},
        {FrameForceSource::HungMass, QStringLiteral("hung_mass"),
         QObject::tr("One hung weight")},
    };
}

QString frameForceUnavailable(FrameForceSource source, const TestRecord &record)
{
    return !record.isOpen()                              ? QString()
           : source == FrameForceSource::RecordByImage   ? record.noImages
           : source == FrameForceSource::RecordByTime    ? record.noTime
                                                         : QString();
}

int FrameForces::known() const
{
    return int(std::count_if(frames.cbegin(), frames.cend(),
                             [](const FrameForce &force) { return force.known; }));
}

FrameForces frameForces(const FrameForceSettings &settings, const TestRecord &record,
                        const FrameTimes &times, const ImageRecord &reference,
                        const QVector<TimedFrame> &frames)
{
    FrameForces out;
    out.source = settings.source;
    out.frames.resize(frames.size());
    if (settings.source == FrameForceSource::None || frames.isEmpty())
        return out;

    // The reference and every frame, by one rule.
    const auto giveAll = [&](const auto &forceOf) {
        const auto force = [&forceOf](const ImageRecord &image, const FrameTime &time) {
            const double newtons = forceOf(image, time);
            return std::isfinite(newtons) ? FrameForce{true, newtons} : FrameForce();
        };
        out.reference = force(reference, times.reference);
        for (int i = 0; i < frames.size(); i++)
            out.frames[i] = force(frames.at(i).image, times.frames.value(i));
    };
    constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
    // Why the frames left without a force have none.
    QString why;

    if (settings.source == FrameForceSource::Typed) {
        out.sourceKey = QStringLiteral("typed");
        out.statement = QObject::tr("As the user typed it.");
        why = QObject::tr("none was typed");
        giveAll([&](const ImageRecord &image, const FrameTime &) {
            return settings.typed.value(image.sha256, kNone);
        });
    } else if (settings.source == FrameForceSource::HungMass) {
        if (!(settings.massKg > 0.0)) {
            out.problem = QObject::tr("Give the mass that hangs from the specimen.");
            return out;
        }
        const double weight = settings.massKg * kGravity;
        out.sourceKey = QStringLiteral("hung_mass");
        out.statement =
            QObject::tr("The weight of %1 kg as the user gave it, at standard gravity, "
                        "9.80665 m/s2; %2.")
                .arg(settings.massKg, 0, 'g', 9)
                .arg(times.fromLoading
                         ? QObject::tr("none in an image taken before the load was applied")
                         : QObject::tr("on every frame"));
        why = QObject::tr("without a date taken there is no telling whether the load was on");
        giveAll([&](const ImageRecord &, const FrameTime &time) {
            return !times.fromLoading ? weight
                   : !time.known      ? kNone
                                      : (time.seconds >= 0.0 ? weight : 0.0);
        });
        if (!times.fromLoading && !settings.massOnReference)
            out.reference.newtons = 0.0;
    } else {
        if (!record.isOpen()) {
            out.problem = QObject::tr("Open the test record to take the forces from.");
            return out;
        }
        const QString unavailable = frameForceUnavailable(settings.source, record);
        if (!unavailable.isEmpty()) {
            out.problem = QObject::tr("No frame has a force: %1.").arg(unavailable);
            return out;
        }
        out.sourceKey = QStringLiteral("test_record");
        out.record = QObject::tr("%1, SHA-256 %2").arg(record.label, record.sha256);
        if (settings.source == FrameForceSource::RecordByImage) {
            out.joinKey = QStringLiteral("sha256");
            out.statement = QObject::tr("The force at capture that test record %1 lists for "
                                        "this image, matched by the image's SHA-256.")
                                .arg(record.label);
            why = QObject::tr("the record does not list those images, or lists one at "
                              "two forces");
            giveAll([&](const ImageRecord &image, const FrameTime &) {
                return record.forceByImage.value(image.sha256.toLower(), kNone);
            });
        } else {
            if (times.known() == 0) {
                out.problem = QObject::tr("The frames have no times to look up in the record. "
                                          "Give them under Frame times.");
                return out;
            }
            out.joinKey = QStringLiteral("time");
            out.statement =
                QObject::tr("From the force channel of test record %1, between the two samples "
                            "nearest the image's time on the record's clock (%2). That clock "
                            "read %3 s at frame time 0, as the user gave it.")
                    .arg(record.label, record.timeColumn)
                    .arg(settings.recordTimeAtZero, 0, 'g', 12);
            why = QObject::tr("they have no time, or one outside the record, which runs from "
                              "%1 s to %2 s, or fall beside a sample with no force")
                      .arg(record.time.first(), 0, 'g', 9)
                      .arg(record.time.last(), 0, 'g', 9);
            giveAll([&](const ImageRecord &, const FrameTime &time) {
                return time.known ? record.forceAt(time.seconds + settings.recordTimeAtZero)
                                  : kNone;
            });
        }
    }

    const int missing = int(frames.size()) - out.known();
    if (missing > 0) {
        out.problem = out.known() == 0
                          ? QObject::tr("No frame has a force: %1.").arg(why)
                          : QObject::tr("%1 of %2 frames have no force: %3.")
                                .arg(missing).arg(frames.size()).arg(why);
    }
    return out;
}

namespace {

QString rangeOf(const FrameForces &forces)
{
    double least = std::numeric_limits<double>::infinity();
    double most = -least;
    for (const FrameForce &force : forces.frames) {
        if (!force.known)
            continue;
        least = std::min(least, force.newtons);
        most = std::max(most, force.newtons);
    }
    return least == most ? QObject::tr("%1 N").arg(least, 0, 'g', 6)
                         : QObject::tr("%1 N to %2 N").arg(least, 0, 'g', 6).arg(most, 0, 'g', 6);
}

}  // namespace

QString frameForcesNote(const FrameForces &forces)
{
    if (forces.source == FrameForceSource::None) {
        return QObject::tr("Exported frames carry no force. Give one to set the field beside a "
                           "simulation at the same load. It changes nothing that is measured.");
    }
    if (forces.frames.isEmpty())
        return QObject::tr("Import target images to see the force each one gets.");
    QStringList says;
    if (forces.known() > 0) {
        says << QObject::tr("%1 of %2 frames have a force, %3.")
                    .arg(forces.known()).arg(forces.frames.size()).arg(rangeOf(forces))
             << (forces.reference.known
                     ? QObject::tr("The reference image was taken at %1 N, and movement is "
                                   "counted from there.").arg(forces.reference.newtons, 0, 'g', 6)
                     : QObject::tr("The force in the reference image, where movement is counted "
                                   "from, is not known; the file does not take it as zero."))
             << forces.statement;
    }
    if (!forces.problem.isEmpty())
        says << forces.problem;
    return says.join(QLatin1Char(' '));
}

QString frameForcesSummary(const FrameForces &forces)
{
    if (forces.source == FrameForceSource::None)
        return QObject::tr("not given");
    if (forces.frames.isEmpty())
        return QObject::tr("no target images yet");
    if (forces.known() == 0)
        return QObject::tr("none yet, see inside");
    return QObject::tr("%1 of %2 frames, %3")
        .arg(forces.known()).arg(forces.frames.size()).arg(rangeOf(forces));
}

bool readNumber(const QString &text, double &value)
{
    // The user's own decimal sign first, then a point.
    bool ok = false;
    value = QLocale().toDouble(text.trimmed(), &ok);
    if (!ok)
        value = text.trimmed().toDouble(&ok);
    return ok && std::isfinite(value);
}

QVector<double> pastedForces(const QString &text, QString &problem)
{
    problem.clear();
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    QVector<double> forces;
    for (int i = 0; i < lines.size(); i++) {
        double value = std::numeric_limits<double>::quiet_NaN();
        if (!lines.at(i).trimmed().isEmpty() && !readNumber(lines.at(i), value)) {
            problem = QObject::tr("Line %1 of what was copied is not a number: %2.")
                          .arg(i + 1).arg(lines.at(i).trimmed().left(40));
            return {};
        }
        forces << value;
    }
    if (forces.isEmpty())
        problem = QObject::tr("Nothing to paste. Copy the forces as one column first.");
    return forces;
}
