// Two cameras that turned since the reference, with no still ground in the picture: how they point
// at each other told by the speckle on the specimen (findTurned(), core/CamerasMoved.h).
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: wrong matches kept; the fit not begun
// from a few; the direction between the cameras not fitted; what all did as one left in the
// movement; an even stretch taken out with it; any mismatch, or too few points, accepted; the
// cameras not looked for by features first; the stated spread too small, taken as if matches
// erred separately, with the common movement still in it, or not in the figures.
// The length that did not change (2027-01-01): caught with the cameras not moved apart by it or the wrong way, what remains
// uncertain not held to it, its own error forgotten or not told, an end that was lost passed over.
// Not caught: the direction between the cameras left out of the spread; the cases pass either way.
// ⚑ Photographs of two moments are NOT refused: a plate stretched 5 and -4 per cent between them
// measured at 0.007 px. A flat plate that moved looks like cameras that turned.
#include "core/CamerasMoved.h"
#include "core/StereoMatch.h"

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QTemporaryDir>
#include <QtTest>

#include <random>

using namespace stereo_photos;

class TestCamerasTurned : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Rig m_rig;
    cv::Mat m_drawing = pattern();
    int m_seed = 1;
    const Surface kPlate{0.0, 0.12, {0, 0, 415}};
    Surface m_after = kPlate;
    static constexpr double kStretchX = -0.0007, kStretchY = 0.002;

    struct Pair { QString left, right; };
    Pair m_first;

    // Each turned where it stands.
    static Rig turned(const Rig &rig, const cv::Vec3d &left, const cv::Vec3d &right)
    {
        Rig now = rig;
        for (int k = 0; k < 2; k++) {
            cv::Matx33d by;
            cv::Rodrigues(k == 0 ? left : right, by);
            now.turn[k] = by * rig.turn[k];
            now.shift[k] = by * rig.shift[k];
        }
        return now;
    }

    Pair take(const Rig &rig, const Surface &plate)
    {
        const QString name = QStringLiteral("p%1").arg(m_seed);
        const Pair pair{m_dir.filePath(name + "_l.png"), m_dir.filePath(name + "_r.png")};
        cv::imwrite(pair.left.toStdString(), rig.photograph(0, plate, m_drawing, m_seed++));
        cv::imwrite(pair.right.toStdString(), rig.photograph(1, plate, m_drawing, m_seed++));
        return pair;
    }

    static QVector<QPoint> grid()
    {
        QVector<QPoint> points;
        for (int y = 110; y < kPhoto.height - 100; y += 24)
            for (int x = 110; x < kPhoto.width - 100; x += 24)
                points.append({x, y});
        return points;
    }
    static StereoMatchSettings by(bool turned)
    {
        StereoMatchSettings settings;
        settings.strainRadius = 70;
        settings.camerasTurned = turned;
        return settings;
    }

    struct Off { double strainX = 0, strainY = 0, points = 0; int n = 0; };
    // From the plate's own stretch, 1e-6; its picture's axes are the specimen's or a quarter turn from them.
    static Off off(const StereoFrame &frame, const char *what)
    {
        Off o;
        for (const StereoMovement &p : frame.points) {
            if (!p.hasStrain())
                continue;
            o.strainX += p.exx - kStretchX;
            o.strainY += p.eyy - kStretchY;
            o.points += std::pow(p.exx - kStretchX, 2) + std::pow(p.eyy - kStretchY, 2);
            o.n++;
        }
        o.strainX *= 1e6 / o.n;
        o.strainY *= 1e6 / o.n;
        o.points = 1e6 * std::sqrt(o.points / (2 * o.n));
        qInfo("%s: %d strained, average off %.0f %.0f, points %.0f microstrain, stated %.0f; right turned %.3f deg, %.2f mm; mismatch %.3f",
              what, o.n, o.strainX, o.strainY, o.points, 1e6 * frame.stretchUncertain, frame.cameras.rightTurned, frame.cameras.rightBy,
              frame.mismatch);
        return o;
    }

private slots:
    void initTestCase()
    {
        m_after.stretchX = kStretchX;
        m_after.stretchY = kStretchY;
        m_after.middle += cv::Vec3d(0.25, -0.15, 0.4);
        m_after.tilt += 0.01;
        m_first = take(m_rig, kPlate);
    }

    void cameras_that_turned_give_the_strain_they_would_have_given()
    {
        const Pair later = take(turned(m_rig, {0.004, -0.012, 0.008}, {-0.007, 0.006, -0.011}), m_after);
        StereoMeasurer with(m_rig.c, grid(), by(true)), without(m_rig.c, grid(), by(false));
        QCOMPARE(with.setReference(m_first.left, m_first.right).problem, QString());
        without.setReference(m_first.left, m_first.right);
        const StereoFrame frame = with.measure(later.left, later.right), wrong = without.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        const Off o = off(frame, "turned");
        QVERIFY(frame.measured > grid().size() * 95 / 100);
        QVERIFY(std::abs(o.strainX) < 200 && std::abs(o.strainY) < 200);
        QVERIFY(std::abs(frame.cameras.rightTurned - 1.0) < 1.0 && frame.cameras.rightTurned > 0.5);
        QVERIFY(frame.cameras.bySpeckle && frame.mismatch < 0.03);
        if (wrong.problem.isEmpty() && wrong.strained > 0) {
            const Off w = off(wrong, "left as it was");
            QVERIFY(std::abs(w.strainX) + std::abs(w.strainY) > 5000);
        }
        // What the plate did as a whole cannot be told from what the cameras did, and is not given.
        double x = 0, y = 0, z = 0, most = 0;
        for (const StereoMovement &p : frame.points)
            if (p.isMeasured()) {
                x += p.movement.x; y += p.movement.y; z += p.movement.z;
                most = std::max({most, std::abs(p.movement.x), std::abs(p.movement.y), std::abs(p.movement.z)});
            }
        QVERIFY2(std::hypot(x, y, z) / frame.measured < 0.003 && most < 0.15, qPrintable(QString::number(most)));
    }

    void cameras_that_did_not_turn_are_found_where_they_were()
    {
        const Pair later = take(m_rig, m_after);
        StereoMeasurer with(m_rig.c, grid(), by(true));
        with.setReference(m_first.left, m_first.right);
        const StereoFrame frame = with.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        const Off o = off(frame, "still");
        // in every strain's own figure as well; and a movement's is not that of the cameras' unknown common part
        double stated = 0;
        for (const StereoMovement &p : frame.points) {
            QVERIFY(!p.hasStrain() || p.strainError >= float(frame.stretchUncertain));
            if (p.isMeasured())
                stated = std::max(stated, std::sqrt(p.errors[5]));
        }
        QVERIFY2(stated < 0.03 && frame.camerasOut > 0, qPrintable(QStringLiteral("%1 %2").arg(stated).arg(frame.camerasOut)));
        QVERIFY(frame.stretchUncertain > 0 && std::abs(o.strainX) < 4e6 * frame.stretchUncertain && std::abs(o.strainY) < 4e6 * frame.stretchUncertain);
    }

    void what_it_leaves_uncertain_is_said()
    {
        std::mt19937 any(5);
        std::normal_distribution<double> turn(0, 0.008);
        StereoMeasurer with(m_rig.c, grid(), by(true));
        with.setReference(m_first.left, m_first.right);
        double squares = 0;
        const int times = 6;
        for (int i = 0; i < times; i++) {
            const cv::Vec3d a(turn(any), turn(any), turn(any)), b(turn(any), turn(any), turn(any));
            const Pair later = take(turned(m_rig, a, b), m_after);
            const StereoFrame frame = with.measure(later.left, later.right);
            QCOMPARE(frame.problem, QString());
            const Off o = off(frame, "any");
            squares += (o.strainX * o.strainX + o.strainY * o.strainY) / std::pow(1e6 * frame.stretchUncertain, 2) / (2 * times);
        }
        qInfo("off by %.2f times what is stated", std::sqrt(squares));
        QVERIFY(std::sqrt(squares) < 2);
    }

    // ⚑ What no photograph can tell, held here so that the words on the screen stay true.
    void cameras_farther_apart_read_as_an_even_stretch()
    {
        Rig apart = m_rig;
        apart.shift[1] *= 1.01;
        const Pair later = take(apart, m_after);
        StereoMeasurer with(m_rig.c, grid(), by(true));
        with.setReference(m_first.left, m_first.right);
        const StereoFrame frame = with.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        const Off o = off(frame, "1 per cent farther apart");
        QVERIFY(std::abs(std::abs(o.strainX) - 10000) < 1000 && std::abs(std::abs(o.strainY) - 10000) < 1000);
    }

    // Knocked, so that they stand 1.5 per cent farther apart as well: a length beside a band of strain, which did not change.
    void a_length_that_did_not_change_gives_back_how_far_apart_they_stand()
    {
        Rig apart = turned(m_rig, {0.004, -0.012, 0.008}, {-0.007, 0.006, -0.011});
        // the right one 1.8 mm aside, seen from the left one
        const cv::Matx33d between = apart.turn[1] * apart.turn[0].t();
        const cv::Vec3d shift = apart.shift[1] - between * apart.shift[0];
        apart.shift[1] += 0.015 * shift;
        Surface strained = kPlate;
        strained.band = 0.02;
        strained.middle += cv::Vec3d(0.25, -0.15, 0.4);
        const Pair later = take(apart, strained);
        StereoMatchSettings settings = by(true);
        settings.length.marked = true;
        settings.length.a = {150, 520};
        settings.length.b = {650, 515};
        StereoMeasurer with(m_rig.c, grid(), settings), without(m_rig.c, grid(), by(true));
        QCOMPARE(with.setReference(m_first.left, m_first.right).problem, QString());
        without.setReference(m_first.left, m_first.right);
        const StereoFrame frame = with.measure(later.left, later.right), wrong = without.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        QCOMPARE(frame.points.size(), grid().size());
        // strain along the band, where there is none
        const auto along = [&](const StereoFrame &one, const StereoMeasurer &by) {
            double sum = 0;
            int n = 0;
            for (const StereoMovement &p : one.points)
                if (p.hasStrain()) {
                    sum += std::fabs(by.axes().x[1]) > 0.7 ? p.eyy : p.exx;
                    n++;
                }
            return 1e6 * sum / n;
        };
        const double is = along(frame, with), was = along(wrong, without);
        qInfo("along the band %.0f microstrain, %.0f without the length; apart %.5f +- %.5f; stated %.0f, %.0f without", is, was,
              frame.cameras.apart, frame.cameras.lengthSure, 1e6 * frame.stretchUncertain, 1e6 * wrong.stretchUncertain);
        QVERIFY(std::abs(was) > 10000 && std::abs(is) < 300);
        QVERIFY(std::abs(frame.cameras.apart - 1.015) < 0.0005);
        QVERIFY(frame.cameras.lengthSure > 1e-5 && frame.cameras.lengthSure < 3e-4);
        QVERIFY(frame.stretchUncertain >= frame.cameras.lengthSure && std::abs(is) < 4e6 * frame.stretchUncertain);
        QCOMPARE(wrong.cameras.apart, 0.0);

        // An end that was not found ends it, in words, and says which.
        settings.length.a = {3, 520};
        StereoMeasurer lost(m_rig.c, grid(), settings);
        const QString why = lost.setReference(m_first.left, m_first.right).problem;
        QVERIFY2(why.contains("end of the known length at (3, 520) was not found"), qPrintable(why));
    }

    // ---- without photographs ----

    static QVector<GroundSight> sights(const Rig &rig, double depth, double noise, unsigned seed)
    {
        std::mt19937 any(seed);
        std::normal_distribution<double> off(0, noise);
        QVector<GroundSight> all;
        for (int i = 0; i < 400; i++) {
            const cv::Vec3d at((i % 20) * 4.0 - 38, (i / 20) * 3.0 - 28, 415 + depth * ((i * 7) % 11 - 5));
            GroundSight one;
            for (int k = 0; k < 2; k++) {
                const CameraNumbers &n = k == 0 ? rig.c.left : rig.c.right;
                std::vector<cv::Point2d> seen;
                cv::Vec3d turn;
                cv::Rodrigues(rig.turn[k], turn);
                cv::projectPoints(std::vector<cv::Point3d>{{at[0], at[1], at[2]}}, turn, rig.shift[k],
                                  cv::Matx33d(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1), cv::Vec<double, 5>(n.k1, n.k2, n.p1, n.p2, n.k3), seen);
                (k == 0 ? one.left : one.right) = QPointF(seen[0].x + off(any), seen[0].y + off(any));
            }
            all.append(one);
        }
        return all;
    }

    void exact_sights_give_the_turn_exactly_and_wrong_matches_are_left_out()
    {
        const Rig rig = turned(m_rig, {0.004, -0.012, 0.008}, {-0.007, 0.006, -0.011});
        QVector<GroundSight> seen = sights(rig, 1.5, 0.0, 1);
        for (int i = 0; i < seen.size(); i += 5)
            seen[i].right += QPointF(30 + i % 70, 40 + i % 110);      // never along the line only, where nothing shows it
        const CamerasMoved found = findTurned(m_rig.c, seen);
        QCOMPARE(found.problem, QString());
        QCOMPARE(found.tried, 400);
        QCOMPARE(found.used, 320);
        const cv::Matx33d between = rig.turn[1] * rig.turn[0].t();
        const cv::Vec3d shift = rig.shift[1] - between * rig.shift[0];
        cv::Matx33d is;
        cv::Rodrigues(cv::Vec3d(found.right.turn), is);
        QVERIFY2(cv::norm(is - between) < 1e-5, qPrintable(QString::number(cv::norm(is - between))));
        QVERIFY(cv::norm(cv::Vec3d(found.right.shift) - shift) < 1e-2);
    }

    // By ground (findCameras()): each camera's own turn and way, which are told apart only where they differ.
    void exact_ground_gives_each_camera_its_own_turn_and_way()
    {
        Rig rig = turned(m_rig, {0.0, 0.004, 0.0}, {0.0, 0.0, 0.02});
        rig.shift[0] += cv::Vec3d(0, 1, 0);
        QVector<GroundSight> seen = sights(rig, 1.5, 0.0, 1);
        for (int i = 0; i < seen.size(); i++)
            seen[i].place = {(i % 20) * 4.0 - 38, (i / 20) * 3.0 - 28, 415 + 1.5 * ((i * 7) % 11 - 5)};
        const CamerasMoved found = findCameras(m_rig.c, seen);
        QCOMPARE(found.problem, QString());
        QCOMPARE(found.used, 400);
        QVERIFY2(std::abs(found.leftTurned - 0.004 * 180 / M_PI) < 1e-3 && std::abs(found.rightTurned - 0.02 * 180 / M_PI) < 1e-3,
                 qPrintable(QStringLiteral("%1 %2").arg(found.leftTurned).arg(found.rightTurned)));
        QVERIFY2(std::abs(found.leftBy - 1) < 0.01 && found.rightBy < 0.01, qPrintable(QStringLiteral("%1 %2").arg(found.leftBy).arg(found.rightBy)));
    }

    // Drawn many times with the noise of a match, an even stretch is off by what is stated.
    void an_even_stretch_is_as_uncertain_as_it_is_said_to_be()
    {
        double squares = 0, stated = 0;
        const int draws = 200;
        const auto length = [&](const CamerasMoved &by, const QVector<GroundSight> &exact, int a, int b) {
            const StereoSurface surface(m_rig.c, by.left, by.right);
            const SpacePoint p = surface.locate(exact.at(a).left, exact.at(a).right), q = surface.locate(exact.at(b).left, exact.at(b).right);
            return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
        };
        const QVector<GroundSight> exact = sights(m_rig, 1.5, 0.0, 1);
        const CamerasMoved right = findTurned(m_rig.c, exact);
        for (int i = 0; i < draws; i++) {
            const QVector<GroundSight> seen = sights(m_rig, 1.5, 0.02, unsigned(100 + i));
            const CamerasMoved found = findTurned(m_rig.c, seen);
            QCOMPARE(found.problem, QString());
            // from side to side, half way up: the longer direction
            squares += std::pow(length(found, exact, 200, 219) / length(right, exact, 200, 219) - 1, 2) / draws;
            stated += turnUncertain(m_rig.c, found, seen).stretch / draws;
        }
        qInfo("stretch off by %.0f microstrain, stated %.0f", 1e6 * std::sqrt(squares), 1e6 * stated);
        QVERIFY(std::sqrt(squares) < 1.2 * stated && std::sqrt(squares) > 0.85 * stated);
    }

    // Held to a length, drawn many times: what remains uncertain is its own ends and the rest of the turn.
    void held_to_a_length_the_stretch_is_as_uncertain_as_it_is_said_to_be()
    {
        constexpr double kOff = 0.02;
        const QVector<GroundSight> exact = sights(m_rig, 1.5, 0.0, 1);
        const int a = 0, b = 19;        // an edge of the plate; what is looked at is the other side and upward
        const StereoSurface true_(m_rig.c);
        const auto place = [&](const StereoSurface &by, int i) { return by.locate(exact.at(i).left, exact.at(i).right); };
        const auto length = [](const SpacePoint &p, const SpacePoint &q) { return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z); };
        const double edge = length(place(true_, a), place(true_, b));
        double squares = 0, stated = 0, ends = 0;
        const int draws = 200;
        std::vector<std::array<double, 2>> found_;
        for (int i = 0; i < draws; i++) {
            const QVector<GroundSight> seen = sights(m_rig, 1.5, kOff, unsigned(400 + i));
            CamerasMoved found = findTurned(m_rig.c, seen);
            const QVector<GroundSight> its = {seen.at(a), seen.at(b)};
            {
                // what those two ends alone make of it, which the matching knows and this test works out
                const double is = length(true_.locate(its[0].left, its[0].right), true_.locate(its[1].left, its[1].right));
                ends += std::pow(is / edge - 1, 2) / draws;
            }
            heldToLength(m_rig.c, found, {place(true_, a), place(true_, b)}, {its[0], its[1]});
            QCOMPARE(found.problem, QString());
            const StereoSurface now(m_rig.c, found.left, found.right);
            found_.push_back({length(place(now, 200), place(now, 219)) / length(place(true_, 200), place(true_, 219)) - 1,
                              length(place(now, 10), place(now, 390)) / length(place(true_, 10), place(true_, 390)) - 1});
        }
        for (int i = 0; i < draws; i++) {
            const QVector<GroundSight> seen = sights(m_rig, 1.5, kOff, unsigned(400 + i));
            CamerasMoved found = findTurned(m_rig.c, seen);
            const QVector<GroundSight> its = {seen.at(a), seen.at(b)};
            heldToLength(m_rig.c, found, {place(true_, a), place(true_, b)}, {its[0], its[1]});
            found.lengthSure = std::sqrt(ends);
            stated += turnUncertain(m_rig.c, found, seen, its).stretch / draws;
        }
        double other[2] = {};
        for (const auto &one : found_)
            for (int k = 0; k < 2; k++)
                other[k] += one[size_t(k)] * one[size_t(k)] / draws;
        squares = std::max(other[0], other[1]);
        qInfo("stretch off by %.0f and %.0f microstrain, stated %.0f; the ends alone %.0f", 1e6 * std::sqrt(other[0]), 1e6 * std::sqrt(other[1]),
              1e6 * stated, 1e6 * std::sqrt(ends));
        QVERIFY(std::sqrt(squares) < 1.25 * stated && std::sqrt(squares) > 0.8 * stated);
    }

    // The same sights counted twice tell nothing more.
    void sights_that_err_together_do_not_make_it_surer()
    {
        const QVector<GroundSight> once = sights(m_rig, 1.5, 0.02, 7), twice = once + once;
        const SharedPattern same(2, 1);
        const double is = turnUncertain(m_rig.c, findTurned(m_rig.c, once, false, &same), once).stretch;
        const double now = turnUncertain(m_rig.c, findTurned(m_rig.c, twice, false, &same), twice).stretch;
        const double fooled = turnUncertain(m_rig.c, findTurned(m_rig.c, twice), twice).stretch;
        QVERIFY2(std::abs(now / is - 1) < 0.03 && fooled < 0.75 * is, qPrintable(QStringLiteral("%1 %2 %3").arg(is).arg(now).arg(fooled)));
    }

    void sights_that_never_meet_and_too_few_are_refused()
    {
        QVector<GroundSight> seen = sights(m_rig, 1.5, 0.0, 1);
        QVERIFY(findTurned(m_rig.c, seen.mid(0, 12)).problem.contains("Only 12"));
        std::mt19937 any(2);
        std::normal_distribution<double> off(0, 3);
        for (GroundSight &one : seen)
            one.right += QPointF(off(any), off(any));
        QVERIFY(findTurned(m_rig.c, seen).problem.contains("do not meet"));
        QVERIFY(!findTurned(m_rig.c, seen).isValid());
    }
};

QTEST_GUILESS_MAIN(TestCamerasTurned)
#include "test_cameras_turned.moc"
