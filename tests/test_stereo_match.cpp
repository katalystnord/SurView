// The same place found in both cameras' photographs, against surfaces whose
// every depth is known.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: no slope of the
// surface in the first guess; no later rounds; a low correlation kept; a match
// off the line kept, or judged without regard to the others; the size of the
// photographs not asked; a place left on a refused point; the noise floor lost.
// Not caught, because each covers for the other: features not held to the
// cameras, and wrong depths believed around a point.

#include "core/StereoMatch.h"

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QTemporaryDir>
#include <QtTest>

using namespace stereo_photos;

class TestStereoMatch : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Rig m_rig;
    cv::Mat m_drawing = pattern();

    struct Pair { QString left, right; Surface surface; };

    Pair take(const QString &name, const Surface &surface)
    {
        const Pair pair{m_dir.filePath(name + "_l.png"), m_dir.filePath(name + "_r.png"), surface};
        if (!QFile::exists(pair.left)) {
            cv::imwrite(pair.left.toStdString(), m_rig.photograph(0, surface, m_drawing, 1));
            cv::imwrite(pair.right.toStdString(), m_rig.photograph(1, surface, m_drawing, 2));
        }
        return pair;
    }
    Pair flat() { return take("flat", {0.0, 0.35, {0, 0, 420}}); }
    Pair round() { return take("round", {45.0, 0.1, {-6, 0, 412}}); }

    static QVector<QPoint> grid(int margin, int step)
    {
        QVector<QPoint> points;
        for (int y = margin; y < kPhoto.height - margin; y += step)
            for (int x = margin; x < kPhoto.width - margin; x += step)
                points.append({x, y});
        return points;
    }

    struct Off { double bias, rms, worst, sigma; int n; };

    Off depthError(const StereoMatching &found, const Surface &surface)
    {
        Off off{0, 0, 0, 0, 0};
        for (const StereoMatch &point : found.points) {
            cv::Vec3d at;
            if (!point.isMatched() || !m_rig.truth(point.left, surface, at))
                continue;
            const double e = point.place.z - at[2];
            off.bias += e;
            off.rms += e * e;
            off.sigma += point.place.sigmaZ;
            off.worst = std::max(off.worst, std::fabs(e));
            off.n++;
        }
        off.bias /= off.n;
        off.sigma /= off.n;
        off.rms = std::sqrt(off.rms / off.n);
        qInfo("%d of %d, features %d, second pass %d: depth bias %.4f rms %.4f worst %.4f mm, stated %.4f; mismatch %.4f px",
              off.n, int(found.points.size()), found.features, found.secondPass, off.bias, off.rms, off.worst, off.sigma,
              found.mismatch);
        return off;
    }

private slots:
    void a_tilted_plate_is_found_at_its_true_depth()
    {
        const Pair pair = flat();
        const StereoMatching found = matchStereo(pair.left, pair.right, m_rig.c, grid(40, 12));
        QVERIFY2(found.problem.isEmpty(), qPrintable(found.problem));
        const Off off = depthError(found, pair.surface);
        QVERIFY(off.n > 0.97 * found.points.size());
        QVERIFY(std::fabs(off.bias) < 0.01);
        QVERIFY(off.rms < 0.03);
        QVERIFY(off.worst < 0.15);
        QVERIFY(found.mismatch < 0.02);
        // The noise floor: what the pattern and the noise allow at best.
        QVERIFY(off.rms > off.sigma && off.rms < 2.5 * off.sigma);
    }

    // Everywhere both cameras look at it from less than 60 degrees off, with
    // room for the patch; and nowhere beside it, where there is only background.
    void a_cylinder_is_found_round_as_far_as_both_cameras_see_it()
    {
        const Pair pair = round();
        const StereoMatching found = matchStereo(pair.left, pair.right, m_rig.c, grid(40, 12));
        QVERIFY2(found.problem.isEmpty(), qPrintable(found.problem));
        const Off off = depthError(found, pair.surface);
        QVERIFY(std::fabs(off.bias) < 0.005);
        QVERIFY(off.rms < 0.03);
        QVERIFY(found.secondPass > 0);

        const cv::Vec3d axis = pair.surface.middle
                               + pair.surface.radius * cv::Vec3d(std::sin(pair.surface.tilt), 0, std::cos(pair.surface.tilt));
        const cv::Vec3d second = -(m_rig.turn[1].t() * m_rig.shift[1]);
        int seen = 0, matched = 0;
        for (const StereoMatch &point : found.points) {
            cv::Vec3d at;
            if (!m_rig.truth(point.left, pair.surface, at)) {
                bool near = false;      // its patch may still hold the edge
                for (int x = -16; x <= 16 && !near; x++)
                    near = m_rig.truth(point.left + QPoint(x, 0), pair.surface, at);
                QVERIFY(near || !point.isMatched());
                QVERIFY(point.isMatched() || std::isnan(point.place.z));
                continue;
            }
            const cv::Vec3d out = cv::normalize(cv::Vec3d(at[0] - axis[0], 0, at[2] - axis[2]));
            if (out.dot(cv::normalize(-at)) > 0.5 && out.dot(cv::normalize(second - at)) > 0.5) {
                seen++;
                matched += point.isMatched();
            }
        }
        qInfo("%d of the %d both can see", matched, seen);
        QVERIFY(seen > 1000);
        QVERIFY(matched > 0.98 * seen);
    }

    // Real photographs: the pair the engine's authors publish with their own
    // answer (examples/3d_dic, in the checkout SurView is built from). Theirs
    // was begun from a parallax set by hand.
    void a_published_pair_gives_the_published_answer()
    {
        const QString folder = QStringLiteral(SURVIEW_ENGINE_SOURCE "/examples/3d_dic/");
        QFile file(folder + "GT4-0273_0_epipolar_sift_r16.csv");
        if (!file.open(QIODevice::ReadOnly))
            QSKIP("The engine's examples are not here.");
        StereoCalibration c;
        c.error = 0.01;
        c.left = {6673.315918, 6669.302734, 872.15778, 579.95532, 0.032258954, -1.01141417, 0, 0, 29.78838921};
        c.right = {6607.618164, 6602.857422, 917.9733887, 531.6352539, 0.064598486, -4.531373978, 0, 0, 29.78838921};
        const double turn[3] = {0.00307711, -0.33278773, 0.00524556}, shift[3] = {122.24886, 1.8488892, 17.624638};
        std::copy_n(turn, 3, c.turn);
        std::copy_n(shift, 3, c.shift);
        QVector<QPoint> points;
        QVector<QPointF> theirs;
        QVector<double> depth;
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (int i = 1; i < lines.size(); i += 7) {
            const QList<QByteArray> v = lines.at(i).split(',');     // x, y, ... r2_x, r2_y, ... ref_z
            if (v.size() < 17)
                continue;
            points << QPoint(v[0].toInt(), v[1].toInt());
            theirs << QPointF(v[8].toDouble(), v[9].toDouble());
            depth << v[16].toDouble();
        }
        QVERIFY(points.size() > 1400);
        const StereoMatching found = matchStereo(folder + "GT4-0000_0.tif", folder + "GT4-0000_1.tif", c, points);
        QVERIFY2(found.problem.isEmpty(), qPrintable(found.problem));
        QCOMPARE(found.matched, int(points.size()));
        for (int i = 0; i < points.size(); i++) {
            const QPointF off = found.points.at(i).right - theirs.at(i);
            QVERIFY2(std::hypot(off.x(), off.y()) < 0.002, qPrintable(QString::number(std::hypot(off.x(), off.y()))));
            QVERIFY(std::fabs(found.points.at(i).place.z - depth.at(i)) < 0.002);
        }
    }

    // The points come back in the order they were asked for, whole pixels as
    // asked, and one alone is measured the same as among others.
    void a_point_is_measured_the_same_whoever_is_beside_it()
    {
        const Pair pair = flat();
        const QVector<QPoint> few{{400, 300}, {120, 500}, {700, 90}};
        const StereoMatching all = matchStereo(pair.left, pair.right, m_rig.c, few);
        const StereoMatching one = matchStereo(pair.left, pair.right, m_rig.c, {few.at(1)});
        QCOMPARE(all.points.size(), 3);
        for (int i = 0; i < 3; i++)
            QCOMPARE(all.points.at(i).left, few.at(i));
        QCOMPARE(one.points.at(0).right, all.points.at(1).right);
    }

    // A label that slid down 2 px on the right photograph only, and a stretch
    // of it lost in noise.
    void a_patch_the_cameras_do_not_agree_on_is_refused_and_the_rest_kept()
    {
        const Pair pair = flat();
        cv::Mat photo = cv::imread(pair.right.toStdString(), cv::IMREAD_GRAYSCALE);
        const cv::Rect label(180, 200, 120, 120), lost(480, 330, 120, 120);
        photo(label).clone().copyTo(photo(label + cv::Point(0, 2)));
        cv::RNG random(4);
        random.fill(photo(lost), cv::RNG::UNIFORM, 40, 200);
        const QString path = m_dir.filePath("marred.png");
        cv::imwrite(path.toStdString(), photo);

        const StereoMatching found = matchStereo(pair.left, path, m_rig.c, grid(40, 12));
        const StereoMatching clean = matchStereo(pair.left, pair.right, m_rig.c, grid(40, 12));
        const auto well = [](cv::Rect r, QPointF at) {      // the whole patch inside
            return at.x() > r.x + 24 && at.x() < r.br().x - 24 && at.y() > r.y + 27 && at.y() < r.br().y - 21;
        };
        const auto beside = [](cv::Rect r, QPointF at) {
            return at.x() < r.x - 30 || at.x() > r.br().x + 30 || at.y() < r.y - 30 || at.y() > r.br().y + 33;
        };
        int slid = 0, gone = 0;
        for (int i = 0; i < found.points.size(); i++) {
            const StereoMatch &point = found.points.at(i);
            const QPointF at = clean.points.at(i).right;
            if (well(label, at)) {
                slid++;
                QVERIFY(!point.isMatched());
                QVERIFY2(point.problem.contains("off the line"), qPrintable(point.problem));
            } else if (well(lost, at)) {
                gone++;
                QVERIFY(!point.isMatched());
            } else if (beside(label, at) && beside(lost, at)) {
                QVERIFY(point.isMatched());
            }
        }
        QVERIFY(slid > 10 && gone > 10);
    }

    // Turned up by a twentieth of a degree since it was calibrated, no single
    // match is at fault: all are kept, and the middle mismatch says it.
    void cameras_no_longer_where_they_were_raise_the_mismatch_of_every_point()
    {
        const Pair pair = flat();
        StereoCalibration moved = m_rig.c;
        moved.turn[0] += 0.05 * M_PI / 180;
        const StereoMatching found = matchStereo(pair.left, pair.right, moved, grid(40, 24));
        QVERIFY2(found.problem.isEmpty(), qPrintable(found.problem));
        QVERIFY(found.matched > 0.97 * found.points.size());
        QVERIFY2(found.mismatch > 0.5, qPrintable(QString::number(found.mismatch)));
    }

    void photographs_that_cannot_belong_together_are_refused_in_words()
    {
        const Pair pair = flat();
        const QVector<QPoint> points = grid(40, 48);
        const QString other = m_dir.filePath("other.png");
        cv::imwrite(other.toStdString(), m_rig.photograph(1, pair.surface, pattern(99), 3));
        const StereoMatching strangers = matchStereo(pair.left, other, m_rig.c, points);
        QCOMPARE(strangers.matched, 0);
        QVERIFY(!strangers.problem.isEmpty());

        StereoCalibration bigger = m_rig.c;
        bigger.leftSize = QSize(1600, 1280);
        QVERIFY(matchStereo(pair.left, pair.right, bigger, points).problem.contains("not the size"));
        QVERIFY(matchStereo(pair.left, m_dir.filePath("none.png"), m_rig.c, points).problem.contains("none.png"));
        QVERIFY(!matchStereo(pair.left, pair.right, m_rig.c, {}).problem.isEmpty());
        QCOMPARE(matchStereo(pair.left, pair.right, m_rig.c, points, {}, [](double) { return false; }).problem,
                 QString("Stopped."));
    }

    // Where one patch covers two depths there is no one answer. The edge of the
    // cylinder is such a place, and a point there is refused with a reason.
    void a_point_without_an_answer_says_why_and_has_no_place()
    {
        const Pair pair = round();
        const StereoMatching found = matchStereo(pair.left, pair.right, m_rig.c, grid(40, 24));
        int refused = 0;
        for (const StereoMatch &point : found.points) {
            QCOMPARE(point.isMatched(), point.problem.isEmpty());
            if (!point.isMatched()) {
                refused++;
                QVERIFY(std::isnan(point.place.x));
            }
        }
        QVERIFY(refused > 0);
        QCOMPARE(found.matched + refused, int(found.points.size()));
    }
};

QTEST_GUILESS_MAIN(TestStereoMatch)
#include "test_stereo_match.moc"
