// A specimen followed through a test by two cameras, against movements and
// stretches that are known exactly.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: movements or strain
// taken in the camera's frame and not the specimen's; the strain measure
// ignored; an unfitted strain left as zero; the last left photograph kept for
// the next frame; a point lost in the left photograph still sought in the right;
// a failed reference, or one without axes, measured against all the same. The
// uncertainty of a movement is held by test_stereo_surface.
// The expected error, 2026-12-26: caught when the two cameras' errors are held for separate, the
// reference's match left out, or the axes not the specimen's.
// Each side of a crack for itself, 2026-12-28: caught when the fit takes both sides. NOT caught when
// only the stated error does (1 per cent apart), nor here at all for one camera carried around, whose
// region takes the same way.
// Without a worn pattern, 2026-12-28: red before there was such a thing for two cameras.
// A worn point asked again before it is given up, 2026-12-28: red before it was. Caught as well: such a point
// asked itself, or by a neighbor given up too, or by none; its answer taken anywhere or at any correlation;
// those that never settled forgotten; one found late without a place.
// Strain the fit flattened, 2026-12-28: caught when the movement is not laid in the fit's plane, or the least
// that can be seen is not said. NOT caught: asked about the middle of the points instead of the point, which
// at an edge comes to nearly the same.
// Not caught: the first guess in the right photograph without the left one's
// stretch, which the solver makes good; and either guard that keeps unmeasured
// points out of the strain, because their movement is not-a-number already.

#include "core/StereoMatch.h"

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QFile>
#include <QTemporaryDir>
#include "core/SpaceResult.h"
#include "core/StrainError.h"
#include "core/PoiGrid.h"
#include <QtTest>

using namespace stereo_photos;

class TestStereoMeasure : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Rig m_rig;
    cv::Mat m_drawing = pattern();
    int m_seed = 1;

    struct Pair { QString left, right; };

    Pair take(const QString &name, const Surface &surface)
    {
        const Pair pair{m_dir.filePath(name + "_l.png"), m_dir.filePath(name + "_r.png")};
        if (!QFile::exists(pair.left)) {
            cv::imwrite(pair.left.toStdString(), m_rig.photograph(0, surface, m_drawing, m_seed++));
            cv::imwrite(pair.right.toStdString(), m_rig.photograph(1, surface, m_drawing, m_seed++));
        }
        return pair;
    }

    const Surface kFlat{0.0, 0.2, {0, 0, 420}};
    const Surface kRound{45.0, 0.1, {-6, 0, 412}};

    static QVector<QPoint> grid(int margin, int step)
    {
        QVector<QPoint> points;
        for (int y = margin; y < kPhoto.height - margin; y += step)
            for (int x = margin; x < kPhoto.width - margin; x += step)
                points.append({x, y});
        return points;
    }

    static cv::Vec3d along(const double (&axis)[3]) { return {axis[0], axis[1], axis[2]}; }

    // The errors of the movement along the three axes, rms, mm; and how many
    // measured points were compared.
    int movementError(const StereoMeasurer &by, const StereoFrame &frame, const Surface &before, const Surface &after,
                      double (&rms)[3], double (&stated)[3])
    {
        int n = 0;
        for (int k = 0; k < 3; k++)
            rms[k] = stated[k] = 0;
        for (int i = 0; i < frame.points.size(); i++) {
            const StereoMovement &point = frame.points.at(i);
            cv::Vec3d from, to;
            if (!point.isMeasured() || !m_rig.moved(by.reference().points.at(i).left, before, after, from, to))
                continue;
            const cv::Vec3d by3 = to - from;
            const double off[3] = {point.movement.x - by3.dot(along(by.axes().x)),
                                   point.movement.y - by3.dot(along(by.axes().y)),
                                   point.movement.z - by3.dot(along(by.axes().z))};
            const double sure[3] = {point.movement.sigmaX(), point.movement.sigmaY(), point.movement.sigmaZ()};
            for (int k = 0; k < 3; k++) {
                rms[k] += off[k] * off[k];
                stated[k] += sure[k];
            }
            n++;
        }
        for (int k = 0; k < 3; k++) {
            rms[k] = std::sqrt(rms[k] / n);
            stated[k] /= n;
        }
        qInfo("%d of %d: movement rms %.4f %.4f %.4f mm, stated %.4f %.4f %.4f; mismatch %.4f px", n,
              int(frame.points.size()), rms[0], rms[1], rms[2], stated[0], stated[1], stated[2], frame.mismatch);
        return n;
    }

    struct Strains { double xx = 0, yy = 0, xy = 0, scatter = 0; int n = 0; };

    static Strains strains(const StereoFrame &frame)
    {
        Strains s;
        for (const StereoMovement &p : frame.points) {
            if (!p.hasStrain())
                continue;
            s.xx += p.exx; s.yy += p.eyy; s.xy += p.exy;
            s.n++;
        }
        s.xx /= s.n; s.yy /= s.n; s.xy /= s.n;
        for (const StereoMovement &p : frame.points)
            if (p.hasStrain())
                s.scatter += std::pow(p.exx - s.xx, 2) / s.n;
        s.scatter = std::sqrt(s.scatter);
        qInfo("strain at %d: exx %.5f eyy %.5f exy %.5f, scatter of exx %.5f", s.n, s.xx, s.yy, s.xy, s.scatter);
        return s;
    }

    static StereoMatchSettings wide(StrainMeasure measure = StrainMeasure::GreenLagrange)
    {
        StereoMatchSettings settings;
        settings.strainRadius = 60;
        settings.strainMeasure = measure;
        return settings;
    }

private slots:
    // Turned and carried toward the cameras: a large movement and no strain.
    void a_plate_that_moves_and_turns_is_followed_and_is_not_strained()
    {
        Surface after = kFlat;
        after.tilt += 0.05;
        after.middle += cv::Vec3d(2.5, -1.5, -6);
        const Pair a = take("flat", kFlat), b = take("moved", after);
        StereoMeasurer measurer(m_rig.c, grid(60, 20), wide());
        QVERIFY2(measurer.setReference(a.left, a.right).problem.isEmpty(), qPrintable(measurer.reference().problem));
        const StereoFrame frame = measurer.measure(b.left, b.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        double rms[3], stated[3];
        QVERIFY(movementError(measurer, frame, kFlat, after, rms, stated) > 0.9 * frame.points.size());
        QVERIFY(rms[0] < 0.01 && rms[1] < 0.01 && rms[2] < 0.03);
        for (int k = 0; k < 3; k++)
            QVERIFY(rms[k] > 0.5 * stated[k] && rms[k] < 3 * stated[k]);
        const Strains s = strains(frame);
        QVERIFY(s.n > 0.9 * frame.points.size());
        QVERIFY(std::fabs(s.xx) < 1e-4 && std::fabs(s.yy) < 1e-4 && std::fabs(s.xy) < 1e-4);
        QVERIFY(s.scatter < 1e-3);
    }

    // Its x is the picture's here, and the two stretches differ in size and sign.
    void a_plate_that_stretches_has_the_strain_it_was_given()
    {
        Surface after = kFlat;
        after.stretchX = 0.02;
        after.stretchY = -0.006;
        after.middle += cv::Vec3d(1, 0.5, 3);
        const Pair a = take("flat", kFlat), b = take("stretched", after);
        StereoMeasurer measurer(m_rig.c, grid(60, 20), wide(StrainMeasure::Cauchy));
        measurer.setReference(a.left, a.right);
        QVERIFY(std::fabs(measurer.axes().x[0]) > 0.9);
        const StereoFrame frame = measurer.measure(b.left, b.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        double rms[3], stated[3];
        QVERIFY(movementError(measurer, frame, kFlat, after, rms, stated) > 0.9 * frame.points.size());
        const Strains s = strains(frame);
        QVERIFY(std::fabs(s.xx - 0.02) < 1e-4);
        QVERIFY(std::fabs(s.yy + 0.006) < 1e-4);
        QVERIFY(std::fabs(s.xy) < 1e-4);
    }

    // The noise floor is blind to a pattern that wore; the expected error is not. Along each
    // axis, and for the strain, flat and round.
    void the_expected_error_is_the_one_there_is_also_where_the_pattern_wore()
    {
        // turned well away from the left camera, or its axes would be the camera's
        for (const Surface &before : {Surface{0.0, 0.5, {0, 0, 420}}, kRound}) {
            for (double worn : {0.0, 0.05}) {
                Surface after = before;
                after.middle += cv::Vec3d(1, 0.5, 3);
                after.stretchX = 0.004;
                after.stretchY = -0.003;
                const QString name = QStringLiteral("wear%1%2").arg(before.radius).arg(worn);
                const Pair a = take(name + "a", before);
                m_drawing = pattern(11, worn);
                const Pair b = take(name + "b", after);
                m_drawing = pattern();
                StereoMeasurer measurer(m_rig.c, grid(60, 16), wide(StrainMeasure::Cauchy));
                measurer.setReference(a.left, a.right);
                const StereoFrame frame = measurer.measure(b.left, b.right);
                QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
                double rms[3], stated[3];
                QVERIFY(movementError(measurer, frame, before, after, rms, stated) > 0.7 * measurer.reference().matched);
                double expected[3] = {}, strainOff = 0, strainExpected = 0;
                int n = 0, strained = 0;
                // upright is x here, or it is not
                const bool upright = std::fabs(measurer.axes().x[1]) > 0.9;
                for (const StereoMovement &p : frame.points) {
                    if (!p.isMeasured())
                        continue;
                    QVERIFY(p.error >= 0 && std::isfinite(p.errors[0]));
                    n++;
                    for (int k = 0; k < 3; k++)
                        expected[k] += p.errors[k == 0 ? 0 : k == 1 ? 3 : 5];
                    if (!p.hasStrain())
                        continue;
                    QVERIFY(p.strainError >= 0);
                    strained++;
                    strainOff += (std::pow(p.exx - (upright ? -0.003 : 0.004), 2) + std::pow(p.eyy - (upright ? 0.004 : -0.003), 2)) / 2;
                    strainExpected += double(p.strainError) * p.strainError;
                }
                for (int k = 0; k < 3; k++) {
                    expected[k] = std::sqrt(expected[k] / n);
                    const QByteArray said = QStringLiteral("radius %1, worn %2, axis %3: %4 off, floor %5, expected %6")
                                                .arg(before.radius).arg(worn).arg(k).arg(rms[k]).arg(stated[k]).arg(expected[k]).toUtf8();
                    qInfo() << said.constData();
                    QVERIFY2(expected[k] > 0.7 * rms[k] && expected[k] < 2.2 * rms[k], said);
                    // out of the plane the two cameras' errors cancel, and so it is told
                    if (worn > 0 && k < 2)
                        QVERIFY2(stated[k] < 0.3 * rms[k], said);
                }
                strainOff = std::sqrt(strainOff / strained);
                strainExpected = std::sqrt(strainExpected / strained);
                const QByteArray said = QStringLiteral("strain at %1: %2 off, expected %3").arg(strained).arg(strainOff).arg(strainExpected).toUtf8();
                qInfo() << said.constData();
                QVERIFY2(strained > 300 && strainExpected > 0.7 * strainOff && strainExpected < 2.2 * strainOff, said);
            }
        }
    }

    // The strain is of the surface where the point lies, not of a flat plane
    // through the specimen: measured in that plane the sides would read short.
    // This one stands, so its x is upright.
    void a_cylinder_that_stretches_reads_the_same_strain_all_round_it()
    {
        Surface after = kRound;
        after.stretchX = -0.004;
        after.stretchY = 0.015;
        const Pair a = take("round", kRound), b = take("round_stretched", after);
        StereoMeasurer measurer(m_rig.c, grid(40, 12), wide());
        measurer.setReference(a.left, a.right);
        QVERIFY(std::fabs(measurer.axes().x[1]) > 0.9);
        const StereoFrame frame = measurer.measure(b.left, b.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        double rms[3], stated[3];
        QVERIFY(movementError(measurer, frame, kRound, after, rms, stated) > 0.9 * measurer.reference().matched);
        const Strains s = strains(frame);
        QVERIFY(std::fabs(s.xx - (0.015 + 0.015 * 0.015 / 2)) < 3e-4);
        QVERIFY(std::fabs(s.yy - (-0.004 + 0.004 * 0.004 / 2)) < 3e-4);
        // The region is not quite upright, so neither is x, and off it by that
        // little the two stretches make this much shear.
        const double lean = measurer.axes().lean * M_PI / 180;
        QVERIFY(std::fabs(std::cos(lean)) > 0.005);
        QVERIFY(std::fabs(s.xy - std::sin(lean) * std::cos(lean) * 0.0191) < 1e-4);
    }

    // What wore off is found in each camera's photograph and left out of both.
    void where_the_pattern_wore_the_points_are_measured_without_it()
    {
        const Surface before{0.0, 0.5, {0, 0, 420}};
        Surface after = before;
        after.middle += cv::Vec3d(1, 0.5, 3);
        after.stretchX = 0.004;
        after.stretchY = -0.003;
        for (double worn : {0.05, 0.0}) {
            const QString name = QStringLiteral("without%1").arg(worn);
            const Pair a = take(name + "a", before);
            m_drawing = pattern(11, worn);
            const Pair b = take(name + "b", after);
            m_drawing = pattern();
            double rms[2][3], stated[3], expected[2] = {}, seconds[2];
            StereoFrame frames[2];
            for (int out = 0; out < 2; out++) {
                StereoMatchSettings settings = wide(StrainMeasure::Cauchy);
                settings.leaveOutChanged = out == 1;
                StereoMeasurer measurer(m_rig.c, grid(60, 16), settings);
                measurer.setReference(a.left, a.right);
                StereoFrame &frame = frames[out];
                QElapsedTimer clock;
                clock.start();
                frame = measurer.measure(b.left, b.right);
                seconds[out] = clock.elapsed() / 1000.0;
                QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
                QVERIFY(movementError(measurer, frame, before, after, rms[out], stated) > 0.7 * measurer.reference().matched);
                for (const StereoMovement &p : frame.points)
                    if (p.isMeasured())
                        expected[out] += p.errors[3] / frame.measured;
                expected[out] = std::sqrt(expected[out]);
            }
            const QByteArray said = QStringLiteral("worn %1: %2 %3 %4 mm off, without %5 %6 %7, expected %8; changed %9, %10 points, %11 too much")
                .arg(worn).arg(rms[0][0]).arg(rms[0][1]).arg(rms[0][2]).arg(rms[1][0]).arg(rms[1][1]).arg(rms[1][2]).arg(expected[1])
                .arg(frames[1].changedPattern).arg(frames[1].changedPoints).arg(frames[1].changedTooMuch).toUtf8();
            qInfo() << said.constData() << seconds[0] << seconds[1] << "s";
            // where the left photograph's answer lies better, the right one may keep a point more or less
            QVERIFY2(frames[1].measured >= 0.99 * frames[0].measured,
                     qPrintable(QStringLiteral("%1 %2").arg(frames[0].measured).arg(frames[1].measured)));
            if (worn > 0) {
                // toward the cameras a worn pattern hardly pulls, so there is little to win
                QVERIFY2(rms[1][0] < rms[0][0] / 2 && rms[1][1] < rms[0][1] / 5 && rms[1][2] < rms[0][2], said);
                QVERIFY2(expected[1] > 0.6 * rms[1][1] && expected[1] < 2.2 * rms[1][1], said);
                QVERIFY2(frames[1].changedPattern > 0.01 && frames[1].changedPattern < 0.3, said);
                QVERIFY2(frames[1].changedPoints > 0.8 * frames[1].measured, said);
            } else {
                // the cameras see it from two sides, which is no change; a few edges are taken for one
                QVERIFY2(frames[1].changedPattern < 1e-3, said);
                for (int k = 0; k < 3; k++)
                    QVERIFY2(rms[1][k] < 1.03 * rms[0][k], said);
            }
        }
    }

    // Torn by a quarter of a millimeter and strained nowhere.
    // A point was given up for matching too poorly before anything was left out of it, so
    // those that needed it most were lost: a third, with a tenth of the paint gone.
    void a_point_is_not_given_up_for_paint_that_can_be_left_out()
    {
        Surface after = kFlat;
        after.middle += cv::Vec3d(0.6, -0.4, 0.5);
        after.stretchY = 0.004;
        const Pair a = take("flat", kFlat);
        for (bool patch : {false, true}) {
            m_drawing = pattern(11, 0.10);
            const cv::Rect other(m_drawing.cols / 2 - 200, m_drawing.rows / 2 - 200, 400, 400);
            if (patch)
                pattern(77)(other).copyTo(m_drawing(other));
            const Pair b = take(patch ? "patched" : "worn10", after);
            m_drawing = pattern();
            StereoMatchSettings settings = wide();
            settings.leaveOutChanged = true;
            StereoMeasurer measurer(m_rig.c, grid(60, 20), settings);
            QVERIFY(measurer.setReference(a.left, a.right).problem.isEmpty());
            const StereoFrame frame = measurer.measure(b.left, b.right);
            QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
            double rms[3], stated[3], worst = 0, times = 0;
            const int n = movementError(measurer, frame, kFlat, after, rms, stated);
            int inside = 0;
            for (int i = 0; i < frame.points.size(); i++) {
                const StereoMovement &p = frame.points.at(i);
                cv::Vec3d from, to;
                if (!p.isMeasured() || !m_rig.moved(measurer.reference().points.at(i).left, kFlat, after, from, to))
                    continue;
                const double x = std::fabs(p.movement.x - (to - from).dot(along(measurer.axes().x))),
                             y = std::fabs(p.movement.y - (to - from).dot(along(measurer.axes().y)));
                worst = std::max({worst, x, y});
                // far off only where it says so itself
                if (std::max(x, y) > 0.02)
                    times = std::max({times, x / std::sqrt(p.errors[0]), y / std::sqrt(p.errors[3])});
                inside += std::fabs(from[0]) < 4 && std::fabs(from[1]) < 4;
            }
            const QByteArray said = QStringLiteral("patch %1: %2 of %3 measured, %4 in it, worst %5 mm, rms %6 %7 %8, at most %9 times what is stated")
                .arg(patch).arg(n).arg(frame.points.size()).arg(inside).arg(worst).arg(rms[0]).arg(rms[1]).arg(rms[2]).arg(times).toUtf8();
            qInfo() << said.constData();
            QVERIFY2(patch || n > frame.points.size() * 97 / 100, said);
            // ⚑ And nothing is found where another pattern was painted over it.
            QVERIFY2(!patch || (inside == 0 && n > frame.points.size() * 9 / 10), said);
            QVERIFY2(times < 3 && worst < 0.1 && rms[0] < 0.006 && rms[1] < 0.006 && rms[2] < 0.02, said);
        }
    }

    // A narrow band of strain 0.02 high across the plate, beside places where it is even.
    void where_strain_changes_within_the_radius_it_says_what_the_fit_lost()
    {
        Surface after = kFlat;
        after.middle += cv::Vec3d(0.4, -0.3, 0.6);
        after.stretchY = 0.003;
        after.band = 0.02;
        const Pair a = take("flat", kFlat), b = take("band", after);
        QVector<QPoint> points;
        for (int y = 140; y <= 500; y += 8)
            for (int x = 200; x <= 600; x += 8)
                points.append({x, y});
        StereoMatchSettings settings = wide(StrainMeasure::Cauchy);
        settings.strainRadius = 40;
        StereoMeasurer measurer(m_rig.c, points, settings);
        const auto reference = measurer.setReference(a.left, a.right);
        QVERIFY(reference.problem.isEmpty());
        const StereoFrame frame = measurer.measure(b.left, b.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        int inBand = 0, saidThere = 0, away = 0, saidAway = 0;
        double said = 0, truth = 0;
        for (int i = 0; i < frame.points.size(); i++) {
            const StereoMovement &p = frame.points.at(i);
            cv::Vec3d from, to;
            const QPoint at = points.at(i);
            if (!p.hasStrain() || at.x() < 250 || at.x() > 550 || at.y() < 190 || at.y() > 450 || !m_rig.moved(at, kFlat, after, from, to))
                continue;
            const double height = from[1];
            if (std::fabs(height) < 0.8) {
                inBand++;
                if (p.strainFlattened > 0) {
                    saidThere++;
                    said += p.strainFlattened;
                    const bool upright = std::fabs(measurer.axes().x[1]) > 0.7;
                    truth += 0.003 + 0.02 / (1 + std::pow(height / Surface::kBandHalf, 2)) - (upright ? p.exx : p.eyy);
                }
            } else if (std::fabs(height) > 17) {
                away++;
                saidAway += p.strainFlattened > 0;
            }
        }
        const QByteArray told = QStringLiteral("said at %1 of %2 in the band, %3 of %4; at %5 of %6 away; least seen %7")
            .arg(saidThere).arg(inBand).arg(said / saidThere).arg(truth / saidThere).arg(saidAway).arg(away).arg(frame.leastFlatteningSeen).toUtf8();
        qInfo() << told.constData();
        QVERIFY2(inBand > 30 && saidThere > 0.8 * inBand, told);
        QVERIFY2(said / truth > 0.5 && said / truth < 1.2, told);
        QVERIFY2(away > 100 && saidAway < 0.03 * away && frame.leastFlatteningSeen > 1e-5, told);
        // What is kept of a frame is enough to ask it again, as is done of several photographs combined.
        CorrelationResult base;
        base.gridColumns = 51, base.gridRows = 46, base.step = 8;
        base.strainRequested = true;
        base.strainRadius = 40;
        base.twoCameras.used = true;
        PoiGrid grid;
        for (int i = 0; i < points.size(); i++) {
            PoiGridCell cell;
            cell.x = points.at(i).x(), cell.y = points.at(i).y(), cell.gridIndex = i;
            grid.cells.append(cell);
        }
        CorrelationResult kept = spaceResult(base, grid, reference.points, measurer.axes(), frame);
        const CorrelationResult first = kept;
        stateFlattening(kept, settings.subsetRadius, 2);
        int both = 0, either = 0;
        double apart = 0;
        for (int i = 0; i < kept.points.size(); i++) {
            const float one = first.points.at(i).strainFlattened, two = kept.points.at(i).strainFlattened;
            either += one > 0 || two > 0;
            if (one > 0 && two > 0) {
                both++;
                apart += std::fabs(double(two) / double(one) - 1);
            }
        }
        qInfo("asked again: at %d the same of %d, %.4f apart; least seen %.6f and %.6f", both, either, apart / both,
              first.leastFlatteningSeen, kept.leastFlatteningSeen);
        QVERIFY(both > 100 && both > 0.85 * either && apart / both < 0.05);
        QVERIFY(std::fabs(kept.leastFlatteningSeen / first.leastFlatteningSeen - 1) < 0.2);
        // At the edge of what is measured the fit leans to one side, and it is asked about the point all the same.
        QVector<QPoint> half;
        std::copy_if(points.begin(), points.end(), std::back_inserter(half), [](QPoint p) { return p.y() <= 324; });
        StereoMeasurer upper(m_rig.c, half, settings);
        QVERIFY(upper.setReference(a.left, a.right).problem.isEmpty());
        const StereoFrame edge = upper.measure(b.left, b.right);
        double saidEdge = 0, truthEdge = 0;
        int atEdge = 0;
        for (int i = 0; i < edge.points.size(); i++) {
            const StereoMovement &p = edge.points.at(i);
            cv::Vec3d from, to;
            if (half.at(i).y() < 316 || half.at(i).x() < 250 || half.at(i).x() > 550 || !(p.strainFlattened > 0) || !m_rig.moved(half.at(i), kFlat, after, from, to))
                continue;
            const bool upright = std::fabs(upper.axes().x[1]) > 0.7;
            saidEdge += p.strainFlattened;
            truthEdge += 0.003 + 0.02 / (1 + std::pow(from[1] / Surface::kBandHalf, 2)) - (upright ? p.exx : p.eyy);
            atEdge++;
        }
        qInfo("at the edge: %d, %.5f of %.5f", atEdge, saidEdge / atEdge, truthEdge / atEdge);
        QVERIFY(atEdge > 20 && saidEdge / truthEdge > 0.6 && saidEdge / truthEdge < 1.4);
        // a plate stretched alike all over has lost nothing
        Surface even = kFlat;
        even.stretchY = 0.004;
        const Pair c = take("even", even);
        const StereoFrame none = measurer.measure(c.left, c.right);
        const int false_ = int(std::count_if(none.points.begin(), none.points.end(), [](const StereoMovement &p) { return p.strainFlattened > 0; }));
        qInfo("alike all over: %d of %d", false_, none.strained);
        QVERIFY(none.strained > 1000 && false_ < 0.01 * none.strained);
        // and neither has a round one that only turned
        Surface turned = kRound;
        turned.tilt += 0.05;
        turned.middle += cv::Vec3d(1, 0.5, -2);
        const Pair d = take("round", kRound), e = take("roundTurned", turned);
        settings.strainMeasure = StrainMeasure::GreenLagrange;
        StereoMeasurer other(m_rig.c, points, settings);
        QVERIFY(other.setReference(d.left, d.right).problem.isEmpty());
        const StereoFrame still = other.measure(e.left, e.right);
        const int round = int(std::count_if(still.points.begin(), still.points.end(), [](const StereoMovement &p) { return p.strainFlattened > 0; }));
        qInfo("round and turned: %d of %d", round, still.strained);
        QVERIFY(still.strained > 1000 && round < 0.01 * still.strained);
    }

    void each_side_of_a_crack_has_its_own_strain()
    {
        Surface after = kFlat;
        after.torn = 0.25;
        const Pair a = take("whole", kFlat), b = take("torn", after);
        StereoMatchSettings settings;
        settings.region.shapes = {{RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(kPhoto.width - 1, kPhoto.height - 1)}},
                                  {RegionShape::Rectangle, RegionShape::Cut, {QPoint(-10, 311), QPoint(kPhoto.width + 10, 319)}}};
        settings.cuts = settings.region;
        QVector<QPoint> points;
        for (const QPoint p : grid(40, 10))
            if (regionContains(settings.region, p.x(), p.y()) && std::abs(p.y() - 315) < 70)
                points.append(p);
        StereoMeasurer measurer(m_rig.c, points, settings);
        measurer.setReference(a.left, a.right);
        const StereoFrame frame = measurer.measure(b.left, b.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        double worst = 0, beside = 0, away = 0;
        int strained = 0, nBeside = 0, nAway = 0;
        for (int i = 0; i < points.size(); i++) {
            const StereoMovement &p = frame.points.at(i);
            if (!p.hasStrain())
                continue;
            strained++;
            worst = std::max({worst, std::fabs(double(p.exx)), std::fabs(double(p.eyy))});
            const int from = std::abs(points.at(i).y() - 315);
            if (from < 12) { beside += double(p.strainError); nBeside++; }
            if (from > 25 && from < 45) { away += double(p.strainError); nAway++; }
        }
        const QByteArray said = QStringLiteral("%1 strained, worst %2, error %3 beside, %4 away").arg(strained).arg(worst)
                                    .arg(beside / nBeside).arg(away / nAway).toUtf8();
        qInfo() << said.constData();
        QVERIFY2(strained > 500 && worst < 0.012, said);
        QVERIFY2(beside / nBeside > 1.5 * away / nAway, said);
    }

    void a_frame_stands_on_its_own_and_not_on_those_before_it()
    {
        Surface after = kFlat;
        after.middle += cv::Vec3d(1, 0.5, 3);
        after.stretchX = 0.02;
        after.stretchY = -0.006;
        Surface far = kFlat;
        far.tilt += 0.05;
        far.middle += cv::Vec3d(2.5, -1.5, -6);
        const Pair a = take("flat", kFlat), b = take("moved", far), c = take("stretched", after);
        const QVector<QPoint> points = grid(100, 60);
        StereoMeasurer one(m_rig.c, points), other(m_rig.c, points);
        one.setReference(a.left, a.right);
        other.setReference(a.left, a.right);
        other.measure(b.left, b.right);
        const StereoFrame direct = one.measure(c.left, c.right), later = other.measure(c.left, c.right);
        QVERIFY(direct.measured > 0);
        for (int i = 0; i < points.size(); i++) {
            QCOMPARE(later.points.at(i).left, direct.points.at(i).left);
            QCOMPARE(later.points.at(i).right, direct.points.at(i).right);
        }
    }

    // What was lost has no movement and no strain, says why, and gives its
    // neighbors nothing: a point clear of the loss is as still as it was. A
    // patch only partly over it can match and be a little off, as in any DIC.
    // And so has a point the reference never had.
    void a_point_lost_on_the_way_has_no_movement_and_says_why()
    {
        const Pair a = take("flat", kFlat);
        cv::Mat photo = cv::imread(a.left.toStdString(), cv::IMREAD_GRAYSCALE);
        const cv::Rect lost(300, 250, 140, 140);
        cv::RNG random(4);
        random.fill(photo(lost), cv::RNG::UNIFORM, 40, 200);
        const QString path = m_dir.filePath("marred.png");
        cv::imwrite(path.toStdString(), photo);

        QVector<QPoint> points = grid(60, 20);
        points.append({3, 3});      // no room for a patch
        StereoMeasurer measurer(m_rig.c, points, wide());
        measurer.setReference(a.left, a.right);
        QVERIFY(!measurer.reference().points.last().isMatched());
        const StereoFrame frame = measurer.measure(path, a.right);
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        int inside = 0, measured = 0, strained = 0;
        for (int i = 0; i < points.size(); i++) {
            const StereoMovement &p = frame.points.at(i);
            QCOMPARE(p.problem.isEmpty(), p.isMeasured());
            measured += p.isMeasured();
            strained += p.hasStrain();
            if (!p.isMeasured()) {
                QVERIFY(std::isnan(p.movement.x) && std::isnan(p.place.z) && !p.hasStrain());
            } else if (points.at(i).x() < 280 || points.at(i).x() > 460 || points.at(i).y() < 230
                       || points.at(i).y() > 410) {
                QVERIFY(std::hypot(p.movement.x, p.movement.y, p.movement.z) < 0.05);
            }
            if (points.at(i).x() > 324 && points.at(i).x() < 416 && points.at(i).y() > 274 && points.at(i).y() < 366) {
                inside++;
                QVERIFY(!p.isMeasured());
            }
        }
        QVERIFY(inside >= 16);
        QCOMPARE(frame.measured, measured);
        QCOMPARE(frame.strained, strained);
        QVERIFY(frame.points.last().problem.contains("reference"));
    }

    void a_point_without_enough_neighbors_has_a_movement_and_no_strain()
    {
        const Pair a = take("flat", kFlat);
        StereoMeasurer measurer(m_rig.c, {{300, 300}, {330, 300}, {300, 340}, {3, 3}, {6, 3}});
        measurer.setReference(a.left, a.right);
        const StereoFrame frame = measurer.measure(a.left, a.right);
        QCOMPARE(frame.measured, 3);
        QCOMPARE(frame.strained, 0);
        QVERIFY(!frame.points.first().hasStrain());
        QVERIFY(std::isnan(frame.points.first().exx));
    }

    void a_frame_that_cannot_be_measured_says_why()
    {
        const Pair a = take("flat", kFlat);
        const QVector<QPoint> points = grid(100, 60);
        StereoMeasurer measurer(m_rig.c, points);
        measurer.setReference(a.left, a.right);
        QVERIFY(measurer.measure(m_dir.filePath("none.png"), a.right).problem.contains("none.png"));
        QCOMPARE(measurer.measure(a.left, a.right, [](double) { return false; }).problem, QString("Stopped."));
        const QString other = m_dir.filePath("other.png");
        cv::imwrite(other.toStdString(), m_rig.photograph(0, kFlat, pattern(99), 3));
        const StereoFrame strangers = measurer.measure(other, a.right);
        QVERIFY(!strangers.problem.isEmpty());
        QCOMPARE(strangers.measured, 0);

        StereoMeasurer never(m_rig.c, points);
        never.setReference(m_dir.filePath("none.png"), a.right);
        QVERIFY(never.measure(a.left, a.right).problem.contains("none.png"));
        StereoMeasurer two(m_rig.c, {{300, 300}, {400, 300}});
        two.setReference(a.left, a.right);
        QVERIFY(two.measure(a.left, a.right).problem.contains("axes"));
    }

    // Real photographs of a loaded specimen, with the engine authors' answer.
    // ⚑ The left photograph differs a little everywhere, and should: they let a
    // patch there stretch and shear only, and we let it bend too. Solved their
    // way from here, theirs came back to 0.0001 px (checked 2026-12-24).
    void a_published_test_gives_the_published_movement()
    {
        const QString folder = QStringLiteral(SURVIEW_ENGINE_SOURCE "/examples/3d_dic/");
        QFile file(folder + "GT4-0273_0_epipolar_sift_r16.csv");
        if (!file.open(QIODevice::ReadOnly))
            QSKIP("The engine's examples are not here.");
        QVector<QPoint> points;
        QVector<QList<double>> theirs;
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (int i = 1; i < lines.size(); i += 7) {
            QList<double> v;
            for (const QByteArray &one : lines.at(i).split(','))
                v << one.toDouble();
            if (v.size() < 20)
                continue;
            points << QPoint(int(v[0]), int(v[1]));
            theirs << v;            // t1_x is 10, t2_x is 12, tar_x is 17
        }
        QVERIFY(points.size() > 1400);
        StereoMeasurer measurer(published(), points);
        measurer.setReference(folder + "GT4-0000_0.tif", folder + "GT4-0000_1.tif");
        const StereoFrame frame = measurer.measure(folder + "GT4-0273_0.tif", folder + "GT4-0273_1.tif");
        QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
        std::vector<double> inLeft, inRight, inSpace;
        for (int i = 0; i < points.size(); i++) {
            const StereoMovement &p = frame.points.at(i);
            if (!p.isMeasured())
                continue;
            const QList<double> &v = theirs.at(i);
            inLeft.push_back(std::hypot(p.left.x() - v[10], p.left.y() - v[11]));
            inRight.push_back(std::hypot(p.right.x() - v[12], p.right.y() - v[13]));
            inSpace.push_back(std::hypot(p.place.x - v[17], p.place.y - v[18], p.place.z - v[19]));
        }
        const auto report = [](const char *what, std::vector<double> v) {
            std::sort(v.begin(), v.end());
            qInfo("%s: half within %.5f, 99%% within %.5f, worst %.5f", what, v[v.size() / 2], v[v.size() * 99 / 100],
                  v.back());
            return v[v.size() * 99 / 100];
        };
        qInfo("%d of %d", frame.measured, int(points.size()));
        QVERIFY(report("left, px", inLeft) < 0.2);
        // theirs are read with a cubic spline, and 0.0002 px off ours while ours were too
        QVERIFY(report("right, px", inRight) < 0.02);
        QVERIFY(report("place, mm", inSpace) < 0.02);
        QVERIFY(frame.measured > 0.99 * points.size());
    }

    // A stain some 10 mm across that took up to half the light, seen by both cameras.
    void light_that_changed_within_the_patches_is_followed_in_both_photographs()
    {
        Surface after = kFlat;
        after.middle += cv::Vec3d(0.6, -0.4, 0.5);
        after.stretchY = 0.004;
        const Pair a = take("clean", kFlat);
        m_drawing = pattern();
        for (int y = 0; y < m_drawing.rows; y++)
            for (int x = 0; x < m_drawing.cols; x++) {
                const double much = 0.5 + 0.5 * std::sin(x / kPxPerMm / 1.9 + 1) * std::sin(y / kPxPerMm / 2.3);
                m_drawing.at<uchar>(y, x) = cv::saturate_cast<uchar>(m_drawing.at<uchar>(y, x) * (1 - 0.5 * much));
            }
        const Pair b = take("stained", after);
        m_drawing = pattern();
        double rms[2][3], stated[2][3];
        for (int follow = 0; follow < 2; follow++) {
            StereoMatchSettings settings = wide(StrainMeasure::Cauchy);
            settings.leaveOutChanged = true;
            settings.followLight = follow == 1;
            StereoMeasurer measurer(m_rig.c, grid(60, 24), settings);
            QVERIFY(measurer.setReference(a.left, a.right).problem.isEmpty());
            const StereoFrame frame = measurer.measure(b.left, b.right);
            QVERIFY2(frame.problem.isEmpty(), qPrintable(frame.problem));
            QVERIFY(movementError(measurer, frame, kFlat, after, rms[follow], stated[follow]) > 0.95 * measurer.reference().matched);
            QVERIFY(follow ? frame.changedLight > 0.9 : frame.changedLight == 0.0);
        }
        const QByteArray said = QStringLiteral("%1 %2 %3 mm off, followed %4 %5 %6").arg(rms[0][0]).arg(rms[0][1]).arg(rms[0][2])
                                    .arg(rms[1][0]).arg(rms[1][1]).arg(rms[1][2]).toUtf8();
        qInfo() << said.constData();
        QVERIFY2(rms[1][0] < rms[0][0] / 2 && rms[1][1] < rms[0][1] / 3 && rms[1][2] < 1.1 * rms[0][2], said);
    }
};

QTEST_GUILESS_MAIN(TestStereoMeasure)
#include "test_stereo_measure.moc"
