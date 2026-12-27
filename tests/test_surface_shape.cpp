// The measured surface as a solid: where its points stand and what lies
// between them.
//
// NEGATIVE CHECKS (2026-12-24), six, each red: the average movement enlarged
// with the rest; a lost point drawn; a cell kept across a lost corner; corners
// named by their number before the gap; the movement out of the specimen left
// out; the words silent about an enlarged movement. Several sides (2026-12-27), four, each red: a movement shifted
// as a place is; the average taken wrong; a side left in its own axes; the words silent about the sides.

#include "core/Correlation.h"
#include "core/SurfaceShape.h"

#include <QtTest>

namespace {

// 4 by 3 points, 10 px and 2 mm apart; y counts down the picture and up the
// specimen. Carried 5 mm along x, and stretched and bulged a little.
CorrelationResult plate()
{
    CorrelationResult result;
    result.twoCameras.used = true;
    result.gridColumns = 4;
    result.gridRows = 3;
    result.step = 10;
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 4; column++) {
            CorrelationPoint point;
            point.gridIndex = row * 4 + column;
            point.x = 10.f * column;
            point.y = 10.f * row;
            point.converged = true;
            point.space.located = point.space.measured = true;
            point.space.x = 2.f * column - 3;
            point.space.y = 2.f - 2.f * row;
            point.space.z = 0.5f * row;
            point.space.dx = 5 + 0.01f * (column - 1.5f);
            point.space.dz = 0.02f * (row - 1);
            result.points.append(point);
        }
    }
    return result;
}

} // namespace

class TestSurfaceShape : public QObject
{
    Q_OBJECT

private slots:
    void a_point_stands_where_it_moved_to()
    {
        const SurfaceShape shape = surfaceShape(plate());
        QCOMPARE(shape.at.size(), 12);
        QCOMPARE(shape.quads.size(), 6);
        QVERIFY(std::fabs(shape.at.at(11)[0] - (3 + 5.015)) < 1e-5);
        QVERIFY(std::fabs(shape.at.at(11)[1] - (-2)) < 1e-5);
        QVERIFY(std::fabs(shape.at.at(11)[2] - (1 + 0.02)) < 1e-5);
    }

    // Enlarged whole, the 5 mm it was carried would be 500.
    void enlarging_keeps_the_average_movement_as_it_is()
    {
        const SurfaceShape shape = surfaceShape(plate(), 100);
        QVERIFY(std::fabs(shape.at.at(11)[0] - (3 + 5 + 1.5)) < 1e-4);
        QVERIFY(std::fabs(shape.at.at(11)[2] - (1 + 2)) < 1e-4);
        QVERIFY(std::fabs(shape.at.at(0)[0] - (-3 + 5 - 1.5)) < 1e-4);
    }

    // The exported file keeps the cells round a lost point, with no number at
    // it. Drawn, that corner would stand somewhere nobody measured.
    void a_point_not_measured_is_a_hole()
    {
        CorrelationResult result = plate();
        result.points[5].converged = false;
        result.points[5].space.dz = 1000;
        const SurfaceShape shape = surfaceShape(result);
        QCOMPARE(shape.at.size(), 11);
        QCOMPARE(shape.quads.size(), 2);
        QVERIFY(!shape.pointSource.contains(5));
        // The corners still name the right points after the gap.
        for (const FieldMeshQuad &quad : shape.quads)
            QCOMPARE(shape.pointSource.at(quad.c) - shape.pointSource.at(quad.a), 5);
        QVERIFY(std::fabs(shape.at.at(0)[2]) < 0.03);
        QVERIFY(surfaceNote(result, shape, 1).contains("1 of 12"));
    }

    // The far side of a specimen: its z the other way, its y with it, 40 mm behind.
    void sides_stand_where_they_are_to_the_first_and_are_enlarged_about_one_average()
    {
        CorrelationResult front = plate(), back = plate();
        front.twoCameras.sides = back.twoCameras.sides = 2;
        back.twoCameras.side = 1;
        back.twoCameras.toFirst = {1, 0, 0, 0, -1, 0, 0, 0, -1, 7, 1, -40};
        const QVector<SurfaceShape> shapes = surfaceShapes({front, back}, 1);
        QCOMPARE(shapes.size(), 2);
        QCOMPARE(shapes.at(0).at, surfaceShape(front).at);
        QVERIFY(std::fabs(shapes.at(1).at.at(11)[0] - (3 + 5.015 + 7)) < 1e-5);
        QVERIFY(std::fabs(shapes.at(1).at.at(11)[1] - (2 + 1)) < 1e-5);
        QVERIFY(std::fabs(shapes.at(1).at.at(11)[2] - (-1.02 - 40)) < 1e-5);

        // One that is wound tighter only on its back: each about its own average, the two would not part.
        for (CorrelationPoint &point : back.points)
            point.space.dx += 0.2f;
        const QVector<SurfaceShape> enlarged = surfaceShapes({front, back}, 100);
        QVERIFY(std::fabs(enlarged.at(0).at.at(0)[0] - (-3 + 5.1 - 0.115 * 100)) < 1e-3);
        QVERIFY(std::fabs(enlarged.at(1).at.at(0)[0] - (-3 + 7 + 5.1 + 0.085 * 100)) < 1e-3);
        const QString said = surfaceNote({front, back}, shapes, 1);
        QVERIFY(said.contains("2 sides") && said.contains("first side"));
        QVERIFY(!surfaceNote(plate(), shapes.first(), 1).contains("sides"));
    }

    void the_words_say_whether_it_is_the_true_shape()
    {
        const CorrelationResult result = plate();
        const SurfaceShape shape = surfaceShape(result);
        QVERIFY(surfaceNote(result, shape, 1).contains("true size"));
        const QString enlarged = surfaceNote(result, shape, 50);
        QVERIFY(enlarged.contains("NOT its true shape") && enlarged.contains("50 times"));
        CorrelationResult one = result;
        one.twoCameras.used = false;
        QVERIFY(surfaceNote(one, shape, 1).contains("One camera"));
        CorrelationResult none = result;
        for (CorrelationPoint &point : none.points)
            point.converged = false;
        QVERIFY(surfaceShape(none).isEmpty());
        QVERIFY(surfaceNote(none, surfaceShape(none), 1).contains("Too few"));
    }
};

QTEST_GUILESS_MAIN(TestSurfaceShape)
#include "test_surface_shape.moc"
