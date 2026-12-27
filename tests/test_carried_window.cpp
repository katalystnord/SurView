// The main window with one camera carried around: a board and folders of photographs in, a surface in
// millimeters on screen and out again. The real window, driven by what it says; photographs whose
// answer is known (view_photos.h).
//
// NEGATIVE CHECKS (2026-12-27), twelve, each red: two cameras and one carried around both on; the
// field left on another photograph; the first state taken for a target; photographs of the wrong state
// in the file; the states or the measured check lengths not kept in the project; a new project still with
// states; states in the order of the alphabet; flipping offered; photographs of every state counted in
// each; movement while a state was photographed not said (not caught until the case counted the
// sentences); a pattern said to have changed that was seen from the side.

#include "core/CarriedCamera.h"
#include "gui/MarksWindow.h"
#include "core/Defaults.h"
#include "core/TwoCameras.h"
#include "gui/CollapsibleSection.h"
#include "gui/ImageViewport.h"
#include "gui/MainWindow.h"
#include "gui/SurfaceWindow.h"

#include "view_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <vtkCamera.h>
#include <vtkRenderer.h>

using namespace stereo_photos;

namespace {

template <typename T>
T *showing(QWidget *root, const QString &text)
{
    for (T *one : root->findChildren<T *>()) {
        if (one->text().contains(text, Qt::CaseInsensitive))
            return one;
    }
    return nullptr;
}

QAction *action(QWidget *root, const QString &text)
{
    for (QAction *one : root->findChildren<QAction *>()) {
        if (one->text().remove('&').contains(text, Qt::CaseInsensitive))
            return one;
    }
    return nullptr;
}

// Every row of the project list, whatever it hangs under.
QStringList projectRows(QWidget *root)
{
    QStringList rows;
    for (QTreeWidgetItemIterator it(root->findChild<QTreeWidget *>()); *it; ++it) {
        if (!(*it)->isHidden() && !((*it)->parent() && (*it)->parent()->isHidden()))
            rows << (*it)->text(0);
    }
    return rows;
}

void pick(QWidget *root, const QString &text)
{
    auto *tree = root->findChild<QTreeWidget *>();
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
        if ((*it)->text(0).startsWith(text))
            return tree->setCurrentItem(*it);
    }
    QFAIL(qPrintable("no row begins with " + text));
}

QString logText(QWidget *root)
{
    QString all;
    for (auto *view : root->findChildren<QPlainTextEdit *>())
        all += view->toPlainText();
    return all;
}

QStringList maps(QWidget *root)
{
    for (QComboBox *box : root->findChild<ImageViewport *>()->findChildren<QComboBox *>()) {
        QStringList names;
        for (int i = 0; i < box->count(); i++)
            names << box->itemText(i);
        if (names.contains("Correlation (ZNCC)") || names.filter("Strain").size() || names.size() > 5)
            return names;
    }
    return {};
}

} // namespace

class TestCarriedWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QStringList m_messages;
    const QString m_board = QStringLiteral(SURVIEW_TEST_FIXTURES "/board-BA0670A5.json");

    void fill(MainWindow &window)
    {
        window.openBoardFile(m_board);
        window.addStates(m_dir.filePath("creep"));
        RegionShape box;
        box.kind = RegionShape::Rectangle;
        box.points = {{230, 200}, {440, 600}};
        RegionOfInterest region;
        region.shapes = {box};
        QVERIFY(QMetaObject::invokeMethod(&window, "onRoiDrawn", Q_ARG(RegionOfInterest, region)));
        for (QSpinBox *spin : window.findChildren<QSpinBox *>()) {
            if (spin->suffix().contains("px") && spin->value() == 5)
                spin->setValue(16);
        }
    }

private slots:
    void cleanup() { QCOMPARE(m_messages.join('\n'), QString()); m_messages.clear(); }

    void initTestCase()
    {
        auto *reader = new QTimer(this);
        connect(reader, &QTimer::timeout, this, [this] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                m_messages << box->text();
                box->accept();
            }
        });
        reader->start(50);
        setDefaultsPathForTesting(m_dir.filePath("defaults.json"));
        const view_photos::Studio studio;
        view_photos::Scene scene;
        int seed = 1;
        const auto photograph = [&](const QString &state, int photographs) {
            QVERIFY(QDir().mkpath(m_dir.filePath("creep/" + state)));
            for (int k = 0; k < photographs; k++) {
                const cv::Mat photo = studio.photograph(scene, view_photos::place(k == 0 ? 1 : -26 + 10 * k, k % 2 ? 11 : -10, 428), seed++);
                cv::imwrite(m_dir.filePath(QString("creep/%1/shot_%2.png").arg(state).arg(k + 1)).toStdString(), photo);
            }
        };
        photograph("week 0", 6);
        photograph("week 1", 2);
        scene.specimen.middle += cv::Vec3d(0, 0.3, 0);
        photograph("week 9", 6);
        scene.specimen.middle += cv::Vec3d(0, 0.2, 0);
        photograph("week 10", 6);
    }

    void the_window_says_what_it_is_for_and_what_is_still_missing()
    {
        MainWindow window;
        auto *around = showing<QCheckBox>(&window, carriedCameraLabel());
        auto *two = showing<QCheckBox>(&window, twoCamerasLabel());
        QVERIFY(around && !around->isChecked());
        QVERIFY(showing<QLabel>(&window, "with a calibration board beside it in every picture"));
        QVERIFY(projectRows(&window).filter("States").isEmpty());
        QAction *run = action(&window, "Run Correlation");
        two->click();
        around->click();
        QVERIFY(!two->isChecked());             // one or the other
        QVERIFY(run->toolTip().contains("calibration board"));
        QVERIFY(!showing<QCheckBox>(&window, "Re-anchor")->isEnabled());
        window.openBoardFile(m_board);
        QVERIFY(showing<QLabel>(&window, "Measure both check lengths"));
        QVERIFY(run->toolTip().contains("photographs of each state"));
        window.addStates(m_dir.filePath("creep/week 0"));
        QVERIFY(run->toolTip().contains("second state"));
        window.addStates(m_dir.filePath("creep"));
        QVERIFY2(run->isEnabled(), qPrintable(run->toolTip()));
        const QStringList rows = projectRows(&window);
        QCOMPARE(rows.filter("week 0 - the first state, 6 photographs").size(), 1);
        QCOMPARE(rows.filter("week 1 - skipped: it has 2 photographs").size(), 1);
        QVERIFY(rows.indexOf("week 9 - 6 photographs") < rows.indexOf("week 10 - 6 photographs"));
        QCOMPARE(rows.filter("the reference image").size(), 1);
        QVERIFY(rows.filter("Target images").isEmpty());
        QVERIFY(showing<QLabel>(&window, "open another of the first state as the reference image"));

        // Another photograph to draw on.
        window.openReferenceImage(m_dir.filePath("creep/week 0/shot_3.png"));
        QVERIFY(run->isEnabled());
        QCOMPARE(projectRows(&window).filter("shot_3.png - the reference image").size(), 1);
        window.openReferenceImage(m_dir.filePath("creep/week 9/shot_3.png"));
        QVERIFY(!run->isEnabled() && run->toolTip().contains("first state, week 0"));

        around->click();
        QVERIFY(projectRows(&window).filter("week").isEmpty());
        QVERIFY(!run->isEnabled());
        QVERIFY(showing<QCheckBox>(&window, "Re-anchor")->isEnabled());
    }

    void a_creep_test_is_measured_shown_and_written_in_millimeters()
    {
        MainWindow window;
        window.resize(1500, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        fill(window);
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QVERIFY(!showing<QPushButton>(&window, "Add States")->isEnabled());
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 120000));
        const CorrelationResult &result = window.lastResult();
        QVERIFY(result.twoCameras.used && result.twoCameras.carried && result.restrictedToRoi);
        QVERIFY(result.converged > 0.95 * result.total());
        for (const CorrelationPoint &point : result.points)
            if (point.converged)
                QVERIFY2(std::fabs(point.space.movement() - 0.5) < 0.02, qPrintable(QString::number(point.space.movement())));
        QCOMPARE(projectRows(&window).filter(QRegularExpression("Frame [12]: week (9|10)")).size(), 2);
        const QString log = logText(&window);
        QVERIFY(log.contains("Skipping week 1"));
        QVERIFY(log.contains("6 photographs of the first state and 6 photographs of this one"));
        QCOMPARE(log.count("it stood still"), 4);       // the first state and the other, for two frames
        QCOMPARE(log.count("No code marker beside the board"), 2);
        QVERIFY(!log.contains("the pattern itself changed"));   // photographs from the side only look so
        QVERIFY(!log.contains("two cameras"));

        auto *view = window.findChild<ImageViewport *>();
        QCOMPARE(view->fieldChannel(), FieldChannel::Movement);
        QVERIFY(view->hasField());
        // ⚑ The field and the region are the reference photograph's, and no other's.
        pick(&window, "shot_4.png");
        QCOMPARE(view->record().fileName, QString("shot_4.png"));
        QVERIFY(!view->hasField());
        pick(&window, "Frame 1:");
        QCOMPARE(view->record().fileName, QString("shot_1.png"));
        QVERIFY(view->hasField());
        QVERIFY(action(&window, "Show the Surface in 3D")->isEnabled());
        QVERIFY(!action(&window, "Flip Between Photographs")->isEnabled());

        QVERIFY(window.exportFieldCsvTo(m_dir.filePath("out.csv")));
        QFile file(m_dir.filePath("out_0002.csv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains("dz_mm"));
        QCOMPARE(text.count("photograph of the first state: "), 6);
        QCOMPARE(text.count("photograph of this state: "), 6);
        QVERIFY(text.contains("week 10/shot_6.png, sha256 "));
        QVERIFY(QRegularExpression("calibration board sha256: [0-9a-f]{64}").match(text).hasMatch());
        QVERIFY(text.contains("check lengths as measured, mm: 64 and 48"));
        QVERIFY(!text.contains("right target image") && !text.contains("camera calibration"));
        QVERIFY(window.exportFieldTo(m_dir.filePath("out.pvd")));
    }

    void a_project_with_states_is_ready_again_after_reopening()
    {
        const QString path = m_dir.filePath("creep.svproj");
        {
            MainWindow window;
            fill(window);
            for (auto *spin : window.findChildren<QDoubleSpinBox *>())
                if (spin->suffix().contains("mm") && spin->value() == 64)
                    spin->setValue(64.05);
            QVERIFY(window.saveProjectTo(path));
        }
        MainWindow other;
        QVERIFY(other.openProjectFrom(path));
        QVERIFY(showing<QCheckBox>(&other, carriedCameraLabel())->isChecked());
        QVERIFY2(action(&other, "Run Correlation")->isEnabled(), qPrintable(action(&other, "Run Correlation")->toolTip()));
        QVERIFY(!projectRows(&other).filter("week 10 - 6 photographs").isEmpty());
        QVERIFY(other.roi().isValid());
        bool kept = false;
        for (auto *spin : other.findChildren<QDoubleSpinBox *>())
            kept = kept || spin->value() == 64.05;
        QVERIFY(kept);
        action(&other, "New Project")->trigger();
        QVERIFY(!showing<QCheckBox>(&other, carriedCameraLabel())->isChecked());
        QVERIFY(projectRows(&other).filter("week").isEmpty());
    }
};

QTEST_MAIN(TestCarriedWindow)
#include "test_carried_window.moc"
