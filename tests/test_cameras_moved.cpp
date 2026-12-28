// Two cameras that were knocked, or set up again, between two visits: put back by ground that
// stood still. A specimen in front of a wall, simulated, so that every movement is known.
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: nothing left out; the fit not begun from
// a few; what one camera left out kept for the other; ground that moved, or lies along a line,
// accepted; cameras not looked for by features first; the stated spread too small, of one camera
// alone, or not in the figures; ground counted among the points or in the axes; its places over
// each other, or on a coarse lattice.
// Not caught: places measured from where features alone put the cameras, which on these photographs
// is nearly as good; and the expected error taken with the cameras where they stood before.

#include "core/CamerasMoved.h"
#include "core/StereoMatch.h"

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <random>

#include <QTemporaryDir>
#include <QtTest>

using namespace stereo_photos;

class TestCamerasMoved : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Rig m_rig;
    cv::Mat m_drawing = pattern(), m_wall = pattern(23);
    int m_seed = 1;

    static constexpr double kHalf = 20.0;       // mm, of the specimen's width
    const Surface kSpecimen{0.0, 0.12, {0, 0, 415}};
    const Surface kWall{0.0, -0.05, {0, 0, 445}};

    struct Pair { QString left, right; };
    struct Scene
    {
        Surface specimen, wall;
        // Below this height, px in the left picture, the wall is this one instead.
        Surface loose;
        int looseFrom = 100000;
    };

    static Rig stand(const Rig &rig, const cv::Vec3d (&turned)[2], const cv::Vec3d (&shifted)[2])
    {
        Rig now = rig;
        for (int k = 0; k < 2; k++) {
            cv::Matx33d by;
            cv::Rodrigues(turned[k], by);
            now.turn[k] = by * rig.turn[k];
            now.shift[k] = by * rig.shift[k] + shifted[k];
        }
        return now;
    }

    // About a degree, and a few millimeters, each its own way.
    Rig knocked() const
    {
        return stand(m_rig, {{0.004, -0.012, 0.008}, {-0.007, 0.006, -0.011}}, {{1.8, -0.9, 2.4}, {-1.1, 1.6, -2.0}});
    }

    Pair take(const QString &name, const Rig &rig, const Scene &scene)
    {
        const Pair pair{m_dir.filePath(name + "_l.png"), m_dir.filePath(name + "_r.png")};
        for (int k = 0; k < 2; k++) {
            const cv::Mat front = rig.photograph(k, scene.specimen, m_drawing, m_seed++);
            cv::Mat picture = rig.photograph(k, scene.wall, m_wall, m_seed++);
            if (scene.looseFrom < kPhoto.height) {
                const cv::Rect below(0, scene.looseFrom, kPhoto.width, kPhoto.height - scene.looseFrom);
                rig.photograph(k, scene.loose, m_wall, m_seed++)(below).copyTo(picture(below));
            }
            for (int y = 0; y < kPhoto.height; y++)
                for (int x = 0; x < kPhoto.width; x++) {
                    cv::Vec3d at;
                    cv::Point2d on;
                    if (rig.follow(k, rig.rays[k].at<cv::Vec2d>(2 * y, 2 * x), scene.specimen, at, on) && std::fabs(on.x) < kHalf)
                        picture.at<uchar>(y, x) = front.at<uchar>(y, x);
                }
            cv::imwrite((k == 0 ? pair.left : pair.right).toStdString(), picture);
        }
        return pair;
    }

    // On the specimen, clear of its edges, as the left reference shows it.
    static QVector<QPoint> places()
    {
        QVector<QPoint> points;
        for (int y = 60; y < kPhoto.height - 60; y += 40)
            for (int x = 325; x <= 490; x += 33)
                points.append({x, y});
        return points;
    }

    // The wall at either side of it.
    static RegionOfInterest wall()
    {
        RegionOfInterest roi;
        for (const QRect &box : {QRect(20, 20, 220, 600), QRect(580, 20, 200, 600)}) {
            RegionShape shape;
            shape.kind = RegionShape::Rectangle;
            shape.role = RegionShape::Ground;
            shape.points = {box.topLeft(), box.bottomRight()};
            roi.shapes.append(shape);
        }
        return roi;
    }

    struct Off { double rms[3] = {0, 0, 0}, mean[3] = {0, 0, 0}, stated[3] = {0, 0, 0}, strain = 0; int n = 0; };

    Off off(const StereoMeasurer &by, const StereoFrame &frame, const Surface &after)
    {
        Off o;
        int strained = 0;
        for (int i = 0; i < frame.points.size(); i++) {
            const StereoMovement &p = frame.points.at(i);
            cv::Vec3d from, to;
            if (!p.isMeasured() || !m_rig.moved(by.reference().points.at(i).left, kSpecimen, after, from, to))
                continue;
            const cv::Vec3d moved = to - from;
            const double *axes[3] = {by.axes().x, by.axes().y, by.axes().z}, is[3] = {p.movement.x, p.movement.y, p.movement.z};
            const double sure[3] = {p.movement.sigmaX(), p.movement.sigmaY(), p.movement.sigmaZ()};
            for (int k = 0; k < 3; k++) {
                const double e = is[k] - moved.dot(cv::Vec3d(axes[k][0], axes[k][1], axes[k][2]));
                o.rms[k] += e * e;
                o.mean[k] += e;
                o.stated[k] += sure[k];
            }
            o.n++;
            if (p.hasStrain()) {
                o.strain += p.exx;       // x runs along its length
                strained++;
            }
        }
        for (int k = 0; k < 3; k++) {
            o.rms[k] = std::sqrt(o.rms[k] / o.n);
            o.mean[k] /= o.n;
            o.stated[k] /= o.n;
        }
        o.strain /= strained;
        qInfo("%d of %d: off %.4f %.4f %.4f mm, together %.4f %.4f %.4f, stated %.4f %.4f %.4f; mismatch %.3f px; strain %.5f",
              o.n, int(frame.points.size()), o.rms[0], o.rms[1], o.rms[2], o.mean[0], o.mean[1], o.mean[2], o.stated[0],
              o.stated[1], o.stated[2], frame.mismatch, o.strain);
        if (frame.cameras.tried > 0)
            qInfo("  ground %d of %d, %.3f px; left by %.3f mm %.3f deg, right by %.3f mm %.3f deg; leaves %.4f %.4f mm",
                  frame.cameras.used, frame.cameras.tried, frame.cameras.off, frame.cameras.leftBy, frame.cameras.leftTurned,
                  frame.cameras.rightBy, frame.cameras.rightTurned, frame.camerasAlong, frame.camerasOut);
        return o;
    }

    static StereoMatchSettings by(const RegionOfInterest &ground)
    {
        StereoMatchSettings settings;
        settings.strainRadius = 90;
        settings.ground = ground;
        return settings;
    }

    Pair m_first;
    Surface m_after = kSpecimen;

private slots:
    void initTestCase()
    {
        m_first = take("first", m_rig, {kSpecimen, kWall, kWall});
        m_after.middle += cv::Vec3d(0.25, -0.15, 0.4);
        m_after.stretchY = 0.002;
    }

    void cameras_that_were_knocked_are_put_back_by_ground_that_stood_still()
    {
        const Rig rig = knocked();
        const Pair later = take("knocked", rig, {m_after, kWall, kWall});
        StereoMeasurer with(m_rig.c, places(), by(wall()));
        QCOMPARE(with.setReference(m_first.left, m_first.right).problem, QString());
        const StereoFrame frame = with.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        const Off o = off(with, frame, m_after);
        QCOMPARE(frame.points.size(), places().size());
        QVERIFY(o.n > places().size() * 9 / 10);
        // ⚑ once the ground's places were fitted with them, past the end of the list
        QCOMPARE(frame.strained, int(std::count_if(frame.points.begin(), frame.points.end(), [](const StereoMovement &p) { return p.hasStrain(); })));
        QVERIFY(o.rms[0] < 0.01 && o.rms[1] < 0.01 && o.rms[2] < 0.03);
        QVERIFY(std::fabs(o.strain - 0.002) < 0.0002);
        QVERIFY(frame.mismatch < 0.03);
        const double leftBy = cv::norm(-(rig.turn[0].t() * rig.shift[0]));
        QVERIFY(std::fabs(frame.cameras.leftBy - leftBy) < 0.3);
        QVERIFY(std::fabs(frame.cameras.leftTurned - cv::norm(cv::Vec3d(0.004, -0.012, 0.008)) * 180 / CV_PI) < 0.05);

        // and without it they are taken to stand where they stood
        StereoMeasurer without(m_rig.c, places(), by({}));
        without.setReference(m_first.left, m_first.right);
        const StereoFrame wrong = without.measure(later.left, later.right);
        QVERIFY(!wrong.problem.isEmpty() || off(without, wrong, m_after).rms[2] > 0.5);
    }

    void cameras_that_did_not_move_measure_as_well_with_the_ground_as_without()
    {
        const Pair later = take("still", m_rig, {m_after, kWall, kWall});
        Off o[2];
        double out = 0;
        for (int k = 0; k < 2; k++) {
            StereoMeasurer measurer(m_rig.c, places(), by(k == 0 ? wall() : RegionOfInterest()));
            measurer.setReference(m_first.left, m_first.right);
            const StereoFrame frame = measurer.measure(later.left, later.right);
            QCOMPARE(frame.problem, QString());
            o[k] = off(measurer, frame, m_after);
            QCOMPARE(frame.cameras.tried > 0, k == 0);
            if (k == 0) {
                out = frame.camerasOut;
                // what it adds is said, and is what it is
                for (int a = 0; a < 3; a++)
                    QVERIFY(std::fabs(o[0].mean[a]) < 3 * std::max(frame.camerasAlong, a == 2 ? frame.camerasOut : 0.0) + 0.001);
            }
        }
        QVERIFY(o[0].rms[2] < 0.03 && o[0].rms[0] < 0.01);
        QVERIFY(o[0].stated[2] > 0.98 * std::hypot(o[1].stated[2], out));
    }

    // However they were knocked, what the measurement says it may be off by is what it is off by.
    void what_the_ground_leaves_uncertain_is_said()
    {
        std::mt19937 any(5);
        std::normal_distribution<double> turn(0, 0.008), shift(0, 2.0);
        double along = 0, out = 0;
        const int times = 6;
        StereoMeasurer measurer(m_rig.c, places(), by(wall()));
        measurer.setReference(m_first.left, m_first.right);
        for (int i = 0; i < times; i++) {
            cv::Vec3d turned[2], shifted[2];
            for (int k = 0; k < 2; k++)
                for (int a = 0; a < 3; a++) {
                    turned[k][a] = turn(any);
                    shifted[k][a] = shift(any);
                }
            const Pair later = take("any", stand(m_rig, turned, shifted), {m_after, kWall, kWall});
            const StereoFrame frame = measurer.measure(later.left, later.right);
            QCOMPARE(frame.problem, QString());
            const Off o = off(measurer, frame, m_after);
            along += (std::pow(o.mean[0] / frame.camerasAlong, 2) + std::pow(o.mean[1] / frame.camerasAlong, 2)) / (2 * times);
            out += std::pow(o.mean[2] / frame.camerasOut, 2) / times;
        }
        qInfo("off by %.2f times what is stated along the specimen, %.2f out of it", std::sqrt(along), std::sqrt(out));
        QVERIFY(std::sqrt(along) < 2 && std::sqrt(out) < 2);
    }

    void a_part_of_the_ground_that_moved_is_left_out()
    {
        Scene scene{m_after, kWall, kWall, 480};
        scene.loose.middle += cv::Vec3d(0.5, 0.2, 0);
        const Pair later = take("loose", knocked(), scene);
        StereoMeasurer measurer(m_rig.c, places(), by(wall()));
        measurer.setReference(m_first.left, m_first.right);
        const StereoFrame frame = measurer.measure(later.left, later.right);
        QCOMPARE(frame.problem, QString());
        const Off o = off(measurer, frame, m_after);
        QVERIFY(frame.cameras.leftOut.size() >= 10);
        QVERIFY(o.rms[0] < 0.01 && o.rms[1] < 0.01 && o.rms[2] < 0.03);
    }

    void ground_that_did_not_stay_still_is_refused_and_nothing_is_measured_by_it()
    {
        Scene scene{m_after, kWall, kWall};
        scene.wall.stretchX = 0.02;
        const Pair later = take("restless", m_rig, scene);
        StereoMeasurer measurer(m_rig.c, places(), by(wall()));
        measurer.setReference(m_first.left, m_first.right);
        const StereoFrame frame = measurer.measure(later.left, later.right);
        QVERIFY2(frame.problem.contains("did not stay still"), qPrintable(frame.problem));
        QCOMPARE(frame.measured, 0);
    }

    // ---- without photographs ----

    static QVector<GroundSight> sights(bool line, double leaning = 0.0)
    {
        const StereoSurface now(cameras());
        QVector<GroundSight> all;
        for (int i = 0; i < 25; i++) {
            GroundSight one;
            one.place = {line ? i * 3.0 - 36 : (i % 5) * 15.0 - 30, line ? 0.0 : (i / 5) * 12.0 - 24, 440.0};
            one.place.z += leaning * one.place.x;
            const cv::Vec3d turn(cameras().turn), shift(cameras().shift);
            const std::vector<cv::Point3d> at{{one.place.x, one.place.y, one.place.z}};
            for (int k = 0; k < 2; k++) {
                const CameraNumbers n = k == 0 ? cameras().left : cameras().right;
                std::vector<cv::Point2d> seen;
                cv::projectPoints(at, k == 0 ? cv::Vec3d() : turn, k == 0 ? cv::Vec3d() : shift,
                                  cv::Matx33d(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1),
                                  cv::Vec<double, 5>(n.k1, n.k2, n.p1, n.p2, n.k3), seen);
                (k == 0 ? one.left : one.right) = QPointF(seen[0].x, seen[0].y);
            }
            all.append(one);
        }
        return all;
    }

    // Drawn many times with the noise of a match, a place is off by what is stated, for both cameras.
    // The wall faces one of them, whose place it then tells the worst.
    void a_place_is_as_uncertain_as_it_is_said_to_be_data()
    {
        QTest::addColumn<double>("leaning");
        QTest::newRow("facing the left camera") << 0.0;
        QTest::newRow("facing the right camera") << -std::tan(0.29);
    }

    void a_place_is_as_uncertain_as_it_is_said_to_be()
    {
        QFETCH(double, leaning);
        const StereoCalibration c = cameras();
        const SpacePoint at{12.0, -9.0, 400.0};
        std::mt19937 any(3);
        std::normal_distribution<double> noise(0, 0.02);
        double is[3] = {0, 0, 0}, said[3] = {0, 0, 0};
        const QVector<GroundSight> exact = sights(false, leaning);
        const CamerasMoved right = findCameras(c, exact);
        // what each camera has the place at, truly
        const auto seenBy = [](const CameraNumbers &n, const CameraPlace &p, const SpacePoint &x) {
            std::vector<cv::Point2d> seen;
            cv::projectPoints(std::vector<cv::Point3d>{{x.x, x.y, x.z}}, cv::Vec3d(p.turn), cv::Vec3d(p.shift),
                              cv::Matx33d(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1),
                              cv::Vec<double, 5>(n.k1, n.k2, n.p1, n.p2, n.k3), seen);
            return QPointF(seen[0].x, seen[0].y);
        };
        const QPointF l = seenBy(c.left, right.left, at), r = seenBy(c.right, right.right, at);
        const int draws = 400;
        for (int i = 0; i < draws; i++) {
            QVector<GroundSight> now = exact;
            for (GroundSight &one : now) {
                one.left += QPointF(noise(any), noise(any));
                one.right += QPointF(noise(any), noise(any));
            }
            const CamerasMoved found = findCameras(c, now);
            const SpacePoint p = StereoSurface(c, found.left, found.right).locate(l, r);
            const auto s = spreadFrom(c, found, at);
            const double off[3] = {p.x - at.x, p.y - at.y, p.z - at.z}, sure[3] = {s[0], s[3], s[5]};
            for (int k = 0; k < 3; k++) {
                is[k] += off[k] * off[k] / draws;
                said[k] += sure[k] / draws;
            }
        }
        qInfo("off %.5f %.5f %.5f, said %.5f %.5f %.5f", std::sqrt(is[0]), std::sqrt(is[1]), std::sqrt(is[2]),
              std::sqrt(said[0]), std::sqrt(said[1]), std::sqrt(said[2]));
        for (int k = 0; k < 3; k++)
            QVERIFY(std::fabs(std::sqrt(is[k] / said[k]) - 1) < 0.15);
    }

    void ground_along_one_line_cannot_tell_how_the_cameras_turned()
    {
        QVERIFY(findCameras(cameras(), sights(false)).isValid());
        QVERIFY(findCameras(cameras(), sights(true)).problem.contains("along one line"));
    }

    void too_few_places_are_not_enough()
    {
        QVector<GroundSight> few = sights(false);
        for (int i = 5; i < few.size(); i++)
            few[i].right.setX(SpacePoint::kNone);
        QVERIFY(findCameras(cameras(), few).problem.contains("Only 5 of the 25"));
    }

    void a_strip_of_ground_hardly_wider_than_a_subset_is_used()
    {
        RegionOfInterest roi;
        RegionShape shape;
        shape.kind = RegionShape::Rectangle;
        shape.role = RegionShape::Ground;
        shape.points = {QPoint(101, 53), QPoint(137, 400)};
        roi.shapes.append(shape);
        const QVector<QPoint> at = groundPlaces(roi, 16, {800, 640});
        QVERIFY(at.size() >= 9);
        for (int i = 0; i < at.size(); i++) {
            QVERIFY(QRect(117, 69, 5, 316).contains(at.at(i)));
            for (int j = 0; j < i; j++)
                QVERIFY(std::max(std::abs(at.at(i).x() - at.at(j).x()), std::abs(at.at(i).y() - at.at(j).y())) >= 33);
        }
    }
};

QTEST_APPLESS_MAIN(TestCamerasMoved)
#include "test_cameras_moved.moc"
