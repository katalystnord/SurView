// The calibration window, driven by its own buttons and boxes, on photographs of
// PatternFab's drawing taken by two simulated cameras. In one of them the board
// moved 0.4 mm between the two cameras; in one there is no board at all.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: the clicked row
// replaced while it handles its click; the old cameras left on screen after a
// tick or after a new length; a tick, or the lengths, never reaching the
// calculation; the odd photograph not named, nor the one without a partner;
// Stop doing nothing; the coverage counting photographs not in use; no reason
// for a board not found; the right picture's dots missing. Not caught: closing
// without waiting for the work, because the thread's own end waits as well.

#include "gui/CalibrationWindow.h"
#include "gui/DotPicture.h"
#include "gui/NoteLabel.h"

#include "board_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <random>

using namespace board_photos;

namespace {
const QString kBoard = QStringLiteral(SURVIEW_TEST_FIXTURES "/board-CFAEF2C3");
constexpr int kPairs = 7;
constexpr int kMoved = 3;   // from 0
}

class TestCalibrationWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QStringList m_left, m_right;

    static QPushButton *button(QWidget &w, const QString &text)
    {
        for (auto *b : w.findChildren<QPushButton *>())
            if (b->text().startsWith(text))
                return b;
        return nullptr;
    }

    static QString onScreen(QWidget &w)
    {
        QString all;
        for (auto *label : w.findChildren<QLabel *>())
            if (label->isVisibleTo(&w))
                all += label->text() + QLatin1Char('\n');
        return all;
    }

    static QTreeWidget *photos(QWidget &w) { return w.findChildren<QTreeWidget *>().value(0); }

    static bool waitDone(CalibrationWindow &w)
    {
        return QTest::qWaitFor([&] { return !w.isBusy(); }, 60000);
    }

    void open(CalibrationWindow &w)
    {
        w.show();
        w.openBoard(kBoard + ".json");
        w.addPhotos(m_left, m_right);
        QVERIFY(waitDone(w));
    }

private slots:
    void initTestCase()
    {
        const cv::Mat drawing = cv::imread((kBoard + ".png").toStdString(), cv::IMREAD_GRAYSCALE);
        QVERIFY(!drawing.empty());
        const Camera left(2400, 618.3, 505.1, {-0.12, 0.08, 0.0004, -0.0003, 0.0});
        const Camera right(2430, 607.7, 520.4, {-0.10, 0.05, -0.0002, 0.0005, 0.0});
        cv::Mat turned;
        cv::Rodrigues(cv::Mat(cv::Vec3d(0.004, 0.29, -0.006)), turned);
        const cv::Mat apart = cv::Mat(cv::Vec3d(-118.0, 1.5, 14.0)).clone();
        std::mt19937 random(5);
        std::uniform_real_distribution<double> any(-1.0, 1.0);
        for (int i = 0; i < kPairs; i++) {
            cv::Mat turn;
            cv::Rodrigues(cv::Mat(cv::Vec3d(0.5 * any(random), 0.5 * any(random), 0.3 * any(random))), turn);
            const cv::Mat shift = cv::Mat(cv::Vec3d(15 * any(random), 15 * any(random), 420 + 30 * any(random))).clone()
                                  - turn * cv::Mat(cv::Vec3d(65, 52, 0));
            const cv::Mat later = shift + cv::Mat(cv::Vec3d(0.1, i == kMoved ? 0.4 : 0.0, 0.0)) * (i == kMoved ? 1.0 : 0.0);
            m_left << m_dir.filePath(QStringLiteral("left_%1.png").arg(i + 1));
            m_right << m_dir.filePath(QStringLiteral("right_%1.png").arg(i + 1));
            cv::imwrite(m_left.last().toStdString(), left.photograph(drawing, turn, shift, 100 + i));
            cv::imwrite(m_right.last().toStdString(),
                        right.photograph(drawing, turned * turn, turned * later + apart, 200 + i));
        }
        // One of nothing, and a left one without a partner.
        m_left << m_dir.filePath("left_8.png") << m_dir.filePath("left_9.png");
        m_right << m_dir.filePath("right_8.png");
        const cv::Mat blank(kPhoto, CV_8U, cv::Scalar(90));
        for (const QString &path : {m_left.at(7), m_left.at(8), m_right.at(7)})
            cv::imwrite(path.toStdString(), blank);
    }

    void the_board_comes_first_and_says_what_to_measure_on_it()
    {
        CalibrationWindow w;
        w.show();
        QVERIFY(onScreen(w).contains("PatternFab"));
        QVERIFY(!button(w, "Add Photographs")->isEnabled());
        QVERIFY(!button(w, "Calibrate")->isEnabled());
        QVERIFY(!button(w, "Save")->isEnabled());
        const auto boxes = w.findChildren<QDoubleSpinBox *>();
        QVERIFY(!boxes.at(0)->isVisible());

        w.openBoard(kBoard + ".png");
        QVERIFY2(onScreen(w).contains("not a calibration board"), qPrintable(onScreen(w)));
        w.openBoard(kBoard + ".json");
        QVERIFY(onScreen(w).contains("CFAEF2C3"));
        QVERIFY(button(w, "Add Photographs")->isEnabled());
        QVERIFY(boxes.at(0)->isVisible());
        QCOMPARE(boxes.at(0)->value(), 110.0);
        QCOMPARE(boxes.at(1)->value(), 80.0);
    }

    void from_photographs_to_saved_cameras_with_the_odd_one_left_out_by_hand()
    {
        CalibrationWindow w;
        QSignalSpy log(&w, &CalibrationWindow::said);
        open(w);
        QTreeWidget *list = photos(w);
        QCOMPARE(list->topLevelItemCount(), kPairs + 1);
        QVERIFY2(onScreen(w).contains("7 of 8 pairs"), qPrintable(onScreen(w)));
        QVERIFY2(onScreen(w).contains("left_9.png"), qPrintable(onScreen(w)));
        QCOMPARE(list->topLevelItem(7)->text(2), QString("no board"));
        QVERIFY(list->topLevelItem(7)->toolTip(2).contains("rings"));

        // The dots are drawn where the board's dots are in the picture.
        const auto pictures = w.findChildren<DotPicture *>();
        QCOMPARE(pictures.size(), 2);
        QVERIFY(pictures.at(0)->hasPicture());
        QCOMPARE(pictures.at(0)->dotCount(), 108);
        QCOMPARE(pictures.at(1)->dotCount(), 108);
        list->setCurrentItem(list->topLevelItem(7));
        QCOMPARE(pictures.at(0)->dotCount(), 0);

        button(w, "Calibrate")->click();
        QVERIFY(w.isBusy());
        QVERIFY(!button(w, "Add Photographs")->isEnabled());
        QVERIFY(waitDone(w));
        QVERIFY2(w.calibration().isValid(), qPrintable(w.calibration().problem));
        QCOMPARE(w.calibration().used(), kPairs);
        QVERIFY2(onScreen(w).contains("Look at left_4.png, right_4.png"), qPrintable(onScreen(w)));
        QVERIFY(list->topLevelItem(kMoved)->font(1).bold());
        QVERIFY(!list->topLevelItem(0)->font(1).bold());
        const double before = std::fabs(w.calibration().shift[0] + 118.0);

        // What it says to do. The cameras on screen are then gone until they
        // have been calculated anew.
        QTreeWidgetItem *row = list->topLevelItem(kMoved);
        row->setCheckState(0, Qt::Unchecked);
        // The row that was clicked is still there. Replaced while it handled the
        // click, it crashed the window about half the time.
        QCOMPARE(list->topLevelItem(kMoved), row);
        QVERIFY(!w.calibration().isValid());
        QVERIFY(!button(w, "Save")->isEnabled());
        QVERIFY(onScreen(w).contains("Calibrate again"));
        QVERIFY(!onScreen(w).contains("mm apart and look"));
        QVERIFY(list->topLevelItem(0)->text(4).isEmpty());

        button(w, "Calibrate")->click();
        QVERIFY(waitDone(w));
        const StereoCalibration good = w.calibration();
        QCOMPARE(good.used(), kPairs - 1);
        QVERIFY(std::fabs(good.shift[0] + 118.0) < 0.03);
        QVERIFY(std::fabs(good.shift[0] + 118.0) < before);
        QVERIFY(std::fabs(good.left.fx - 2400.0) < 1.0);
        QVERIFY2(onScreen(w).contains("118.8"), qPrintable(onScreen(w)));
        QVERIFY(!onScreen(w).contains("Look at"));

        const QString path = m_dir.filePath("rig.calibration.json");
        w.saveCalibration(path);
        QVERIFY(QFile::exists(path));
        QVERIFY(log.last().first().toString().contains("Saved"));

        // Opened elsewhere it is the same, the odd one still out.
        CalibrationWindow other;
        other.show();
        other.openCalibration(path);
        QVERIFY(waitDone(other));
        QVERIFY(other.calibration().isValid());
        QCOMPARE(other.calibration().used(), kPairs - 1);
        QCOMPARE(photos(other)->topLevelItem(kMoved)->checkState(0), Qt::Unchecked);
        QVERIFY(std::fabs(other.calibration().left.fx - good.left.fx) < 0.1 * good.leftUncertainty.fx);
    }

    void a_measured_length_changes_the_cameras_and_takes_the_old_ones_away()
    {
        CalibrationWindow w;
        open(w);
        button(w, "Calibrate")->click();
        QVERIFY(waitDone(w));
        const double before = w.calibration().distance();
        const auto boxes = w.findChildren<QDoubleSpinBox *>();
        boxes.at(0)->setValue(111.1);
        QVERIFY(!w.calibration().isValid());
        boxes.at(1)->setValue(80.8);
        button(w, "Calibrate")->click();
        QVERIFY(waitDone(w));
        QVERIFY(std::fabs(w.calibration().distance() / before - 1.01) < 1e-4);
    }

    void where_the_board_has_been_is_shown_for_the_photographs_in_use()
    {
        CalibrationWindow w;
        open(w);
        auto *coverage = w.findChild<QCheckBox *>();
        QVERIFY(coverage->text().contains("where in the picture"));
        coverage->setChecked(true);
        const auto pictures = w.findChildren<DotPicture *>();
        QCOMPARE(pictures.at(1)->dotCount(), 108 * kPairs);
        photos(w)->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        QCOMPARE(pictures.at(1)->dotCount(), 108 * (kPairs - 1));
    }

    void it_can_be_stopped_and_closed_in_the_middle()
    {
        CalibrationWindow w;
        open(w);
        button(w, "Calibrate")->click();
        QVERIFY(button(w, "Stop")->isVisible());
        button(w, "Stop")->click();
        QVERIFY(waitDone(w));
        QVERIFY(!w.calibration().isValid());
        QVERIFY(onScreen(w).contains("Stopped"));
        QVERIFY(button(w, "Calibrate")->isEnabled());
        button(w, "Calibrate")->click();
        QVERIFY(w.isBusy());
        // and the window goes away here, at work
    }
};

QTEST_MAIN(TestCalibrationWindow)
#include "test_calibration_window.moc"
