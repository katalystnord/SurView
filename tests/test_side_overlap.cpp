// How far two sides of a specimen disagree where both show it (core/SideOverlap.h), on made-up places.
//
// NEGATIVE CHECKS (2026-12-27), four, each red: both faces of a sheet taken for one spot; compared beyond the last
// point; the surface laid flat; another part of the specimen compared.
#include "core/SideOverlap.h"

#include <QtTest>

#include <cmath>

namespace {

using Eigen::Vector3d;

// A column of radius 20 about the y axis, seen from `degrees` to 50 either way, on a grid that no other side shares.
MeasuredSide side(double degrees, double grown = 0.0)
{
    MeasuredSide s;
    const double a = degrees * M_PI / 180;
    s.camera = 500 * Vector3d(std::sin(a), 0.1, -std::cos(a));
    s.places.resize(2);
    for (double t = -50 + degrees / 97; t <= 50; t += 5.3)
        for (double y = -20 + degrees / 131; y <= 20; y += 1.9) {
            const double b = a + t * M_PI / 180, r = 20 + grown;
            const Vector3d at(r * std::sin(b), y, -r * std::cos(b));
            s.places[0].push_back(at);
            s.places[1].push_back(at + Vector3d(0.1, 0.004 * y, 0.2));
        }
    return s;
}

// One face of a sheet a millimeter thick.
MeasuredSide face(int which)
{
    MeasuredSide s;
    s.camera = Vector3d(30, 20, which ? 500 : -500);
    s.places.resize(1);
    for (double x = 0; x < 40; x += 2.1)
        for (double y = 0; y < 40; y += 1.9)
            s.places[0].push_back(Vector3d(x + 0.3 * which, y, which ? 0.5 : -0.5));
    return s;
}

} // namespace

class TestSideOverlap : public QObject
{
    Q_OBJECT

private slots:
    void on_a_curved_surface_two_that_agree_are_not_apart()
    {
        const auto both = overlapOf(side(0), side(80));
        QVERIFY(both);
        qInfo("%d points, %.5f mm apart, moved %.5f", both->points, both->apart, both->movedApart.first());
        QVERIFY(both->points > 30 && both->points < 100);
        QVERIFY(both->apart < 2e-3);
        QCOMPARE(both->movedApart.size(), 1);
        QVERIFY(both->movedApart.first() < 1e-6);
    }

    void one_that_lies_farther_out_is_that_far_apart()
    {
        const auto both = overlapOf(side(0), side(80, 0.05));
        QVERIFY(both);
        QVERIFY2(std::fabs(both->apart - 0.05) < 3e-3, qPrintable(QString::number(both->apart)));
    }

    void one_that_moved_otherwise_says_by_how_much()
    {
        MeasuredSide other = side(80);
        for (auto &p : other.places[1])
            *p += Vector3d(0.03, 0, 0.04);
        QVERIFY(std::fabs(overlapOf(side(0), other)->movedApart.first() - 0.05) < 1e-6);
    }

    void sides_that_show_nothing_together_are_not_compared()
    {
        QVERIFY(!overlapOf(side(0), side(180)));
        QVERIFY(!overlapOf(side(0), side(110)));    // they end ten degrees from each other
        QVERIFY(!overlapOf(side(0), MeasuredSide()));
    }

    void the_two_faces_of_a_sheet_are_not_one_spot()
    {
        QVERIFY(!overlapOf(face(0), face(1)));
        QVERIFY(overlapOf(face(0), face(0)));
    }

    void a_part_that_lies_farther_back_is_another_part()
    {
        MeasuredSide back = face(0);
        for (auto &p : back.places[0])
            *p += Vector3d(0.7, 0.4, 30);
        QVERIFY(!overlapOf(face(0), back));
    }

    void a_state_one_of_them_does_not_have_says_nothing()
    {
        MeasuredSide other = side(80);
        for (auto &p : other.places[1])
            p.reset();
        const auto both = overlapOf(side(0), other);
        QVERIFY(both && std::isnan(both->movedApart.first()));
    }
};

QTEST_APPLESS_MAIN(TestSideOverlap)
#include "test_side_overlap.moc"
