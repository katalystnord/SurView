// The force each frame was taken at: read from a test record, by the image or by
// the clock, or typed.
//
// WHY THESE CASES. A simulation is compared at the force written here, so a
// wrong one moves the whole comparison and nothing shows it. What is pinned is
// where a force is refused: outside the record, across a gap, for an image the
// record does not know, or from a file that is no longer the record's.
//
// tests/fixtures/tensense_record was written by TenSense itself, so the reader
// is held to a real record. Records with frames are built here from TenSense's
// spec: TenSense does not capture frames yet.

#include "core/FrameForce.h"
#include "core/TestRecord.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

namespace {

const QString kReal = QStringLiteral(SURVIEW_TEST_FIXTURES "/tensense_record/manifest.tsrec");

QByteArray hash(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

// A record of these files, with a manifest that lists them truly.
QString record(const QTemporaryDir &dir, const QMap<QString, QByteArray> &files,
               const QString &version = QStringLiteral("1.0"))
{
    QJsonArray listed;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const QString path = dir.filePath(it.key());
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(it.value());
        listed.append(QJsonObject{{"path", it.key()}, {"sha256", QString(hash(it.value()))}});
    }
    const QString path = dir.filePath(QStringLiteral("manifest.tsrec"));
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{"format", "tensense-record"},
                                             {"version", version},
                                             {"files", listed}}).toJson());
    }
    return path;
}

const QString kForce = QStringLiteral("channels/force.csv");
const QString kFrames = QStringLiteral("frames.csv");

QVector<TimedFrame> images(const QStringList &hashes)
{
    QVector<TimedFrame> frames;
    for (const QString &sha : hashes) {
        TimedFrame frame;
        frame.image.sha256 = sha;
        frame.place = int(frames.size()) + 1;
        frames << frame;
    }
    return frames;
}

FrameTimes at(const QVector<double> &seconds)
{
    FrameTimes times;
    for (double s : seconds)
        times.frames << FrameTime{!std::isnan(s), std::isnan(s) ? 0.0 : s};
    return times;
}

FrameForceSettings from(FrameForceSource source, double clock = 0.0)
{
    FrameForceSettings settings;
    settings.source = source;
    settings.recordTimeAtZero = clock;
    return settings;
}

}  // namespace

class TestFrameForce : public QObject
{
    Q_OBJECT

private slots:
    void a_record_tensense_wrote_gives_its_force_at_a_time()
    {
        TestRecord r;
        QCOMPARE(openTestRecord(kReal, r), QString());
        QCOMPARE(r.label, QStringLiteral("tensense_record/manifest.tsrec"));
        QCOMPARE(r.timeColumn, QStringLiteral("t_source_s"));
        QCOMPARE(r.forceAt(50.0), 39270.0);
        // A quarter of the way between two samples, on the way down.
        QVERIFY(std::abs(r.forceAt(50.0125) - (39270.0 - 0.25 * 19.635)) < 1e-6);
        QVERIFY(!r.noImages.isEmpty());
    }

    void a_force_is_never_read_past_the_ends_of_the_record()
    {
        TestRecord r;
        openTestRecord(kReal, r);
        QCOMPARE(r.forceAt(0.0), 0.0);
        QVERIFY(std::isnan(r.forceAt(-0.001)));
        QVERIFY(!std::isnan(r.forceAt(r.time.last())));
        QVERIFY(std::isnan(r.forceAt(r.time.last() + 0.001)));
    }

    void a_force_is_never_read_across_a_sample_that_has_none()
    {
        QTemporaryDir dir;
        TestRecord r;
        QCOMPARE(openTestRecord(record(dir, {{kForce, "t_device_s,t_host_s,raw,force_N\n"
                                                      ",0,1,100\n,1,1,\n,2,1,300\n,4,1,500\n"}}),
                                r), QString());
        QCOMPARE(r.timeColumn, QStringLiteral("t_host_s"));
        QVERIFY(std::isnan(r.forceAt(0.5)));
        QVERIFY(std::isnan(r.forceAt(1.5)));
        QCOMPARE(r.forceAt(2.5), 350.0);
    }

    void the_machine_and_the_camera_need_not_have_started_together()
    {
        TestRecord r;
        openTestRecord(kReal, r);
        const double none = std::nan("");
        // The record's clock read 10 s at frame time 0.
        const FrameForces f = frameForces(from(FrameForceSource::RecordByTime, 10.0), r,
                                          at({0.0, 2.5, none, 1e6}),
                                          images({"a", "b", "c", "d"}));
        QCOMPARE(f.known(), 2);
        QVERIFY(std::abs(f.frames.at(0).newtons - 7854.0) < 1e-6);
        QVERIFY(std::abs(f.frames.at(1).newtons - 9817.5) < 1e-6);
        QCOMPARE(f.sourceKey, QStringLiteral("test_record"));
        QCOMPARE(f.joinKey, QStringLiteral("time"));
        QVERIFY(f.record.contains(r.sha256));
        QVERIFY2(f.statement.contains(QStringLiteral("read 10 s at frame time 0")),
                 qPrintable(f.statement));
        QVERIFY2(f.problem.contains(QStringLiteral("2 of 4")), qPrintable(f.problem));
    }

    void frames_without_times_are_told_where_to_get_them()
    {
        TestRecord r;
        openTestRecord(kReal, r);
        const FrameForces f = frameForces(from(FrameForceSource::RecordByTime), r,
                                          at({std::nan("")}), images({"a"}));
        QCOMPARE(f.known(), 0);
        QVERIFY(f.problem.contains(QStringLiteral("Frame times")));
    }

    void a_frame_is_matched_to_the_record_by_its_picture_not_its_place()
    {
        // Listed in another order than imported, one missing, and one picture
        // held at two forces, which says nothing about either.
        QTemporaryDir dir;
        TestRecord r;
        QCOMPARE(openTestRecord(record(dir, {{kFrames, "frame,file,sha256,t_device_s,t_host_s,"
                                                       "force_at_capture_N\r\n"
                                                       "1,\"a,1.tif\",BB,,1,200\r\n"
                                                       "2,b.tif,aa,,2,150\r\n"
                                                       "3,c.tif,dd,,3,300\r\n"
                                                       "4,c.tif,dd,,4,310\r\n"}}), r),
                 QString());
        QVERIFY(!r.noTime.isEmpty());
        const FrameForces f = frameForces(from(FrameForceSource::RecordByImage), r, FrameTimes(),
                                          images({"aa", "bb", "cc", "dd"}));
        QCOMPARE(f.frames.at(0).newtons, 150.0);
        QCOMPARE(f.frames.at(1).newtons, 200.0);
        QVERIFY(!f.frames.at(2).known);
        QVERIFY(!f.frames.at(3).known);
        QCOMPARE(f.joinKey, QStringLiteral("sha256"));
        // And the route it cannot serve gives the reason.
        QCOMPARE(frameForceUnavailable(FrameForceSource::RecordByTime, r), r.noTime);
        QCOMPARE(frameForces(from(FrameForceSource::RecordByTime), r, at({1.0}), images({"aa"}))
                     .known(), 0);
    }

    void a_record_whose_files_have_changed_is_refused()
    {
        QTemporaryDir dir;
        const QString path = record(dir, {{kForce, "t_host_s,force_N\n0,1\n1,2\n"}});
        TestRecord r;
        QCOMPARE(openTestRecord(path, r), QString());
        QFile file(dir.filePath(kForce));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("t_host_s,force_N\n0,1\n1,9\n");
        file.close();
        QVERIFY(openTestRecord(path, r).contains(QStringLiteral("has changed")));
        QVERIFY(!r.isOpen());
        file.remove();
        QVERIFY(openTestRecord(path, r).contains(QStringLiteral("could not be opened")));
    }

    void what_is_no_record_or_holds_no_measured_force_is_refused()
    {
        TestRecord r;
        QVERIFY(!openTestRecord(QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_reference.tif"), r)
                     .isEmpty());
        const QByteArray good = "t_host_s,force_N\n0,1\n1,2\n";
        QTemporaryDir newer, commanded, timeless, backward, empty;
        QVERIFY(openTestRecord(record(newer, {{kForce, good}}, QStringLiteral("2.0")), r)
                    .contains(QStringLiteral("version 2.0")));
        QVERIFY(openTestRecord(record(commanded,
                                      {{kForce, good},
                                       {QStringLiteral("test.json"),
                                        R"({"channels":{"force":{"kind":"commanded"}}})"}}), r)
                    .contains(QStringLiteral("commanded")));
        QVERIFY(openTestRecord(record(timeless, {{kForce, "t_host_s,force_N\n,1\n,2\n"}}), r)
                    .contains(QStringLiteral("keeps no time")));
        QVERIFY(openTestRecord(record(backward, {{kForce, "t_host_s,force_N\n0,1\n2,2\n1,3\n"}}), r)
                    .contains(QStringLiteral("does not run forward")));
        QVERIFY(openTestRecord(record(empty, {{kForce, "t_host_s,force_N\n0,\n1,\n"}}), r)
                    .contains(QStringLiteral("holds no force")));
        QVERIFY(!r.isOpen());
    }

    void a_typed_force_belongs_to_its_picture()
    {
        FrameForceSettings settings = from(FrameForceSource::Typed);
        settings.typed = {{QStringLiteral("a"), -120.0}, {QStringLiteral("c"), 0.0}};
        const FrameForces f =
            frameForces(settings, TestRecord(), FrameTimes(), images({"c", "b", "a"}));
        // Zero is a force, and compression is negative; the untyped has none.
        QVERIFY(f.frames.at(0).known);
        QCOMPARE(f.frames.at(0).newtons, 0.0);
        QVERIFY(!f.frames.at(1).known);
        QCOMPARE(f.frames.at(2).newtons, -120.0);
        QCOMPARE(f.sourceKey, QStringLiteral("typed"));
        QVERIFY(f.joinKey.isEmpty() && f.record.isEmpty());
        QVERIFY(frameForcesNote(f).contains(QStringLiteral("2 of 3 frames have a force")));
    }

    void a_copied_column_is_read_in_the_users_own_numbers()
    {
        QString problem;
        const QLocale before;
        QLocale::setDefault(QLocale(QLocale::Swedish, QLocale::Sweden));
        const QVector<double> swedish = pastedForces(QStringLiteral("12,5\r\n\r\n7.25\r\n"), problem);
        QLocale::setDefault(before);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(swedish.size(), 3);
        QCOMPARE(swedish.at(0), 12.5);
        QVERIFY(std::isnan(swedish.at(1)));
        QCOMPARE(swedish.at(2), 7.25);

        QVERIFY(pastedForces(QStringLiteral("1\nForce\n3"), problem).isEmpty());
        QVERIFY(problem.contains(QStringLiteral("Line 2")));
        QVERIFY(pastedForces(QStringLiteral("\n"), problem).isEmpty() && !problem.isEmpty());
    }

    void every_source_has_its_own_key_and_name()
    {
        QStringList keys, names;
        for (const FrameForceSourceChoice &choice : offeredFrameForceSources()) {
            QVERIFY(!keys.contains(choice.key) && !names.contains(choice.name));
            keys << choice.key;
            names << choice.name;
        }
        QCOMPARE(keys.size(), 4);
    }
};

QTEST_GUILESS_MAIN(TestFrameForce)
#include "test_frame_force.moc"
