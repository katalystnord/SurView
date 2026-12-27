// Following separate marks (core/Marks.h), on simulated photographs whose movements
// are exact (mark_photos.h).
//
// NEGATIVE CHECKS (2026-12-24), about thirty, each red: one threshold for a whole
// outline; no ellipse asked for; surroundings not asked to be plain; light dots left
// out; the noise of one ray; no search for the pattern; a gate as wide as the
// spacing; a similarity where the sheet stretched; one pair of ends; ties settled
// always, never or not noticed; a camera upside down allowed; only the followed dots
// used; dark not told from light nor small from large; the frame before not used; a
// patch not turned, searched too near, or kept at any correlation; the camera left in,
// or its scale; a tilt never or always; marker numbers not compared; a lost mark
// given a value or zeros.
//
// Ten of them went unnoticed at first, and the fixtures were the reason. Two rules no
// case could make matter were taken out instead. NOT caught by any case: that a cell
// of a code marker is never taken for a dot; none was, even out of focus.

#include "core/Marks.h"
#include "mark_photos.h"

#include <opencv2/imgproc.hpp>

#include <QTemporaryDir>
#include <QTest>

namespace {

// An uneven set: no turn or shift of it lies on itself.
MarkScene dots()
{
    MarkScene scene;
    const cv::Point2d at[] = {{60.3, 70.7}, {150.2, 52.4}, {255.8, 80.1}, {350.5, 60.6},
                              {90.4, 180.9}, {215.6, 165.2}, {330.1, 205.3}};
    for (const cv::Point2d &p : at) {
        DrawnMark m;
        m.at = p;
        scene.marks.push_back(m);
    }
    return scene;
}

// Turned about the picture's middle, scaled, and shifted.
cv::Matx33d cameraMoved(double degrees, double scale, double x, double y)
{
    const double c = scale * std::cos(degrees * CV_PI / 180), s = scale * std::sin(degrees * CV_PI / 180);
    return {c, -s, 210 - c * 210 + s * 160 + x, s, c, 160 - s * 210 - c * 160 + y, 0, 0, 1};
}

// The mark drawn as number i, among those followed.
int drawnAs(const QVector<Mark> &marks, const MarkScene &scene, size_t i)
{
    for (int k = 0; k < marks.size(); k++)
        if (std::hypot(marks[k].at.x() - scene.marks[i].at.x, marks[k].at.y() - scene.marks[i].at.y) < 1)
            return k;
    return -1;
}

double worst(const QVector<Mark> &marks, const MarkFrame &frame, const MarkScene &reference, const MarkScene &now)
{
    double off = 0;
    for (size_t i = 0; i < reference.marks.size(); i++) {
        const int k = drawnAs(marks, reference, i);
        if (k < 0 || !frame.readings[k].found)
            return 1e9;
        const cv::Point2d is = now.marks[i].moved;
        off = std::max(off, std::hypot(frame.readings[k].moved.x() - is.x, frame.readings[k].moved.y() - is.y));
    }
    return off;
}

} // namespace

class TestMarks : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_next = 0;

    MarkPhoto photo(const MarkScene &scene)
    {
        return MarkPhoto(saveScene(scene, m_dir.filePath(QStringLiteral("p%1.png").arg(m_next++))));
    }

private slots:
    void every_dot_standing_alone_is_found_at_its_middle()
    {
        MarkScene scene = dots();
        scene.marks[3].light = true;
        scene.marks[1].size = 4;
        scene.marks[4].size = 40;   // wider than the look at its surroundings
        const QVector<Mark> marks = findMarks(photo(scene));
        QCOMPARE(marks.size(), qsizetype(7));
        for (size_t i = 0; i < 7; i++) {
            const int k = drawnAs(marks, scene, i);
            QVERIFY(k >= 0);
            QVERIFY(std::hypot(marks[k].at.x() - scene.marks[i].at.x, marks[k].at.y() - scene.marks[i].at.y) < 0.05);
            QVERIFY(std::abs(marks[k].radius - scene.marks[i].size) < 0.2);
        }
    }

    void a_speckled_surface_is_not_taken_for_a_field_of_dots()
    {
        MarkScene scene;
        DrawnMark island;
        island.kind = DrawnMark::Island;
        island.at = {210, 160};
        island.size = 120;
        scene.marks = {island};
        QVERIFY2(findMarks(photo(scene)).size() <= 2, qPrintable(QString::number(findMarks(photo(scene)).size())));
    }

    void a_square_and_a_dot_against_something_dark_are_no_dots()
    {
        MarkScene scene;
        DrawnMark square, bar, dot;
        square.kind = bar.kind = DrawnMark::Block;
        square.at = {80, 80};
        square.size = 8;
        bar.at = {300, 200};
        bar.size = 40;
        dot.at = {251, 200};    // a pixel off the bar
        dot.size = 8;
        scene.marks = {square, bar, dot};
        QCOMPARE(findMarks(photo(scene)).size(), qsizetype(0));
    }

    void the_cells_of_a_code_marker_are_no_dots()
    {
        MarkScene scene;
        for (int i = 0; i < 8; i++) {
            DrawnMark m;
            m.kind = DrawnMark::Code;
            m.at = {60.0 + 100 * (i % 4), 80.0 + 130 * (i / 4)};
            m.size = 27;
            m.seed = 17 * i + 3;
            scene.marks.push_back(m);
        }
        // a little out of focus, which rounds the cells
        cv::Mat soft;
        cv::GaussianBlur(photographOf(scene), soft, {}, 2.2);
        const QString path = m_dir.filePath(QStringLiteral("soft.png"));
        cv::imwrite(path.toStdString(), soft);
        const QVector<Mark> marks = findMarks(MarkPhoto(path));
        QVERIFY2(marks.size() == 8 || marks.size() == 7,      // OpenCV 5.1 leaves one unread
                 qPrintable(QString::number(marks.size())));
        for (const Mark &m : marks)
            QCOMPARE(m.kind, Mark::Code);
    }

    void each_mark_is_followed_through_a_movement_of_its_own()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        for (size_t i = 0; i < after.marks.size(); i++)
            after.marks[i].moved = {1.3 + 0.7 * double(i), -2.1 + 0.4 * double(i)};
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.05, qPrintable(QString::number(off)));
    }

    void other_light_in_the_photograph_does_not_move_a_dot()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        after.light = 0.75;
        after.falloff = 0.12;
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.06, qPrintable(QString::number(off)));
    }

    void the_stated_noise_is_the_size_of_the_error()
    {
        MarkScene before = dots();
        before.noise = 5;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        double squares = 0, stated = 0;
        int n = 0;
        for (unsigned seed = 20; seed < 32; seed++) {
            MarkScene after = before;
            after.seed = seed;
            const MarkFrame frame = followMarks(reference, marks, photo(after));
            for (const MarkReading &r : frame.readings) {
                QVERIFY(r.found);
                squares += 0.5 * (r.moved.x() * r.moved.x() + r.moved.y() * r.moved.y());
                stated += 2 * r.noise * r.noise;    // the reference's as well
                n++;
            }
        }
        const double ratio = std::sqrt(stated / squares);
        QVERIFY2(ratio > 0.6 && ratio < 1.8, qPrintable(QStringLiteral("stated %1 times the error %2").arg(ratio).arg(std::sqrt(squares / n))));
    }

    void a_camera_set_up_anew_is_taken_out_by_the_marks_that_stand_still()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        after.marks[5].moved = {3.2, -1.7};
        after.marks[6].moved = {0.4, 5.1};
        after.camera = cameraMoved(4, 1.06, 38, -21);
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks = findMarks(reference);
        for (size_t i = 0; i < 5; i++)
            marks[drawnAs(marks, before, i)].still = true;
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QVERIFY(frame.cameraOut);
        QCOMPARE(frame.stillUsed, 5);
        QVERIFY(!frame.tilt);
        const double off = worst(marks, frame, before, after);
        QVERIFY2(off < 0.08, qPrintable(QString::number(off)));
    }

    void a_camera_that_was_tilted_as_well_is_taken_out_where_enough_stands_still()
    {
        MarkScene before = dots();
        DrawnMark more;
        more.at = {200.5, 262.3};
        before.marks.push_back(more);
        MarkScene after = before;
        after.marks[5].moved = {2.2, 1.1};
        after.camera = cameraMoved(2, 1.0, 6, 4);
        after.camera(2, 0) = 1.6e-4;
        after.camera(2, 1) = -1.1e-4;
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks = findMarks(reference);
        for (size_t i = 0; i < before.marks.size(); i++)
            marks[drawnAs(marks, before, i)].still = i != 5;
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QVERIFY(frame.tilt);
        const double off = worst(marks, frame, before, after);
        QVERIFY2(off < 0.12, qPrintable(QString::number(off)));
    }

    void a_camera_that_was_not_tilted_is_not_said_to_have_been()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        after.camera = cameraMoved(2, 1.02, 8, -5);
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks = findMarks(reference);
        for (Mark &m : marks)
            m.still = true;
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QVERIFY(frame.cameraOut && !frame.tilt);
        QVERIFY(frame.cameraRms < 0.03);
    }

    void a_sheet_stretched_far_one_way_is_followed_to_its_corners()
    {
        MarkScene before;
        before.width = 900;
        before.height = 420;
        for (int i = 0; i < 12; i++) {
            DrawnMark m;
            m.at = {120.0 + 150 * (i % 4) + 7 * (i % 3), 70.0 + 130 * (i / 4) + 5 * (i % 2)};
            before.marks.push_back(m);
        }
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {0.3 * (m.at.x - 345), -0.1 * (m.at.y - 200)};
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.06, qPrintable(QString::number(off)));
    }

    // Two dots make no pattern, so the frame before has to carry them.
    void two_dots_alone_are_followed_step_by_step_past_their_own_spacing()
    {
        MarkScene before;
        for (int i = 0; i < 2; i++) {
            DrawnMark m;
            m.at = {60.0 + 60 * i, 150};
            before.marks.push_back(m);
        }
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        MarkFrame last;
        for (int f = 1; f <= 6; f++) {
            MarkScene after = before;
            for (DrawnMark &m : after.marks)
                m.moved = {14.0 * f, 0};
            last = followMarks(reference, marks, photo(after), f == 1 ? nullptr : &last);
            QVERIFY2(worst(marks, last, before, after) < 0.05, qPrintable(QString::number(f)));
        }
    }

    // It would lie on itself upside down, which no camera set up again does.
    void a_rectangle_of_four_dots_that_moved_far_is_read()
    {
        MarkScene before;
        for (cv::Point2d at : {cv::Point2d(50, 50), {250, 50}, {50, 150}, {250, 150}}) {
            DrawnMark m;
            m.at = at;
            before.marks.push_back(m);
        }
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {90, 80};
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QVERIFY(worst(marks, followMarks(reference, marks, photo(after)), before, after) < 0.05);
    }

    void a_far_movement_is_read_though_a_dot_at_the_end_is_lost()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {48, 70};
        after.marks[6].gone = true;     // with [0], the two farthest apart
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QCOMPARE(followMarks(reference, marks, photo(after)).found(), 6);
    }

    void another_dot_standing_in_its_place_is_not_taken_for_it()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        after.marks[1].light = true;
        after.marks[5].size = 14;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QVERIFY(!frame.readings[drawnAs(marks, before, 1)].found);
        QVERIFY(!frame.readings[drawnAs(marks, before, 5)].found);
        QCOMPARE(frame.found(), 5);
    }

    // Nearest to nearest, a row moved by most of its spacing reads as moved back.
    void a_row_of_like_dots_that_could_have_moved_either_way_is_not_read()
    {
        MarkScene before;
        for (int i = 0; i < 5; i++) {
            DrawnMark m;
            m.at = {70.0 + 50 * i, 150};
            before.marks.push_back(m);
        }
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {40, 0};
        // one more like them has come into the picture where the row used to begin
        DrawnMark stranger;
        stranger.at = {60, 150};
        after.marks.push_back(stranger);
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QCOMPARE(marks.size(), qsizetype(5));
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QCOMPARE(frame.found(), 0);
        QVERIFY2(frame.readings[0].why.contains(QStringLiteral("more than one way")), qPrintable(frame.readings[0].why));
    }

    void a_row_that_lost_the_dot_at_its_end_is_still_followed()
    {
        MarkScene before;
        for (int i = 0; i < 5; i++) {
            DrawnMark m;
            m.at = {70.0 + 50 * i, 150};
            before.marks.push_back(m);
        }
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {3, 1};
        after.marks[0].gone = true;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QCOMPARE(frame.found(), 4);
        QVERIFY(!frame.readings[0].found);
        QVERIFY(std::abs(frame.readings[1].moved.x() - 3) < 0.05);
    }

    // Two of a row chosen: the rest still tell which they are.
    void dots_that_are_not_followed_help_to_tell_the_others_apart()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {48, 70};
        const MarkPhoto reference = photo(before);
        const QVector<Mark> all = findMarks(reference);
        const QVector<Mark> two{all[drawnAs(all, before, 1)], all[drawnAs(all, before, 5)]};
        const MarkFrame frame = followMarks(reference, two, photo(after));
        QCOMPARE(frame.found(), 2);
        for (const MarkReading &r : frame.readings)
            QVERIFY(std::hypot(r.moved.x() - 48, r.moved.y() - 70) < 0.05);
    }

    void a_far_movement_is_told_from_a_near_one_by_the_pattern_the_dots_make()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {48, 70};
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.05, qPrintable(QString::number(off)));
    }

    // Red until 2026-12-28: any code marker that was read said where the dots were, so
    // one on the bench said they had not moved.
    void a_marker_that_stands_still_does_not_say_the_dots_stood_still()
    {
        MarkScene before = dots();
        DrawnMark bench;
        bench.kind = DrawnMark::Code;
        bench.at = {60, 270};
        bench.size = 24;
        bench.seed = 11;
        before.marks.push_back(bench);
        MarkScene after = before;
        for (size_t i = 0; i < 7; i++)
            after.marks[i].moved = {48, 70};
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks = findMarks(reference);
        QCOMPARE(marks.size(), qsizetype(8));
        marks[drawnAs(marks, before, 7)].still = true;
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.1, qPrintable(QString::number(off)));
    }

    // Red until 2026-12-28: the camera's movement came back into the curve for that
    // photograph alone, as a jump that looked measured.
    void a_photograph_that_lost_its_still_marks_is_a_gap_and_not_a_jump()
    {
        const MarkScene before = dots();
        MarkScene after = before, hidden;
        after.camera = cameraMoved(0, 1, 9, -6);
        hidden = after;
        hidden.marks.erase(hidden.marks.begin());     // one of the two that stand still
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks = findMarks(reference);
        const int gone = drawnAs(marks, before, 0), other = drawnAs(marks, before, 3), one = drawnAs(marks, before, 5), two = drawnAs(marks, before, 6);
        marks[gone].still = marks[other].still = true;
        const QVector<MarkFrame> frames{followMarks(reference, marks, photo(after)), followMarks(reference, marks, photo(hidden))};
        QVERIFY(frames[0].cameraOut && !frames[0].cameraMissed);
        QVERIFY(!frames[1].cameraOut && frames[1].cameraMissed);
        QVERIFY(frames[1].readings[one].found);
        const Series moved = markMovementSeries(marks, one, frames);
        QVERIFY(moved.points[0].measured && moved.points[0].value < 0.1);
        QVERIFY(!moved.points[1].measured);
        const Series length = markGaugeSeries(marks, {one, two}, frames, ExtensometerQuantity::Strain);
        QVERIFY(length.points[0].measured && !length.points[1].measured);
        QVERIFY2(marksReport(marks, frames).contains(QStringLiteral("Frame 2: too few of the marks that stand still")), qPrintable(marksReport(marks, frames)));
        const QStringList rows = marksCsv(marks, frames, FrameTimes(), FrameForces()).trimmed().split(QLatin1Char('\n'));
        const QStringList cells = rows.at(3 + int(marks.size()) + one).split(QLatin1Char(','));
        QVERIFY(!cells[9].isEmpty() && cells[11].isEmpty() && cells[12].isEmpty() && !cells[13].isEmpty());
    }

    void a_dot_that_is_gone_is_not_read_from_the_one_beside_it()
    {
        const MarkScene before = dots();
        MarkScene after = before;
        for (DrawnMark &m : after.marks)
            m.moved = {4, 3};
        after.marks[5].gone = true;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QCOMPARE(frame.found(), 6);
        QVERIFY(!frame.readings[drawnAs(marks, before, 5)].found);
        QVERIFY(!frame.readings[drawnAs(marks, before, 5)].why.isEmpty());
    }

    // The cut sticker: each island its own way, turned as well as moved.
    void the_islands_of_a_cut_sticker_are_followed_each_its_own_way()
    {
        MarkScene before;
        for (int i = 0; i < 4; i++) {
            DrawnMark m;
            m.kind = DrawnMark::Island;
            m.at = {80.0 + 85 * i, 150.0 + 12 * (i % 2)};
            m.size = 26;
            m.seed = i + 1;
            before.marks.push_back(m);
        }
        MarkScene after = before;
        const cv::Point2d moved[] = {{-6.3, 2.2}, {-1.4, -3.6}, {4.7, 5.1}, {11.2, -0.8}};
        const double turned[] = {0, 3, -11, 20};
        for (size_t i = 0; i < 4; i++) {
            after.marks[i].moved = moved[i];
            after.marks[i].turned = turned[i];
        }
        after.seed = 8;
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks;
        for (const DrawnMark &m : before.marks) {
            QString why;
            marks.append(markAt(reference, {m.at.x, m.at.y}, 18, &why));
            QCOMPARE(marks.last().kind, Mark::Patch);
        }
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        const double off = worst(marks, frame, before, after);
        QVERIFY2(off < 0.03, qPrintable(QString::number(off)));
        for (const MarkReading &r : frame.readings)
            QVERIFY(r.noise > 0 && r.noise < 0.05);
    }

    void an_island_that_came_off_is_said_to_be_lost()
    {
        MarkScene before;
        for (int i = 0; i < 2; i++) {
            DrawnMark m;
            m.kind = DrawnMark::Island;
            m.at = {120.0 + 150 * i, 150};
            m.size = 26;
            m.seed = i + 1;
            before.marks.push_back(m);
        }
        MarkScene after = before;
        after.marks[1].gone = true;
        const MarkPhoto reference = photo(before);
        QVector<Mark> marks{markAt(reference, {120, 150}, 18, nullptr), markAt(reference, {270, 150}, 18, nullptr)};
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        QVERIFY(frame.readings[0].found);
        QVERIFY(!frame.readings[1].found);
    }

    void code_markers_say_which_they_are_however_far_they_moved()
    {
        MarkScene before;
        for (int i = 0; i < 3; i++) {
            DrawnMark m;
            m.kind = DrawnMark::Code;
            m.at = {90.0 + 120 * i, 110.0 + 40 * i};
            m.size = 27;
            m.seed = 11 + i;
            before.marks.push_back(m);
        }
        MarkScene after = before;
        // two change places, which nothing but the number can tell
        after.marks[0].moved = {120.6, 40.2};
        after.marks[1].moved = {-120.3, -40.7};
        after.marks[2].moved = {5.4, 6.8};
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QCOMPARE(marks.size(), qsizetype(3));
        QCOMPARE(marks[0].kind, Mark::Code);
        QCOMPARE(marks[0].name, QStringLiteral("C11"));
        const double off = worst(marks, followMarks(reference, marks, photo(after)), before, after);
        QVERIFY2(off < 0.1, qPrintable(QString::number(off)));
    }

    // Correlated against what was filled in beyond the edge, it would still agree
    // well enough over the rest of it.
    void an_island_partly_out_of_the_photograph_is_not_read_and_one_just_inside_is()
    {
        for (int side = 0; side < 4; side++) {
            for (const bool out : {true, false}) {
                MarkScene before;
                DrawnMark m;
                m.kind = DrawnMark::Island;
                m.at = {210, 160};
                m.size = 26;
                before.marks = {m};
                MarkScene after = before;
                const double to = out ? 16 : 22;    // from the edge, to its middle; its radius is 18
                after.marks[0].moved = side == 0   ? cv::Point2d(to - 210, 0)
                                       : side == 1 ? cv::Point2d(0, to - 160)
                                       : side == 2 ? cv::Point2d(419 - to - 210, 0)
                                                   : cv::Point2d(0, 319 - to - 160);
                const MarkPhoto reference = photo(before);
                const QVector<Mark> marks{markAt(reference, {210, 160}, 18, nullptr)};
                // the frame before was close to it, as it is in a sequence
                MarkFrame last;
                last.readings.resize(1);
                last.readings[0].found = true;
                last.readings[0].at = {210 + after.marks[0].moved.x * 0.97, 160 + after.marks[0].moved.y * 0.97};
                const MarkFrame frame = followMarks(reference, marks, photo(after), &last);
                QVERIFY2(frame.readings[0].found != out, qPrintable(QStringLiteral("side %1, out %2").arg(side).arg(out)));
            }
        }
    }

    void the_middle_of_a_marker_is_its_middle_also_seen_at_a_tilt()
    {
        MarkScene before;
        for (int i = 0; i < 2; i++) {
            DrawnMark m;
            m.kind = DrawnMark::Code;
            m.at = {120.0 + 170 * i, 160};
            m.size = 45;
            m.turned = 25;
            m.seed = 21 + i;
            before.marks.push_back(m);
        }
        MarkScene after = before;
        after.camera(2, 0) = 6e-4;
        after.camera(2, 1) = 4e-4;
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QCOMPARE(marks.size(), qsizetype(2));
        const MarkFrame frame = followMarks(reference, marks, photo(after));
        for (int i = 0; i < 2; i++) {
            QVERIFY(frame.readings[i].found);
            const cv::Point2d is = seenAt(after.camera, before.marks[size_t(i)].at);
            const double off = std::hypot(frame.readings[i].at.x() - is.x, frame.readings[i].at.y() - is.y);
            QVERIFY2(off < 0.1, qPrintable(QString::number(off)));     // the mean of the corners is 0.6 off
        }
    }

    void dots_in_a_faint_sixteen_bit_photograph_are_found()
    {
        cv::Mat faint;
        photographOf(dots()).convertTo(faint, CV_16U, 2.0, 9000.0);
        const QString path = m_dir.filePath(QStringLiteral("faint.tif"));
        cv::imwrite(path.toStdString(), faint);
        QCOMPARE(findMarks(MarkPhoto(path)).size(), qsizetype(7));
    }

    void a_click_on_a_plain_place_or_a_single_edge_is_refused()
    {
        MarkScene scene = dots();
        scene.noise = 0.3;
        DrawnMark block;    // a large plain dot: one edge in any small patch
        block.at = {380, 300};
        block.size = 60;
        scene.marks.push_back(block);
        const MarkPhoto reference = photo(scene);
        QString why;
        QVERIFY(markAt(reference, {290, 130}, 15, &why).name.isEmpty());
        QVERIFY(!why.isEmpty());
        why.clear();
        QVERIFY(markAt(reference, {320, 300}, 10, &why).name.isEmpty());
        QVERIFY(!why.isEmpty());
        QVERIFY(markAt(reference, {5, 5}, 15, &why).name.isEmpty());
        QCOMPARE(markAt(reference, {152, 54}, 15, &why).kind, Mark::Dot);
    }

    // Loaded a little more in each photograph, until the row's end has gone farther
    // than the dots are apart.
    void a_stretching_row_is_followed_from_photograph_to_photograph()
    {
        MarkScene before;
        before.width = 640;
        for (int i = 0; i < 8; i++) {
            DrawnMark m;
            m.at = {60.0 + 45 * i, 150.0 + (i % 3) * 9};
            before.marks.push_back(m);
        }
        const MarkPhoto reference = photo(before);
        const QVector<Mark> marks = findMarks(reference);
        QVector<MarkFrame> frames;
        for (int f = 1; f <= 5; f++) {
            MarkScene after = before;
            for (DrawnMark &m : after.marks)
                m.moved = {0.05 * f * (m.at.x - 40), 0};
            after.seed = 40u + unsigned(f);
            frames.append(followMarks(reference, marks, photo(after), frames.isEmpty() ? nullptr : &frames.last()));
            const double off = worst(marks, frames.last(), before, after);
            QVERIFY2(off < 0.06, qPrintable(QStringLiteral("frame %1: %2").arg(f).arg(off)));
        }
        const int a = drawnAs(marks, before, 0), b = drawnAs(marks, before, 6);
        const Series strain = markGaugeSeries(marks, {a, b}, frames, ExtensometerQuantity::Strain);
        QCOMPARE(strain.points.size(), qsizetype(5));
        for (int f = 0; f < 5; f++)
            QVERIFY2(std::abs(strain.points[f].value - 0.05 * (f + 1)) < 5e-4, qPrintable(QString::number(strain.points[f].value)));
        // reversed, the length is the same length
        const Series back = markGaugeSeries(marks, {b, a}, frames, ExtensometerQuantity::Elongation);
        QVERIFY(std::abs(back.points[4].value - 0.25 * 270) < 0.1);
    }

    void a_mark_that_was_not_found_breaks_the_curve_and_leaves_its_cells_empty()
    {
        QVector<Mark> marks(2);
        marks[0].name = QStringLiteral("M1");
        marks[1].name = QStringLiteral("M2");
        marks[1].at = {100, 0};
        QVector<MarkFrame> frames(2);
        for (MarkFrame &frame : frames) {
            frame.path = QStringLiteral("/x/a.png");
            frame.readings.resize(2);
            frame.readings[0].found = frame.readings[1].found = true;
            frame.readings[1].moved = {3, 4};
            frame.readings[1].at = {103, 4};
        }
        frames[1].readings[1].found = false;
        const Series s = markGaugeSeries(marks, {0, 1}, frames, ExtensometerQuantity::Elongation);
        QVERIFY(s.points[0].measured && !s.points[1].measured);
        const Series m = markMovementSeries(marks, 1, frames);
        QCOMPARE(m.points[0].value, 5.0);
        QVERIFY(!m.points[1].measured);
        FrameForces forces;
        forces.frames.resize(2);
        forces.frames[1].known = true;
        forces.frames[1].newtons = 12.5;
        const QStringList rows = marksCsv(marks, frames, FrameTimes(), forces).trimmed().split(QLatin1Char('\n'));
        QCOMPARE(rows.size(), qsizetype(3 + 4));
        QCOMPARE(rows[4], QStringLiteral("1,\"a.png\",,,\"M2\",dot,0,100,0,103,4,3,4,0,0"));
        QCOMPARE(rows[6], QStringLiteral("2,\"a.png\",,12.5,\"M2\",dot,0,100,0,,,,,,0"));
        QCOMPARE(rows[6].count(QLatin1Char(',')), rows[2].count(QLatin1Char(',')));
        QVERIFY(marksReport(marks, frames).contains(QStringLiteral("Frame 2: M2 not found")));
    }

    void a_photograph_that_cannot_be_read_reads_no_mark()
    {
        const MarkPhoto reference = photo(dots());
        const QVector<Mark> marks = findMarks(reference);
        const MarkFrame frame = followMarks(reference, marks, MarkPhoto(m_dir.filePath(QStringLiteral("none.png"))));
        QCOMPARE(frame.found(), 0);
        QVERIFY(!frame.problem.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestMarks)
#include "test_marks.moc"
