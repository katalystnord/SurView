// From matched pixels to a surface in millimeters: where, how sure, and along
// which axes.
//
// The pixels come from cv::projectPoints(), so the lens and the cameras of the
// fixture are not our own arithmetic turned round.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: p1 and p2 swapped in
// the lens; the start not settled on the pixels; how sure each match is left
// out; a wrong mismatch; z away from the cameras; axes left-handed; a length
// read into a square; x pointing left; the plane begun from a plain fit, or
// keeping the points far off; a line taken for a plane. Not caught, because the
// answer is the same: the first of two checks for points behind the cameras,
// and movement() not asking whether both places were measured.

#include "core/StereoSurface.h"

#include <opencv2/calib3d.hpp>

#include <QtTest>

#include <cmath>
#include <random>

namespace {

StereoCalibration rig()
{
    StereoCalibration c;
    c.error = 0.01;
    c.left = {2400, 2405, 618.3, 505.1, -0.12, 0.08, 0.0004, -0.0003, 0.02};
    c.right = {2430, 2428, 607.7, 520.4, -0.10, 0.05, -0.0002, 0.0005, 0.0};
    const double turn[3] = {0.004, 0.29, -0.006}, shift[3] = {-118.0, 1.5, 14.0};
    std::copy_n(turn, 3, c.turn);
    std::copy_n(shift, 3, c.shift);
    return c;
}

QPointF seen(const StereoCalibration &c, bool right, const cv::Point3d &at)
{
    const CameraNumbers &n = right ? c.right : c.left;
    const cv::Matx33d k(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1);
    const cv::Vec<double, 5> lens(n.k1, n.k2, n.p1, n.p2, n.k3);
    const cv::Vec3d none(0, 0, 0);
    std::vector<cv::Point2d> out;
    cv::projectPoints(std::vector<cv::Point3d>{at}, right ? cv::Vec3d(c.turn[0], c.turn[1], c.turn[2]) : none,
                      right ? cv::Vec3d(c.shift[0], c.shift[1], c.shift[2]) : none, k, lens, out);
    return {out[0].x, out[0].y};
}

// A flat specimen: `length` along a direction `lean` degrees up from the
// picture's horizontal, tilted about the vertical, 420 mm away.
QVector<SpacePoint> plate(double length, double width, double lean, double tilted = 25)
{
    cv::Matx33d tilt;
    cv::Rodrigues(cv::Vec3d(0, tilted * CV_PI / 180, 0), tilt);
    const double a = lean * CV_PI / 180;
    QVector<SpacePoint> points;
    for (int i = -20; i <= 20; i++)
        for (int j = -20; j <= 20; j++) {
            const double s = length * i / 40, t = width * j / 40;
            const cv::Vec3d p = tilt * cv::Vec3d(s * std::cos(a) + t * std::sin(a), -s * std::sin(a) + t * std::cos(a), 0);
            points.append({p[0] + 10, p[1] - 5, p[2] + 420});
        }
    return points;
}

double dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

} // namespace

class TestStereoSurface : public QObject
{
    Q_OBJECT

private slots:
    void a_point_seen_by_both_cameras_is_found_where_it_is()
    {
        const StereoCalibration c = rig();
        const StereoSurface surface(c);
        for (const cv::Point3d at : {cv::Point3d(0, 0, 420), cv::Point3d(80, -60, 400), cv::Point3d(-70, 65, 450)}) {
            const SpacePoint p = surface.locate(seen(c, false, at), seen(c, true, at));
            QVERIFY(p.isMeasured());
            QVERIFY2(std::hypot(p.x - at.x, p.y - at.y, p.z - at.z) < 1e-6, qPrintable(QString::number(p.z, 'g', 12)));
            QVERIFY(p.mismatch < 1e-6);
        }
    }

    // Where to look for a point in the other picture, given how deep it lies. A
    // lens far worse than a good one, so that every one of its terms counts.
    void a_point_of_known_depth_is_looked_for_where_the_other_camera_sees_it()
    {
        StereoCalibration c = rig();
        c.left.p1 = 0.004;
        c.left.p2 = -0.003;
        const StereoSurface surface(c);
        for (const cv::Point3d at : {cv::Point3d(0, 0, 420), cv::Point3d(80, -60, 400), cv::Point3d(-70, 65, 450)}) {
            const QPointF found = surface.across(seen(c, false, at), 1.0 / at.z), there = seen(c, true, at);
            QVERIFY2(std::hypot(found.x() - there.x(), found.y() - there.y()) < 1e-3,
                     qPrintable(QStringLiteral("%1, %2").arg(found.x() - there.x()).arg(found.y() - there.y())));
        }
        for (const double none : {0.0, -0.002, std::nan("")})
            QVERIFY(std::isnan(surface.across({600, 500}, none).x()));
    }

    // Off the other picture's epipolar line the two sights do not meet, and that
    // is all the pixels can say against a match.
    void a_match_that_is_off_says_so_and_one_slid_along_the_line_cannot()
    {
        const StereoCalibration c = rig();
        const StereoSurface surface(c);
        const cv::Point3d at(10, 20, 420);
        const QPointF l = seen(c, false, at), r = seen(c, true, at);
        const SpacePoint off = surface.locate(l, r + QPointF(0, 1.0));
        QVERIFY2(off.mismatch > 0.3 && off.mismatch < 1.0, qPrintable(QString::number(off.mismatch)));

        const cv::Vec3d sight = cv::Vec3d(at.x, at.y, at.z) * (415.0 / 420.0);
        const SpacePoint slid = surface.locate(l, seen(c, true, {sight[0], sight[1], sight[2]}));
        QVERIFY(slid.mismatch < 1e-6);
        QVERIFY(std::fabs(slid.z - 415.0) < 1e-5);
    }

    void the_stated_uncertainty_is_the_spread_of_repeats()
    {
        const StereoCalibration c = rig();
        const StereoSurface surface(c);
        const cv::Point3d at(40, -30, 430);
        const QPointF l = seen(c, false, at), r = seen(c, true, at);
        std::mt19937 random(3);
        std::normal_distribution<double> left(0, 0.02), right(0, 0.05);
        double sum[3] = {}, squares[3] = {};
        const int n = 4000;
        for (int i = 0; i < n; i++) {
            const SpacePoint p = surface.locate(l + QPointF(left(random), left(random)),
                                                r + QPointF(right(random), right(random)), 0.02, 0.05);
            const double off[3] = {p.x - at.x, p.y - at.y, p.z - at.z};
            for (int k = 0; k < 3; k++) {
                sum[k] += off[k];
                squares[k] += off[k] * off[k];
            }
        }
        const SpacePoint stated = surface.locate(l, r, 0.02, 0.05);
        const double sure[3] = {stated.sigmaX(), stated.sigmaY(), stated.sigmaZ()};
        for (int k = 0; k < 3; k++) {
            const double spread = std::sqrt(squares[k] / n - (sum[k] / n) * (sum[k] / n));
            QVERIFY2(std::fabs(sure[k] / spread - 1) < 0.05,
                     qPrintable(QString("%1: %2 stated, %3 found").arg(k).arg(sure[k]).arg(spread)));
        }
        QVERIFY(stated.sigmaZ() > 2 * stated.sigmaX());     // depth is the weak direction
    }

    void a_point_missing_from_a_picture_is_nowhere_and_not_at_zero()
    {
        const StereoCalibration c = rig();
        const StereoSurface surface(c);
        const QPointF good = seen(c, false, {0, 0, 420});
        QVERIFY(!surface.locate(good, QPointF(qQNaN(), qQNaN())).isMeasured());
        // Sights that part instead of meeting: behind the cameras.
        const SpacePoint behind = surface.locate(good, good + QPointF(900, 0));
        QVERIFY(!behind.isMeasured());
        QVERIFY(std::isnan(behind.x) && std::isnan(behind.z));
    }

    void the_axes_lie_in_the_specimen_with_x_along_its_length()
    {
        for (int i = 0; i < 28; i++) {
            const double lean = -40 + 10 * (i % 14), tilted = i < 14 ? 25 : -35;
            const SpecimenAxes axes = specimenAxes(plate(100, 30, lean, tilted));
            QVERIFY(axes.isValid());
            QVERIFY(axes.lengthDecides);
            const double t = tilted * M_PI / 180, a = lean * M_PI / 180;
            const double along[3] = {std::cos(a) * std::cos(t), -std::sin(a), -std::cos(a) * std::sin(t)};
            QVERIFY2(std::fabs(dot(axes.x, along) - 1) < 1e-9, qPrintable(QString("lean %1").arg(lean)));
            // z toward the cameras, and the three right-handed.
            QVERIFY(axes.z[2] < 0);
            const double cross[3] = {axes.x[1] * axes.y[2] - axes.x[2] * axes.y[1], axes.x[2] * axes.y[0] - axes.x[0] * axes.y[2],
                                     axes.x[0] * axes.y[1] - axes.x[1] * axes.y[0]};
            QVERIFY(std::fabs(dot(cross, axes.z) - 1) < 1e-9);
            QVERIFY2(std::fabs(axes.lean - lean) < 1e-6, qPrintable(QString::number(axes.lean)));
        }
    }

    // It has no length to follow. Whichever way noise leans would be taken.
    void a_specimen_as_long_as_it_is_wide_follows_the_picture()
    {
        const SpecimenAxes axes = specimenAxes(plate(60, 58, 35));
        QVERIFY(axes.isValid());
        QVERIFY(!axes.lengthDecides);
        const double t = 25 * M_PI / 180;
        const double level[3] = {std::cos(t), 0, -std::sin(t)};
        QVERIFY(std::fabs(dot(axes.x, level) - 1) < 1e-9);
    }

    void a_few_points_far_off_do_not_tilt_the_plane()
    {
        QVector<SpacePoint> points = plate(100, 30, 0);
        const SpecimenAxes clean = specimenAxes(points);
        for (int i = 0; i < points.size(); i += 25)
            points[i].z += (i % 2 ? 40 : 90);
        points.append(SpacePoint());
        const SpecimenAxes axes = specimenAxes(points);
        QVERIFY2(dot(axes.z, clean.z) > std::cos(0.02 * M_PI / 180), qPrintable(QString::number(dot(axes.z, clean.z), 'g', 12)));
        QVERIFY(dot(axes.x, clean.x) > std::cos(0.5 * M_PI / 180));
    }

    // A place loses the origin, a movement does not: a specimen that came 1 mm
    // toward the cameras did so wherever the origin is.
    void places_and_movements_are_given_along_the_axes()
    {
        const SpecimenAxes axes = specimenAxes(plate(100, 30, 0));
        const SpacePoint origin{axes.origin[0], axes.origin[1], axes.origin[2]};
        const SpacePoint at = axes.place(origin);
        QVERIFY(std::hypot(at.x, at.y, at.z) < 1e-9);
        SpacePoint later = origin;
        later.x += axes.z[0] + 0.5 * axes.x[0];
        later.y += axes.z[1] + 0.5 * axes.x[1];
        later.z += axes.z[2] + 0.5 * axes.x[2];
        const SpacePoint moved = axes.movement(origin, later);
        QVERIFY(std::fabs(moved.x - 0.5) < 1e-9 && std::fabs(moved.y) < 1e-9 && std::fabs(moved.z - 1.0) < 1e-9);
        QVERIFY(!axes.movement(origin, SpacePoint()).isMeasured());

        // The uncertainty turns with it. Sure in every direction but straight
        // out of the specimen, it is so along the axes too.
        SpacePoint a = origin, b = later;
        int k = 0;
        for (int i = 0; i < 3; i++)
            for (int j = i; j < 3; j++, k++) {
                a.covariance[k] = 9e-6 * axes.z[i] * axes.z[j];
                b.covariance[k] = 16e-6 * axes.z[i] * axes.z[j];
            }
        const SpacePoint sure = axes.movement(a, b);
        QVERIFY(std::fabs(sure.sigmaZ() - 0.005) < 1e-9);
        QVERIFY(sure.sigmaX() < 1e-6 || std::isnan(sure.sigmaX()));    // a square root of rounding
        QVERIFY(std::fabs(axes.place(b).sigmaZ() - 0.004) < 1e-9);
    }

    void too_little_to_fit_a_plane_to_has_no_axes()
    {
        QVERIFY(!specimenAxes({}).isValid());
        QVector<SpacePoint> line;
        for (int i = 0; i < 20; i++)
            line.append({double(i), 2.0 * i, 400});
        QVERIFY(!specimenAxes(line).isValid());
    }
};

QTEST_APPLESS_MAIN(TestStereoSurface)
#include "test_stereo_surface.moc"
