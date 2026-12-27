// 3D from one camera, on photographs worked out ray by ray (tests/view_photos.h): a cylinder with
// a board beside it, from eight places in each state, and never the same eight twice.
//
// NEGATIVE CHECKS (2026-12-27), nine, each red: photographs not judged as a whole first; one
// point of the specimen shared by two states; the board's measured length not used; the cameras'
// own uncertainty, or the reference's part, left out of the error; movements and strain not along
// the specimen's axes; a state of two photographs let through. Not checked by itself: that the first
// guess takes in how far the specimen moved, since here it moved little.
// And three more, each red: a later state that fails stops the run; the drift given along the board's
// axes; any drift at all called a movement. And one: a marker stuck to the board speaks for it.
#include "core/OneCamera.h"
#include "view_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QTemporaryDir>
#include <QtTest>

using namespace view_photos;

namespace {

struct Off
{
    int n = 0;
    cv::Vec3d mean{0, 0, 0}, rms{0, 0, 0};
    double said = 0;        // rms of the error over the noise floor of it
    double expected = 0;    // and over the expected error
};

} // namespace

class TestOneCamera : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Studio m_studio;
    Scene m_before, m_after;
    Place m_reference = place(1, 3);
    OneCameraJob m_job;
    OneCameraResult m_result;

    QStringList photographs(const Scene &scene, const QString &name, double turnedBy, const QVector<Place> &others = {})
    {
        QVector<Place> places = others;
        if (places.isEmpty()) {
            for (int k = 0; k < 7; k++)
                places.append(place(-27 + 9 * k + turnedBy, k % 2 ? 11 : -10, 425 + 6 * (k % 3)));
        }
        QStringList paths;
        for (int k = 0; k < places.size(); k++) {
            paths.append(m_dir.filePath(QString("%1_%2.png").arg(name).arg(k + 1)));
            cv::imwrite(paths.last().toStdString(), m_studio.photograph(scene, places.at(k), int(qHash(name) % 1000) + k));
        }
        return paths;
    }

    static cv::Vec3d onBoard(const OneCameraResult &r, const SpacePoint &p)
    {
        const ViewPlace &v = r.network.views.first();      // the reference photograph comes first here
        cv::Matx33d turn;
        cv::Rodrigues(cv::Vec3d(v.turn[0], v.turn[1], v.turn[2]), turn);
        return turn.t() * (cv::Vec3d(p.x, p.y, p.z) - cv::Vec3d(v.shift[0], v.shift[1], v.shift[2]));
    }

    // Movements against the truth, along the specimen's axes.
    Off movements(const OneCameraResult &r, int state, const Scene &after, const QVector<QPoint> &points) const
    {
        Off off;
        const auto along = [](const double *axis, const cv::Vec3d &v) { return axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2]; };
        for (int i = 0; i < points.size(); i++) {
            const StereoMovement &p = r.sides.at(0).states.at(state).points.at(i);
            cv::Vec3d was, is;
            if (!p.isMeasured() || !m_studio.moved(points.at(i), m_reference, m_before, after, was, is))
                continue;
            const cv::Vec3d by = is - was;
            const cv::Vec3d d(p.movement.x - along(r.sides.at(0).axes.x, by), p.movement.y - along(r.sides.at(0).axes.y, by), p.movement.z - along(r.sides.at(0).axes.z, by));
            const double s[3] = {p.movement.sigmaX(), p.movement.sigmaY(), p.movement.sigmaZ()};
            for (int k = 0; k < 3; k++) {
                off.mean[k] += d[k];
                off.rms[k] += d[k] * d[k];
                off.said += d[k] * d[k] / (s[k] * s[k]) / 3;
                off.expected += d[k] * d[k] / p.errors[k == 0 ? 0 : k == 1 ? 3 : 5] / 3;
            }
            off.n++;
        }
        off.mean /= off.n;
        for (int k = 0; k < 3; k++)
            off.rms[k] = std::sqrt(off.rms[k] / off.n);
        off.said = std::sqrt(off.said / off.n);
        off.expected = std::sqrt(off.expected / off.n);
        return off;
    }

private slots:
    void initTestCase()
    {
        m_job.board = board();
        m_job.sides.resize(1);
        // On the table below and above the board, each a little turned; and one stuck to the board itself.
        m_before.markers = {{3, {32, 46, 428}, {0.05, 0.1, 0.4}}, {7, {66, -48, 436}, {-0.08, 0.05, -0.2}}};
        m_after = m_before;
        m_after.specimen.stretchY = 0.004;
        m_after.specimen.middle += cv::Vec3d(0.10, -0.22, 0.15);
        QStringList first = photographs(m_before, "first", 0);
        const QString reference = m_dir.filePath("first_0.png");
        cv::imwrite(reference.toStdString(), m_studio.photograph(m_before, m_reference, 77));
        first.prepend(reference);
        m_job.states = {first, photographs(m_after, "second", 3)};
        for (int y = 150; y <= 650; y += 10)
            for (int x = 200; x <= 460; x += 10)
                m_job.sides[0].points.append({x, y});
        QElapsedTimer clock;
        clock.start();
        m_result = measureOneCamera(m_job);
        qInfo("%lld ms", clock.elapsed());
        QVERIFY2(m_result.problem.isEmpty(), qPrintable(m_result.problem));
    }

    void the_specimen_is_found_where_it_is()
    {
        int n = 0;
        double sum = 0;
        for (int i = 0; i < m_job.sides.at(0).points.size(); i++) {
            const StereoMatch &p = m_result.sides.at(0).reference.at(i);
            cv::Vec3d was, is;
            if (!p.isMatched() || !m_studio.moved(m_job.sides.at(0).points.at(i), m_reference, m_before, m_before, was, is))
                continue;
            n++;
            // On the board. In the camera's own frame it is a few hundredths of a mm to the side, by
            // as much as the middle of the lens is unsure, and that carries everything along.
            const cv::Vec3d there = m_before.boardTurn.t() * (m_reference.turn.t() * (was - m_reference.shift) - m_before.boardAt);
            sum += std::pow(cv::norm(onBoard(m_result, p.place) - there), 2);
        }
        qInfo("%d of %d points, off by %.4f mm, mismatch %.3f px, focal length %.1f", n, int(m_job.sides.at(0).points.size()),
              std::sqrt(sum / n), m_result.sides.at(0).mismatch, m_result.network.camera.fx);
        QVERIFY(n > 0.95 * m_job.sides.at(0).points.size());
        QVERIFY(std::sqrt(sum / n) < 0.01);
    }

    void how_it_moved_is_found_against_the_board_from_other_places()
    {
        const Off off = movements(m_result, 0, m_after, m_job.sides.at(0).points);
        qInfo("%d points, mean %.4f %.4f %.4f, rms %.4f %.4f %.4f mm, %.2f of the noise floor, %.2f of the expected error", off.n, off.mean[0], off.mean[1],
              off.mean[2], off.rms[0], off.rms[1], off.rms[2], off.said, off.expected);
        QVERIFY(off.n > 0.9 * m_job.sides.at(0).points.size());
        QVERIFY(off.rms[0] < 0.002 && off.rms[1] < 0.002 && off.rms[2] < 0.005);
        // As with two cameras, the noise floor is about two thirds of the truth.
        QVERIFY(off.said < 2.2 && off.expected > 0.6 && off.expected < 1.5);
        // Where the camera stood is uncertain too, and that comes on top of the matching at both ends.
        double whole = 0, matching = 0;
        for (int i = 0; i < m_job.sides.at(0).points.size(); i++) {
            const StereoMovement &p = m_result.sides.at(0).states.first().points.at(i);
            for (int k : {0, 3, 5}) {
                whole += p.movement.covariance[k];
                matching += p.place.covariance[k] + m_result.sides.at(0).reference.at(i).place.covariance[k];
            }
        }
        qInfo("with the cameras %.3f times the matching alone", std::sqrt(whole / matching));
        QVERIFY(whole > 1.02 * matching);
        // It stood still both times, and that is what is said.
        QCOMPARE(m_result.drifts.size(), 2);
        for (const StateDrift &d : m_result.drifts) {
            qInfo("while photographed %.4f %.4f %.4f, sure to %.4f %.4f %.4f mm", d.by[0], d.by[1], d.by[2], d.sigma[0], d.sigma[1], d.sigma[2]);
            QVERIFY(d.isKnown() && !d.isMovement());
        }
        // Where the reference photograph would have it now.
        for (int i = 0; i < m_job.sides.at(0).points.size(); i += 40) {
            cv::Vec3d was, is;
            const StereoMovement &p = m_result.sides.at(0).states.first().points.at(i);
            if (!p.isMeasured() || !m_studio.moved(m_job.sides.at(0).points.at(i), m_reference, m_before, m_after, was, is))
                continue;
            std::vector<cv::Point2d> at;
            cv::projectPoints(std::vector<cv::Vec3d>{was, is}, cv::Vec3d(), cv::Vec3d(), kCamera, kLens, at);
            QVERIFY(std::hypot(p.left.x() - m_job.sides.at(0).points.at(i).x() - (at[1].x - at[0].x), p.left.y() - m_job.sides.at(0).points.at(i).y() - (at[1].y - at[0].y)) < 0.05);
        }
    }

    void a_board_that_was_moved_is_told_by_the_markers_beside_it()
    {
        QCOMPARE(m_result.boardStill.size(), 2);
        QCOMPARE(m_result.boardStill.at(0).verdict, BoardStill::Unknown);
        const BoardStill stood = m_result.boardStill.at(1);
        qInfo("%d markers, the farthest %.4f mm, sure to %.4f", int(stood.markers.size()), stood.largest(), stood.sure());
        QCOMPARE(stood.verdict, BoardStill::Stood);
        QCOMPARE(stood.numbers(false), QVector<int>({3, 7}));

        // Knocked by a tenth of a millimeter, specimen untouched. A third marker is stuck to the board and goes
        // along: it must not speak for it.
        OneCameraJob job = m_job;
        job.sides[0].points = m_job.sides.at(0).points.mid(300, 200);
        Scene before = m_before;
        const auto stuck = [](const Scene &s) {
            cv::Vec3d turn;
            cv::Rodrigues(s.boardTurn, turn);
            return Marker{11, s.boardTurn * cv::Vec3d(72, 24, 0) + s.boardAt, turn, 9.0};
        };
        before.markers.push_back(stuck(before));
        Scene knocked = m_before;
        knocked.boardAt += cv::Vec3d(0.08, 0.06, 0);
        knocked.markers.push_back(stuck(knocked));
        job.states = {photographs(before, "knock_before", 0), photographs(knocked, "knock_after", 2)};
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        const BoardStill gone = r.boardStill.at(1);
        for (const MarkerAgainstBoard &m : gone.markers)
            qInfo("marker %d: %.4f mm, sure to %.4f", m.marker, m.by, m.sigma);
        QCOMPARE(gone.verdict, BoardStill::Moved);
        QCOMPARE(gone.numbers(true), QVector<int>({3, 7}));
        QVERIFY(std::fabs(gone.largest() - 0.1) < 0.03);
        // and the specimen, which nobody touched, seems to have moved: the reason for all this
        double seems = 0;
        for (const StereoMovement &p : r.sides.at(0).states.first().points)
            if (p.isMeasured())
                seems = std::max(seems, std::hypot(p.movement.x, p.movement.y, p.movement.z));
        qInfo("the specimen seems to have moved by %.3f mm", seems);
        QVERIFY(seems > 0.08);
    }

    // Settling under its weight while the camera was carried around, and of one state in between nothing
    // to be made: the board is hidden in all but two photographs of it.
    void a_state_that_moved_while_it_was_photographed_is_told_and_one_that_failed_costs_only_itself()
    {
        OneCameraJob job = m_job;
        job.sides[0].points = m_job.sides.at(0).points.mid(300, 300);
        const cv::Vec3d by(0.03, 0.10, -0.02);
        QStringList paths;
        for (int k = 0; k < 8; k++) {
            Scene now = m_after;
            now.specimen.middle += by * (k / 7.0 - 0.5);
            const int at = k == 7 ? 0 : k;      // the first place once more
            paths.append(m_dir.filePath(QString("settling_%1.png").arg(k)));
            cv::imwrite(paths.last().toStdString(), m_studio.photograph(now, place(-24 + 8 * at, at % 2 ? 11 : -10, 428), 40 + k));
        }
        job.states = {m_job.states.first(), m_job.states.at(1).mid(0, 2), paths};
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        QCOMPARE(r.sides.at(0).states.size(), 2);
        QVERIFY(r.sides.at(0).states.at(0).problem.contains("State 2"));
        QVERIFY(!r.drifts.at(1).isKnown());
        QVERIFY(r.sides.at(0).states.at(1).measured > 0.95 * job.sides.at(0).points.size());
        const StateDrift &d = r.drifts.at(2);
        // the board is turned against the camera; its axes in the reference photograph's frame
        const cv::Vec3d seen = m_reference.turn * by;
        double off = 0;
        for (int k = 0; k < 3; k++) {
            const double *axis = k == 0 ? r.sides.at(0).axes.x : k == 1 ? r.sides.at(0).axes.y : r.sides.at(0).axes.z;
            const double truth = axis[0] * seen[0] + axis[1] * seen[1] + axis[2] * seen[2];
            qInfo("%.4f mm, was %.4f, sure to %.4f", d.by[k], truth, d.sigma[k]);
            off = std::max(off, std::fabs(d.by[k] - truth) / d.sigma[k]);
        }
        QVERIFY(d.isMovement());
        QVERIFY(off < 4);
        QVERIFY(!r.drifts.at(0).isMovement());
    }

    void strain_is_that_of_the_surface()
    {
        double exx = 0, eyy = 0;
        int n = 0;
        double off = 0, said = 0;
        for (const StereoMovement &p : m_result.sides.at(0).states.first().points)
            if (p.hasStrain()) {
                // x is along the length of what was measured, which is upright
                off = std::max(off, std::max(std::fabs(p.exx - 0.004), std::fabs(p.eyy)));
                said += p.strainError;
                exx += p.exx;
                eyy += p.eyy;
                n++;
            }
        qInfo("%d strains, exx %.5f eyy %.5f, at worst %.5f off, said %.5f", n, exx / n, eyy / n, off, said / n);
        QVERIFY(n > 0.95 * m_job.sides.at(0).points.size());
        QVERIFY(std::fabs(exx / n - 0.004) < 5e-5 && std::fabs(eyy / n) < 5e-5);
        QVERIFY(said / n > 0 && off < 6 * said / n);
    }

    void a_photograph_without_the_board_is_left_out_by_name_and_the_rest_measured()
    {
        OneCameraJob job = m_job;
        const QString bare = m_dir.filePath("bare.png");
        cv::imwrite(bare.toStdString(), m_studio.photograph(m_after, place(0, 0), 5)(cv::Rect(0, 0, 480, kPhoto.height)).clone());
        cv::Mat covered = cv::imread(bare.toStdString(), cv::IMREAD_GRAYSCALE), whole(kPhoto, CV_8U, cv::Scalar(90));
        covered.copyTo(whole(cv::Rect(0, 0, 480, kPhoto.height)));
        cv::imwrite(bare.toStdString(), whole);
        job.states[1][2] = bare;
        job.sides[0].points = m_job.sides.at(0).points.mid(300, 300);
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        QVERIFY(!r.photos.at(10).problem.isEmpty());
        QCOMPARE(r.photos.at(10).path, bare);
        QCOMPARE(r.photos.at(10).points, 0);
        QVERIFY(r.photos.at(11).points > 250);
        QVERIFY(r.sides.at(0).states.first().measured > 0.95 * job.sides.at(0).points.size());
    }

    void too_few_photographs_and_other_refusals_are_said_in_words()
    {
        OneCameraJob job = m_job;
        job.states[1] = job.states.at(1).mid(0, 2);
        QVERIFY(measureOneCamera(job).problem.contains("State 2"));
        job = m_job;
        job.states.resize(1);
        QVERIFY(measureOneCamera(job).problem.contains("Two states"));
        job = m_job;
        job.sides[0].points.clear();
        QVERIFY(measureOneCamera(job).problem.contains("no points"));
        job = m_job;
        const QString small = m_dir.filePath("small.png");
        cv::Mat half;
        cv::resize(cv::imread(job.states.at(1).at(1).toStdString(), cv::IMREAD_GRAYSCALE), half, {}, 0.9, 0.9, cv::INTER_AREA);
        cv::imwrite(small.toStdString(), half);
        job.states[1][1] = small;
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(!r.problem.isEmpty() || !r.photos.at(9).problem.isEmpty(), qPrintable(r.problem));
    }

    void it_can_be_stopped()
    {
        QCOMPARE(measureOneCamera(m_job, [](double done) { return done < 0.3; }).problem, QString("Stopped."));
    }

    // Longer than designed by a printer, and said so.
    void the_boards_measured_length_is_the_scale()
    {
        OneCameraJob job = m_job;
        job.checkLengthX = m_job.board.checkLengthX * 1.01;
        job.checkLengthY = m_job.board.checkLengthY * 1.01;
        job.sides[0].points = m_job.sides.at(0).points.mid(300, 300);
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        const SpacePoint a = r.sides.at(0).reference.at(0).place, b = r.sides.at(0).reference.at(290).place;
        const SpacePoint c = m_result.sides.at(0).reference.at(300).place, d = m_result.sides.at(0).reference.at(590).place;
        const double longer = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z) / std::hypot(d.x - c.x, d.y - c.y, d.z - c.z);
        QVERIFY2(std::fabs(longer - 1.01) < 2e-4, qPrintable(QString::number(longer, 'f', 5)));
    }

    // Among eight photographs one that shows the specimen moved: its matches are perfect and its place is
    // wrong. It must not draw the points along.
    void a_photograph_that_does_not_agree_is_not_used_for_the_points()
    {
        Scene bumped = m_after;
        bumped.specimen.middle += cv::Vec3d(0.6, 0.5, 0);
        const QString path = m_dir.filePath("bumped.png");
        cv::imwrite(path.toStdString(), m_studio.photograph(bumped, place(3, 11, 431), 9));
        OneCameraJob job = m_job;
        job.states[1][3] = path;
        job.sides[0].points = m_job.sides.at(0).points.mid(300, 300);
        const OneCameraResult r = measureOneCamera(job);
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        const Off off = movements(r, 0, m_after, job.sides.at(0).points);
        qInfo("%d points, rms %.4f %.4f %.4f, used for %d points", off.n, off.rms[0], off.rms[1], off.rms[2], r.photos.at(11).points);
        QCOMPARE(r.photos.at(11).points, 0);
        QVERIFY(r.photos.at(11).problem.contains("elsewhere"));
        QCOMPARE(std::count_if(r.photos.begin(), r.photos.end(), [](const OneCameraPhoto &p) { return !p.problem.isEmpty(); }), 1);
        QVERIFY(off.n > 0.95 * job.sides.at(0).points.size());
        QVERIFY(off.rms[0] < 0.003 && off.rms[1] < 0.003 && off.rms[2] < 0.006);
    }
};

QTEST_GUILESS_MAIN(TestOneCamera)
#include "test_one_camera.moc"
