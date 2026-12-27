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
//
// Several sides, the same day, eight, each red: a region not kept with its side; the side on screen saved as the
// first; every result given to the side on screen; the wrong reference photograph in a file, and the other sides'
// results kept when one is removed (neither caught until the case looked at the side that is NOT on screen); frames
// of an old region left in the list; one side in 3D; another moment shown when the side changes.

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
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <vtkCamera.h>
#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>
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

    static void draw(MainWindow &window, QPoint from, QPoint to)
    {
        RegionShape box;
        box.kind = RegionShape::Rectangle;
        box.points = {from, to};
        RegionOfInterest region;
        region.shapes = {box};
        QVERIFY(QMetaObject::invokeMethod(&window, "onRoiDrawn", Q_ARG(RegionOfInterest, region)));
    }

    void fill(MainWindow &window)
    {
        window.openBoardFile(m_board);
        window.addStates(m_dir.filePath("creep"));
        draw(window, {230, 200}, {440, 600});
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

    // Picked from the list, given a region of its own, and measured with the first in one run.
    void another_side_is_measured_with_the_first_and_shown_with_it()
    {
        MainWindow window;
        window.resize(1500, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        fill(window);
        auto *view = window.findChild<ImageViewport *>();
        auto *add = showing<QPushButton>(&window, "Add This Side"), *remove = showing<QPushButton>(&window, "Remove Side");
        QVERIFY(showing<QLabel>(&window, "To measure all round a specimen"));
        QVERIFY(!add->isEnabled() && add->toolTip().contains("first pick a photograph of the first state"));
        QVERIFY(!remove->isEnabled());
        QCOMPARE(projectRows(&window).filter("Side 1: shot_1.png").size(), 1);
        pick(&window, "shot_6.png");
        QVERIFY2(add->isEnabled() && add->toolTip().contains("shot_6.png"), qPrintable(add->toolTip()));
        add->click();
        QCOMPARE(view->record().fileName, QString("shot_6.png"));
        QVERIFY(!add->isEnabled());                     // it is one now
        QVERIFY(!window.roi().isValid());               // and nothing of the other's is on it
        QCOMPARE(projectRows(&window).filter("Side 2: shot_6.png, no region - shown").size(), 1);
        draw(window, {260, 220}, {460, 580});
        QVERIFY(showing<QLabel>(&window, "2 sides are measured"));
        pick(&window, "Side 1:");
        QCOMPARE(view->record().fileName, QString("shot_1.png"));
        QCOMPARE(window.roi().bounds().left(), 230);
        pick(&window, "Side 2:");
        QCOMPARE(window.roi().bounds().left(), 260);

        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 120000));
        QCOMPARE(window.lastResult().twoCameras.side, 1);
        QCOMPARE(window.lastResult().twoCameras.sides, 2);
        const auto right = [&window] {
            int n = 0;
            for (const CorrelationPoint &point : window.lastResult().points)
                n += point.converged && std::fabs(point.space.movement() - 0.5) < 0.02;
            return n > 0.95 * window.lastResult().total();
        };
        QVERIFY(right());
        const QString log = logText(&window);
        QVERIFY(log.contains("Side 1 of 2 is seen on shot_1.png") && log.contains("Side 2 of 2 is seen on shot_6.png"));
        QCOMPARE(log.count("This is side 1 of 2."), 2);
        QCOMPARE(log.count(QRegularExpression("Side 1 shows [0-9]+ of the same spots")), 2);

        // Both at once in 3D, lying in one surface where both show it.
        action(&window, "Show the Surface in 3D")->trigger();
        auto *surface = window.findChild<SurfaceWindow *>();
        QCOMPARE(surface->sides(), 2);
        QVERIFY(showing<QLabel>(surface, "2 sides of it"));
        int near = 0;
        for (const auto &a : surface->shape(0).at)
            for (const auto &b : surface->shape(1).at)
                near += std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < 1.0;
        QVERIFY2(near > 50, qPrintable(QString::number(near)));

        // The same moment from the other side, on its own photograph.
        pick(&window, "Frame 1:");
        pick(&window, "Side 1:");
        QCOMPARE(view->record().fileName, QString("shot_1.png"));
        QVERIFY(view->hasField());
        QCOMPARE(window.lastResult().twoCameras.side, 0);
        QVERIFY(std::fabs(window.lastResult().points.first().space.movement() - 0.3) < 0.02);
        QCOMPARE(projectRows(&window).filter(QRegularExpression("^Frame [12]:")).size(), 2);

        // A file for each side, and one of them all under the name that was given.
        QVERIFY(window.exportFieldTo(m_dir.filePath("round.pvd")));
        QFile series(m_dir.filePath("round.pvd"));
        QVERIFY(series.open(QIODevice::ReadOnly));
        const QByteArray listed = series.readAll();
        QVERIFY(listed.contains("round_0002.vtu") && !listed.contains("side"));
        QVERIFY(QFile::exists(m_dir.filePath("round_side1_0002.vtu")) && QFile::exists(m_dir.filePath("round_side2_0001.vtu")));
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(qPrintable(m_dir.filePath("round_0002.vtu")));
        reader->Update();
        vtkUnstructuredGrid *all = reader->GetOutput();
        vtkDataArray *whose = all->GetPointData()->GetArray("side"), *moved = all->GetPointData()->GetArray("displacement_magnitude");
        QVERIFY(whose && moved);
        QCOMPARE(whose->GetRange()[0], 1.0);
        QCOMPARE(whose->GetRange()[1], 2.0);
        QVERIFY(all->GetNumberOfPoints() > window.lastResult().total() + 100 && all->GetNumberOfCells() > 200);
        QVERIFY(std::fabs(moved->GetTuple1(all->GetNumberOfPoints() - 1) - 0.5) < 0.02);
        double box[6];
        all->GetBounds(box);
        QVERIFY(box[5] - box[4] < 40);          // one specimen, not two that lie across each other
        QVERIFY(window.exportFieldCsvTo(m_dir.filePath("round.csv")));
        QFile table(m_dir.filePath("round_side2_0001.csv"));
        QVERIFY(table.open(QIODevice::ReadOnly));
        const QByteArray text = table.readAll();
        QVERIFY(text.contains("reference image: " + m_dir.filePath("creep/week 0/shot_6.png").toUtf8()));
        QVERIFY(text.contains("This is side 2 of 2.") && text.contains("from this side's axes to the first side's"));
        QVERIFY(!QFile::exists(m_dir.filePath("round_0001.csv")));
        QFile first(m_dir.filePath("round_side1_0001.csv"));    // measured while the other was on screen
        QVERIFY(first.open(QIODevice::ReadOnly));
        QVERIFY(first.readAll().contains("reference image: " + m_dir.filePath("creep/week 0/shot_1.png").toUtf8()));

        // ⚑ Force and time are counted from one photograph, the first side's, whichever is on screen.
        for (QComboBox *choice : window.findChildren<QComboBox *>())
            if (const int typed = choice->findText("Typed", Qt::MatchContains); typed >= 0)
                choice->setCurrentIndex(typed);
        for (QTableWidget *forces : window.findChildren<QTableWidget *>())
            if (forces->item(0, 0) && forces->item(0, 0)->text().startsWith("Reference"))
                forces->item(0, 1)->setText("26.5");
        pick(&window, "Side 2:");
        QVERIFY(window.exportFieldTo(m_dir.filePath("force.pvd")));
        vtkNew<vtkXMLUnstructuredGridReader> with;
        with->SetFileName(qPrintable(m_dir.filePath("force_side1_0001.vtu")));
        with->Update();
        vtkDataArray *force = with->GetOutput()->GetFieldData()->GetArray("reference_force_N");
        QVERIFY(force);
        QCOMPARE(force->GetTuple1(0), 26.5);

        // ⚑ Another region: what was measured over the old one is gone, from the list too. The other side keeps its own.
        pick(&window, "Side 2:");
        draw(window, {250, 210}, {430, 590});
        QVERIFY(projectRows(&window).filter(QRegularExpression("^Frame ")).isEmpty());
        QVERIFY(!view->hasField());
        pick(&window, "Side 1:");
        QCOMPARE(window.measuredFrames(), 2);
        pick(&window, "Side 2:");
        QVERIFY(remove->isEnabled());
        remove->click();
        // The other's results as well: they say which side of how many they are.
        QCOMPARE(window.measuredFrames(), 0);
        QCOMPARE(view->record().fileName, QString("shot_1.png"));
        QCOMPARE(window.roi().bounds().left(), 230);
        QVERIFY(projectRows(&window).filter("Side 2").isEmpty());
        QVERIFY(run->isEnabled());
    }

    void a_project_keeps_its_sides_whichever_is_shown()
    {
        const QString path = m_dir.filePath("round.svproj");
        {
            MainWindow window;
            fill(window);
            QVERIFY(window.addSide(m_dir.filePath("creep/week 0/shot_4.png")));
            draw(window, {260, 220}, {460, 580});
            QVERIFY(!window.addSide(m_dir.filePath("creep/week 0/shot_4.png")));        // twice
            QVERIFY(!window.addSide(m_dir.filePath("creep/week 9/shot_2.png")));        // another state's
            QVERIFY(window.saveProjectTo(path));
        }
        MainWindow other;
        QVERIFY(other.openProjectFrom(path));
        QVERIFY(action(&other, "Run Correlation")->isEnabled());
        QCOMPARE(projectRows(&other).filter("Side 1: shot_1.png - shown").size(), 1);
        QCOMPARE(projectRows(&other).filter("Side 2: shot_4.png").size(), 1);
        QCOMPARE(other.roi().bounds().left(), 230);
        pick(&other, "Side 2:");
        QCOMPARE(other.roi().bounds().left(), 260);
        action(&other, "New Project")->trigger();
        QVERIFY(projectRows(&other).filter("Side ").isEmpty());
        other.addStates(m_dir.filePath("creep"));
        QCOMPARE(projectRows(&other).filter("Side ").size(), 1);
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
