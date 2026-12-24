#pragma once

#include <QString>
#include <QtGlobal>

// When an image file says it was taken: EXIF DateTimeOriginal, with its
// sub-seconds and its offset from UTC where the camera wrote them.
//
// ⚑ ONLY DateTimeOriginal. The file's modification time and TIFF's own DateTime
// tag both change when a file is copied, converted or saved again, and read
// exactly like a capture time when they have.
//
// Our own reader for three tags, because the library that reads them all
// (Exiv2) is GPL-2.0-or-later, which SurView's LGPL cannot take on.
struct CaptureTime
{
    bool known = false;

    // The camera's wall clock, in seconds since 1970 as if it were UTC. Two of
    // these compare directly while the clock keeps one offset, which is why the
    // offset is carried beside it rather than folded in: a caller must not
    // apply it to one image of a sequence and not another.
    qint64 wallSeconds = 0;

    // The fraction of that second, and whether the camera recorded one. A time
    // with none is good to the whole second, not exact.
    double fraction = 0.0;
    bool hasFraction = false;

    int offsetSeconds = 0;   // east of UTC
    bool hasOffset = false;

    // How the file asks to be turned for showing, 1 to 8 as EXIF counts them, 1
    // being not at all. Beside the time because it is read from the same place;
    // set whether or not a time is known.
    int orientation = 1;
};

// Reads the header of a TIFF, JPEG or PNG. Not known when the file carries no
// capture time, is some other kind, or is damaged.
CaptureTime readCaptureTime(const QString &path);

// "2026-12-23 14:03:07.25 (UTC+01:00)", or empty when not known.
QString captureTimeText(const CaptureTime &time);
