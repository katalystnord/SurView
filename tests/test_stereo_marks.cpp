// Following separate marks with two cameras, on simulated photographs whose marks are
// at known places in millimeters.
//
// NEGATIVE CHECKS (2026-12-26), each red: two ways of pairing the dots taken for one; code
// markers not asked how far away it is; the depth held level from dot to dot; any dot near
// enough; the cameras' movement left in, or taken out by three marks in a line; its own
// uncertainty left out; a plane laid through a row; the right camera's last frame forgotten;
// a mark one camera has lost measured; cameras that moved apart not said; a patch between
// pixels read at a whole one; lengths taken in the picture.
// Not caught: the turn's slope with its signs changed (the start is nearly the answer already);
// marks of the bench used for the axes, which the fit to a plane leaves out by itself here.

#include "core/StereoMarks.h"

#include "stereo_mark_photos.h"

#include <QTemporaryDir>
#include <QTest>

using Drawn = StereoMarkScene::Drawn;

namespace {

double far(const SpacePoint &p, const cv::Vec3d &q) { return std::hypot(p.x - q[0], p.y - q[1], p.z - q[2]); }

} // namespace

class TestStereoMarks : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<stereo_photos::Rig> m_rig;

    struct Pair
    {
        MarkPhoto left, right;
    };
    Pair photographs(const StereoMarkScene &scene, const char *name)
    {
        const QString stem = m_dir.filePath(QString::fromLatin1(name));
        scene.photograph(*m_rig, stem);
        return {MarkPhoto(stem + "_l.png"), MarkPhoto(stem + "_r.png")};
    }
    // The pixel of the left photograph a place is seen at.
    QPointF seen(const cv::Vec3d &at) const
    {
        const CameraNumbers &n = m_rig->c.left;
        std::vector<cv::Point2d> px;
        cv::projectPoints(std::vector<cv::Point3d>{{at[0], at[1], at[2]}}, cv::Vec3d(), cv::Vec3d(),
                          cv::Matx33d(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1), cv::Vec<double, 5>(n.k1, n.k2, n.p1, n.p2, n.k3), px);
        return {px[0].x, px[0].y};
    }
    // The marks of a scene as a user would choose them, in the order drawn.
    QVector<Mark> chosen(const StereoMarkScene &scene, const MarkPhoto &left)
    {
        QVector<Mark> marks;
        for (int bench = 0; bench < 2; bench++) {
            for (const Drawn &d : bench ? scene.onBench : scene.onSpecimen) {
                const cv::Vec3d at = (bench ? scene.bench : scene.specimen).where(d.on);
                QString why;
                Mark m = markAt(left, seen(at), 28, &why);
                if (m.name.isEmpty())
                    qWarning() << d.on.x << d.on.y << why;
                m.name = nextMarkName(marks);
                m.still = bench;
                marks.append(m);
            }
        }
        return marks;
    }
    static cv::Vec3d truth(const StereoMarkScene &scene, int i)
    {
        const int n = int(scene.onSpecimen.size());
        const Drawn &d = i < n ? scene.onSpecimen[size_t(i)] : scene.onBench[size_t(i - n)];
        return (i < n ? scene.specimen : scene.bench).where(d.on + d.moved);
    }

    static std::vector<Drawn> grid(int across, int down, double step)
    {
        std::vector<Drawn> dots;
        for (int j = 0; j < down; j++)
            for (int i = 0; i < across; i++)
                dots.push_back({Drawn::Dot, {(i - (across - 1) / 2.0) * step, (j - (down - 1) / 2.0) * step}});
        return dots;
    }

private slots:
    void initTestCase() { m_rig = std::make_unique<stereo_photos::Rig>(); }

    void marks_of_every_kind_are_placed_and_followed_in_millimeters()
    {
        StereoMarkScene scene;
        scene.onSpecimen = grid(3, 4, 13);
        scene.onSpecimen.push_back({Drawn::Island, {-6.5, 30}, 5, 3});
        scene.onSpecimen.push_back({Drawn::Island, {8, 31}, 5, 4});
        scene.onSpecimen.push_back({Drawn::Code, {0, -32}, 5, 17});
        const Pair before = photographs(scene, "a0");
        const QVector<Mark> marks = chosen(scene, before.left);
        QCOMPARE(marks.last().kind, Mark::Code);
        QCOMPARE(marks.at(12).kind, Mark::Patch);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QVERIFY2(pairs.problem.isEmpty(), qPrintable(pairs.problem));
        for (int i = 0; i < marks.size(); i++) {
            QVERIFY2(pairs.why.at(i).isEmpty(), qPrintable(QStringLiteral("%1: %2").arg(i).arg(pairs.why.at(i))));
            // of a code marker, it is known only to 0.02 mm where it was drawn
            QVERIFY2(far(pairs.place.at(i), truth(scene, i)) < 0.1, qPrintable(QStringLiteral("%1: %2").arg(i).arg(far(pairs.place.at(i), truth(scene, i)))));
        }

        // it is pulled, comes 0.8 mm nearer and turns, and an island slides on its own
        StereoMarkScene now = scene;
        now.specimen.stretchY = 0.01;
        now.specimen.middle += cv::Vec3d(0.3, -0.2, -0.8);
        now.specimen.tilt += 0.02;
        now.onSpecimen[12].moved = {-0.5, 0.4};
        now.seed = 6;
        const Pair after = photographs(now, "a1");
        const MarkFrame frame = followMarks(before.left, before.right, marks, pairs, m_rig->c, after.left, after.right);
        QCOMPARE(frame.found(), int(marks.size()));
        const auto along = [&](const double (&axis)[3], const cv::Vec3d &v) { return axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2]; };
        for (int i = 0; i < marks.size(); i++) {
            const cv::Vec3d by = truth(now, i) - truth(scene, i);
            const SpacePoint &m = frame.readings.at(i).movement;
            const double off[3] = {m.x - along(pairs.axes.x, by), m.y - along(pairs.axes.y, by), m.z - along(pairs.axes.z, by)};
            QVERIFY2(std::abs(off[0]) < 0.01 && std::abs(off[1]) < 0.01 && std::abs(off[2]) < 0.03,
                     qPrintable(QStringLiteral("%1: %2 %3 %4, stated %5 %6 %7").arg(i).arg(off[0]).arg(off[1]).arg(off[2])
                                    .arg(m.sigmaX()).arg(m.sigmaY()).arg(m.sigmaZ())));
            QVERIFY(m.z > 0.4);     // nearer is more
        }

        // a length between the two ends of a column, in mm and in space
        const QVector<MarkFrame> frames{frame};
        const Series length = markGaugeSeries(marks, {0, 9}, frames, ExtensometerQuantity::Length);
        QCOMPARE(length.unit, QStringLiteral("mm"));
        QVERIFY2(std::abs(length.points.first().value - 39 * 1.01) < 0.02, qPrintable(QString::number(length.points.first().value)));
        QVERIFY(std::abs(markGaugeSeries(marks, {0, 9}, frames, ExtensometerQuantity::Strain).points.first().value - 0.01) < 4e-4);
        QVERIFY(std::abs(markMovementSeries(marks, 4, frames).points.first().value - cv::norm(truth(now, 4) - truth(scene, 4))) < 0.03);
        QCOMPARE(markApproachSeries(marks, 4, frames).points.first().value, frame.readings.at(4).movement.z);
        const QString said = stereoMarksReport(marks, pairs, frames);
        QVERIFY2(said.contains("15 marks followed") && said.contains("mm from the left camera"), qPrintable(said));
        qInfo().noquote() << said;
    }

    void two_cameras_that_moved_together_are_taken_out_by_what_stands_still()
    {
        StereoMarkScene scene;
        scene.half = {20, 60};
        scene.onSpecimen = grid(2, 4, 14);
        scene.onBench = {{Drawn::Dot, {-52, -40}}, {Drawn::Dot, {-48, 5}}, {Drawn::Dot, {-53, 38}}, {Drawn::Dot, {40, -36}}, {Drawn::Dot, {45, 30}}};
        const Pair before = photographs(scene, "b0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 13);
        StereoMarkScene now = scene;
        now.specimen.stretchY = 0.004;
        const StereoMarkScene unmoved = now;
        now.moveCameras(0.01, {-1.5, 0.7, 0.4});
        const Pair after = photographs(now, "b1");
        const MarkFrame frame = followMarks(before.left, before.right, marks, pairs, m_rig->c, after.left, after.right);
        QCOMPARE(frame.found(), 13);
        QVERIFY(frame.cameraOut);
        QCOMPARE(frame.stillUsed, 5);
        QVERIFY2(frame.cameraShift > 2 && frame.cameraRms < 0.03, qPrintable(QStringLiteral("%1 %2").arg(frame.cameraShift).arg(frame.cameraRms)));
        double squares = 0;
        for (int i = 0; i < marks.size(); i++) {
            const SpacePoint &r = frame.readings.at(i).place, &was = pairs.place.at(i);
            const cv::Vec3d by = truth(unmoved, i) - truth(scene, i), off = cv::Vec3d(r.x - was.x, r.y - was.y, r.z - was.z) - by;
            QVERIFY2(cv::norm(off) < 0.05, qPrintable(QStringLiteral("%1: %2 %3 %4").arg(i).arg(off[0]).arg(off[1]).arg(off[2])));
            const cv::Vec3d z(pairs.axes.z[0], pairs.axes.z[1], pairs.axes.z[2]);
            squares += std::pow(off.dot(z) / frame.readings.at(i).movement.sigmaZ(), 2);
        }
        // and what is stated is about the size of the error
        QVERIFY2(squares / marks.size() > 0.1 && squares / marks.size() < 6, qPrintable(QString::number(squares / marks.size())));

        // the axes are the specimen's, not the bench's
        const cv::Vec3d out(-std::sin(scene.specimen.tilt), 0, -std::cos(scene.specimen.tilt));
        QVERIFY(out.dot(cv::Vec3d(pairs.axes.z[0], pairs.axes.z[1], pairs.axes.z[2])) > 0.9999);

        // two that stand still are not enough, nor three in a line
        QVector<Mark> two = marks;
        two[8].still = two[9].still = two[10].still = false;
        const MarkFrame less = followMarks(before.left, before.right, two, pairMarks(before.left, before.right, two, m_rig->c), m_rig->c, after.left, after.right);
        QVERIFY(!less.cameraOut);
        QCOMPARE(less.stillUsed, 2);
        QVERIFY(!less.cameraMissed);     // never could be taken out, and the report says so
        // Enough on the reference, too few in this photograph: a movement of the cameras would
        // look like one of the specimen. A length has none of it in it.
        StereoMarkScene fewer = now;
        fewer.onBench.resize(2);
        const Pair later = photographs(fewer, "b2");
        const QVector<MarkFrame> lost{followMarks(before.left, before.right, marks, pairs, m_rig->c, later.left, later.right)};
        QVERIFY(lost[0].cameraMissed && lost[0].readings.at(0).found);
        QVERIFY(!markMovementSeries(marks, 0, lost).points[0].measured && !markApproachSeries(marks, 0, lost).points[0].measured);
        QVERIFY(markGaugeSeries(marks, {0, 6}, lost, ExtensometerQuantity::Strain).points[0].measured);
        QVERIFY(stereoMarksReport(marks, pairs, lost).contains(QStringLiteral("Frame 1: too few of the marks that stand still")));
        // what stands still is not perfectly placed either, and that is stated
        QVERIFY(frame.readings.at(0).movement.sigmaZ() > 1.1 * less.readings.at(0).movement.sigmaZ());
        QVector<Mark> line = marks;
        for (int i = 8; i < 13; i++)
            line[i].still = false;
        line[0].still = line[2].still = line[6].still = true;
        QVERIFY(!followMarks(before.left, before.right, line, pairMarks(before.left, before.right, line, m_rig->c), m_rig->c, after.left, after.right).cameraOut);
    }

    void a_row_of_dots_alone_is_matched_and_measured_along_itself()
    {
        // the row lies along the line between the cameras, where every neighbor fits too
        StereoMarkScene scene;
        scene.half = {48, 20};
        scene.onSpecimen = grid(5, 1, 12);
        const Pair before = photographs(scene, "c0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 5);
        for (int i = 0; i < 5; i++)
            QVERIFY(far(pairs.place.at(i), truth(scene, i)) < 0.1);
        const cv::Vec3d row = cv::normalize(truth(scene, 4) - truth(scene, 0));
        QVERIFY(row.dot(cv::Vec3d(pairs.axes.x[0], pairs.axes.x[1], pairs.axes.x[2])) > 0.9999);
        QVERIFY(pairs.axes.z[2] < -0.9);
        QVERIFY(pairs.axesNote.contains("along the line"));
        StereoMarkScene now = scene;
        now.specimen.stretchX = 0.02;
        const Pair after = photographs(now, "c1");
        const MarkFrame frame = followMarks(before.left, before.right, marks, pairs, m_rig->c, after.left, after.right);
        QVERIFY(std::abs(frame.readings.at(4).movement.x - 24 * 0.02) < 0.01);
    }

    void a_row_whose_ends_the_cameras_do_not_both_see_is_not_guessed_at()
    {
        // each camera has four of the five, and shifted by one they fit as well
        StereoMarkScene scene;
        scene.half = {48, 20};
        scene.onSpecimen = grid(5, 1, 12);
        scene.onSpecimen[0].goneRight = true;
        const Pair before = photographs(scene, "d0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 0);
        QVERIFY2(pairs.problem.contains("more than one way") && pairs.problem.contains("code marker"), qPrintable(pairs.problem));

        // a code marker beside it settles it, though it is not followed
        scene.onSpecimen.push_back({Drawn::Code, {0, 12}, 4, 9});
        const Pair marked = photographs(scene, "d1");
        const MarkPairs sure = pairMarks(marked.left, marked.right, marks, m_rig->c);
        QCOMPARE(sure.found(), 4);
        QVERIFY(!sure.why.at(0).isEmpty());
        for (int i = 1; i < 5; i++)
            QVERIFY(far(sure.place.at(i), truth(scene, i)) < 0.1);
    }

    void dots_on_a_round_specimen_are_matched()
    {
        StereoMarkScene scene;
        scene.half = {34, 40};
        scene.specimen.radius = 40;
        scene.onSpecimen = grid(6, 5, 11);
        const Pair before = photographs(scene, "e0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QVERIFY2(pairs.found() >= 28, qPrintable(QStringLiteral("%1 %2").arg(pairs.found()).arg(pairs.problem)));
        for (int i = 0; i < marks.size(); i++)
            if (pairs.why.at(i).isEmpty())
                QVERIFY2(far(pairs.place.at(i), truth(scene, i)) < 0.15, qPrintable(QString::number(far(pairs.place.at(i), truth(scene, i)))));
    }

    void dots_seen_from_well_to_the_side_are_matched()
    {
        StereoMarkScene scene;
        scene.half = {44, 40};
        scene.specimen.tilt = -0.85;
        scene.onSpecimen = grid(6, 3, 13);
        const Pair before = photographs(scene, "s0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 18);
        for (int i = 0; i < marks.size(); i++)
            QVERIFY(far(pairs.place.at(i), truth(scene, i)) < 0.2);
    }

    void two_dots_are_followed_step_by_step_past_their_own_spacing()
    {
        StereoMarkScene scene;
        scene.half = {60, 14};
        scene.specimen.middle[0] = -16;
        scene.onSpecimen = grid(2, 1, 8);
        scene.onSpecimen.push_back({Drawn::Code, {-30, 0}, 4, 9});
        const Pair before = photographs(scene, "h0");
        QVector<Mark> marks = chosen(scene, before.left).mid(0, 2);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 2);
        scene.onSpecimen.pop_back();
        MarkFrame last;
        for (int f = 1; f <= 6; f++) {
            scene.specimen.middle[0] += 2;
            const Pair now = photographs(scene, "h1");
            last = followMarks(before.left, before.right, marks, pairs, m_rig->c, now.left, now.right, f > 1 ? &last : nullptr);
            QVERIFY2(last.found() == 2, qPrintable(QStringLiteral("%1: %2").arg(f).arg(last.readings.at(0).why)));
        }
        QVERIFY(std::abs(std::hypot(last.readings.at(0).movement.x, last.readings.at(0).movement.z) - 12) < 0.05);
    }

    void a_mark_one_camera_lost_is_not_measured_and_is_found_again()
    {
        StereoMarkScene scene;
        scene.onSpecimen = grid(3, 3, 14);
        const Pair before = photographs(scene, "f0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        QCOMPARE(pairs.found(), 9);
        StereoMarkScene now = scene;
        now.onSpecimen[4].goneRight = true;
        const Pair hidden = photographs(now, "f1");
        const MarkFrame one = followMarks(before.left, before.right, marks, pairs, m_rig->c, hidden.left, hidden.right);
        QCOMPARE(one.found(), 8);
        QVERIFY(one.readings.at(4).inLeft && !one.readings.at(4).inRight);
        QVERIFY2(one.readings.at(4).why.contains("right camera"), qPrintable(one.readings.at(4).why));
        const MarkFrame two = followMarks(before.left, before.right, marks, pairs, m_rig->c, before.left, before.right, &one);
        QCOMPARE(two.found(), 9);
        QVERIFY(std::abs(two.readings.at(4).movement.z) < 1e-3);

        const QVector<MarkFrame> frames{one, two};
        const QString table = stereoMarksCsv(marks, pairs, frames, {}, {});
        const QStringList rows = table.trimmed().split('\n');
        QCOMPARE(rows.size(), 3 + 18);
        const QStringList head = rows.at(2).split(','), lost = rows.at(3 + 4).split(','), kept = rows.at(3 + 9 + 4).split(',');
        QCOMPARE(lost.size(), head.size());
        QCOMPARE(kept.size(), head.size());
        QVERIFY(lost.at(head.indexOf("dz_mm")).isEmpty() && lost.at(head.indexOf("x_right")).isEmpty() && !lost.at(head.indexOf("x_left")).isEmpty());
        QVERIFY(!kept.at(head.indexOf("dz_mm")).isEmpty() && kept.at(head.indexOf("sigma_dz_mm")).toDouble() > 0);
        QVERIFY(!markGaugeSeries(marks, {4, 5}, frames, ExtensometerQuantity::Length).points.first().measured);
        QVERIFY(stereoMarksReport(marks, pairs, frames).contains("Frame 1: M5 not found"));
    }

    void a_camera_that_moved_against_the_other_is_said_to_have()
    {
        StereoMarkScene scene;
        scene.onSpecimen = grid(3, 3, 14);
        const Pair before = photographs(scene, "g0");
        const QVector<Mark> marks = chosen(scene, before.left);
        const MarkPairs pairs = pairMarks(before.left, before.right, marks, m_rig->c);
        StereoMarkScene now = scene;    // the right camera nodded: its picture is 3 px higher
        now.specimen.middle[1] -= 0.52;
        const Pair nodded = photographs(now, "g1");
        const MarkFrame frame = followMarks(before.left, before.right, marks, pairs, m_rig->c, before.left, nodded.right);
        QVERIFY2(frame.mismatch > 1, qPrintable(QString::number(frame.mismatch)));
        const QString said = stereoMarksReport(marks, pairs, {frame});
        QVERIFY2(said.contains("calibrating again"), qPrintable(said));
        // photographs of another size are refused
        StereoCalibration other = m_rig->c;
        other.rightSize = {1000, 800};
        QVERIFY(pairMarks(before.left, before.right, marks, other).problem.contains("size"));
    }
};

QTEST_GUILESS_MAIN(TestStereoMarks)
#include "test_stereo_marks.moc"
