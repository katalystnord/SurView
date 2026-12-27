// Whether the board stood still, told by markers beside it (core/BoardStill.h), on places worked out from known
// numbers with noise added. On photographs: tests/test_one_camera.cpp.
//
// NEGATIVE CHECKS (2026-12-27), eight, each red: how badly a marker was read left out; places that do not meet used;
// one corner looked at, not four; markers that went apart, or a single one, taken for a board that moved; one
// knocked marker blamed on the board; two photographs enough; a marker that does not count used. Not noticed: how
// unsure the camera's places are left out, because the marker's own places then meet less well, which covers it.
// Later, red: a marker too badly seen to tell, counted for a board that stood.
#include "core/BoardStill.h"

#include <QtTest>

#include <opencv2/calib3d.hpp>

#include <random>

namespace {

const cv::Matx33d kCamera(5200, 0, 2031, 0, 5190, 1478, 0, 0, 1);
const cv::Vec4d kLens(-0.08, 0.11, 0.0004, -0.0006);

// The middle and how it is turned in its plane, in the table's frame, which is the board's while that stands.
struct Marker { int number; cv::Vec3d at; double turned = 0.3; double worse = 0.0; };

struct Test
{
    ViewNetwork network;
    QVector<int> before, after;
    QVector<MarkerSight> sights;
};

// Two states of seven photographs each, from different places. In the second the board has moved by `by` and
// turned by `turn`, and the markers are where `now` has them.
Test make(int seed, const QVector<Marker> &first, const QVector<Marker> &now, cv::Vec3d by = {}, cv::Vec3d turn = {}, double noise = 0.05, double dotNoise = 0.05)
{
    std::mt19937 any{unsigned(seed)};
    std::normal_distribution<double> n(0, 1);
    Test t;
    QVector<std::array<double, 3>> dots;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 11; c++)
            dots.append({c * 12.0, r * 12.0, 0});
    cv::Matx33d turned;
    cv::Rodrigues(turn, turned);
    QVector<BoardView> views;
    for (int v = 0; v < 14; v++) {
        const bool later = v >= 7;
        (later ? t.after : t.before) << v;
        const double side = (((v % 7) / 6.0 - 0.5) * 60 + (later ? 4 : 0)) * M_PI / 180, up = (v % 2 ? 14 : -11) * M_PI / 180;
        const cv::Vec3d middle(40, 45, 0);
        const cv::Vec3d stood = middle + 700 * cv::Vec3d(std::sin(side) * std::cos(up), std::sin(up), -std::cos(side) * std::cos(up));
        const cv::Vec3d z = cv::normalize(middle - stood), x = cv::normalize(cv::Vec3d(0, 1, 0).cross(z)), y = z.cross(x);
        const cv::Matx33d r(x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]);
        cv::Vec3d about;
        cv::Rodrigues(r, about);
        std::vector<cv::Point3d> all;
        for (const auto &d : dots) {
            const cv::Vec3d p(d[0], d[1], d[2]);
            all.push_back(later ? cv::Point3d(turned * p + by) : cv::Point3d(p));
        }
        for (const Marker &m : later ? now : first)
            for (int c = 0; c < 4; c++) {
                const double a = m.turned + c * M_PI / 2;
                all.push_back(cv::Point3d(m.at + 14 * cv::Vec3d(std::cos(a), std::sin(a), 0)));
            }
        std::vector<cv::Point2d> at;
        cv::projectPoints(all, about, -(r * stood), kCamera, kLens, at);
        BoardView view;
        for (int i = 0; i < dots.size(); i++) {
            view.dots << i;
            view.places << QPointF(at[size_t(i)].x + dotNoise * n(any), at[size_t(i)].y + dotNoise * n(any));
        }
        views << view;
        size_t i = size_t(dots.size());
        for (const Marker &m : later ? now : first) {
            MarkerSight s;
            s.view = v;
            s.marker = m.number;
            for (QPointF &corner : s.corner) {
                const double off = noise + m.worse;
                corner = QPointF(at[i].x + off * n(any), at[i].y + off * n(any));
                i++;
            }
            t.sights << s;
        }
    }
    t.network = solveViews(dots, QSize(4000, 3000), views);
    return t;
}

BoardStill verdict(const Test &t, const std::function<bool(const SpacePoint &)> &counts = {})
{
    return boardAgainstMarkers(t.network, t.before, t.after, t.sights, counts);
}

const Marker kThree{3, {-45, 30, 6}}, kSeven{7, {170, 70, -4}, 1.0}, kNine{9, {60, 130, 12}, 0.1};

Marker shifted(Marker m, cv::Vec3d by)
{
    m.at += by;
    return m;
}

} // namespace

class TestBoardStill : public QObject
{
    Q_OBJECT

private slots:
    void a_board_nobody_touched_stood_still_and_the_uncertainty_is_what_it_is()
    {
        // A false alarm here would have somebody throw a good test away.
        int moved = 0, all = 0;
        double squares = 0;
        for (int seed = 0; seed < 40; seed++) {
            const Test t = make(seed, {kThree, kSeven}, {kThree, kSeven});
            QVERIFY2(t.network.isValid(), qPrintable(t.network.problem));
            const BoardStill b = verdict(t);
            QCOMPARE(b.verdict, BoardStill::Stood);
            QCOMPARE(b.markers.size(), 2);
            for (const MarkerAgainstBoard &m : b.markers) {
                moved += m.moved;
                all++;
                squares += m.by * m.by / (m.sigma * m.sigma);
                QVERIFY(m.sigma > 0.001 && m.sigma < 0.05);
            }
        }
        qInfo("%d of %d called moved; %.2f times the uncertainty said", moved, all, std::sqrt(squares / all));
        QCOMPARE(moved, 0);
        // of the corner that went farthest of four, so more than 1
        QVERIFY(std::sqrt(squares / all) > 0.7 && std::sqrt(squares / all) < 2.5);
    }

    void a_board_that_was_moved_is_told_from_two_markers_by_how_much()
    {
        const BoardStill b = verdict(make(1, {kThree, kSeven}, {kThree, kSeven}, {0.12, -0.09, 0.0}));
        QCOMPARE(b.verdict, BoardStill::Moved);
        QCOMPARE(b.numbers(true), QVector<int>({3, 7}));
        qInfo("%.3f mm, sure to %.3f", b.largest(), b.sure());
        QVERIFY(std::fabs(b.largest() - 0.15) < 0.03);
    }

    // Turned about the marker itself, which then lies where it lay and only looks another way.
    void a_board_turned_about_the_marker_is_noticed()
    {
        const cv::Vec3d turn(0, 0, 0.02);
        cv::Matx33d r;
        cv::Rodrigues(turn, r);
        const BoardStill b = verdict(make(2, {kThree}, {kThree}, kThree.at - r * kThree.at, turn));
        QCOMPARE(b.verdict, BoardStill::BoardOrMarker);
        QVERIFY(std::fabs(b.largest() - 14 * 0.02) < 0.05);

        // and about its first corner, which then is where it was
        const cv::Vec3d corner = kThree.at + 14 * cv::Vec3d(std::cos(kThree.turned), std::sin(kThree.turned), 0);
        const BoardStill c = verdict(make(2, {kThree}, {kThree}, corner - r * corner, turn));
        QCOMPARE(c.verdict, BoardStill::BoardOrMarker);
        QVERIFY(std::fabs(c.largest() - 28 * 0.02) < 0.05);
    }

    // Then how unsure the camera's places are counts for more than how a corner is read, most of all far from it.
    void a_board_read_badly_gives_no_false_alarm()
    {
        const Marker far{5, {-100, 110, 30}};
        double squares = 0;
        for (int seed = 0; seed < 40; seed++) {
            const BoardStill b = verdict(make(seed, {far}, {far}, {}, {}, 0.05, 0.3));
            QCOMPARE(b.verdict, BoardStill::Stood);
            squares += std::pow(b.markers.first().by / b.markers.first().sigma, 2) / 40;
        }
        qInfo("%.2f times the uncertainty said", std::sqrt(squares));
        QVERIFY(std::sqrt(squares) > 0.7 && std::sqrt(squares) < 2.5);
    }

    void one_marker_that_went_does_not_say_which_of_the_two_it_was()
    {
        QCOMPARE(verdict(make(3, {kThree}, {kThree}, {0.2, 0, 0})).verdict, BoardStill::BoardOrMarker);
        QCOMPARE(verdict(make(3, {kThree}, {shifted(kThree, {0.2, 0, 0})})).verdict, BoardStill::BoardOrMarker);
    }

    void a_marker_that_was_knocked_is_named_and_the_others_still_speak_for_the_board()
    {
        const BoardStill b = verdict(make(4, {kThree, kSeven, kNine}, {kThree, shifted(kSeven, {0, 0.4, 0}), kNine}));
        QCOMPARE(b.verdict, BoardStill::Stood);
        QCOMPARE(b.numbers(true), QVector<int>{7});
        QCOMPARE(b.numbers(false), QVector<int>({3, 9}));
        QVERIFY(b.largest() < 0.05);        // of those that stood
    }

    // ⚑ Not shown to have moved is not shown to have stood. Seen from three places close together and read badly, it
    // could not have told, and outvoted the one that could: "the board stood where it did", in 11 of 12.
    void a_marker_too_badly_seen_to_tell_does_not_say_that_the_board_stood()
    {
        Marker poor = kSeven;
        poor.worse = 0.10;
        for (int seed = 0; seed < 12; seed++) {
            for (double by : {0.04, 0.075}) {
                Test t = make(seed, {kThree, poor}, {kThree, poor}, {by, 0, 0});
                t.sights.removeIf([](const MarkerSight &s) { return s.marker == 7 && s.view % 7 > 2; });
                const BoardStill b = verdict(t);
                if (!b.numbers(true).contains(3))
                    continue;           // so little that nothing was seen to move at all
                QVERIFY2(b.verdict != BoardStill::Stood, qPrintable(QString("seed %1, %2 mm").arg(seed).arg(by)));
                QVERIFY(!b.numbers(false).contains(7));
            }
        }
    }

    void markers_that_went_different_ways_do_not_make_a_board_that_moved()
    {
        const BoardStill b = verdict(make(5, {kThree, kSeven}, {shifted(kThree, {0.3, 0, 0}), shifted(kSeven, {-0.3, 0.1, 0})}));
        QCOMPARE(b.verdict, BoardStill::BoardOrMarker);
    }

    void without_a_marker_seen_from_three_places_both_times_nothing_is_claimed()
    {
        QCOMPARE(verdict(make(6, {}, {})).verdict, BoardStill::Unknown);
        QCOMPARE(verdict(make(6, {kThree}, {kSeven})).verdict, BoardStill::Unknown);
        Test t = make(6, {kThree}, {kThree}, {0.3, 0, 0});
        t.sights.removeIf([](const MarkerSight &s) { return s.view >= 9; });
        QCOMPARE(verdict(t).verdict, BoardStill::Unknown);
    }

    void a_marker_that_does_not_count_is_left_out()
    {
        const Test t = make(7, {kThree, kSeven}, {shifted(kThree, {0.4, 0, 0}), kSeven});
        const BoardStill b = verdict(t, [](const SpacePoint &p) { return p.x > 0; });
        QCOMPARE(b.markers.size(), 1);
        QCOMPARE(b.verdict, BoardStill::Stood);
        QCOMPARE(verdict(t, [](const SpacePoint &p) { return p.x < 0; }).verdict, BoardStill::BoardOrMarker);
    }

    // A number read wrong, or two markers alike: its places do not meet.
    void a_marker_whose_places_do_not_meet_is_not_used()
    {
        Test t = make(8, {kThree, kSeven}, {kThree, kSeven});
        for (MarkerSight &s : t.sights)
            if (s.marker == 3 && s.view == 10)
                for (QPointF &c : s.corner)
                    c += QPointF(60, 25);
        const BoardStill b = verdict(t);
        QCOMPARE(b.markers.size(), 1);
        QCOMPARE(b.verdict, BoardStill::Stood);
    }

    // Read worse than usual, a marker is less sure, and no alarm.
    void a_marker_read_badly_is_less_sure_of_it()
    {
        const double good = verdict(make(9, {kThree}, {kThree})).sure();
        for (int seed = 20; seed < 30; seed++) {
            const BoardStill b = verdict(make(seed, {kThree}, {kThree}, {}, {}, 0.4));
            QCOMPARE(b.verdict, BoardStill::Stood);
            QVERIFY(b.sure() > 3 * good);
        }
    }
};

QTEST_GUILESS_MAIN(TestBoardStill)
#include "test_board_still.moc"
