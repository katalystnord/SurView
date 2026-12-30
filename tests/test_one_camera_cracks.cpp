// Cracks looked for with one camera carried around (core/CrackSearch.h, thoseThatMoved()), on photographs worked out
// ray by ray: a cylinder, and a board beside it that lies farther back.
//
// Shown to fail (2026-12-30) with: every line kept, the jump left in pixels, and movement out of the surface not looked at.
// ⚑ The case of the still specimen's edge passes with every line kept as well: no line is seen there to begin with.
#include "core/CrackSearch.h"
#include "core/OneCamera.h"
#include "view_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QTemporaryDir>
#include <QtTest>

using namespace view_photos;

class TestOneCameraCracks : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Studio m_studio;
    Scene m_before;
    Place m_reference = place(1, 3);
    QStringList m_first;
    int m_named = 0;

    QStringList photographs(const Scene &scene, double turnedBy, bool near = false)
    {
        QStringList paths;
        for (int k = 0; k < 5; k++) {
            paths.append(m_dir.filePath(QString("p%1.png").arg(m_named++)));
            cv::imwrite(paths.last().toStdString(), m_studio.photograph(scene, near && k == 2 ? place(3, 1) : place(-20 + 10 * k + turnedBy, k % 2 ? 11 : -10, 425 + 6 * (k % 3)), 100 + m_named));
        }
        return paths;
    }
    OneCameraResult measure(const QVector<Scene> &later, QRect over = QRect(QPoint(200, 150), QPoint(460, 650)))
    {
        OneCameraJob job;
        job.board = board();
        job.states = {m_first};
        for (const Scene &scene : later)
            job.states.append(photographs(scene, 4, job.states.size() % 2 == 0));
        job.sides.resize(1);
        OneCameraSideJob &side = job.sides[0];
        side.lattice = {over.width() / 10 + 1, over.height() / 10 + 1, 10, double(over.left()), double(over.top())};
        for (int y = 0; y < side.lattice.rows; y++)
            for (int x = 0; x < side.lattice.columns; x++)
                side.points.append({over.left() + 10 * x, over.top() + 10 * y});
        job.settings.strain = false;
        return measureOneCamera(job);
    }

private slots:
    void initTestCase()
    {
        const QString reference = m_dir.filePath("reference.png");
        cv::imwrite(reference.toStdString(), m_studio.photograph(m_before, m_reference, 77));
        m_first = photographs(m_before, 0);
        m_first.prepend(reference);
    }

    void a_crack_is_found_with_how_far_it_opened_and_steep_strain_is_none()
    {
        Scene torn = m_before, hair = m_before, steep = m_before, still = m_before;
        torn.specimen.middle += cv::Vec3d(0.10, -0.22, 0.15);
        hair.specimen.middle = steep.specimen.middle = torn.specimen.middle;
        torn.specimen.torn = 0.25;
        hair.specimen.torn = 0.08;
        steep.specimen.band = 0.03;
        const OneCameraResult r = measure({torn, hair, steep, still});
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        const QVector<StereoFrame> &states = r.sides.at(0).states;
        for (const StereoFrame &f : states) {
            qInfo("%d points, %d lines", f.measured, int(f.cracks.size()));
            for (const CrackLine &c : f.cracks)
                qInfo("  %.0f px long, jump %.4f mm, (%.0f, %.0f) to (%.0f, %.0f)", c.length(), c.largestJump(), c.places.first().at.x(),
                      c.places.first().at.y(), c.places.last().at.x(), c.places.last().at.y());
        }
        const double opened[] = {0.25, 0.08};
        for (int k = 0; k < 2; k++) {
            QVERIFY(states.at(k).cracksLookedFor);
            QCOMPARE(states.at(k).cracks.size(), 1);
            const CrackLine &line = states.at(k).cracks.first();
            QVERIFY(line.length() > 150);
            QVERIFY(std::abs(line.largestJump() - opened[k]) < 0.02);
            for (const CrackPlace &p : line.places) {
                cv::Vec3d was, is;
                QVERIFY(m_studio.moved(p.at.toPoint(), m_reference, m_before, m_before, was, is));
                const double height = (m_reference.turn.t() * (was - m_reference.shift))[1] - m_before.specimen.middle[1];
                QVERIFY2(std::abs(height) < 1.0, qPrintable(QString::number(height)));
            }
        }
        for (int k : {2, 3}) {
            QVERIFY(states.at(k).cracksLookedFor);
            QCOMPARE(states.at(k).cracks.size(), 0);
        }
    }

    // What steps in a photograph and what moved are two things.
    void a_line_nothing_moved_across_is_no_crack()
    {
        const PointLattice lattice{41, 41, 10, 0, 0};
        CrackLine line;
        for (int k = 0; k < 20; k++)
            line.places << CrackPlace{QPointF(100 + 12 * k, 200), 0, 3.0};
        for (int axis = 0; axis < 3; axis++)
            for (double step : {0.0, 0.05}) {
                std::vector<std::array<float, 3>> moved;
                std::vector<int> index;
                std::mt19937 any(7);
                std::normal_distribution<double> noise(0, 0.004);
                for (int i = 0; i < 41 * 41; i++) {
                    const double x = 10 * (i % 41), y = 10 * (i / 41);
                    std::array<float, 3> by{float(1 + 2e-4 * x + noise(any)), float(-3e-4 * y + noise(any)), float(2 + 1e-4 * (x + y) + noise(any))};
                    by[size_t(axis)] += float(y > 200 ? step : 0);
                    if (i % 17 == 0)
                        by.fill(std::nanf(""));
                    moved.push_back(by);
                    index.push_back(i);
                }
                const QVector<CrackLine> kept = thoseThatMoved({line}, moved, index, lattice, 16);
                QCOMPARE(kept.size(), step > 0 ? 1 : 0);
                if (step > 0)
                    QVERIFY2(std::abs(kept.first().largestJump() - step) < 0.012, qPrintable(QString::number(kept.first().largestJump())));
            }
    }

    // The table with its board lies behind the specimen, whose edge steps when seen from elsewhere.
    void the_edge_of_a_specimen_that_did_not_move_is_none()
    {
        const OneCameraResult r = measure({m_before}, QRect(QPoint(330, 200), QPoint(660, 560)));
        QVERIFY2(r.problem.isEmpty(), qPrintable(r.problem));
        const StereoFrame &f = r.sides.at(0).states.first();
        qInfo("%d of %d points, %d lines", f.measured, int(f.points.size()), int(f.cracks.size()));
        QVERIFY(f.cracksLookedFor);
        QCOMPARE(f.cracks.size(), 0);
    }
};

QTEST_GUILESS_MAIN(TestOneCameraCracks)
#include "test_one_camera_cracks.moc"
