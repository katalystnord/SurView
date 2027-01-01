// Strain between separate marks (core/MarkStrain.h), on marks whose movement is known exactly.
//
// NEGATIVE CHECKS (2026-12-28): each turned a case here red: turning left in; the square of the stretch;
// y by the order of the corners; still marks, or one the right camera missed, used; thin triangles
// kept, or lost along the rim; a corner that was not found used; the camera's movement not taken
// out, or asked for in space; the noise of one photograph; the smallest for the largest.
// Not caught: marks in one line handed on all the same, of which VTK makes nothing either.
#include "core/MarkStrain.h"

#include <Eigen/Dense>

#include <QtTest>

#include <random>

class TestMarkStrain : public QObject
{
    Q_OBJECT

    // Uneven, so that no triangle is another one turned.
    static QVector<Mark> marks()
    {
        QVector<Mark> all;
        const QPointF at[] = {{40, 50}, {150, 38}, {265, 61}, {52, 170}, {161, 149}, {250, 178}, {33, 281}, {148, 262}, {271, 290}};
        for (const QPointF &p : at) {
            Mark mark;
            mark.name = nextMarkName(all);
            mark.at = p;
            all.append(mark);
        }
        return all;
    }
    static MarkFrame moved(const QVector<Mark> &marks, const Eigen::Matrix2d &by, const Eigen::Vector2d &shift, double noise = 0, unsigned seed = 1)
    {
        std::mt19937 any(seed);
        std::normal_distribution<double> off(0, 1);
        MarkFrame frame;
        for (const Mark &mark : marks) {
            const Eigen::Vector2d was(mark.at.x(), mark.at.y()), is = by * was + shift;
            MarkReading r;
            r.found = true;
            r.moved = QPointF(is.x() - was.x() + noise * off(any), is.y() - was.y() + noise * off(any));
            r.noise = noise;
            r.at = mark.at + r.moved;
            frame.readings.append(r);
        }
        return frame;
    }
    static Eigen::Matrix2d turn(double degrees) { return Eigen::Rotation2Dd(degrees * M_PI / 180).toRotationMatrix(); }

private slots:
    void every_triangle_has_the_strain_the_marks_were_moved_by_however_they_were_turned()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        QVERIFY(triangles.all.size() >= 8);
        Eigen::Matrix2d stretch;
        stretch << 1.012, 0.0035, 0.0035, 0.994;
        const QVector<MarkStrain> strains = markStrains(all, triangles, moved(all, turn(25) * stretch, {31, -12}));
        QCOMPARE(strains.size(), triangles.all.size());
        for (const MarkStrain &s : strains) {
            QVERIFY(s.measured());
            QVERIFY(std::abs(s.exx - 0.012) < 1e-9 && std::abs(s.eyy + 0.006) < 1e-9 && std::abs(s.exy - 0.0035) < 1e-9);
            QVERIFY(std::abs(s.largest - (0.003 + std::hypot(0.009, 0.0035))) < 1e-9);
        }
    }

    void the_triangles_cover_the_marks_once()
    {
        const QVector<Mark> all = marks();
        double area = 0;
        const MarkTriangles triangles = markTriangles(all);
        for (const MarkTriangle &t : triangles.all) {
            const QPointF a = all.at(t[1]).at - all.at(t[0]).at, b = all.at(t[2]).at - all.at(t[0]).at;
            area += std::abs(a.x() * b.y() - a.y() * b.x()) / 2;
        }
        QVERIFY2(area > 45000 && area < 57500, qPrintable(QString::number(area)));
    }

    void a_mark_that_was_not_found_takes_only_its_own_triangles()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        MarkFrame frame = moved(all, 1.01 * Eigen::Matrix2d::Identity(), {0, 0});
        frame.readings[8].found = false;
        const QVector<MarkStrain> strains = markStrains(all, triangles, frame);
        int without = 0;
        for (int t = 0; t < strains.size(); t++) {
            const MarkTriangle &one = triangles.all.at(t);
            const bool has = one[0] == 8 || one[1] == 8 || one[2] == 8;
            QCOMPARE(strains.at(t).measured(), !has);
            without += has;
        }
        QVERIFY(without > 0 && without < strains.size());
    }

    void no_strain_where_the_cameras_movement_could_not_be_taken_out()
    {
        const QVector<Mark> all = marks();
        MarkFrame frame = moved(all, 1.01 * Eigen::Matrix2d::Identity(), {0, 0});
        frame.cameraMissed = true;
        for (const MarkStrain &s : markStrains(all, markTriangles(all), frame))
            QVERIFY(!s.measured());
    }

    void still_marks_marks_in_a_line_and_too_few_make_no_triangles()
    {
        QVector<Mark> all = marks();
        for (int i : {0, 4, 6})
            all[i].still = true;
        const MarkTriangles triangles = markTriangles(all);
        QVERIFY(!triangles.all.isEmpty());
        for (const MarkTriangle &t : triangles.all)
            for (int i : t)
                QVERIFY(!all.at(i).still);
        QVector<Mark> line = marks().mid(0, 5);
        for (int i = 0; i < line.size(); i++)
            line[i].at = QPointF(30 + 40 * i, 20 + 30 * i);
        QVERIFY(markTriangles(line).all.isEmpty());
        QVERIFY(markTriangles(marks().mid(0, 2)).all.isEmpty());
    }

    void a_triangle_too_thin_is_left_out_and_counted()
    {
        QVector<Mark> all = marks().mid(0, 3);
        all[0].at = {40, 50};
        all[1].at = {150, 55};
        all[2].at = {265, 50};
        const MarkTriangles triangles = markTriangles(all);
        QCOMPARE(triangles.all.size(), 0);
        QCOMPARE(triangles.tooThin, 1);
    }

    void the_stated_noise_is_the_scatter_found()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        double worst = 0, stated = 0;
        const int draws = 400;
        QVector<Eigen::Vector3d> squares(triangles.all.size(), Eigen::Vector3d::Zero());
        for (int d = 0; d < draws; d++) {
            // both photographs read with it, so the movement has it twice
            MarkFrame frame = moved(all, Eigen::Matrix2d::Identity(), {5, 5}, 0.02 * std::sqrt(2.0), unsigned(d + 1));
            for (MarkReading &r : frame.readings)
                r.noise = 0.02;
            const QVector<MarkStrain> strains = markStrains(all, triangles, frame);
            for (int t = 0; t < strains.size(); t++) {
                squares[t] += Eigen::Vector3d(strains[t].exx, strains[t].eyy, strains[t].exy).cwiseAbs2() / draws;
                if (t == 0)
                    stated += strains[t].noise / draws;
            }
        }
        worst = std::sqrt(squares[0].maxCoeff());
        QVERIFY2(std::abs(worst / stated - 1) < 0.15, qPrintable(QStringLiteral("%1 %2").arg(worst).arg(stated)));
    }

    void in_space_a_specimen_that_only_turned_has_no_strain_and_one_that_stretched_has_its_own()
    {
        QVector<Mark> all = marks();
        MarkPairs pairs;
        MarkFrame frame;
        frame.twoCameras = true;
        frame.cameraMissed = true;      // a length is a length wherever the cameras stand
        const auto place = [](const Eigen::Vector3d &p) {
            SpacePoint point{p.x(), p.y(), p.z()};
            for (int k : {0, 3, 5})
                point.covariance[k] = 1e-6;
            for (int k : {1, 2, 4})
                point.covariance[k] = 0;
            return point;
        };
        // a tilted plate, 1 per cent longer along itself, then turned about an axis of its own
        const Eigen::Matrix3d tilt = Eigen::AngleAxisd(0.3, Eigen::Vector3d::UnitY()).toRotationMatrix();
        const Eigen::Matrix3d turned = Eigen::AngleAxisd(0.4, Eigen::Vector3d(1, 2, -1).normalized()).toRotationMatrix();
        for (const Mark &mark : all) {
            const Eigen::Vector3d flat(0.2 * mark.at.x(), 0.2 * mark.at.y(), 0);
            const Eigen::Vector3d longer(1.01 * flat.x() + 0.002 * flat.y(), 0.997 * flat.y() + 0.002 * flat.x(), 0);
            MarkReading r;
            r.found = true;
            r.from = place(tilt * flat + Eigen::Vector3d(0, 0, 400));
            r.place = place(turned * (tilt * longer) + Eigen::Vector3d(3, 5, 410));
            pairs.place.append(r.from);
            frame.readings.append(r);
        }
        for (int k = 0; k < 3; k++) {
            pairs.axes.x[k] = k == 0;
            pairs.axes.y[k] = k == 1 ? -1 : 0;      // up, and z toward the cameras, as real ones are
            pairs.axes.z[k] = k == 2 ? -1 : 0;
        }
        const MarkTriangles triangles = markTriangles(all, &pairs);
        QVERIFY(triangles.all.size() >= 7);
        for (const MarkStrain &s : markStrains(all, triangles, frame, &pairs)) {
            QVERIFY(std::abs(s.exx - 0.01) < 1e-9 && std::abs(s.eyy + 0.003) < 1e-9 && std::abs(s.exy + 0.002) < 1e-9);
            QVERIFY(s.noise > 0 && s.noise < 1e-3);
        }
        // one the right camera never saw has none
        pairs.place[4] = SpacePoint();
        for (const MarkTriangle &t : markTriangles(all, &pairs).all)
            for (int i : t)
                QVERIFY(i != 4);
    }

    void the_table_and_the_report_say_what_was_measured()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        QVector<MarkFrame> frames{moved(all, 1.002 * Eigen::Matrix2d::Identity(), {0, 0}, 0), moved(all, 1.004 * Eigen::Matrix2d::Identity(), {0, 0}, 0)};
        frames[1].readings[8].found = false;
        QVector<QVector<MarkStrain>> strains;
        for (const MarkFrame &frame : frames)
            strains.append(markStrains(all, triangles, frame));
        QVERIFY(std::abs(markStrainRange(strains, MarkStrainKind::AlongY) - 0.004) < 1e-9);
        QVERIFY(markStrainReport(triangles, strains).contains("0.004000 along x"));
        QVERIFY(markStrainReport(triangles, strains).contains("across a crack"));
        MarkTriangles wide = triangles;
        wide.tooThin = 2;
        QVERIFY(markStrainReport(wide, strains).contains("2 triangles were too thin"));
        wide.tooThin = 0;
        QVERIFY(!markStrainReport(wide, strains).contains("too thin"));
        const QStringList lines = markStrainCsv(all, triangles, frames, strains, {}, {}).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 4 + 2 * triangles.all.size());
        for (const QString &line : lines.mid(4))
            QCOMPARE(line.count(','), 11);
        QCOMPARE(lines.filter(",,,,").size(), int(std::count_if(strains[1].begin(), strains[1].end(), [](const MarkStrain &s) { return !s.measured(); })));
    }
};

QTEST_GUILESS_MAIN(TestMarkStrain)
#include "test_mark_strain.moc"
