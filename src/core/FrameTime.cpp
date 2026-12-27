#include "core/FrameTime.h"

#include <QDateTime>
#include <QFileInfo>
#include <QObject>
#include <QRegularExpression>
#include <QStringList>
#include <QTimeZone>

#include <algorithm>
#include <cmath>

namespace {

struct Token
{
    const char *name;
    double seconds;   // what one of it is worth
    const char *digits;
};

const Token kTokens[] = {
    {"hh", 3600.0, "[0-9]{2}"}, {"mm", 60.0, "[0-9]{2}"}, {"ss", 1.0, "[0-9]{2}"},
    {"h", 3600.0, "[0-9]+"},    {"min", 60.0, "[0-9]+"},  {"s", 1.0, "[0-9]+(?:\\.[0-9]+)?"},
    {"ms", 1e-3, "[0-9]+"},     {"us", 1e-6, "[0-9]+"},
};

// A pattern as an expression over a whole name, or why it is not one.
struct NamePattern
{
    QRegularExpression expression;
    QVector<double> worth;   // of each capture, in order
    QString problem;
};

NamePattern compiled(const QString &pattern)
{
    NamePattern out;
    QString expression = QStringLiteral("^");
    QStringList used;
    for (int i = 0; i < pattern.size();) {
        const QChar c = pattern.at(i);
        if (c == QLatin1Char('*')) {
            expression += QStringLiteral(".*?");
            i++;
            continue;
        }
        const int close = c == QLatin1Char('{') ? int(pattern.indexOf(QLatin1Char('}'), i)) : -1;
        if (close < 0) {
            expression += QRegularExpression::escape(QString(c));
            i++;
            continue;
        }
        const QString name = pattern.mid(i + 1, close - i - 1);
        const auto *token = std::find_if(std::begin(kTokens), std::end(kTokens),
                                         [&name](const Token &t) {
                                             return name == QLatin1String(t.name);
                                         });
        if (token == std::end(kTokens)) {
            out.problem = QObject::tr("{%1} is not something a pattern can read. It reads "
                                      "{h}, {min}, {s}, {ms}, {us}, and {hh}, {mm}, {ss} "
                                      "two digits wide.").arg(name);
            return out;
        }
        if (used.contains(name)) {
            out.problem = QObject::tr("The pattern reads {%1} twice.").arg(name);
            return out;
        }
        used << name;
        out.worth << token->seconds;
        expression += QLatin1Char('(') + QLatin1String(token->digits) + QLatin1Char(')');
        i = close + 1;
    }
    if (used.isEmpty()) {
        out.problem = QObject::tr("The pattern reads no time. Put {s} where the seconds "
                                  "are, and * for anything that varies, as in *_{s}s.");
        return out;
    }
    out.expression.setPattern(expression + QLatin1Char('$'));
    return out;
}

QString missingSentence(int missing, int total, const QString &why)
{
    return missing == total ? QObject::tr("No frame has a time: %1.").arg(why)
                            : QObject::tr("%1 of %2 frames have no time: %3.")
                                  .arg(missing).arg(total).arg(why);
}

void fromNames(const FrameTimeSettings &settings, const ImageRecord &reference,
               const QVector<TimedFrame> &frames, FrameTimes &out)
{
    const NamePattern pattern = compiled(settings.pattern);
    if (!pattern.problem.isEmpty()) {
        out.problem = pattern.problem;
        return;
    }
    const auto read = [&pattern](const ImageRecord &image) {
        const QRegularExpressionMatch match =
            pattern.expression.match(QFileInfo(image.fileName).completeBaseName());
        if (!match.hasMatch())
            return FrameTime();
        double seconds = 0.0;
        for (int t = 0; t < pattern.worth.size(); t++)
            seconds += match.captured(t + 1).toDouble() * pattern.worth.at(t);
        return FrameTime{true, seconds};
    };
    out.reference = read(reference);
    QString unread;
    for (int i = 0; i < frames.size(); i++) {
        out.frames[i] = read(frames.at(i).image);
        if (!out.frames.at(i).known && unread.isEmpty())
            unread = QFileInfo(frames.at(i).image.fileName).completeBaseName();
    }
    out.statement = QObject::tr("In seconds as written in each image's file name, read by "
                                "the pattern %1.").arg(settings.pattern);
    if (!unread.isEmpty()) {
        out.problem = missingSentence(int(frames.size()) - out.known(), int(frames.size()),
                                      QObject::tr("%1 does not fit the pattern %2")
                                          .arg(unread, settings.pattern));
    }
}

void fromMetadata(const FrameTimeSettings &settings, const ImageRecord &reference, const QVector<TimedFrame> &frames, FrameTimes &out)
{
    // The offset from UTC counts only when every time carries one: applied to
    // some and not others it would shift those by whole hours.
    bool offsets = true;
    bool fractions = true;
    const CaptureTime *zero = reference.captured.known ? &reference.captured : nullptr;
    const auto look = [&](const CaptureTime &time) {
        offsets = offsets && time.hasOffset;
        fractions = fractions && time.hasFraction;
    };
    if (zero)
        look(*zero);
    for (const TimedFrame &frame : frames) {
        if (!frame.image.captured.known)
            continue;
        look(frame.image.captured);
        if (!zero)
            zero = &frame.image.captured;
    }
    if (!zero) {
        out.problem = missingSentence(int(frames.size()), int(frames.size()),
                                      QObject::tr("the image files record no date taken"));
        return;
    }
    // ⚑ The moment of loading is on the camera's clock as it stood then: that of the
    // image taken nearest to it, for a long test crosses into summer time and back.
    CaptureTime start = *zero;
    if (settings.fromLoading) {
        start.wallSeconds = settings.loadedAt;
        start.fraction = 0.0;
        const auto nearer = [&](const CaptureTime &time) {
            if (time.known && std::abs(time.wallSeconds - settings.loadedAt) < std::abs(zero->wallSeconds - settings.loadedAt))
                zero = &time;
        };
        const CaptureTime *first = zero;
        for (const TimedFrame &frame : frames)
            nearer(frame.image.captured);
        start.offsetSeconds = zero->offsetSeconds;
        zero = first;
        out.fromLoading = true;
    }
    const auto after = [&](const CaptureTime &time) {
        if (!time.known)
            return FrameTime();
        // Whole seconds subtracted as integers first: a date in seconds since
        // 1970 leaves a double little room for a fraction.
        qint64 whole = time.wallSeconds - start.wallSeconds;
        if (offsets)
            whole -= time.offsetSeconds - start.offsetSeconds;
        return FrameTime{true, double(whole) + (time.fraction - start.fraction)};
    };
    out.reference = after(reference.captured);
    for (int i = 0; i < frames.size(); i++)
        out.frames[i] = after(frames.at(i).image.captured);
    out.statement =
        (settings.fromLoading
             ? QObject::tr("In seconds after the load was applied, at %1 on the camera's clock "
                           "as the user gave it, from the date taken that each image file "
                           "records (EXIF DateTimeOriginal).")
                   .arg(QDateTime::fromSecsSinceEpoch(settings.loadedAt, QTimeZone::utc())
                            .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
         : zero == &reference.captured
             ? QObject::tr("In seconds after the reference image, from the date taken that "
                           "each image file records (EXIF DateTimeOriginal).")
             : QObject::tr("In seconds after the first frame with a time, from the date taken "
                           "that each image file records (EXIF DateTimeOriginal). The "
                           "reference image records none."))
        + (fractions ? QString()
                     : QObject::tr(" Not every file records a fraction of a second, so these "
                                   "are good to the whole second only."));
    const int missing = int(frames.size()) - out.known();
    if (missing > 0) {
        out.problem = missingSentence(missing, int(frames.size()),
                                      QObject::tr("their files record no date taken"));
    }
}

void evenly(double interval, const QString &spacing, const QVector<TimedFrame> &frames,
            FrameTimes &out)
{
    if (!(interval > 0.0) || !std::isfinite(interval)) {
        out.problem = QObject::tr("The spacing of the frames has to be more than zero.");
        return;
    }
    out.reference = FrameTime{true, 0.0};
    for (int i = 0; i < frames.size(); i++)
        out.frames[i] = FrameTime{true, frames.at(i).place * interval};
    out.statement = QObject::tr("In seconds after the reference image, taking every imported "
                                "target image as evenly spaced from it, %1 as the user gave "
                                "it.").arg(spacing);
}

}  // namespace

QVector<FrameTimeSourceChoice> offeredFrameTimeSources()
{
    return {
        {FrameTimeSource::None, QStringLiteral("none"), QObject::tr("Not given")},
        {FrameTimeSource::ImageMetadata, QStringLiteral("image_metadata"),
         QObject::tr("Date taken, from the image files")},
        {FrameTimeSource::FileName, QStringLiteral("file_name"),
         QObject::tr("A number in the file names")},
        {FrameTimeSource::FrameRate, QStringLiteral("frame_rate"),
         QObject::tr("A frame rate")},
        {FrameTimeSource::FrameInterval, QStringLiteral("frame_interval"),
         QObject::tr("A time between frames")},
    };
}

QString frameTimeSourceKey(FrameTimeSource source)
{
    for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources()) {
        if (choice.source == source)
            return choice.key;
    }
    return QString();
}

int FrameTimes::known() const
{
    return int(std::count_if(frames.cbegin(), frames.cend(),
                             [](const FrameTime &time) { return time.known; }));
}

bool FrameTimes::usableAsAxis() const
{
    for (int i = 0; i < frames.size(); i++) {
        if (!frames.at(i).known || (i > 0 && !(frames.at(i).seconds > frames.at(i - 1).seconds)))
            return false;
    }
    return !frames.isEmpty();
}

FrameTimes frameTimes(const FrameTimeSettings &settings, const ImageRecord &reference,
                      const QVector<TimedFrame> &frames)
{
    FrameTimes out;
    out.source = settings.source;
    out.frames.resize(frames.size());
    if (frames.isEmpty())
        return out;

    switch (settings.source) {
    case FrameTimeSource::None:
        break;
    case FrameTimeSource::ImageMetadata:
        fromMetadata(settings, reference, frames, out);
        break;
    case FrameTimeSource::FileName:
        fromNames(settings, reference, frames, out);
        break;
    case FrameTimeSource::FrameRate:
        evenly(1.0 / settings.framesPerSecond,
               QObject::tr("%1 frames/s").arg(settings.framesPerSecond, 0, 'g', 9), frames, out);
        break;
    case FrameTimeSource::FrameInterval:
        evenly(settings.secondsBetween,
               QObject::tr("%1 s apart").arg(settings.secondsBetween, 0, 'g', 9), frames, out);
        break;
    }

    // Every frame timed and still no axis: two share a time, or one is earlier.
    // The times are kept, being what the source says; the order is what is off.
    if (out.problem.isEmpty() && out.known() == frames.size() && !out.usableAsAxis()) {
        for (int i = 1; i < out.frames.size(); i++) {
            const double before = out.frames.at(i - 1).seconds;
            const double after = out.frames.at(i).seconds;
            if (after > before)
                continue;
            out.problem = after == before
                              ? QObject::tr("Frames %1 and %2 have the same time, %3 s.")
                                    .arg(i).arg(i + 1).arg(after, 0, 'g', 9)
                              : QObject::tr("Frame %1, at %2 s, is earlier than frame %3, at "
                                            "%4 s.")
                                    .arg(i + 1).arg(after, 0, 'g', 9)
                                    .arg(i).arg(before, 0, 'g', 9);
            break;
        }
    }
    return out;
}

QString frameTimesNote(const FrameTimes &times)
{
    if (times.source == FrameTimeSource::None) {
        return QObject::tr("Exported frames are numbered and carry no time. Give one to play "
                           "a series back in seconds, or to match its frames to another "
                           "record of the test. It changes nothing that is measured.");
    }
    if (times.frames.isEmpty())
        return QObject::tr("Import target images to see the time each one gets.");

    QStringList says;
    if (times.known() > 0) {
        double first = 0.0, last = 0.0;
        bool any = false;
        for (const FrameTime &time : times.frames) {
            if (!time.known)
                continue;
            if (!any)
                first = time.seconds;
            last = time.seconds;
            any = true;
        }
        says << (times.known() == 1
                     ? QObject::tr("One frame has a time, %1 s.").arg(first, 0, 'g', 9)
                     : QObject::tr("%1 frames have a time, %2 s to %3 s.")
                           .arg(times.known()).arg(first, 0, 'g', 9).arg(last, 0, 'g', 9))
             << times.statement;
    }
    if (!times.problem.isEmpty()) {
        says << times.problem
             << QObject::tr("An exported series will be numbered by frame instead.");
    }
    return says.join(QLatin1Char(' '));
}

QString frameTimesSummary(const FrameTimes &times)
{
    if (times.source == FrameTimeSource::None)
        return QObject::tr("not given");
    if (times.frames.isEmpty())
        return QObject::tr("no target images yet");
    if (!times.usableAsAxis())
        return QObject::tr("not usable, see inside");
    return QObject::tr("%1 s to %2 s")
        .arg(times.frames.first().seconds, 0, 'g', 6)
        .arg(times.frames.last().seconds, 0, 'g', 6);
}
