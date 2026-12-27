#include "core/CaptureTime.h"

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QTimeZone>

namespace {

// Bounds on what is believed of a file: it is somebody else's bytes, and a
// damaged count must not become an allocation or an endless walk.
constexpr int kMostEntries = 4096;
constexpr quint32 kLongestText = 256;
constexpr int kMostChunks = 4096;

constexpr quint16 kExifPointer = 0x8769;
constexpr quint16 kOrientation = 0x0112;
constexpr quint16 kDateTimeOriginal = 0x9003;
constexpr quint16 kOffsetTimeOriginal = 0x9011;
constexpr quint16 kSubSecTimeOriginal = 0x9291;
constexpr quint16 kAscii = 2;

// Exactly `count` bytes at `offset`, or empty.
QByteArray bytesAt(QFile &file, qint64 offset, qint64 count)
{
    if (offset < 0 || count <= 0 || offset + count > file.size() || !file.seek(offset))
        return QByteArray();
    const QByteArray bytes = file.read(count);
    return bytes.size() == count ? bytes : QByteArray();
}

quint32 unsignedAt(const QByteArray &bytes, int at, int width, bool little)
{
    quint32 value = 0;
    for (int i = 0; i < width; i++) {
        const quint32 byte = quint8(bytes.at(at + (little ? width - 1 - i : i)));
        value = (value << 8) | byte;
    }
    return value;
}

// One TIFF structure, which is what EXIF is wherever it is embedded: every
// offset inside it counts from `base`.
struct Tiff
{
    QFile &file;
    qint64 base;
    bool little;

    // The 12-byte entries of the directory at `offset`; empty if it is not one.
    QByteArray directory(quint32 offset) const
    {
        const QByteArray head = bytesAt(file, base + offset, 2);
        if (head.isEmpty())
            return QByteArray();
        const int entries = int(unsignedAt(head, 0, 2, little));
        if (entries == 0 || entries > kMostEntries)
            return QByteArray();
        return bytesAt(file, base + offset + 2, entries * 12);
    }

    // Where `tag` is in a directory, or -1.
    int find(const QByteArray &entries, quint16 tag) const
    {
        for (int at = 0; at + 12 <= entries.size(); at += 12) {
            if (unsignedAt(entries, at, 2, little) == tag)
                return at;
        }
        return -1;
    }

    QString text(const QByteArray &entries, quint16 tag) const
    {
        const int at = find(entries, tag);
        if (at < 0 || unsignedAt(entries, at + 2, 2, little) != kAscii)
            return QString();
        const quint32 count = unsignedAt(entries, at + 4, 4, little);
        if (count == 0 || count > kLongestText)
            return QString();
        // Four bytes or fewer sit in the entry itself, more at an offset.
        const QByteArray bytes =
            count <= 4 ? entries.mid(at + 8, int(count))
                       : bytesAt(file, base + unsignedAt(entries, at + 8, 4, little), count);
        const int end = int(bytes.indexOf('\0'));
        return QString::fromLatin1(end < 0 ? bytes : bytes.left(end)).trimmed();
    }
};

CaptureTime fromTiff(QFile &file, qint64 base)
{
    CaptureTime time;
    const QByteArray head = bytesAt(file, base, 8);
    if (head.isEmpty())
        return time;
    const bool little = head.startsWith("II");
    if (!little && !head.startsWith("MM"))
        return time;
    const Tiff tiff{file, base, little};
    if (unsignedAt(head, 2, 2, little) != 42)
        return time;

    const QByteArray first = tiff.directory(unsignedAt(head, 4, 4, little));
    const int turned = tiff.find(first, kOrientation);
    if (turned >= 0) {
        const quint32 value = unsignedAt(first, turned + 8, 2, little);
        if (value >= 1 && value <= 8)
            time.orientation = int(value);
    }
    const int pointer = tiff.find(first, kExifPointer);
    if (pointer < 0)
        return time;
    const QByteArray exif = tiff.directory(unsignedAt(first, pointer + 8, 4, little));

    // An unset clock is written as zeros or blanks, neither of which is a date.
    // ⚑ Read as a day and a time of day, never as one moment: that would be a moment
    // where this computer stands, and an hour there each spring does not exist.
    const QString text = tiff.text(exif, kDateTimeOriginal);
    const QDateTime taken(QDate::fromString(text.left(10), QStringLiteral("yyyy:MM:dd")),
                          QTime::fromString(text.mid(11), QStringLiteral("HH:mm:ss")), QTimeZone::utc());
    if (!taken.date().isValid() || !taken.time().isValid() || text.at(10) != QLatin1Char(' '))
        return time;
    time.known = true;
    time.wallSeconds = taken.toSecsSinceEpoch();

    // Digits after the decimal point, so "05" is a twentieth, not five.
    const QString sub = tiff.text(exif, kSubSecTimeOriginal);
    static const QRegularExpression digits(QStringLiteral("^[0-9]+$"));
    if (digits.match(sub).hasMatch()) {
        time.fraction = (QStringLiteral("0.") + sub).toDouble();
        time.hasFraction = true;
    }

    static const QRegularExpression zone(QStringLiteral("^([+-])([0-9]{2}):([0-9]{2})$"));
    const QRegularExpressionMatch offset = zone.match(tiff.text(exif, kOffsetTimeOriginal));
    if (offset.hasMatch()) {
        const int seconds = offset.captured(2).toInt() * 3600 + offset.captured(3).toInt() * 60;
        time.offsetSeconds = offset.captured(1) == QLatin1String("-") ? -seconds : seconds;
        time.hasOffset = true;
    }
    return time;
}

CaptureTime fromJpeg(QFile &file)
{
    qint64 at = 2;
    for (int i = 0; i < kMostChunks; i++) {
        const QByteArray head = bytesAt(file, at, 4);
        // The scan (DA) ends the headers.
        if (head.isEmpty() || quint8(head.at(0)) != 0xFF || quint8(head.at(1)) == 0xDA)
            break;
        const qint64 length = unsignedAt(head, 2, 2, false);
        if (quint8(head.at(1)) == 0xE1
            && bytesAt(file, at + 4, 6) == QByteArray("Exif\0\0", 6))
            return fromTiff(file, at + 10);
        if (length < 2)
            break;
        at += 2 + length;
    }
    return CaptureTime();
}

CaptureTime fromPng(QFile &file)
{
    qint64 at = 8;
    for (int i = 0; i < kMostChunks; i++) {
        const QByteArray head = bytesAt(file, at, 8);
        if (head.isEmpty() || head.endsWith("IEND"))
            break;
        if (head.endsWith("eXIf"))
            return fromTiff(file, at + 8);
        at += 12 + qint64(unsignedAt(head, 0, 4, false));
    }
    return CaptureTime();
}

}  // namespace

CaptureTime readCaptureTime(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return CaptureTime();
    const QByteArray magic = bytesAt(file, 0, 8);
    if (magic.startsWith("\xFF\xD8"))
        return fromJpeg(file);
    if (magic == QByteArray("\x89PNG\r\n\x1a\n", 8))
        return fromPng(file);
    return fromTiff(file, 0);
}

QString captureTimeText(const CaptureTime &time)
{
    if (!time.known)
        return QString();
    QString text = QDateTime::fromSecsSinceEpoch(time.wallSeconds, QTimeZone::utc())
                       .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (time.hasFraction)
        text += QString::number(time.fraction, 'g', 6).mid(1);
    if (time.hasOffset) {
        const int minutes = qAbs(time.offsetSeconds) / 60;
        text += QStringLiteral(" (UTC%1%2:%3)")
                    .arg(time.offsetSeconds < 0 ? QLatin1Char('-') : QLatin1Char('+'))
                    .arg(minutes / 60, 2, 10, QLatin1Char('0'))
                    .arg(minutes % 60, 2, 10, QLatin1Char('0'));
    }
    return text;
}
