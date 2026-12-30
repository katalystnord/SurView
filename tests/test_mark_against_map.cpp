// The strain between separate marks held against the full map (core/MarkAgainstMap.h): on maps written down exactly, and
// on photographs of a speckled specimen with dots stuck to it, measured both ways.
//
// NEGATIVE CHECKS (2026-12-30), each red: the camera left in the map, or taken out twice; a map across sessions held against
// marks with the camera in; other cameras not refused; a hole read as no movement; movement or uncertainty along the
// wrong axes; the noise of one photograph; differing too readily, or never; a mark named that has a triangle that agrees.
// Not caught, and harmless: a lost mark read from the map all the same, since the marks have no strain there.
// In the window (test_marks_window.cpp), red: the difference not shown; maps that come later not looked at; a table without them.
#include "core/Correlation.h"
#include "core/MarkAgainstMap.h"

#include "speckle_photos.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QtTest>

#include <functional>

class TestMarkAgainstMap : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    using Way = std::function<QPointF(QPointF)>;

    static QVector<Mark> marks()
    {
        QVector<Mark> all;
        const QPointF at[] = {{60, 63}, {207, 48}, {352, 71}, {72, 181}, {211, 170}, {341, 188}, {53, 291}, {198, 302}, {361, 285}};
        for (const QPointF &p : at) {
            Mark mark;
            mark.name = nextMarkName(all);
            mark.at = p;
            mark.radius = 8;
            all.append(mark);
        }
        return all;
    }
    // Bent, so that the strain is not the same anywhere.
    static QPointF bent(QPointF p)
    {
        const double x = p.x() - 210, y = p.y() - 180;
        return {1.3 + 0.012 * x - 0.02 * y + 2e-5 * x * x, -0.7 + 0.03 * x - 0.007 * y + 3e-5 * x * y};
    }
    static CorrelationResult mapOf(const Way &way, float error = 0.01f)
    {
        CorrelationResult map;
        map.originX = 20, map.originY = 20, map.step = 5, map.gridColumns = 77, map.gridRows = 65;
        for (int row = 0; row < map.gridRows; row++)
            for (int column = 0; column < map.gridColumns; column++) {
                CorrelationPoint p;
                p.gridIndex = row * map.gridColumns + column;
                p.x = float(20 + 5 * column), p.y = float(20 + 5 * row);
                const QPointF by = way({p.x, p.y});
                p.u = float(by.x()), p.v = float(by.y());
                p.converged = true;
                p.expectedError = error;
                map.points.append(p);
            }
        return map;
    }
    static MarkFrame followed(const QVector<Mark> &all, const Way &way, const Way &camera = {})
    {
        MarkFrame frame;
        for (const Mark &mark : all) {
            MarkReading r;
            r.found = true;
            r.noise = 0.005;
            r.moved = way(mark.at);
            r.at = mark.at + r.moved + (camera ? camera(mark.at) : QPointF());
            frame.readings.append(r);
        }
        frame.cameraOut = bool(camera);
        return frame;
    }
    static double farthest(const QVector<MarkStrain> &a, const QVector<MarkStrain> &b)
    {
        double most = a.size() == b.size() && !a.isEmpty() ? 0 : 1e9;
        for (int t = 0; t < a.size() && t < b.size(); t++) {
            const MarkStrain off = strainDifference(a.at(t), b.at(t));
            most = off.measured() ? std::max({most, std::abs(off.exx), std::abs(off.eyy), std::abs(off.exy), std::abs(off.largest)}) : 1e9;
        }
        return most;
    }

private slots:
    void where_both_are_right_they_agree_however_the_strain_varies_in_between()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        const MarkFrame frame = followed(all, bent), on = marksOnMap(all, frame, mapOf(bent));
        QVERIFY2(on.problem.isEmpty(), qPrintable(on.problem));
        const auto a = markStrains(all, triangles, frame), b = markStrains(all, triangles, on);
        QVERIFY2(farthest(a, b) < 2e-5, qPrintable(QString::number(farthest(a, b))));
        // what the map states of a movement is not made larger or smaller on the way
        QVERIFY(std::abs(on.readings.first().noise * std::sqrt(2.0) - 0.01) < 1e-6);
        const MapStrains map{{b}, {QString()}};
        QVERIFY(map.any());
        const QString said = markAgainstMapReport(all, triangles, {a}, map);
        QVERIFY2(said.contains("8 triangles of photograph 1") && said.contains("Nowhere"), qPrintable(said));
    }

    void a_mark_that_went_wrong_is_named()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        MarkFrame frame = followed(all, bent);
        frame.readings[2].moved += QPointF(0.4, -1.1);
        const auto a = markStrains(all, triangles, frame), b = markStrains(all, triangles, marksOnMap(all, frame, mapOf(bent)));
        int apart = 0;
        for (int t = 0; t < a.size(); t++) {
            const MarkTriangle &c = triangles.all.at(t);
            const bool of = c[0] == 2 || c[1] == 2 || c[2] == 2;
            QCOMPARE(strainsApart(a.at(t), b.at(t)), of);
            apart += of;
        }
        QVERIFY(apart > 0);
        const QString said = markAgainstMapReport(all, triangles, {a}, {{b}, {QString()}});
        QVERIFY2(said.contains(QStringLiteral("In %1 of them").arg(apart)) && said.endsWith("They are all the triangles that M3 is a corner of, and no others."), qPrintable(said));
    }

    // A camera that came nearer and turned stretches both, and is taken out of the marks alone.
    void a_camera_taken_out_of_the_marks_is_taken_out_of_the_map_as_well()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        const Way camera = [](QPointF p) { return QPointF(4 + 0.01 * p.x() - 0.02 * p.y(), -3 + 0.02 * p.x() + 0.01 * p.y()); };
        const Way seen = [&](QPointF p) { return bent(p) + camera(p); };
        const MarkFrame frame = followed(all, bent, camera);
        const auto a = markStrains(all, triangles, frame);
        const double off = farthest(a, markStrains(all, triangles, marksOnMap(all, frame, mapOf(seen))));
        QVERIFY2(off < 2e-5, qPrintable(QString::number(off)));
        // a map measured across sessions has it out already
        CorrelationResult aligned = mapOf(bent);
        aligned.alignment.fittedOn = SessionAlignmentRecord::Ground;
        QVERIFY(farthest(a, markStrains(all, triangles, marksOnMap(all, frame, aligned))) < 2e-5);
        // and marks that have it in cannot be held against that
        const MarkFrame raw = followed(all, seen);
        const MarkFrame on = marksOnMap(all, raw, aligned);
        QVERIFY(on.problem.contains("stand still"));
        const QString said = markAgainstMapReport(all, triangles, {markStrains(all, triangles, raw)}, {{markStrains(all, triangles, on)}, {on.problem}});
        QVERIFY2(said.startsWith("Not held against the full map: the camera's movement"), qPrintable(said));
    }

    void where_the_map_has_a_hole_or_a_mark_was_lost_nothing_is_compared()
    {
        const QVector<Mark> all = marks();
        const MarkTriangles triangles = markTriangles(all);
        CorrelationResult map = mapOf(bent);
        for (CorrelationPoint &p : map.points)
            if (std::hypot(p.x - 211, p.y - 170) < 12)
                p.converged = false;
        MarkFrame frame = followed(all, bent);
        frame.readings[0].found = false;
        const MarkFrame on = marksOnMap(all, frame, map);
        const auto a = markStrains(all, triangles, frame), b = markStrains(all, triangles, on);
        int compared = 0;
        for (int t = 0; t < a.size(); t++) {
            const MarkTriangle &c = triangles.all.at(t);
            const bool hole = std::count(c.begin(), c.end(), 4) || std::count(c.begin(), c.end(), 0);
            QCOMPARE(strainDifference(a.at(t), b.at(t)).measured(), !hole);
            QVERIFY(!hole || !strainsApart(a.at(t), b.at(t)));
            compared += !hole;
        }
        const QString said = markAgainstMapReport(all, triangles, {a}, {{b}, {QString()}});
        QVERIFY2(said.contains(compared > 1 ? QStringLiteral("in %1 triangles").arg(compared) : compared ? QStringLiteral("in one triangle") : QStringLiteral("no triangle")), qPrintable(said));
        QCOMPARE(markAgainstMapReport(all, triangles, {a}, {{{}}, {QString()}}), QString());
    }

    void with_two_cameras_it_is_in_space_and_along_the_axes_of_the_marks()
    {
        const QVector<Mark> all = marks();
        CorrelationResult map = mapOf(bent);
        map.twoCameras.used = true;
        MarkPairs pairs;
        // the specimen's axes lie turned a quarter from those of the marks
        const double mx[3] = {1, 0, 0}, my[3] = {0, -1, 0}, z[3] = {0, 0, -1}, sx[3] = {0, 1, 0}, sy[3] = {1, 0, 0};
        for (int k = 0; k < 3; k++) {
            pairs.axes.x[k] = mx[k], pairs.axes.y[k] = my[k], pairs.axes.z[k] = z[k];
            map.twoCameras.axes.x[k] = sx[k], map.twoCameras.axes.y[k] = sy[k], map.twoCameras.axes.z[k] = z[k];
        }
        const auto place = [](QPointF p) { return SpacePoint{0.1 * p.x(), 0.1 * p.y(), 400 + 0.02 * p.x()}; };
        const auto by = [](QPointF p) { const QPointF b = bent(p); return std::array<double, 3>{0.1 * b.x(), 0.1 * b.y(), 0.3 + 1e-3 * p.y()}; };
        for (CorrelationPoint &p : map.points) {
            const SpacePoint at = place({p.x, p.y});
            const auto d = by({p.x, p.y});
            p.space.located = p.space.measured = true;
            p.space.x = float(at.x), p.space.y = float(at.y), p.space.z = float(at.z);
            p.space.dx = float(d[1]), p.space.dy = float(d[0]), p.space.dz = float(-d[2]);
            p.space.errorX = 0.003f, p.space.errorY = 0.001f, p.space.errorZ = 0.009f;
        }
        MarkFrame frame;
        frame.twoCameras = true;
        for (const Mark &mark : all) {
            MarkReading r;
            r.found = true;
            r.from = place(mark.at);
            const auto d = by(mark.at);
            r.place = {r.from.x + d[0], r.from.y + d[1], r.from.z + d[2]};
            for (double &c : r.from.covariance) c = 0;
            for (double &c : r.place.covariance) c = 0;
            pairs.place.append(r.from);
            frame.readings.append(r);
        }
        const MarkTriangles triangles = markTriangles(all, &pairs);
        const MarkFrame on = marksOnMap(all, frame, map);
        QVERIFY2(on.problem.isEmpty(), qPrintable(on.problem));
        const double off = farthest(markStrains(all, triangles, frame, &pairs), markStrains(all, triangles, on, &pairs));
        QVERIFY2(off < 5e-5, qPrintable(QString::number(off)));
        const SpacePoint sure = pairs.axes.place(on.readings.first().place);
        QVERIFY(std::abs(sure.sigmaX() * std::sqrt(2.0) - 0.001) < 1e-6 && std::abs(sure.sigmaY() * std::sqrt(2.0) - 0.003) < 1e-6
                && std::abs(sure.sigmaZ() * std::sqrt(2.0) - 0.009) < 1e-6);
        // one camera's map says nothing of marks in space
        QVERIFY(!marksOnMap(all, frame, mapOf(bent)).problem.isEmpty());
        QVERIFY(!marksOnMap(all, followed(all, bent), map).problem.isEmpty());
    }

    // Dots on white stickers, on the speckled specimen itself; both read from the same photographs.
    void on_photographs_the_two_agree_and_a_sticker_that_slipped_is_found()
    {
        const QVector<Mark> all = marks();
        int triangle = 0, falsely = 0, slipped = 0;
        for (unsigned seed : {3u, 7u, 12u, 20u}) {
            const auto speckles = speckle_photos::pattern(seed);
            const auto stuck = [&](cv::Mat picture, bool after, bool slip) {
                cv::Mat fine;
                cv::resize(picture, fine, {}, 4, 4, cv::INTER_CUBIC);
                for (int i = 0; i < all.size(); i++) {
                    cv::Point2d at(all.at(i).at.x(), all.at(i).at.y());
                    if (after)
                        at = speckle_photos::moved(at.x, at.y);
                    if (after && slip && i == 5)
                        at += cv::Point2d(-0.6, 0.9);
                    // a pixel's middle is where its number says, four times as fine
                    const cv::Point c(cvRound((at.x * 4 + 1.5) * 1024), cvRound((at.y * 4 + 1.5) * 1024));
                    cv::circle(fine, c, 14 * 4 * 1024, 215, cv::FILLED, cv::LINE_AA, 10);
                    cv::circle(fine, c, 8 * 4 * 1024, 45, cv::FILLED, cv::LINE_AA, 10);
                }
                cv::Mat out;
                cv::resize(fine, out, picture.size(), 0, 0, cv::INTER_AREA);
                return out;
            };
            const QString a = m_dir.filePath(QStringLiteral("a.png"));
            cv::imwrite(a.toStdString(), stuck(speckle_photos::drawn(speckles, false, seed + 1), false, false));
            for (bool slip : {false, true}) {
                const QString b = m_dir.filePath(QStringLiteral("b%1.png").arg(slip));
                cv::imwrite(b.toStdString(), stuck(speckle_photos::drawn(speckles, true, seed + 2), true, slip));
                CorrelationSettings s;
                s.gridStep = 10;
                CorrelationResult map;
                CorrelationRunner runner(s, {}, a, b);
                connect(&runner, &CorrelationRunner::finished, this, [&](const CorrelationResult &r) { map = r; });
                runner.run();
                const MarkPhoto reference(a), photo(b);
                QVector<Mark> found;
                for (const Mark &mark : all) {
                    QString why;
                    found.append(markAt(reference, mark.at, 12, &why));
                    QVERIFY2(found.last().kind == Mark::Dot, qPrintable(why));
                    found.last().name = mark.name;
                }
                const MarkFrame frame = followMarks(reference, found, photo);
                QCOMPARE(frame.found(), 9);
                const MarkTriangles triangles = markTriangles(found);
                const auto x = markStrains(found, triangles, frame), y = markStrains(found, triangles, marksOnMap(found, frame, map));
                const QString said = markAgainstMapReport(found, triangles, {x}, {{y}, {QString()}});
                qInfo("seed %u%s: %s", seed, slip ? ", slipped" : "", qPrintable(said));
                QCOMPARE(said.contains("They are all the triangles that M6 is a corner of, and no others."), slip);
                for (int t = 0; t < x.size(); t++) {
                    const MarkStrain off = strainDifference(x.at(t), y.at(t));
                    QVERIFY(off.measured());
                    const MarkTriangle &c = triangles.all.at(t);
                    if (slip && std::count(c.begin(), c.end(), 5))
                        slipped += strainsApart(x.at(t), y.at(t));
                    else
                        triangle++, falsely += strainsApart(x.at(t), y.at(t));
                }
            }
        }
        qInfo("%d of %d said to differ that do not, %d that do", falsely, triangle, slipped);
        QCOMPARE(falsely, 0);
        QVERIFY(slipped >= 8);
    }
};

QTEST_GUILESS_MAIN(TestMarkAgainstMap)
#include "test_mark_against_map.moc"
