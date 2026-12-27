// When each frame was taken: reading it from the file, from the name, or from
// what the user says, and saying so.
//
// WHY THESE CASES. A wrong time is worse than none, because nothing downstream
// can see it: the field is right, the frame is right, and the curve against the
// testing machine's force is quietly shifted. So most of what is pinned here is
// refusal and admission: no time where the source gives none, a whole-second
// clock said to be one, a UTC offset applied to all or to none, and no time
// axis for frames that do not come one after another.
//
// The image fixtures are Pillow's (tools/make-exif-fixtures.py), so our reader
// is checked against another program's writer.
//
// NEGATIVE CHECKS, 2026-12-23, each turning a case of this file red: the wrong
// tag, the offset's sign lost, an offset applied where only some images have
// one, whole seconds not admitted, the pattern unescaped or not matched to the
// whole name, the fraction read as an integer, an unmeasured target not counted,
// equal times taken as an axis. The fraction and the whole name survived at
// first: every fixture had two digits of fraction, and no name went on after
// the time. The reference's own time: its name not read, timed when its file
// records none, and missing for evenly spaced frames.

#include "core/CaptureTime.h"
// 2026-12-24, time from loading, each red: the moment ignored, the fraction of
// the image that would be zero kept, and the offset from UTC turned round.

#include "core/FrameTime.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

namespace {

QString fixture(const char *name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + QLatin1String(name);
}

TimedFrame named(const QString &name, int place)
{
    TimedFrame frame;
    frame.image.fileName = name;
    frame.place = place;
    return frame;
}

ImageRecord taken(qint64 wall, double fraction, bool hasFraction, int offset, bool hasOffset)
{
    ImageRecord record;
    record.captured = CaptureTime{true, wall, fraction, hasFraction, offset, hasOffset};
    return record;
}

FrameTimeSettings byName(const QString &pattern)
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::FileName;
    settings.pattern = pattern;
    return settings;
}

double timeInName(const QString &pattern, const QString &name)
{
    const FrameTimes times = frameTimes(byName(pattern), ImageRecord(), {named(name, 1)});
    return times.frames.at(0).known ? times.frames.at(0).seconds : std::nan("");
}

}  // namespace

// Where 2026-03-29 02:30 does not exist, for the case about it.
[[maybe_unused]] const bool kInStockholm = qputenv("TZ", "Europe/Stockholm");

class TestFrameTime : public QObject
{
    Q_OBJECT

private slots:
    void the_date_taken_is_read_from_a_jpeg_a_png_and_a_tiff();
    void a_date_in_the_hour_the_clocks_skip_here_is_read_as_it_stands();
    void loading_in_winter_is_not_an_hour_off_a_reference_taken_in_summer();
    void a_file_saved_again_later_does_not_pass_that_off_as_when_it_was_taken();
    void a_damaged_file_has_no_time_and_does_no_harm();
    void frames_from_different_containers_are_timed_from_the_reference();
    void an_offset_from_utc_counts_only_when_every_image_has_one();
    void without_a_time_on_the_reference_the_first_timed_frame_is_zero_and_it_says_so();
    void time_counts_from_when_the_load_went_on_and_is_negative_before_it();
    void a_clock_that_records_whole_seconds_is_said_to();
    void a_time_is_read_out_of_the_name_wherever_the_pattern_says();
    void a_name_that_does_not_fit_has_no_time_and_is_named();
    void a_pattern_that_reads_no_time_says_how_to_write_one();
    void evenly_spaced_frames_count_the_images_that_could_not_be_measured();
    void frames_that_share_a_time_or_go_back_are_no_time_axis();
    void no_source_gives_no_time_and_claims_none();
    void the_reference_image_is_timed_on_the_frames_own_clock();
    void every_source_offered_has_its_own_key_and_name();
};

void TestFrameTime::the_date_taken_is_read_from_a_jpeg_a_png_and_a_tiff()
{
    // "05" is a twentieth of a second, not a half or five.
    QCOMPARE(captureTimeText(readCaptureTime(fixture("taken_a.jpg"))),
             QStringLiteral("2026-03-01 23:59:58.25 (UTC+01:00)"));
    QCOMPARE(captureTimeText(readCaptureTime(fixture("taken_b.png"))),
             QStringLiteral("2026-03-02 00:00:01.05 (UTC+01:00)"));
    QCOMPARE(captureTimeText(readCaptureTime(fixture("taken_c.tif"))),
             QStringLiteral("2026-03-01 19:30:04 (UTC-03:30)"));
}

// Red until 2026-12-28: 02:30 that night does not exist in Stockholm, and came back as
// 03:30 on a computer standing there, whatever zone the camera was in.
void TestFrameTime::a_date_in_the_hour_the_clocks_skip_here_is_read_as_it_stands()
{
    QFile original(fixture("taken_a.jpg"));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QByteArray bytes = original.readAll();
    QVERIFY(bytes.contains("2026:03:01 23:59:58"));
    bytes.replace("2026:03:01 23:59:58", "2026:03:29 02:30:00");
    QTemporaryDir dir;
    QFile file(dir.filePath("night.jpg"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
    file.close();
    QCOMPARE(captureTimeText(readCaptureTime(file.fileName())),
             QStringLiteral("2026-03-29 02:30:00.25 (UTC+01:00)"));
}

// Red until 2026-12-28: the moment typed is on the camera's clock as it stood then, and
// was read as if that were the reference's.
void TestFrameTime::loading_in_winter_is_not_an_hour_off_a_reference_taken_in_summer()
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    settings.fromLoading = true;
    settings.loadedAt = 1793620800;     // 2026-11-02 12:00
    TimedFrame first, second;
    first.image = taken(settings.loadedAt + 60, 0.0, true, 3600, true);
    second.image = taken(settings.loadedAt + 86400, 0.0, true, 3600, true);
    const FrameTimes times = frameTimes(settings, taken(settings.loadedAt - 30 * 86400, 0.0, true, 7200, true),
                                        {first, second});
    QCOMPARE(times.frames.at(0).seconds, 60.0);
    QCOMPARE(times.frames.at(1).seconds, 86400.0);
    QCOMPARE(times.reference.seconds, -30 * 86400.0 - 3600.0);
}

void TestFrameTime::a_file_saved_again_later_does_not_pass_that_off_as_when_it_was_taken()
{
    // It carries TIFF's DateTime, which every program that saves it rewrites.
    QVERIFY(!readCaptureTime(fixture("taken_not.tif")).known);
    QVERIFY(!readCaptureTime(fixture("shift_reference.tif")).known);
    QVERIFY(!readCaptureTime(fixture("no_such_file.tif")).known);
}

void TestFrameTime::a_damaged_file_has_no_time_and_does_no_harm()
{
    // Every length and offset in it is somebody else's. Cut short at every
    // byte, then with each byte of the header set to its largest: the answer
    // may be a time or none, and must come back.
    QTemporaryDir dir;
    for (const char *name : {"taken_a.jpg", "taken_b.png", "taken_c.tif"}) {
        QFile original(fixture(name));
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray whole = original.readAll();
        const QString path = dir.filePath(QLatin1String(name));
        const auto readAs = [&path](const QByteArray &bytes) {
            QFile file(path);
            if (file.open(QIODevice::WriteOnly))
                file.write(bytes);
            file.close();
            return readCaptureTime(path);
        };
        QVERIFY(!readAs(whole.left(20)).known);
        for (int cut = 0; cut < whole.size(); cut++)
            readAs(whole.left(cut));
        for (int at = 0; at < std::min<int>(int(whole.size()), 400); at++) {
            QByteArray bent = whole;
            bent[at] = char(0xFF);
            readAs(bent);
        }
        QVERIFY(readAs(whole).known);
    }
}

void TestFrameTime::frames_from_different_containers_are_timed_from_the_reference()
{
    // Across midnight, and the last from a camera on another clock: 19:30:04 at
    // UTC-03:30 is 00:00:04 at UTC+01:00.
    ImageRecord reference;
    reference.captured = readCaptureTime(fixture("taken_a.jpg"));
    TimedFrame b, c;
    b.image.captured = readCaptureTime(fixture("taken_b.png"));
    c.image.captured = readCaptureTime(fixture("taken_c.tif"));
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;

    const FrameTimes times = frameTimes(settings, reference, {b, c});
    QCOMPARE(times.known(), 2);
    QVERIFY(std::abs(times.frames.at(0).seconds - 2.8) < 1e-9);
    QVERIFY(std::abs(times.frames.at(1).seconds - 5.75) < 1e-9);
    QVERIFY(times.usableAsAxis());
    QVERIFY(times.problem.isEmpty());
    QVERIFY2(times.statement.contains(QStringLiteral("after the reference image")),
             qPrintable(times.statement));
}

void TestFrameTime::an_offset_from_utc_counts_only_when_every_image_has_one()
{
    // Applied to the one image that has it, it would put that frame an hour
    // from its neighbors.
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    TimedFrame with, without;
    with.image = taken(1010, 0.0, true, 3600, true);
    without.image = taken(1020, 0.0, true, 0, false);
    const FrameTimes times =
        frameTimes(settings, taken(1000, 0.0, true, 7200, true), {with, without});
    QCOMPARE(times.frames.at(0).seconds, 10.0);
    QCOMPARE(times.frames.at(1).seconds, 20.0);

    // All of them, and it counts: an hour west is an hour later.
    const FrameTimes all = frameTimes(settings, taken(1000, 0.0, true, 7200, true), {with});
    QCOMPARE(all.frames.at(0).seconds, 3610.0);
}

void TestFrameTime::without_a_time_on_the_reference_the_first_timed_frame_is_zero_and_it_says_so()
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    TimedFrame one, two, three;
    two.image = taken(500, 0.5, true, 0, false);
    three.image = taken(503, 0.25, true, 0, false);
    const FrameTimes times = frameTimes(settings, ImageRecord(), {one, two, three});
    QVERIFY(!times.frames.at(0).known);
    QCOMPARE(times.frames.at(1).seconds, 0.0);
    QCOMPARE(times.frames.at(2).seconds, 2.75);
    QVERIFY(!times.usableAsAxis());
    QVERIFY(times.statement.contains(QStringLiteral("first frame with a time")));
    QVERIFY2(times.problem.contains(QStringLiteral("1 of 3")), qPrintable(times.problem));

    const FrameTimes none = frameTimes(settings, ImageRecord(), {one});
    QCOMPARE(none.known(), 0);
    QVERIFY(none.problem.contains(QStringLiteral("No frame has a time")));
}

void TestFrameTime::time_counts_from_when_the_load_went_on_and_is_negative_before_it()
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    settings.fromLoading = true;
    settings.loadedAt = 1782297000;   // 2026-06-24 10:30:00
    const qint64 at = settings.loadedAt;
    TimedFrame before, after, untimed;
    before.image = taken(at - 60, 0.5, true, 3600, true);
    // An hour east, so an hour earlier than its clock reads.
    after.image = taken(at + 90000, 0.25, true, 7200, true);
    FrameTimes times = frameTimes(settings, taken(at - 600, 0.75, true, 3600, true),
                                  {before, after});
    QVERIFY(times.fromLoading);
    QCOMPARE(times.reference.seconds, -599.25);
    QCOMPARE(times.frames.at(0).seconds, -59.5);
    QCOMPARE(times.frames.at(1).seconds, 86400.25);
    QVERIFY(times.usableAsAxis());
    QVERIFY2(times.statement.contains(QStringLiteral("load was applied, at 2026-06-24 10:30:00")),
             qPrintable(times.statement));

    // Zero does not move to an image because the reference has no time.
    times = frameTimes(settings, ImageRecord(), {untimed, after});
    QVERIFY(!times.reference.known);
    QVERIFY(!times.frames.at(0).known);
    QCOMPARE(times.frames.at(1).seconds, 90000.25);

    // It belongs to the dates in the files, and to no other source.
    settings.source = FrameTimeSource::FrameInterval;
    times = frameTimes(settings, ImageRecord(), {after});
    QVERIFY(!times.fromLoading);
}

void TestFrameTime::a_clock_that_records_whole_seconds_is_said_to()
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    TimedFrame coarse, fine;
    coarse.image = taken(1003, 0.0, false, 0, false);
    fine.image = taken(1003, 0.5, true, 0, false);
    const ImageRecord reference = taken(1000, 0.0, true, 0, false);
    QVERIFY(frameTimes(settings, reference, {coarse}).statement.contains(
        QStringLiteral("whole second")));
    QVERIFY(!frameTimes(settings, reference, {fine}).statement.contains(
        QStringLiteral("whole second")));
}

void TestFrameTime::a_time_is_read_out_of_the_name_wherever_the_pattern_says()
{
    // The default, on a name with another number and a decimal point in it.
    QCOMPARE(timeInName(FrameTimeSettings().pattern, QStringLiteral("run_2_012.5s.tif")), 12.5);
    QCOMPARE(timeInName(QStringLiteral("*_{h}h{min}min{s}s"),
                        QStringLiteral("creep_30h05min07s.tif")), 108307.0);
    QCOMPARE(timeInName(QStringLiteral("t{ms}ms_*"), QStringLiteral("t1250ms_cam1.png")), 1.25);
    QCOMPARE(timeInName(QStringLiteral("{us}us"), QStringLiteral("400us.tif")), 400e-6);
    QCOMPARE(timeInName(QStringLiteral("*_{hh}{mm}{ss}"),
                        QStringLiteral("20261223_143015.tif")), 52215.0);
    // The whole name has to fit: an index after the time is not ignored, or a
    // pattern would read a number the name never offered as one.
    QVERIFY(std::isnan(timeInName(QStringLiteral("t{s}"), QStringLiteral("t7_cam2.tif"))));
    QVERIFY(std::isnan(timeInName(QStringLiteral("t{s}"), QStringLiteral("shot7.tif"))));
    // A character that means something to a regular expression means itself.
    QCOMPARE(timeInName(QStringLiteral("a.b({s})"), QStringLiteral("a.b(7).tif")), 7.0);
    QVERIFY(std::isnan(timeInName(QStringLiteral("a.b({s})"), QStringLiteral("axb(7).tif"))));
}

void TestFrameTime::a_name_that_does_not_fit_has_no_time_and_is_named()
{
    const FrameTimes times = frameTimes(byName(QStringLiteral("*_{s}s")), ImageRecord(),
                                        {named(QStringLiteral("a_1s.tif"), 1),
                                         named(QStringLiteral("a_final.tif"), 2),
                                         named(QStringLiteral("a_3s.tif"), 3)});
    QCOMPARE(times.known(), 2);
    QVERIFY(!times.frames.at(1).known);
    QVERIFY(!times.usableAsAxis());
    QVERIFY2(times.problem.contains(QStringLiteral("a_final"))
                 && times.problem.contains(QStringLiteral("1 of 3")),
             qPrintable(times.problem));
}

void TestFrameTime::a_pattern_that_reads_no_time_says_how_to_write_one()
{
    const QVector<TimedFrame> frames{named(QStringLiteral("a_1s.tif"), 1)};
    QVERIFY(frameTimes(byName(QStringLiteral("a_*")), ImageRecord(), frames)
                .problem.contains(QStringLiteral("Put {s}")));
    QVERIFY(frameTimes(byName(QStringLiteral("a_{sec}s")), ImageRecord(), frames)
                .problem.contains(QStringLiteral("{sec}")));
    QVERIFY(frameTimes(byName(QStringLiteral("{s}_{s}")), ImageRecord(), frames)
                .problem.contains(QStringLiteral("twice")));
}

void TestFrameTime::evenly_spaced_frames_count_the_images_that_could_not_be_measured()
{
    // The third image could not be read. The fourth was still taken four
    // intervals after the reference.
    const QVector<TimedFrame> frames{named(QStringLiteral("1"), 1), named(QStringLiteral("2"), 2),
                                     named(QStringLiteral("4"), 4)};
    FrameTimeSettings settings;
    settings.source = FrameTimeSource::FrameRate;
    settings.framesPerSecond = 8.0;
    settings.secondsBetween = 30.0;
    const FrameTimes rate = frameTimes(settings, ImageRecord(), frames);
    QCOMPARE(rate.frames.at(0).seconds, 0.125);
    QCOMPARE(rate.frames.at(2).seconds, 0.5);
    QVERIFY(rate.statement.contains(QStringLiteral("8 frames/s")));

    settings.source = FrameTimeSource::FrameInterval;
    const FrameTimes interval = frameTimes(settings, ImageRecord(), frames);
    QCOMPARE(interval.frames.at(2).seconds, 120.0);
    QVERIFY(interval.statement.contains(QStringLiteral("30 s apart")));

    settings.secondsBetween = 0.0;
    QCOMPARE(frameTimes(settings, ImageRecord(), frames).known(), 0);
    settings.source = FrameTimeSource::FrameRate;
    settings.framesPerSecond = 0.0;
    QCOMPARE(frameTimes(settings, ImageRecord(), frames).known(), 0);
}

void TestFrameTime::frames_that_share_a_time_or_go_back_are_no_time_axis()
{
    // The times stay, being what the names say. What they cannot be is an axis.
    const FrameTimes same = frameTimes(byName(QStringLiteral("*_{s}s")), ImageRecord(),
                                       {named(QStringLiteral("a_4s.tif"), 1),
                                        named(QStringLiteral("b_4s.tif"), 2)});
    QCOMPARE(same.known(), 2);
    QVERIFY(!same.usableAsAxis());
    QVERIFY2(same.problem.contains(QStringLiteral("same time")), qPrintable(same.problem));

    const FrameTimes back = frameTimes(byName(QStringLiteral("*_{s}s")), ImageRecord(),
                                       {named(QStringLiteral("a_1s.tif"), 1),
                                        named(QStringLiteral("b_9s.tif"), 2),
                                        named(QStringLiteral("c_5s.tif"), 3)});
    QVERIFY(!back.usableAsAxis());
    QVERIFY2(back.problem.contains(QStringLiteral("Frame 3, at 5 s, is earlier than frame 2")),
             qPrintable(back.problem));
    QVERIFY(frameTimesNote(back).contains(QStringLiteral("numbered by frame instead")));
}

void TestFrameTime::no_source_gives_no_time_and_claims_none()
{
    const FrameTimes times = frameTimes(FrameTimeSettings(), taken(5, 0, true, 0, true),
                                        {named(QStringLiteral("a_1s.tif"), 1)});
    QCOMPARE(times.frames.size(), 1);
    QCOMPARE(times.known(), 0);
    QVERIFY(times.statement.isEmpty() && times.problem.isEmpty());
    QVERIFY(!times.usableAsAxis());
}

void TestFrameTime::every_source_offered_has_its_own_key_and_name()
{
    QStringList keys, names;
    for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources()) {
        QVERIFY(!choice.key.isEmpty() && !keys.contains(choice.key));
        QVERIFY(!choice.name.isEmpty() && !names.contains(choice.name));
        QCOMPARE(frameTimeSourceKey(choice.source), choice.key);
        keys << choice.key;
        names << choice.name;
    }
    QCOMPARE(keys.size(), 5);
}

void TestFrameTime::the_reference_image_is_timed_on_the_frames_own_clock()
{
    // A clock already running when the reference was taken: not zero.
    ImageRecord reference;
    reference.fileName = QStringLiteral("test_12s.tif");
    FrameTimes times = frameTimes(byName(QStringLiteral("*_{s}s")), reference,
                                  {named(QStringLiteral("test_20s.tif"), 1)});
    QVERIFY(times.reference.known);
    QCOMPARE(times.reference.seconds, 12.0);

    // A name that does not fit leaves it without, and is no fault in a frame.
    reference.fileName = QStringLiteral("before.tif");
    times = frameTimes(byName(QStringLiteral("*_{s}s")), reference,
                       {named(QStringLiteral("test_20s.tif"), 1)});
    QVERIFY(!times.reference.known);
    QVERIFY(times.problem.isEmpty());

    FrameTimeSettings settings;
    settings.source = FrameTimeSource::ImageMetadata;
    TimedFrame frame;
    frame.image = taken(1010, 0.0, true, 0, true);
    frame.place = 1;
    QVERIFY(frameTimes(settings, taken(1000, 0.0, true, 0, true), {frame}).reference.known);
    QVERIFY(!frameTimes(settings, ImageRecord(), {frame}).reference.known);

    settings.source = FrameTimeSource::FrameInterval;
    times = frameTimes(settings, ImageRecord(), {frame});
    QVERIFY(times.reference.known);
    QCOMPARE(times.reference.seconds, 0.0);
    QVERIFY(!frameTimes(FrameTimeSettings(), reference, {frame}).reference.known);
}

QTEST_GUILESS_MAIN(TestFrameTime)
#include "test_frame_time.moc"
