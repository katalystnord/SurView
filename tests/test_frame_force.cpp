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
//
// NEGATIVE CHECKS, 2026-12-23, each turning a case of this file red: the
// interpolation reversed, a read past the end, a changed file accepted, hashes
// compared by case, an image at two forces given the last, a commanded force
// accepted, time running backward accepted, the clock's sign, zero taken as no
// force, a decimal comma not read; and for the reference, no force at all, the
// force at frame time 0 when it has no time, the first frame's time, and its
// absence not said.

// 2026-12-24, one hung weight, each red: on before it was hung, off at the
// moment itself, given to an image with no time, and the reference not asked.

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
               const QString &version = QStringLiteral("1.0"),
               const QString &format = QStringLiteral("tensense-record"))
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
        file.write(QJsonDocument(QJsonObject{{"format", format},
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

// The reference, whose hash no case's frames share.
ImageRecord reference(const QString &sha = QStringLiteral("ref"))
{
    ImageRecord image;
    image.sha256 = sha;
    return image;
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
    void a_hung_weight_is_on_every_image_taken_after_it_was_hung()
    {
        const QVector<TimedFrame> two = images({QStringLiteral("aa"), QStringLiteral("bb")});
        FrameForceSettings settings = from(FrameForceSource::HungMass);
        FrameForces forces = frameForces(settings, TestRecord(), at({1, 2}), reference(), two);
        QCOMPARE(forces.known(), 0);
        QVERIFY(forces.problem.contains(QStringLiteral("Give the mass")));

        // With no time of loading the frames carry it, and the reference is asked.
        settings.massKg = 20.0;
        forces = frameForces(settings, TestRecord(), at({1, 2}), reference(), two);
        QCOMPARE(forces.frames.at(0).newtons, 196.133);
        QVERIFY(forces.reference.known);
        QCOMPARE(forces.reference.newtons, 0.0);
        QVERIFY(forces.statement.contains(QStringLiteral("20 kg")));
        settings.massOnReference = true;
        forces = frameForces(settings, TestRecord(), at({1, 2}), reference(), two);
        QCOMPARE(forces.reference.newtons, 196.133);

        // With one, the times decide, whatever was answered before.
        FrameTimes times = at({-5, 0});
        times.fromLoading = true;
        times.reference = FrameTime{true, -60};
        forces = frameForces(settings, TestRecord(), times, reference(), two);
        QCOMPARE(forces.reference.newtons, 0.0);
        QCOMPARE(forces.frames.at(0).newtons, 0.0);
        QCOMPARE(forces.frames.at(1).newtons, 196.133);

        // An image with no time may have been taken either side of it.
        times.frames[0].known = false;
        times.reference.known = false;
        forces = frameForces(settings, TestRecord(), times, reference(), two);
        QVERIFY(!forces.frames.at(0).known);
        QVERIFY(!forces.reference.known);
        QVERIFY2(forces.problem.contains(QStringLiteral("1 of 2")), qPrintable(forces.problem));
    }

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

    // Tests of months were begun before 2026-11-15, when TenSense was TenForge.
    void a_record_written_under_the_old_name_is_still_read()
    {
        const QMap<QString, QByteArray> files{{kFrames, "frame,file,sha256,t_device_s,t_host_s,"
                                                        "force_at_capture_N\n1,a.tif,aa,,1,200\n"}};
        for (const char *name : {"tensense-record", "tenforge-record"}) {
            QTemporaryDir dir;
            TestRecord r;
            QCOMPARE(openTestRecord(record(dir, files, "1.0", QString::fromLatin1(name)), r), QString());
            QCOMPARE(frameForces(from(FrameForceSource::RecordByImage), r, FrameTimes(), reference(), images({"aa"}))
                         .frames.at(0).newtons, 200.0);
        }
        QTemporaryDir dir;
        TestRecord r;
        QVERIFY(openTestRecord(record(dir, files, "1.0", "speckle"), r).contains(QStringLiteral("not a TenSense")));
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
                                          reference(), images({"a", "b", "c", "d"}));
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
                                          at({std::nan("")}), reference(), images({"a"}));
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
                                          reference(), images({"aa", "bb", "cc", "dd"}));
        QCOMPARE(f.frames.at(0).newtons, 150.0);
        QCOMPARE(f.frames.at(1).newtons, 200.0);
        QVERIFY(!f.frames.at(2).known);
        QVERIFY(!f.frames.at(3).known);
        QCOMPARE(f.joinKey, QStringLiteral("sha256"));
        // And the route it cannot serve gives the reason.
        QCOMPARE(frameForceUnavailable(FrameForceSource::RecordByTime, r), r.noTime);
        QCOMPARE(frameForces(from(FrameForceSource::RecordByTime), r, at({1.0}), reference(), images({"aa"}))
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
            frameForces(settings, TestRecord(), FrameTimes(), reference(), images({"c", "b", "a"}));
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

    void the_reference_image_has_a_force_by_every_route()
    {
        // A preloaded specimen: movement is counted from the reference, so a
        // comparison needs the force there as much as the frame's.
        FrameForceSettings typed = from(FrameForceSource::Typed);
        typed.typed = {{QStringLiteral("ref"), 500.0}, {QStringLiteral("a"), 900.0}};
        FrameForces f = frameForces(typed, TestRecord(), FrameTimes(), reference(), images({"a"}));
        QCOMPARE(f.reference.newtons, 500.0);
        QCOMPARE(f.frames.at(0).newtons, 900.0);
        QCOMPARE(f.known(), 1);
        QVERIFY(frameForcesNote(f).contains(QStringLiteral("reference image was taken at 500 N")));

        TestRecord r;
        openTestRecord(kReal, r);
        FrameTimes times = at({4.0});
        times.reference = FrameTime{true, 1.0};
        f = frameForces(from(FrameForceSource::RecordByTime, 2.0), r, times, reference(),
                        images({"a"}));
        QVERIFY(std::abs(f.reference.newtons - 3 * 785.4) < 1e-6);
        QVERIFY(std::abs(f.frames.at(0).newtons - 6 * 785.4) < 1e-6);

        QTemporaryDir dir;
        openTestRecord(record(dir, {{kFrames, "frame,file,sha256,force_at_capture_N\n"
                                              "0,r.tif,ref,50\n1,a.tif,a,60\n"}}), r);
        f = frameForces(from(FrameForceSource::RecordByImage), r, FrameTimes(), reference(),
                        images({"a"}));
        QCOMPARE(f.reference.newtons, 50.0);
    }

    void a_reference_without_a_force_is_said_and_never_taken_as_zero()
    {
        FrameForceSettings typed = from(FrameForceSource::Typed);
        typed.typed = {{QStringLiteral("a"), 900.0}};
        FrameForces f = frameForces(typed, TestRecord(), FrameTimes(), reference(), images({"a"}));
        QVERIFY(!f.reference.known);
        QVERIFY(frameForcesNote(f).contains(QStringLiteral("does not take it as zero")));

        // By time, a reference with no time of its own is not at time zero.
        TestRecord r;
        openTestRecord(kReal, r);
        f = frameForces(from(FrameForceSource::RecordByTime, 5.0), r, at({1.0}), reference(),
                        images({"a"}));
        QVERIFY(f.frames.at(0).known);
        QVERIFY(!f.reference.known);
    }

    void every_source_has_its_own_key_and_name()
    {
        QStringList keys, names;
        for (const FrameForceSourceChoice &choice : offeredFrameForceSources()) {
            QVERIFY(!keys.contains(choice.key) && !names.contains(choice.name));
            keys << choice.key;
            names << choice.name;
        }
        QCOMPARE(keys.size(), 5);
    }
};

QTEST_GUILESS_MAIN(TestFrameForce)
#include "test_frame_force.moc"
