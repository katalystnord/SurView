// The main window with two cameras: photographs and calibration in, a surface
// in millimeters on screen and out again. The real window, driven by what it
// says; photographs of a surface whose movement is known (stereo_photos.h).
//
// NEGATIVE CHECKS (2026-12-24), fourteen, each red: the field left on a right
// photograph, not put back on a left one, a gauge placed on a right one, a
// frame shown over one; one camera's run in place of two's; no hash of the
// calibration in the file; the right photographs or the calibration left out of
// the project; a new project still with two cameras; re-anchoring offered; the
// buttons live during a run; a frame listed in pixels; a skipped image not
// said. The maps of the other kind of run were not caught until
// each_run_offers_the_maps_of_the_cameras_it_used, because a second frame put
// the list right.
//
// The 3D view, six more, each red: seen from behind, drawn without perspective,
// turned back at every frame, left on an old frame, not told of a new one, not
// told of a new map (not caught until the case picked one).

#include "core/CalibrationFile.h"
#include "gui/MarkView.h"
#include "gui/MarksWindow.h"
#include "gui/PlotPanel.h"
#include "core/Defaults.h"
#include "core/FrameTime.h"
#include "core/TwoCameras.h"
#include "core/Visits.h"
#include "gui/CollapsibleSection.h"
#include "gui/ImageViewport.h"
#include "gui/MainWindow.h"
#include "gui/SurfaceWindow.h"

#include "stereo_photos.h"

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

#include <QVTKOpenGLNativeWidget.h>
#include <vtkRenderWindow.h>
#include <vtkRendererCollection.h>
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

class TestTwoCameraWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QStringList m_messages;     // every modal message the window raised
    Rig m_rig;
    QString m_calibration;
    QStringList m_left, m_right;    // the reference, then two frames

    // What a reader does before anything can run.
    void fill(MainWindow &window)
    {
        window.openReferenceImage(m_left.at(0));
        window.addTargetImages(m_left.mid(1));
        window.openCameraCalibration(m_calibration);
        window.openRightReferenceImage(m_right.at(0));
        window.addRightTargetImages(m_right.mid(1));
        RegionShape box;
        box.kind = RegionShape::Rectangle;
        box.points = {{200, 150}, {600, 480}};
        RegionOfInterest region;
        region.shapes = {box};
        QVERIFY(QMetaObject::invokeMethod(&window, "onRoiDrawn", Q_ARG(RegionOfInterest, region)));
        QVERIFY(window.roi().isValid());
        for (QSpinBox *spin : window.findChildren<QSpinBox *>()) {
            if (spin->suffix().contains("px") && spin->value() == 5)
                spin->setValue(16);
        }
    }

private slots:
    // None is expected, and unread it would hold the test for good.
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
        const cv::Mat drawing = pattern();
        Surface surface{0.0, 0.2, {0, 0, 420}};
        for (int i = 0; i < 3; i++) {
            for (int camera = 0; camera < 2; camera++) {
                const QString path = m_dir.filePath(QStringLiteral("%1_%2.png").arg(camera ? "right" : "left").arg(i));
                cv::imwrite(path.toStdString(), m_rig.photograph(camera, surface, drawing, 1 + 2 * i + camera));
                (camera ? m_right : m_left) << path;
            }
            surface.middle += cv::Vec3d(0, 0, -2);
        }
        // The file carries the board it was made with, and none is refused.
        QCOMPARE(readCalibrationBoard(QStringLiteral(SURVIEW_TEST_FIXTURES "/board-CFAEF2C3.json"), m_rig.c.board),
                 QString());
        m_calibration = m_dir.filePath("rig.calibration.json");
        QCOMPARE(writeCalibration(m_calibration, m_rig.c, "pin"), QString());
    }

    void the_window_says_what_two_cameras_are_for_and_what_is_still_missing()
    {
        MainWindow window;
        auto *two = showing<QCheckBox>(&window, twoCamerasLabel());
        QVERIFY(two && !two->isChecked());
        QVERIFY(showing<QLabel>(&window, "Calibrate Two Cameras"));
        QVERIFY(projectRows(&window).filter("Right").isEmpty());
        QAction *run = action(&window, "Run Correlation");
        two->click();
        QVERIFY(run->toolTip().contains("calibration"));
        QVERIFY(showing<QPushButton>(&window, "Calibration")->isEnabled());
        QVERIFY(!showing<QCheckBox>(&window, "Re-anchor")->isEnabled());

        window.openCameraCalibration(m_calibration);
        QVERIFY(run->toolTip().contains("left camera's reference"));
        window.openReferenceImage(m_left.at(0));
        QVERIFY(run->toolTip().contains("right camera's reference"));
        window.openRightReferenceImage(m_right.at(0));
        window.addTargetImages(m_left.mid(1));
        QVERIFY(run->toolTip().contains("right camera's target"));
        QVERIFY(!run->isEnabled());
        window.addRightTargetImages({m_right.at(2)});
        QVERIFY(run->isEnabled());
        const QStringList rows = projectRows(&window);
        QCOMPARE(rows.filter("left_2.png with right_2.png").size(), 1);
        QCOMPARE(rows.filter("left_1.png - skipped").size(), 1);
        QVERIFY(showing<QLabel>(&window, "1 left target image(s) will be skipped"));

        // One camera again is one camera.
        two->click();
        QVERIFY(projectRows(&window).filter("ight").isEmpty());
        QVERIFY(run->isEnabled());
        QVERIFY(showing<QCheckBox>(&window, "Re-anchor")->isEnabled());
    }

    // Red until 2026-12-28: a time was promised to a photograph with no partner, which no
    // run measures.
    void only_photographs_with_a_partner_are_promised_a_time()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.openReferenceImage(m_left.at(0));
        window.addTargetImages(m_left.mid(1));
        window.openCameraCalibration(m_calibration);
        window.openRightReferenceImage(m_right.at(0));
        window.addRightTargetImages(m_right.mid(1, 1));
        for (QComboBox *box : window.findChildren<QComboBox *>()) {
            for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources())
                if (choice.source == FrameTimeSource::FrameInterval && box->findText(choice.name) >= 0)
                    box->setCurrentIndex(box->findText(choice.name));
        }
        QStringList notes;
        for (QLabel *label : window.findChildren<QLabel *>())
            notes << label->text();
        QVERIFY2(notes.filter("One frame has a time").size() == 1, qPrintable(notes.filter("frame").join('|')));
        // and a record's clock may be one that counts from 1970
        bool wide = false;
        for (QDoubleSpinBox *box : window.findChildren<QDoubleSpinBox *>())
            wide = wide || (box->minimum() < -1.8e9 && box->maximum() > 1.8e9);
        QVERIFY(wide);
    }

    void a_test_seen_by_two_cameras_is_measured_and_shown_in_millimeters()
    {
        MainWindow window;
        window.resize(1500, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        fill(window);
        QAction *run = action(&window, "Run Correlation");
        QVERIFY(run->isEnabled());
        run->trigger();
        QVERIFY(!showing<QPushButton>(&window, "Right targets")->isEnabled());
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 120000));

        const CorrelationResult &result = window.lastResult();
        QVERIFY(result.twoCameras.used);
        QVERIFY(result.restrictedToRoi);
        QCOMPARE(result.converged, result.total());
        for (const CorrelationPoint &point : result.points)
            QVERIFY(std::fabs(point.space.movement() - 4) < 0.1);
        QVERIFY(!projectRows(&window).filter(QRegularExpression("Frame 2: left_2.png.*(3.9|4.0)\\d to 4.0\\d mm"))
                     .isEmpty());
        const QString log = logText(&window);
        QVERIFY(log.contains("left_1.png with right_1.png"));
        QVERIFY(log.contains("ICGN"));
        QVERIFY(log.contains(twoCameraLimitation()));

        const QStringList offered = maps(&window);
        QVERIFY2(offered.contains(fieldChannelName(FieldChannel::Height)), qPrintable(offered.join(", ")));
        QVERIFY(!offered.contains(fieldChannelName(FieldChannel::DisplacementX)));
        auto *view = window.findChild<ImageViewport *>();
        QCOMPARE(view->fieldChannel(), FieldChannel::Movement);
        QVERIFY(view->hasField());

        // ⚑ The field and the region are the left picture's.
        pick(&window, "right_1.png");
        QCOMPARE(view->record().fileName, QString("right_1.png"));
        QVERIFY(!view->hasField());
        pick(&window, "Left reference image");
        QVERIFY(view->hasField());
        pick(&window, "right_1.png");
        action(&window, "Extensometer")->trigger();
        QCOMPARE(view->record().fileName, QString("left_0.png"));
        view->cancelRoiDrawing();
        pick(&window, "right_1.png");
        pick(&window, "Frame 1:");
        QCOMPARE(view->record().fileName, QString("left_0.png"));
        QVERIFY(view->hasField());

        const QString table = m_dir.filePath("out.csv");
        QVERIFY(window.exportFieldCsvTo(table));
        QFile file(m_dir.filePath("out_0002.csv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains("dz_mm"));
        QVERIFY(text.contains("right target image: " + m_right.at(2)));
        QVERIFY(!text.contains("camera calibration sha256: \n"));
        QVERIFY(QRegularExpression("camera calibration sha256: [0-9a-f]{64}").match(text).hasMatch());
        QVERIFY(text.contains("subset radius") || text.contains("ICGN"));
    }

    // ⚑ The same photographs, with the plate's ends marked as standing still: now it was the cameras
    // that came nearer, and the middle of it has not moved.
    void with_ground_marked_the_cameras_moved_and_not_the_specimen()
    {
        MainWindow window;
        window.resize(1500, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(!action(&window, "Mark Ground")->isEnabled());
        fill(window);
        QVERIFY(action(&window, "Mark Ground")->isEnabled());
        RegionOfInterest region = window.roi();
        region.shapes[0].points = {{330, 150}, {470, 480}};
        for (const QRect &at : {QRect(120, 60, 170, 520), QRect(510, 60, 170, 520)}) {
            RegionShape ground;
            ground.kind = RegionShape::Rectangle;
            ground.role = RegionShape::Ground;
            ground.points = {at.topLeft(), at.bottomRight()};
            region.shapes.append(ground);
        }
        QVERIFY(QMetaObject::invokeMethod(&window, "onRoiDrawn", Q_ARG(RegionOfInterest, region)));
        QVERIFY(projectRows(&window).filter("not used").isEmpty());
        QVERIFY(projectRows(&window).filter("Ground unused").isEmpty());
        QVERIFY(projectRows(&window).filter("Ground fits").isEmpty());
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 120000));
        const CorrelationResult &result = window.lastResult();
        QCOMPARE(result.converged, result.total());
        for (const CorrelationPoint &point : result.points)
            QVERIFY2(point.space.movement() < 0.06, qPrintable(QString::number(point.space.movement())));
        QVERIFY(std::fabs(result.twoCameras.cameras.leftBy - 4) < 0.1);
        QVERIFY(logText(&window).contains("Where the cameras stood was found by the still ground"));

        const QString table = m_dir.filePath("ground.csv");
        QVERIFY(window.exportFieldCsvTo(table));
        QFile file(m_dir.filePath("ground_0002.csv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("by the still ground"));
    }

    void cameras_that_may_have_turned_are_put_right_by_the_speckle()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCheckBox *box = nullptr;
        for (QCheckBox *one : window.findChildren<QCheckBox *>())
            if (one->text().remove('&') == camerasTurnedLabel())
                box = one;
        QVERIFY(box && box->isHidden() && !box->isChecked());
        fill(window);
        QVERIFY(!box->isHidden());
        QVERIFY(showing<QLabel>(&window, "For cameras that were knocked") || !box->isVisible());
        box->click();
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 60000));
        const CorrelationResult &result = window.lastResult();
        QVERIFY(result.twoCameras.bySpeckle() && !result.twoCameras.byGround());
        // The plate only came nearer, 4 mm: as a whole, so none of it is given, and the screen says so.
        for (const CorrelationPoint &point : result.points)
            QVERIFY2(point.space.movement() < 0.3, qPrintable(QString::number(point.space.movement())));
        QVERIFY(logText(&window).contains("was found from the speckle"));
        QVERIFY(showing<QLabel>(&window, "What all points did as one is not known"));
        const QString table = m_dir.filePath("turned.csv");
        QVERIFY(window.exportFieldCsvTo(table));
        QFile file(m_dir.filePath("turned_0002.csv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("was found from the speckle"));
        QVERIFY(!logText(&window).contains("times as far apart"));

        // With a length that did not change, how far apart they stand as well. Marked as on the picture, and said there.
        const auto rows = [&] { return projectRows(&window).join('\n'); };
        QVERIFY(showing<QLabel>(&window, "mark a known length"));
        action(&window, "Mark Known Length")->trigger();
        QVERIFY(showing<QLabel>(&window, "How far apart the cameras stand is taken from it"));
        window.findChild<ImageViewport *>()->cancelExtensometerPlacement();
        QVERIFY(QMetaObject::invokeMethod(&window, "onKnownLengthPlaced", Q_ARG(QPoint, QPoint(150, 90)), Q_ARG(QPoint, QPoint(640, 95))));
        QCOMPARE(window.measuredFrames(), 0);       // measured without it
        QVERIFY2(rows().contains("known length") && !rows().contains("not used: known"), qPrintable(rows()));
        QVERIFY(logText(&window).contains("how far apart the two cameras stand"));
        box->click();
        QVERIFY2(rows().contains("not used: known"), qPrintable(rows()));
        box->click();
        QVERIFY(!rows().contains("not used: known"));
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 60000));
        const CamerasMoved &now = window.lastResult().twoCameras.cameras;
        QVERIFY2(std::fabs(now.apart - 1) < 0.002 && now.lengthSure > 0, qPrintable(QString::number(now.apart)));
        // what counts is the plate, which only came nearer
        double stretch = 0;
        int n = 0;
        for (const CorrelationPoint &point : window.lastResult().points)
            if (point.strainFitted) {
                stretch += double(point.exx + point.eyy) / 2;
                n++;
            }
        QVERIFY2(n > 20 && std::fabs(stretch / n) < 4 * window.lastResult().twoCameras.stretchUncertain && std::fabs(stretch / n) < 0.0004,
                 qPrintable(QString::number(stretch / n)));
        QVERIFY(logText(&window).contains("times as far apart"));
        action(&window, "Remove Known Length")->trigger();
        QCOMPARE(window.measuredFrames(), 0);
    }

    void photographs_of_one_visit_are_combined_with_their_partners()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        fill(window);
        for (QLabel *label : window.findChildren<QLabel *>())
            if (label->text().remove('&') == photographsPerVisitLabel())
                qobject_cast<QSpinBox *>(label->buddy())->setValue(2);
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        // the reference with 1, 2 mm nearer, and then 2 alone, 4 mm
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 1; }, 120000));
        for (const CorrelationPoint &point : window.lastResult().points)
            QVERIFY(std::fabs(point.space.movement() - 3) < 0.1);
        const QString table = m_dir.filePath("visit.csv");
        QVERIFY(window.exportFieldCsvTo(table));
        QFile file(table);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains("right photograph of this visit: " + m_right.at(2)));
        QVERIFY(text.contains("right photograph of the reference visit: " + m_right.at(1)));
    }

    void the_surface_can_be_turned_and_is_not_drawn_mirrored()
    {
        MainWindow window;
        window.resize(1200, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QAction *show = action(&window, "Show the Surface in 3D");
        QVERIFY(!show->isEnabled() && show->toolTip().contains("two cameras"));
        fill(window);
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 2; }, 60000));
        QVERIFY(logText(&window).contains("Show the Surface in 3D"));
        QVERIFY(show->isEnabled());
        show->trigger();
        auto *surface = window.findChild<SurfaceWindow *>();
        QVERIFY(surface && QTest::qWaitForWindowExposed(surface));
        QCOMPARE(surface->shape().at.size(), window.lastResult().points.size());
        QVERIFY(showing<QLabel>(surface, "Frame 2, left_2.png"));
        QVERIFY(showing<QLabel>(surface, "true size"));
        QVERIFY(!surface->renderer()->GetActiveCamera()->GetParallelProjection());

        // Seen from the front, right is right and down is down, as in the left
        // photograph.
        showing<QPushButton>(surface, "Front")->click();
        const auto onScreen = [&](int i) {
            const auto &at = surface->shape().at.at(i);
            surface->renderer()->SetWorldPoint(at[0], at[1], at[2], 1);
            surface->renderer()->WorldToDisplay();
            const double *p = surface->renderer()->GetDisplayPoint();
            return QPointF(p[0], -p[1]);
        };
        const int last = int(surface->shape().at.size()) - 1;
        QVERIFY(onScreen(last).x() > onScreen(0).x() + 50);
        QVERIFY(onScreen(last).y() > onScreen(0).y() + 50);

        for (auto *spin : surface->findChildren<QDoubleSpinBox *>())
            spin->setValue(20);
        QVERIFY(showing<QLabel>(surface, "NOT its true shape"));

        // It follows the main window, from the side chosen.
        double before[3], after[3];
        surface->renderer()->GetActiveCamera()->GetPosition(before);
        pick(&window, "Frame 1:");
        surface->renderer()->GetActiveCamera()->GetPosition(after);
        QVERIFY(showing<QLabel>(surface, "Frame 1, left_1.png"));
        QCOMPARE(after[0], before[0]);
        QCOMPARE(after[2], before[2]);
        for (auto *box : window.findChild<ImageViewport *>()->findChildren<QComboBox *>()) {
            const int height = box->findText(fieldChannelName(FieldChannel::Height));
            if (height >= 0)
                box->setCurrentIndex(height);
        }
        QCOMPARE(surface->channel(), FieldChannel::Height);
    }

    // Of a specimen as deep as it is wide. ⚑ In a small window: letters keep their size, and in a large
    // one they have room anyway, so there this passes without the fix. NEGATIVE CHECK (2026-12-28): the view
    // fitted to the surface alone, red.
    void the_names_of_the_axes_have_room_however_a_column_is_looked_at()
    {
        QVector<SurfaceWindow::Side> sides;
        for (int half = 0; half < 2; half++) {
            CorrelationResult result;
            result.twoCameras.used = true;
            result.gridColumns = 11;
            result.gridRows = 19;
            result.step = 10;
            for (int row = 0; row < 19; row++) {
                for (int column = 0; column < 11; column++) {
                    CorrelationPoint point;
                    point.x = 100 + 10 * column;
                    point.y = 100 + 10 * row;
                    point.converged = true;
                    point.gridIndex = 11 * row + column;
                    const double turn = CV_PI * (half + row / 18.0);
                    point.space.located = point.space.measured = true;
                    point.space.x = 5 * column - 25;
                    point.space.y = 25 * std::cos(turn);
                    point.space.z = 25 * std::sin(turn);
                    point.space.dx = 0.01 * column;
                    result.points.append(point);
                }
            }
            result.converged = int(result.points.size());
            sides.append({result, QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_reference.tif")});
        }
        SurfaceWindow window;
        window.resize(760, 560);
        window.showFrame(sides, FieldChannel::MovementX, "a column");
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(window.shape(1).quads.size(), 180);

        // One color behind it, so that whatever else is at the edge is something drawn there.
        window.findChild<QVTKOpenGLNativeWidget *>()->renderWindow()->GetRenderers()->GetFirstRenderer()
            ->GradientBackgroundOff();
        window.findChild<QVTKOpenGLNativeWidget *>()->renderWindow()->Render();
        const auto cutOff = [&] {
            const QImage picture = window.findChild<QVTKOpenGLNativeWidget *>()->grab().toImage();
            const QRgb ground = picture.pixel(0, 0);
            int reached = 0;
            for (int x = 0; x < picture.width(); x++)
                for (int y : {0, 1, picture.height() - 2, picture.height() - 1})
                    reached += picture.pixel(x, y) != ground;
            for (int y = 0; y < picture.height(); y++)
                for (int x : {0, 1, picture.width() - 2, picture.width() - 1})
                    reached += picture.pixel(x, y) != ground;
            return reached;
        };
        QTest::qWait(300);
        QStringList cut;
        if (const int n = cutOff())
            cut << QString("as it opens: %1").arg(n);
        for (const char *from : {"Front", "Side", "Top"}) {
            showing<QPushButton>(&window, from)->click();
            QTest::qWait(200);
            if (const int n = cutOff())
                cut << QString("%1: %2").arg(from).arg(n);
        }
        QVERIFY2(cut.isEmpty(), qPrintable(cut.join(", ")));
    }

    // One frame, so the list of maps is the one the bar was built with.
    void each_run_offers_the_maps_of_the_cameras_it_used()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QStringList left = m_left, right = m_right;
        m_left.removeLast();
        m_right.removeLast();
        fill(window);
        m_left = left;
        m_right = right;
        QAction *run = action(&window, "Run Correlation");
        const auto measure = [&] {
            run->trigger();
            return QTest::qWaitFor([&] { return run->isEnabled() && window.measuredFrames() == 1; }, 60000);
        };
        auto *view = window.findChild<ImageViewport *>();
        QVERIFY(measure());
        QVERIFY(maps(&window).contains(fieldChannelName(FieldChannel::Height)));
        showing<QCheckBox>(&window, twoCamerasLabel())->click();
        QVERIFY(measure());
        QVERIFY(!window.lastResult().twoCameras.used);
        QCOMPARE(view->fieldChannel(), FieldChannel::DisplacementMagnitude);
        QVERIFY(maps(&window).contains(fieldChannelName(FieldChannel::DisplacementX)));
        QVERIFY(!maps(&window).contains(fieldChannelName(FieldChannel::Height)));
    }

    void separate_marks_of_such_a_project_are_followed_by_both_cameras()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        fill(window);
        action(&window, "Follow Separate Marks")->trigger();
        auto *marks = window.findChild<MarksWindow *>();
        QVERIFY(marks && marks->isVisible());
        QVERIFY(showing<QLabel>(marks, "measured in millimeters"));
        QPushButton *add = showing<QPushButton>(marks, "Add by Clicking");
        add->click();
        auto *view = marks->findChild<MarkView *>();
        for (const QPointF &at : {QPointF(250, 200), QPointF(540, 220), QPointF(400, 450)}) {
            QTest::mouseClick(view, Qt::LeftButton, {}, view->toWidget(at).toPoint());
            QTRY_VERIFY_WITH_TIMEOUT(!marks->isBusy(), 30000);
        }
        QCOMPARE(marks->marks().size(), 3);
        showing<QPushButton>(marks, "Follow")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!marks->isBusy(), 60000);
        QCOMPARE(marks->frames().size(), 2);
        // 2 mm nearer in each frame, on a plane that stands 0.2 radians aslant
        for (int f = 0; f < 2; f++) {
            for (const MarkReading &r : marks->frames().at(f).readings) {
                QVERIFY2(r.found, qPrintable(r.why));
                QVERIFY2(std::abs(r.movement.z - 2 * (f + 1) * std::cos(0.2)) < 0.03, qPrintable(QString::number(r.movement.z)));
            }
        }
        auto *plot = window.findChild<PlotPanel *>();
        QComboBox *curves = nullptr;
        for (auto *box : plot->findChildren<QComboBox *>())
            if (box->findText("Marks: M1, Movement toward the cameras") >= 0)
                curves = box;
        QVERIFY(curves);
        curves->setCurrentIndex(curves->findText("Marks: M1, Movement toward the cameras"));
        QCOMPARE(plot->currentSeries().unit, QString("mm"));

        // one camera again, and it is pixels again
        showing<QCheckBox>(&window, twoCamerasLabel())->click();
        QVERIFY(marks->frames().isEmpty());
        QVERIFY(!showing<QLabel>(marks, "measured in millimeters"));
    }

    void a_project_with_two_cameras_is_measured_the_same_after_reopening()
    {
        const QString path = m_dir.filePath("rig.svproj");
        {
            MainWindow window;
            fill(window);
            QVERIFY(window.saveProjectTo(path));
        }
        MainWindow other;
        QVERIFY(other.openProjectFrom(path));
        QVERIFY(showing<QCheckBox>(&other, twoCamerasLabel())->isChecked());
        QVERIFY2(action(&other, "Run Correlation")->isEnabled(),
                 qPrintable(action(&other, "Run Correlation")->toolTip()));
        const QStringList rows = projectRows(&other);
        QVERIFY(!rows.filter("rig.calibration.json").isEmpty());
        QVERIFY(!rows.filter("left_1.png with right_1.png").isEmpty());
        QCOMPARE(other.findChild<ImageViewport *>()->record().fileName, QString("left_0.png"));

        action(&other, "New Project")->trigger();
        QVERIFY(!showing<QCheckBox>(&other, twoCamerasLabel())->isChecked());
        QVERIFY(projectRows(&other).filter("ight").isEmpty());
    }
};

QTEST_MAIN(TestTwoCameraWindow)
#include "test_two_camera_window.moc"
