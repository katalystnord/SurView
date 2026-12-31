#pragma once

#include <QHash>
#include <QString>
#include <QVector>

// The force side of a MatterSense test record (MatterSense docs/specs/
// test-record-v1.md): what SurView needs to say which force a frame was taken
// at, and nothing else. Read at the file level only (tenet 6).
struct TestRecord
{
    QString path;      // of the manifest
    QString label;     // "S355-07/manifest.msrec": which record, without where
    QString sha256;    // of the manifest, which itself holds every file's hash

    // From frames.csv: the force each image was captured at, by the image's
    // SHA-256. NaN where the record holds the same picture at two forces, which
    // then says nothing about either. Empty, with the reason, when the record
    // lists no frames.
    QHash<QString, double> forceByImage;
    QString noImages;

    // The force channel against the record's time. Empty, with the reason, when
    // the record keeps no time.
    QVector<double> time;
    QVector<double> force;   // NaN for a sample with none
    QString timeColumn;
    QString noTime;

    bool isOpen() const { return !path.isEmpty(); }

    // Linear between the two nearest samples, as MatterSense does it. NaN outside
    // the record, and beside a sample with no force: never extrapolated, never
    // reached across.
    double forceAt(double seconds) const;
};

// Reads the record whose manifest is at `path`. Empty on success, otherwise the
// reason. A file that no longer matches the hash its manifest holds is refused:
// a force read from it would carry the record's name for another file's data.
QString openTestRecord(const QString &path, TestRecord &record);
