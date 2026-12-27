// 3D from one camera all round a specimen, on photographs worked out ray by ray (tests/view_photos.h): a column
// with a board below its front, code markers fixed all round above and below it, and sixteen places in
// each state, never the same twice. From behind, the board is out of sight.
//
// NEGATIVE CHECKS (2026-12-27), two red: each side chooses its own x; a knocked marker still ties the states. Four
// were not noticed: no marker ties the states (each state's own markers place its photographs as well, here);
// every photograph used for every side (it only takes longer); only the first side's points help place the
// photographs; and a marker behind the specimen taken for one on it, since none here lies behind a point.
// Later the same day, three more red: the cuts of a side not used; a side turned the other way to the first; the
// camera's shift left out of where a side lies. And one red: a side gone on with after a stranger left it two
// photographs. Not noticed: how unsure the camera's places are counted in the strain's error, which here is 5 per
// cent of it.
#include "core/OneCamera.h"
#include "view_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <Eigen/Dense>

#include <QTemporaryDir>
#include <QtTest>

using namespace view_photos;

namespace {

constexpr int kPlaces = 16, kKnocked = 26;
constexpr double kKnockedBy = 0.5;      // mm

Place around(double side, int k)
{
    return place(side, k % 2 ? 11 : -8, 600 + 6 * (k % 3), {0, 25, 430});
}

Eigen::Vector3d vec(const double *v) { return {v[0], v[1], v[2]}; }

} // namespace

class TestOneCameraRound : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Studio m_studio;
    Scene m_before, m_after;
    QVector<Place> m_places;        // of the first state
    OneCameraJob m_job;
    OneCameraResult m_result;

    QString photograph(const Scene &scene, const Place &from, const QString &name)
    {
        const QString path = m_dir.filePath(name + ".png");
        cv::imwrite(path.toStdString(), m_studio.photograph(scene, from, int(qHash(name) % 10000)));
        return path;
    }

    const Place &reference(int side) const { return m_places.at(m_job.sides.at(side).referencePhoto); }

private slots:
    void initTestCase()
    {
        const cv::Vec3d axis(0, 0, 430);
        m_before.halfHeight = 32;
        m_before.specimen.radius = 26;      // the pattern just goes round it
        m_before.specimen.middle = axis - cv::Vec3d(0, 0, 26);
        m_before.boardAt = axis + cv::Vec3d(-32, 48, -46);
        cv::Rodrigues(cv::Vec3d(0.04, -0.06, 0.02), m_before.boardTurn);
        // Facing outward, 30 degrees apart: a ring above, and one below but where the board is. ⚑ None of them
        // upright: an edge along the rows of a made-up photograph is drawn to half a pixel only.
        const auto marker = [&](int number, double degrees, double y, double radius) {
            const double a = degrees * CV_PI / 180;
            cv::Matx33d outward, askew;
            cv::Rodrigues(cv::Vec3d(0, -a, 0), outward);
            cv::Rodrigues(cv::Vec3d(0, 0, (number % 2 ? 1 : -1) * (0.15 + 0.02 * (number % 5))), askew);
            cv::Vec3d turn;
            cv::Rodrigues(outward * askew, turn);
            m_before.markers.push_back({number, axis + cv::Vec3d(radius * std::sin(a), y, -radius * std::cos(a)), turn});
        };
        for (int k = 0; k < 12; k++)
            marker(10 + k, 30 * k + 7, -51, 42);
        for (int k = 0; k < 7; k++)
            marker(30 + k, 90 + 30 * k, 57, 46);
        marker(kKnocked, 195, 76, 46);
        m_after = m_before;
        m_after.specimen.stretchY = 0.004;
        m_after.specimen.middle += cv::Vec3d(0.10, -0.12, 0.15);
        m_after.markers.back().at += cv::Vec3d(kKnockedBy, 0, 0);

        QStringList first, second;
        for (int k = 0; k < kPlaces; k++) {
            m_places.append(around(k * 360.0 / kPlaces, k));
            first.append(photograph(m_before, m_places.last(), QString("first_%1").arg(k)));
            second.append(photograph(m_after, around(k * 360.0 / kPlaces + 5, k + 1), QString("second_%1").arg(k)));
        }
        // And one from behind that shows no marker.
        Scene bare = m_before;
        bare.markers.clear();
        first.append(photograph(bare, around(184, 0), "bare"));
        m_job.board = board();
        m_job.states = {first, second};
        // Four sides, a quarter turn apart, each a little more than its quarter.
        for (int side = 0; side < 4; side++) {
            OneCameraSideJob one;
            one.referencePhoto = side * kPlaces / 4;
            const Place &from = m_places.at(one.referencePhoto);
            const cv::Vec3d stood = -(from.turn.t() * from.shift);
            for (int y = 60; y < kPhoto.height - 60; y += 10)
                for (int x = 300; x < 820; x += 10) {
                    cv::Vec3d was, is;
                    if (!m_studio.moved({x, y}, from, m_before, m_before, was, is))
                        continue;
                    const cv::Vec3d at = from.turn.t() * (was - from.shift);
                    const cv::Vec3d out(at[0] - axis[0], 0, at[2] - axis[2]), to(stood[0] - axis[0], 0, stood[2] - axis[2]);
                    if (std::fabs(at[1]) < 26 && cv::normalize(out).dot(cv::normalize(to)) > std::cos(55 * CV_PI / 180))
                        one.points.append({x, y});
                }
            // A little hole in the third side's region, in the middle of its picture.
            if (side == 2) {
                RegionShape whole, hole;
                whole.kind = RegionShape::Rectangle;
                whole.points = {{0, 0}, {kPhoto.width - 1, kPhoto.height - 1}};
                hole.kind = RegionShape::Ellipse;
                hole.role = RegionShape::Cut;
                const QPoint middle = one.points.at(one.points.size() / 2);
                hole.points = {middle - QPoint(6, 6), middle + QPoint(6, 6)};
                one.cuts.shapes = {whole, hole};
            }
            m_job.sides.append(one);
        }
        if (qEnvironmentVariableIsSet("KEEP_PHOTOS"))
            for (const char *name : {"first_0", "first_5", "first_12", "bare"})
                QFile::copy(m_dir.filePath(QString("%1.png").arg(name)), qEnvironmentVariable("KEEP_PHOTOS") + QString("/%1.png").arg(name));
        QElapsedTimer clock;
        clock.start();
        m_result = measureOneCamera(m_job);
        qInfo("%lld ms", clock.elapsed());
        for (const OneCameraPhoto &p : m_result.photos)
            if (!p.problem.isEmpty())
                qInfo("%s: %s", qPrintable(QFileInfo(p.path).fileName()), qPrintable(p.problem));
        QVERIFY2(m_result.problem.isEmpty(), qPrintable(m_result.problem));
        QCOMPARE(m_result.sides.size(), 4);
    }

    // Against the board, on every side as well as on the one the board is on.
    void every_side_is_where_it_is_and_moved_as_it_did()
    {
        for (int s = 0; s < 4; s++) {
            const OneCameraSide &side = m_result.sides.at(s);
            const QVector<QPoint> &points = m_job.sides.at(s).points;
            const ViewPlace &v = m_result.network.views.at(side.view);
            cv::Matx33d turn;
            cv::Rodrigues(cv::Vec3d(v.turn[0], v.turn[1], v.turn[2]), turn);
            const Place &from = reference(s);
            int n = 0;
            double apart = 0, off = 0, expected = 0, mean[3] = {0, 0, 0};
            for (int i = 0; i < points.size(); i++) {
                cv::Vec3d was, is;
                const SpacePoint &p = side.reference.at(i).place;
                const StereoMovement &m = side.states.first().points.at(i);
                if (!p.isMeasured() || !m.isMeasured() || !m_studio.moved(points.at(i), from, m_before, m_after, was, is))
                    continue;
                const cv::Vec3d found = turn.t() * (cv::Vec3d(p.x, p.y, p.z) - cv::Vec3d(v.shift[0], v.shift[1], v.shift[2]));
                const cv::Vec3d truth = m_before.boardTurn.t() * (from.turn.t() * (was - from.shift) - m_before.boardAt);
                apart += std::pow(cv::norm(found - truth), 2);
                const Eigen::Vector3d by(is[0] - was[0], is[1] - was[1], is[2] - was[2]);
                const double d[3] = {m.movement.x - vec(side.axes.x).dot(by), m.movement.y - vec(side.axes.y).dot(by),
                                     m.movement.z - vec(side.axes.z).dot(by)};
                for (int k = 0; k < 3; k++) {
                    mean[k] += d[k];
                    off += d[k] * d[k] / 3;
                    expected += d[k] * d[k] / m.errors[k == 0 ? 0 : k == 1 ? 3 : 5] / 3;
                }
                n++;
            }
            qInfo("side %d: %d of %d points, place off by %.4f mm, movement by %.4f, mean %.4f %.4f %.4f, %.2f of the expected error, mismatch %.3f px",
                  s + 1, n, int(points.size()), std::sqrt(apart / n), std::sqrt(off / n), mean[0] / n, mean[1] / n, mean[2] / n,
                  std::sqrt(expected / n), side.mismatch);
            QVERIFY(points.size() > 350 && n > 0.95 * points.size());
            QVERIFY(std::sqrt(apart / n) < 0.03);
            QVERIFY(std::sqrt(off / n) < 0.01);
            QVERIFY(std::sqrt(expected / n) > 0.5 && std::sqrt(expected / n) < 1.6);
        }
    }

    // Upright, as the first side's is, though the others would each choose for themselves.
    void x_is_the_same_direction_on_all_sides()
    {
        const auto inScene = [this](int s) {
            const double *x = m_result.sides.at(s).axes.x;
            return reference(s).turn.t() * cv::Vec3d(x[0], x[1], x[2]);
        };
        QVERIFY(std::fabs(inScene(0)[1]) > 0.99);       // along the column, as closely as a patch of it tells
        for (int s = 0; s < 4; s++) {
            const OneCameraSide &side = m_result.sides.at(s);
            QVERIFY2(inScene(s).dot(inScene(0)) > 0.99999, qPrintable(QString::number(inScene(s).dot(inScene(0)), 'f', 6)));
            QVERIFY(vec(side.axes.x).cross(vec(side.axes.y)).dot(vec(side.axes.z)) > 0.999);
            QVERIFY(side.axes.z[2] < 0);        // toward its camera
            double exx = 0, eyy = 0, off = 0;
            int n = 0;
            for (const StereoMovement &p : side.states.first().points)
                if (p.hasStrain()) {
                    exx += p.exx;
                    eyy += p.eyy;
                    off += std::pow((p.exx - 0.004) / p.strainError, 2) / 2 + std::pow(p.eyy / p.strainError, 2) / 2;
                    n++;
                }
            qInfo("side %d: %d strains, exx %.5f eyy %.5f, %.2f of the expected error", s + 1, n, exx / n, eyy / n, std::sqrt(off / n));
            QVERIFY(std::sqrt(off / n) > 0.4 && std::sqrt(off / n) < 1.6);
            QVERIFY(n > 0.85 * side.reference.size());
            QVERIFY(std::fabs(exx / n - 0.004) < 1e-4 && std::fabs(eyy / n) < 1e-4);
        }
    }

    void a_cut_belongs_to_the_side_it_was_drawn_on()
    {
        for (int s = 0; s < 4; s++) {
            int reached = 0;
            for (const StereoMatch &point : m_result.sides.at(s).reference)
                reached += point.validShare < 1.f;
            QVERIFY2(s == 2 ? reached > 5 && reached < 60 : reached == 0, qPrintable(QString("side %1: %2").arg(s + 1).arg(reached)));
        }
    }

    // For a picture and a file that hold them all. Checked against the board, which is where places are known: a
    // camera's own distance is not, by 0.4 mm here, since a longer lens from farther away sees much the same.
    void every_side_is_told_where_it_lies_to_the_first()
    {
        const OneCameraSide &one = m_result.sides.at(0);
        const ViewPlace &v = m_result.network.views.at(one.view);
        cv::Matx33d turn;
        cv::Rodrigues(cv::Vec3d(v.turn[0], v.turn[1], v.turn[2]), turn);
        for (int s = 0; s < 4; s++) {
            const std::array<double, 12> to = toFirstSide(m_result, s);
            const OneCameraSide &side = m_result.sides.at(s);
            double worst = 0;
            int n = 0;
            for (int i = 0; i < side.reference.size(); i += 10) {
                cv::Vec3d was, is;
                if (!side.reference.at(i).isMatched()
                    || !m_studio.moved(m_job.sides.at(s).points.at(i), reference(s), m_before, m_before, was, is))
                    continue;
                const SpacePoint own = side.axes.place(side.reference.at(i).place);
                const Eigen::Vector3d p(own.x, own.y, own.z);
                const Eigen::Vector3d there(vec(&to[0]).dot(p) + to[9], vec(&to[3]).dot(p) + to[10], vec(&to[6]).dot(p) + to[11]);
                const Eigen::Vector3d seen = vec(one.axes.origin) + there[0] * vec(one.axes.x) + there[1] * vec(one.axes.y)
                                             + there[2] * vec(one.axes.z);
                const cv::Vec3d found = turn.t() * (cv::Vec3d(seen[0], seen[1], seen[2]) - cv::Vec3d(v.shift[0], v.shift[1], v.shift[2]));
                const cv::Vec3d truth = m_before.boardTurn.t() * (reference(s).turn.t() * (was - reference(s).shift) - m_before.boardAt);
                worst = std::max(worst, cv::norm(found - truth));
                n++;
            }
            qInfo("side %d: %.4f mm at worst of %d", s + 1, worst, n);
            QVERIFY(n > 30 && worst < 0.06);
        }
    }

    void sides_that_show_the_same_spot_agree_and_opposite_ones_are_not_compared()
    {
        QSet<QPair<int, int>> pairs;
        for (const SideOverlap &o : m_result.overlaps) {
            pairs.insert({o.first, o.second});
            qInfo("sides %d and %d: %d points, %.4f mm apart, moved %.4f apart", o.first + 1, o.second + 1, o.points, o.apart, o.movedApart.first());
            QVERIFY(o.points >= 10);
            QVERIFY(o.apart < 0.02);
            QCOMPARE(o.movedApart.size(), 1);
            QVERIFY(o.movedApart.first() < 0.02);
        }
        QCOMPARE(pairs, (QSet<QPair<int, int>>{{0, 1}, {1, 2}, {2, 3}, {0, 3}}));
    }

    // It is seen from behind only, where markers are all there is to go by.
    void a_marker_that_was_knocked_is_named_and_pulls_at_nothing()
    {
        const BoardStill &still = m_result.boardStill.at(1);
        for (const MarkerAgainstBoard &m : still.markers)
            if (m.moved)
                qInfo("marker %d: %.3f mm, sure to %.3f", m.marker, m.by, m.sigma);
        QCOMPARE(still.numbers(true), QVector<int>{kKnocked});
        QVERIFY(still.numbers(false).size() > 10);
    }

    // ⚑ Taken from every side, a photograph one of them found out leaves another too few: that is what it has to say.
    void a_side_left_with_too_few_photographs_says_so()
    {
        Scene knocked = m_after;
        knocked.specimen.middle += cv::Vec3d(0.6, 0.5, 0);
        const QString stranger = photograph(knocked, around(41, 0), "stranger");
        OneCameraJob job = m_job;
        const QStringList second = job.states.at(1);
        // Side 1 is seen by all seven, side 2 by two and the stranger.
        job.states = {m_job.states.first().mid(0, 8) + m_job.states.first().mid(13, 3),
                      {second.at(13), second.at(14), second.at(15), second.at(0), second.at(1), second.at(2), stranger}};
        job.sides = {m_job.sides.at(0), m_job.sides.at(1)};
        for (OneCameraSideJob &side : job.sides) {
            QVector<QPoint> some;
            for (int i = 0; i < side.points.size(); i += 4)
                some.append(side.points.at(i));
            side.points = some;
        }
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        for (int s = 0; s < 2; s++)
            qInfo("side %d: %d measured, %s", s + 1, r.sides.at(s).states.first().measured, qPrintable(r.sides.at(s).states.first().problem));
        for (const OneCameraPhoto &p : r.photos)
            qInfo("%s: %d points %s", qPrintable(QFileInfo(p.path).fileName()), p.points, qPrintable(p.problem));
        QVERIFY(r.photos.last().problem.contains("elsewhere"));
        QVERIFY(r.sides.at(0).states.first().problem.isEmpty());
        QVERIFY(r.sides.at(1).states.first().problem.contains("photographs that look at it"));
    }

    void a_photograph_nothing_places_is_left_out_by_name()
    {
        QCOMPARE(m_result.photos.at(kPlaces).points, 0);
        QVERIFY(!m_result.photos.at(kPlaces).problem.isEmpty());
        for (int k = 0; k < m_result.photos.size(); k++)
            if (k != kPlaces)
                QVERIFY2(m_result.photos.at(k).problem.isEmpty() && m_result.photos.at(k).points > 0,
                         qPrintable(QString("%1 %2").arg(m_result.photos.at(k).path, m_result.photos.at(k).problem)));
    }
};

QTEST_GUILESS_MAIN(TestOneCameraRound)
#include "test_one_camera_round.moc"
