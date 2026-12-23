// Two cameras from photographs of a board, and what the result says about
// itself. On calculated dots; the pictures are test_calibration_board's.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: the measured lengths
// not used; a photograph checked by cameras that had seen it; every far one said
// to stand out, or none; the one that stands out left out without asking; the
// uncertainties swapped for the numbers; no word on a board hardly tilted; two
// photographs taken as enough; the size stated as a ratio.

#include "core/StereoCalibration.h"

#include "stereo_dots.h"

#include <QtTest>

#include <cmath>

class TestStereoCalibration : public QObject
{
    Q_OBJECT

    CalibrationBoard m_board;

    std::unique_ptr<StereoCalibrator> with(const stereo_dots::How &how)
    {
        auto calibrator = std::make_unique<StereoCalibrator>(m_board);
        for (const StereoPhoto &photo : stereo_dots::of(m_board, how))
            calibrator->addFound(photo, stereo_dots::kSize, stereo_dots::kSize);
        return calibrator;
    }

private slots:
    void initTestCase()
    {
        QCOMPARE(readCalibrationBoard(QStringLiteral(SURVIEW_TEST_FIXTURES "/board-CFAEF2C3.json"), m_board),
                 QString());
    }

    void the_cameras_are_found_within_what_the_result_says_of_itself()
    {
        const StereoCalibration c = with({})->solve();
        QVERIFY2(c.isValid(), qPrintable(c.problem));
        QCOMPARE(c.used(), 10);
        QCOMPARE(c.leftSize, stereo_dots::kSize);
        const auto within = [](double got, double truth, double sure) {
            QVERIFY2(sure > 0.0 && std::fabs(got - truth) < 4.0 * sure,
                     qPrintable(QStringLiteral("%1 for %2, said to be sure to %3").arg(got).arg(truth).arg(sure)));
        };
        within(c.left.fx, 2400, c.leftUncertainty.fx);
        within(c.left.cy, 505.1, c.leftUncertainty.cy);
        within(c.right.fy, 2433, c.rightUncertainty.fy);
        within(c.right.k1, -0.10, c.rightUncertainty.k1);
        within(c.shift[0], -118, c.shiftUncertainty[0]);
        within(c.shift[2], 14, c.shiftUncertainty[2]);
        within(c.turn[1], 0.29, c.turnUncertainty[1]);
        QVERIFY(c.leftUncertainty.fx < 1.0);
        QVERIFY(std::fabs(c.distance() - 118.837) < 0.05);
        QVERIFY(std::fabs(c.angle() - 16.62) < 0.05);
        QVERIFY2(c.note.isEmpty(), qPrintable(c.note));
    }

    void every_photograph_is_checked_by_cameras_that_never_saw_it()
    {
        const StereoCalibration c = with({})->solve();
        for (const StereoPhoto &photo : c.photos) {
            QVERIFY(photo.checked);
            QVERIFY(!photo.standsOut);
            QVERIFY(photo.checkError > std::hypot(photo.leftError, photo.rightError) / std::sqrt(2.0));
            QVERIFY(std::fabs(photo.checkSize) < 5e-4);
            QVERIFY(photo.checkShape > 0.0 && photo.checkShape < 0.05);
        }
    }

    void a_photograph_taken_while_the_board_moved_stands_out_and_is_not_left_out_for_you()
    {
        stereo_dots::How how;
        how.moved = 6;
        auto calibrator = with(how);
        const StereoCalibration bad = calibrator->solve();
        for (int i = 0; i < bad.photos.size(); i++)
            QCOMPARE(bad.photos.at(i).standsOut, i == 6);
        QCOMPARE(bad.used(), 10);

        calibrator->setUse(6, false);
        const StereoCalibration good = calibrator->solve();
        QCOMPARE(good.used(), 9);
        QVERIFY(good.error < 0.5 * bad.error);
        QVERIFY(good.photos.at(6).checked);
        QVERIFY(good.photos.at(6).standsOut);
    }

    void a_board_measured_longer_one_way_is_taken_at_its_measured_size()
    {
        stereo_dots::How how;
        how.stretchX = 1.004;
        auto calibrator = with(how);
        calibrator->setLengths(110.44, 80.0);
        const StereoCalibration c = calibrator->solve();
        QVERIFY2(std::fabs(c.shift[0] + 118.0) < 0.05, qPrintable(QString::number(c.shift[0])));
        QVERIFY(std::fabs(c.photos.first().checkSize) < 5e-4);
    }

    void a_board_that_was_hardly_tilted_is_said_to_be_the_trouble()
    {
        stereo_dots::How how;
        how.tilt = 5.0;
        const StereoCalibration c = with(how)->solve();
        QVERIFY2(c.isValid(), qPrintable(c.problem));
        QVERIFY2(c.note.contains("degrees"), qPrintable(c.note));
        QVERIFY(c.leftUncertainty.fx > 5.0 * with({})->solve().leftUncertainty.fx);
        QVERIFY(c.largestTilt() > 1.0 && c.largestTilt() < 5.1);
    }

    void too_few_photographs_and_pictures_without_a_board_are_said()
    {
        stereo_dots::How how;
        how.photos = 2;
        auto calibrator = with(how);
        calibrator->addPhoto("/no/such/left.png", "/no/such/right.png");
        const StereoCalibration c = calibrator->solve();
        QVERIFY(!c.isValid());
        QVERIFY2(c.problem.contains("three"), qPrintable(c.problem));
        QVERIFY(!c.photos.last().found());
        QVERIFY2(c.photos.last().problem.contains("left.png"), qPrintable(c.photos.last().problem));
    }

    void it_can_be_stopped()
    {
        int asked = 0;
        const StereoCalibration c = with({})->solve([&](double) { return ++asked < 3; });
        QCOMPARE(asked, 3);
        QVERIFY(!c.isValid());
    }
};

QTEST_GUILESS_MAIN(TestStereoCalibration)
#include "test_stereo_calibration.moc"
