// One camera carried around a specimen: where it stood, and where the specimen's points are.
// On places worked out from known numbers, with noise added.
//
// NEGATIVE CHECKS (2026-12-26), ten, each red: a point's uncertainty from the matching only, or
// without the lens; a dot taken to be as sure as a point; the unknowns not counted for that; two
// numbers of the lens changed about; the lens not undone; the mismatch added up over the rounds; the
// specimen's points kept out; two photographs, or a few dots, let through. Not caught: a point
// from one photograph, which gives no number anyway.
// And five on the drift (2026-12-27), each red: the board's say on the cameras, or the lens, left out;
// a point's own place not taken out; its turn the wrong way about; the last photograph not at the end.
// And six on the markers (2026-12-27), each red: used for the start only; their corners numbered as the specimen's
// points are, or handed out among them; one marker enough, or one seen from one place; taken to be surer than
// they are. Not caught, for it is only a start: the lens left out where the markers place a photograph.
#include "core/ViewNetwork.h"

#include <QtTest>

#include <opencv2/calib3d.hpp>

#include <Eigen/Dense>

#include <random>

namespace {

const QSize kPicture(4000, 3000);
const cv::Matx33d kCamera(5200, 0, 2031, 0, 5190, 1478, 0, 0, 1);
const cv::Vec4d kLens(-0.08, 0.11, 0.0004, -0.0006);

struct Made
{
    QVector<std::array<double, 3>> board;
    QVector<BoardView> views;
    std::vector<cv::Vec3d> turn, shift;
    std::vector<cv::Point3d> points;
    QVector<Sight> sights;
};

// A board of 11 by 8 dots, 12 mm apart, with a curved specimen beside it; the camera about 700 mm
// away on an arc of 70 degrees, high and low in turn.
Made make(int seed, int places = 8, double dotNoise = 0.05, double noise = 0.02, cv::Vec3d moved = {}, double arc = 70,
          cv::Vec3d drift = {}, bool back = false)
{
    std::mt19937 any{unsigned(seed)};
    std::normal_distribution<double> n(0, 1);
    Made m;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 11; c++)
            m.board.append({c * 12.0, r * 12.0, 0});
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 7; j++) {
            const double a = (j - 3) * 0.22;
            m.points.push_back(cv::Point3d(-60 + 40 * std::sin(a), -10 + 14 * i, 25 - 40 * std::cos(a)) + cv::Point3d(moved));
        }
    const cv::Vec3d middle(25, 45, 0);
    for (int v = 0; v < places; v++) {
        const int w = back && v == places - 1 ? 0 : v;      // the first place once more, at the end
        const double side = (places == 1 ? 0 : double(w) / (places - 1) - 0.5) * arc * M_PI / 180, up = (w % 2 ? 14 : -11) * M_PI / 180;
        const cv::Vec3d stood = middle + (700 + 25 * (w % 3)) * cv::Vec3d(std::sin(side) * std::cos(up), std::sin(up), -std::cos(side) * std::cos(up));
        const cv::Vec3d z = cv::normalize(middle - stood), x = cv::normalize(cv::Vec3d(0, 1, 0).cross(z)), y = z.cross(x);
        const cv::Matx33d r(x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]);
        cv::Vec3d turn;
        cv::Rodrigues(r, turn);
        m.turn.push_back(turn);
        m.shift.push_back(-(r * stood));
        std::vector<cv::Point3d> all;
        for (const auto &p : m.board)
            all.push_back({p[0], p[1], p[2]});
        for (const cv::Point3d &p : m.points)
            all.push_back(p + cv::Point3d(drift * (places == 1 ? 0 : double(v) / (places - 1) - 0.5)));
        std::vector<cv::Point2d> at;
        cv::projectPoints(all, turn, m.shift.back(), kCamera, kLens, at);
        BoardView view;
        for (int i = 0; i < int(at.size()); i++) {
            const bool dot = i < m.board.size();
            const QPointF place(at[size_t(i)].x + n(any) * (dot ? dotNoise : noise), at[size_t(i)].y + n(any) * (dot ? dotNoise : noise));
            if (dot) {
                view.dots << i;
                view.places << place;
            } else {
                m.sights.append({v, i - int(m.board.size()), place, noise});
            }
        }
        m.views << view;
    }
    return m;
}

// A column 80 mm thick, photographed from all round, a board on one side of it and code markers round it. A board, a
// marker or a point is in a photograph when it faces the camera, more or less.
struct Round : Made
{
    QVector<FixedMarker> markers;
    QVector<std::array<cv::Point3d, 4>> corners;    // of each
};
Round allRound(int seed, int places = 16, int marks = 12, double dotNoise = 0.05, double noise = 0.02)
{
    std::mt19937 any{unsigned(seed)};
    std::normal_distribution<double> n(0, 1);
    Round m;
    const cv::Vec3d middle(60, 42, 60);
    const auto outward = [](double a) { return cv::Vec3d(std::sin(a), 0, -std::cos(a)); };
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 11; c++)
            m.board.append({c * 12.0, r * 12.0, 0});
    std::vector<cv::Vec3d> facing;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 24; j++) {
            facing.push_back(outward(j * CV_PI / 12));
            m.points.push_back(cv::Point3d(middle + 40 * facing.back() + cv::Vec3d(0, 20.0 * i - 30, 0)));
        }
    std::vector<cv::Vec3d> markerFacing;
    for (int k = 0; k < marks; k++) {
        const cv::Vec3d out = outward((k + 0.4) * 2 * CV_PI / marks), along = cv::Vec3d(0, 1, 0).cross(out);
        const cv::Vec3d at = middle + 85 * out + cv::Vec3d(0, k % 2 ? 60 : -60, 0);
        const cv::Vec3d x = 10 * along, y(0, 10, 0);
        m.corners.append({cv::Point3d(at - x - y), cv::Point3d(at + x - y), cv::Point3d(at + x + y), cv::Point3d(at - x + y)});
        markerFacing.push_back(out);
    }
    for (int v = 0; v < places; v++) {
        const double a = v * 2 * CV_PI / places, up = (v % 2 ? 14 : -11) * CV_PI / 180;
        const cv::Vec3d from = outward(a) * std::cos(up) + cv::Vec3d(0, std::sin(up), 0), stood = middle + (700 + 25 * (v % 3)) * from;
        const cv::Vec3d z = cv::normalize(middle - stood), x = cv::normalize(cv::Vec3d(0, 1, 0).cross(z)), y = z.cross(x);
        const cv::Matx33d r(x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]);
        cv::Vec3d turn;
        cv::Rodrigues(r, turn);
        m.turn.push_back(turn);
        m.shift.push_back(-(r * stood));
        const auto shown = [&](const cv::Point3d &p, double off) {
            std::vector<cv::Point2d> at;
            cv::projectPoints(std::vector<cv::Point3d>{p}, turn, m.shift.back(), kCamera, kLens, at);
            return QPointF(at[0].x + off * n(any), at[0].y + off * n(any));
        };
        BoardView view;
        if (from.dot(outward(0)) > 0.45)
            for (int i = 0; i < m.board.size(); i++) {
                view.dots << i;
                view.places << shown({m.board[i][0], m.board[i][1], m.board[i][2]}, dotNoise);
            }
        m.views << view;
        for (int p = 0; p < int(m.points.size()); p++)
            if (from.dot(facing[size_t(p)]) > 0.45)
                m.sights.append({v, p, shown(m.points[size_t(p)], noise), 0.02});
        for (int k = 0; k < marks; k++)
            if (from.dot(markerFacing[size_t(k)]) > 0.45) {
                FixedMarker f;
                f.view = v;
                f.number = 10 + k;
                f.sigma = 0.05;
                for (size_t c = 0; c < 4; c++)
                    f.corner[c] = shown(m.corners[k][c], dotNoise);
                m.markers << f;
            }
    }
    return m;
}

// mm, rms over all points and directions; and against what was said of them, which should be 1
struct Off { double rms = 0, said = 0; };
Off off(const Made &m, const QVector<SpacePoint> &found)
{
    Off o;
    for (size_t i = 0; i < m.points.size(); i++) {
        const SpacePoint &p = found.at(qsizetype(i));
        const double d[3] = {p.x - m.points[i].x, p.y - m.points[i].y, p.z - m.points[i].z};
        const double s[3] = {p.sigmaX(), p.sigmaY(), p.sigmaZ()};
        for (int k = 0; k < 3; k++) {
            o.rms += d[k] * d[k];
            o.said += d[k] * d[k] / (s[k] * s[k]);
        }
    }
    o.rms = std::sqrt(o.rms / double(3 * m.points.size()));
    o.said = std::sqrt(o.said / double(3 * m.points.size()));
    return o;
}

QVector<SpacePoint> located(const Made &m, const ViewNetwork &n)
{
    QVector<SpacePoint> all;
    for (int p = 0; p < int(m.points.size()); p++) {
        QVector<Sight> its;
        for (const Sight &s : m.sights)
            if (s.point == p)
                its << s;
        all << locate(n, its);
    }
    return all;
}

} // namespace

class TestViewNetwork : public QObject
{
    Q_OBJECT

private slots:
    void without_noise_the_camera_and_every_place_come_out_exactly()
    {
        const Made m = make(1, 6, 0, 0);
        QVector<Sight> sights = m.sights;
        for (Sight &s : sights)
            s.sigma = 0.02;
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, sights);
        QVERIFY2(n.isValid(), qPrintable(n.problem));
        QVERIFY(std::abs(n.camera.fx - 5200) < 1e-3 && std::abs(n.camera.cy - 1478) < 1e-3);
        QVERIFY(std::abs(n.camera.k2 - 0.11) < 1e-5 && std::abs(n.camera.p2 + 0.0006) < 1e-7);
        for (int v = 0; v < 6; v++)
            for (size_t i = 0; i < 3; i++)
                QVERIFY(std::abs(n.views.at(v).shift[i] - m.shift[size_t(v)][int(i)]) < 1e-4);
        QVERIFY(off(m, n.points).rms < 1e-5);
    }

    // Over twenty makings: what is said of a point holds all that is uncertain in it, and what
    // locate() says only the matching.
    void what_a_point_may_be_off_by_is_what_it_is_off_by()
    {
        double said = 0, alone = 0, mismatch = 0;
        for (int seed = 0; seed < 20; seed++) {
            const Made m = make(100 + seed);
            const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights);
            QVERIFY2(n.isValid(), qPrintable(n.problem));
            QVERIFY(std::abs(n.dotSigma - 0.05) < 0.005);
            const Off o = off(m, n.points);
            said += o.said * o.said / 20;
            const Off l = off(m, located(m, n));
            alone += l.said * l.said / 20;
            for (const SpacePoint &p : n.points)
                mismatch += p.mismatch * p.mismatch / 20 / double(n.points.size());
        }
        qInfo("off by %.2f of what is said, %.2f of what the matching alone says", std::sqrt(said), std::sqrt(alone));
        QVERIFY(std::sqrt(said) > 0.85 && std::sqrt(said) < 1.15);
        QVERIFY(std::sqrt(alone) > 1.3);
        // 0.02 px each way, of which placing the point takes up a part
        QVERIFY2(std::sqrt(mismatch) > 0.022 && std::sqrt(mismatch) < 0.029, qPrintable(QString::number(std::sqrt(mismatch))));
    }

    void the_specimens_own_points_make_the_cameras_places_better()
    {
        double with = 0, without = 0;
        for (int seed = 0; seed < 10; seed++) {
            const Made m = make(200 + seed);
            with += off(m, solveViews(m.board, kPicture, m.views, m.sights).points).rms / 10;
            without += off(m, located(m, solveViews(m.board, kPicture, m.views))).rms / 10;
        }
        qInfo("%.4f mm with, %.4f mm without", with, without);
        QVERIFY(with < 0.95 * without);
    }

    // Two states from other places, solved in one: the specimen moved and must be seen to have.
    void a_specimen_that_moved_as_a_whole_is_not_taken_for_a_camera_that_did()
    {
        const cv::Vec3d by(0.12, -0.31, 0.05);
        Made m = make(7);
        const Made later = make(8, 7, 0.05, 0.02, by, 62);
        const int points = int(m.points.size());
        for (Sight s : later.sights) {
            s.view += int(m.views.size());
            s.point += points;
            m.sights << s;
        }
        m.views += later.views;
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights);
        QVERIFY2(n.isValid(), qPrintable(n.problem));
        cv::Vec3d mean;
        for (int i = 0; i < points; i++) {
            const SpacePoint &a = n.points.at(i), &b = n.points.at(points + i);
            mean += cv::Vec3d(b.x - a.x, b.y - a.y, b.z - a.z) / points;
        }
        qInfo("moved %.4f %.4f %.4f", mean[0], mean[1], mean[2]);
        QVERIFY(cv::norm(mean - by) < 0.02);
    }

    void a_wrong_match_shows_in_the_mismatch_of_many_views()
    {
        const Made m = make(9);
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights);
        QVector<Sight> its;
        for (const Sight &s : m.sights)
            if (s.point == 30)
                its << s;
        const double right = locate(n, its).mismatch;
        its[3].place += QPointF(3, 0);      // along the row, where two photographs would not see it
        const double wrong = locate(n, its).mismatch;
        QVERIFY2(right < 0.05 && wrong > 0.5, qPrintable(QString("%1 %2").arg(right).arg(wrong)));
    }

    // Loads settle and stands creep: a specimen that moves while it is photographed.
    void a_specimen_that_moved_while_it_was_photographed_is_told_by_how_much()
    {
        const cv::Vec3d by(0.04, -0.03, 0.05);
        const auto over = [](const Made &m) {
            QVector<int> views;
            for (int v = 0; v < m.views.size(); v++)
                views << v;
            return driftOver(solveViews(m.board, kPicture, m.views), views, m.sights);
        };
        double said = 0;
        const int makings = 40;
        for (int seed = 1; seed <= makings; seed++) {
            const Drift d = over(make(seed, 9, 0.05, 0.02, {}, 70, by, true));
            QVERIFY(d.known);
            const Eigen::Vector3d off = d.by - Eigen::Vector3d(by[0], by[1], by[2]);
            said += off.dot(d.spread.ldlt().solve(off)) / 3 / makings;
            if (seed == 1)
                qInfo("found %.4f %.4f %.4f, sure to %.4f %.4f %.4f mm", d.by[0], d.by[1], d.by[2],
                      std::sqrt(d.spread(0, 0)), std::sqrt(d.spread(1, 1)), std::sqrt(d.spread(2, 2)));
        }
        qInfo("off by %.2f of what is said", std::sqrt(said));
        QVERIFY(said > 0.7 && said < 1.35);

        // Without the first place again it is much less sure, and says so.
        const Drift with = over(make(3, 9, 0.05, 0.02, {}, 70, by, true)), without = over(make(3, 9, 0.05, 0.02, {}, 70, by));
        qInfo("sideways sure to %.4f, without the first place again %.4f mm", std::sqrt(with.spread(0, 0)), std::sqrt(without.spread(0, 0)));
        QVERIFY(without.spread(0, 0) > 1.5 * with.spread(0, 0));
        QVERIFY(!driftOver(solveViews(make(3).board, kPicture, make(3).views), {0, 1}, make(3).sights).known);
    }

    void one_photograph_places_nothing_and_a_few_dots_are_refused()
    {
        Made m = make(10);
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights);
        QVERIFY(!locate(n, {m.sights.first()}).isMeasured());
        QVERIFY(solveViews(m.board, kPicture, m.views.mid(0, 2)).problem.contains("three"));
        m.views[4].dots.resize(5);
        m.views[4].places.resize(5);
        QVERIFY(solveViews(m.board, kPicture, m.views).problem.contains("Photograph 5"));
    }

    // From behind, the board is out of sight.
    void without_noise_every_place_all_round_comes_out_exactly()
    {
        const Round m = allRound(1, 16, 12, 0, 0);
        int without = 0;
        for (const BoardView &v : m.views)
            without += v.dots.isEmpty();
        QVERIFY(without >= 8);
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights, m.markers);
        QVERIFY2(n.isValid(), qPrintable(n.problem));
        QCOMPARE(n.points.size(), qsizetype(m.points.size()));      // the markers' corners are not among them
        for (int v = 0; v < 16; v++)
            for (size_t i = 0; i < 3; i++)
                QVERIFY(std::abs(n.views.at(v).shift[i] - m.shift[size_t(v)][int(i)]) < 1e-3);
        QVERIFY(off(m, n.points).rms < 1e-4);
    }

    void all_round_a_point_is_off_by_what_is_said_of_it_on_the_far_side_too()
    {
        double said = 0, front = 0, back = 0;
        const int makings = 12;
        for (int seed = 0; seed < makings; seed++) {
            const Round m = allRound(300 + seed);
            const ViewNetwork n = solveViews(m.board, kPicture, m.views, m.sights, m.markers);
            QVERIFY2(n.isValid(), qPrintable(n.problem));
            const Off o = off(m, n.points);
            said += o.said * o.said / makings;
            for (int i = 0; i < int(m.points.size()); i++) {
                const SpacePoint &p = n.points.at(i);
                const cv::Vec3d d(p.x - m.points[size_t(i)].x, p.y - m.points[size_t(i)].y, p.z - m.points[size_t(i)].z);
                (m.points[size_t(i)].z < 60 ? front : back) += d.dot(d) / 3;
            }
        }
        const double many = makings * 48.0;
        qInfo("off by %.2f of what is said; %.4f mm on the board's side, %.4f on the far one", std::sqrt(said), std::sqrt(front / many), std::sqrt(back / many));
        QVERIFY(std::sqrt(said) > 0.8 && std::sqrt(said) < 1.2);
        QVERIFY(std::sqrt(back / many) < 0.05);
    }

    // The solution without the specimen is what tells whether it moved while it was photographed.
    void the_markers_hold_the_far_photographs_without_the_specimens_points()
    {
        const Round m = allRound(7);
        const ViewNetwork n = solveViews(m.board, kPicture, m.views, {}, m.markers);
        QVERIFY2(n.isValid(), qPrintable(n.problem));
        const Off o = off(m, located(m, n));
        qInfo("%.4f mm", o.rms);
        QVERIFY(o.rms < 0.05);
        // photograph 9 is the farthest round; how sure its place is, mm
        for (int i = 3; i < 6; i++) {
            const double sure = std::sqrt(n.spread(8 + 6 * 8 + i, 8 + 6 * 8 + i));
            QVERIFY2(sure > 0.005 && sure < 1, qPrintable(QString::number(sure)));
        }
    }

    void a_marker_seen_from_one_place_only_places_no_other_photograph()
    {
        BoardView board;
        for (int i = 0; i < 20; i++) {
            board.dots << i;
            board.places << QPointF();
        }
        const auto in = [](int view, int number) { FixedMarker m; m.view = view; m.number = number; return m; };
        const QVector<BoardView> views{board, board, board, {}};
        QCOMPARE(outOfReach(views, {in(0, 1), in(0, 2), in(3, 1), in(3, 2)}), QVector<int>{3});
        QVERIFY(outOfReach(views, {in(0, 1), in(0, 2), in(1, 1), in(1, 2), in(3, 1), in(3, 2)}).isEmpty());
    }

    void a_photograph_nothing_places_is_named()
    {
        Round m = allRound(5);
        QVERIFY(outOfReach(m.views, m.markers).isEmpty());
        QVERIFY(!outOfReach(m.views, {}).isEmpty());
        // the far one shows a single marker that others know
        int kept = 0;
        QVector<FixedMarker> fewer;
        for (const FixedMarker &f : m.markers)
            if (f.view != 8 || kept++ == 0)
                fewer << f;
        QCOMPARE(outOfReach(m.views, fewer), QVector<int>{8});
        QVERIFY(solveViews(m.board, kPicture, m.views, m.sights, fewer).problem.contains("Photograph 9"));
    }

    // From nearly one place, how far away anything is goes with the focal length.
    void places_close_together_are_told_by_the_uncertainty()
    {
        const Made wide = make(11), narrow = make(11, 8, 0.05, 0.02, {}, 4);
        const ViewNetwork a = solveViews(wide.board, kPicture, wide.views, wide.sights);
        const ViewNetwork b = solveViews(narrow.board, kPicture, narrow.views, narrow.sights);
        QVERIFY(a.isValid());
        if (b.isValid())
            QVERIFY2(b.cameraUncertainty.fx > 2 * a.cameraUncertainty.fx, qPrintable(QString("%1 %2").arg(a.cameraUncertainty.fx).arg(b.cameraUncertainty.fx)));
    }
};

QTEST_GUILESS_MAIN(TestViewNetwork)
#include "test_view_network.moc"
