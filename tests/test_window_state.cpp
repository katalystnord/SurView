// What the main window keeps when something else changes: a field, a region and a mark belong to the photographs,
// the side and the run they came from, and to no others. The real window, driven by what it says. All of these
// were wrong on 2026-12-27, found by a second reader and not by a test.
//
// NEGATIVE CHECKS (2026-12-27). Every case was red before the mending. After it, twelve, each red: the menu left open
// during a run; the region neither locked nor guarded (⚑ either alone is enough, so taking one away is not noticed);
// files by the sides listed; the field kept on another reference; a mark not ended; gauges kept; curves kept; a region
// put on the next photograph; the second state made the first; the force of the side shown; marks that follow the
// side; one photograph a side twice. 2026-12-28, each red: a shape begun beside a gauge; no Escape; a gauge's
// words for every empty curve; one frame without what is said of its force. 2027-01-01: a row of the plot's controls that
// cannot break, red at 1248 px; one that breaks and does not say how high it is then, red in the walkthrough.

#include "core/Defaults.h"
#include "core/TwoCameras.h"
#include "core/CarriedCamera.h"
#include "gui/ImageViewport.h"
#include "gui/FigureWindow.h"
#include "gui/MainWindow.h"
#include "gui/MarksWindow.h"
#include "gui/PlotPanel.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QTreeWidget>
#include <QtTest>

#include <vtkDataArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

namespace {

template <typename T>
T *showing(QWidget *root, const QString &text)
{
    for (T *one : root->findChildren<T *>())
        if (one->text().contains(text, Qt::CaseInsensitive))
            return one;
    return nullptr;
}

QAction *action(QWidget *root, const QString &text)
{
    for (QAction *one : root->findChildren<QAction *>())
        if (one->text().remove('&').contains(text, Qt::CaseInsensitive))
            return one;
    return nullptr;
}

QStringList projectRows(QWidget *root)
{
    QStringList rows;
    for (QTreeWidgetItemIterator it(root->findChild<QTreeWidget *>()); *it; ++it)
        if (!(*it)->isHidden() && !((*it)->parent() && (*it)->parent()->isHidden()))
            rows << (*it)->text(0);
    return rows;
}

void pick(QWidget *root, const QString &text)
{
    auto *tree = root->findChild<QTreeWidget *>();
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if ((*it)->text(0).startsWith(text))
            return tree->setCurrentItem(*it);
    QFAIL(qPrintable("no row begins with " + text));
}

QString logText(QWidget *root)
{
    QString all;
    for (auto *view : root->findChildren<QPlainTextEdit *>())
        all += view->toPlainText();
    return all;
}

RegionOfInterest box(QPoint from, QPoint to)
{
    RegionShape shape;
    shape.kind = RegionShape::Rectangle;
    shape.points = {from, to};
    RegionOfInterest region;
    region.shapes = {shape};
    return region;
}

void draw(MainWindow &window, QPoint from, QPoint to)
{
    const RegionOfInterest region = box(from, to);
    QVERIFY(QMetaObject::invokeMethod(&window, "onRoiDrawn", Q_ARG(RegionOfInterest, region)));
}

} // namespace

class TestWindowState : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QStringList m_messages;
    const QString m_reference = QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_reference.tif");
    QStringList m_targets;

    void pair(MainWindow &window)
    {
        window.resize(1300, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.openReferenceImage(m_reference);
        window.addTargetImages(m_targets);
        for (QSpinBox *spin : window.findChildren<QSpinBox *>())
            if (spin->suffix().contains("px") && spin->value() == 5)
                spin->setValue(12);
    }
    void measure(MainWindow &window)
    {
        QAction *run = action(&window, "Run Correlation");
        QVERIFY2(run->isEnabled(), qPrintable(run->toolTip()));
        run->trigger();
        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled(); }, 120000));
        QCOMPARE(window.measuredFrames(), int(m_targets.size()));
    }
    void click(ImageViewport *view, QPointF pixel)
    {
        QPointF at;
        QVERIFY(view->widgetPositionForImagePixel(pixel, at));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }

    // The Analysis panel's own, by the name that stands beside it.
    QSpinBox *radius(MainWindow &window)
    {
        for (QFormLayout *form : window.findChildren<QFormLayout *>())
            for (QSpinBox *spin : window.findChildren<QSpinBox *>())
                if (auto *label = qobject_cast<QLabel *>(form->labelForField(spin)); label && label->text() == "Subset radius")
                    return spin;
        return nullptr;
    }

private slots:
    void cleanup() { m_messages.clear(); }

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
        for (int k = 1; k <= 3; k++) {
            m_targets << m_dir.filePath(QString("load_%1.tif").arg(k));
            QVERIFY(QFile::copy(QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_target.tif"), m_targets.last()));
        }
        // Three states of four photographs each. Nothing is measured in them here.
        cv::Mat noise(300, 400, CV_8U);
        cv::RNG random(5);
        for (const char *state : {"a", "b", "c"}) {
            QVERIFY(QDir().mkpath(m_dir.filePath(QString("states/%1").arg(state))));
            for (int k = 1; k <= 4; k++) {
                random.fill(noise, cv::RNG::UNIFORM, 0, 255);
                cv::imwrite(m_dir.filePath(QString("states/%1/p%2.png").arg(state).arg(k)).toStdString(), noise);
            }
        }
    }

    // ⚑ A corner dragged after the second frame had come in emptied the list the third was put into by number.
    void nothing_a_run_depends_on_can_be_changed_while_it_runs()
    {
        MainWindow window;
        pair(window);
        draw(window, {60, 60}, {200, 180});
        auto *view = window.findChild<ImageViewport *>();
        const QStringList locked{"New Project", "Open Project", "Import Reference Image", "Import Target Image", "Open Camera Calibration",
                                 "Import Right Reference", "Import Right Target", "Open Calibration Board", "Add States from"};
        for (const QString &name : locked)
            QVERIFY2(action(&window, name) && action(&window, name)->isEnabled(), qPrintable(name));
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        for (const QString &name : locked)
            QVERIFY2(!action(&window, name)->isEnabled(), qPrintable(name));
        QVERIFY(!action(&window, "Open Example")->isEnabled());

        const RegionOfInterest before = window.roi();
        QPointF corner, away, edge;
        QVERIFY(view->widgetPositionForImagePixel({200, 180}, corner) && view->widgetPositionForImagePixel({150, 120}, away)
                && view->widgetPositionForImagePixel({130, 60}, edge));
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, corner.toPoint());
        QTest::mouseMove(view, away.toPoint());
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, away.toPoint());
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, away.toPoint());
        QTest::mouseMove(view, away.toPoint() + QPoint(40, 10));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, away.toPoint() + QPoint(40, 10));
        QTest::mouseDClick(view, Qt::LeftButton, Qt::NoModifier, edge.toPoint());
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, corner.toPoint());
        QCOMPARE(window.roi().shapes, before.shapes);

        QVERIFY(QTest::qWaitFor([&] { return run->isEnabled(); }, 120000));
        QCOMPARE(window.measuredFrames(), 3);
        QVERIFY(view->hasField());
        for (const QString &name : locked)
            QVERIFY2(action(&window, name)->isEnabled(), qPrintable(name));
        QVERIFY(action(&window, "Open Example")->isEnabled());
        // And the corner is there to be dragged again.
        QVERIFY(view->widgetPositionForImagePixel({200, 180}, corner) && view->widgetPositionForImagePixel({150, 120}, away));
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, corner.toPoint());
        QTest::mouseMove(view, away.toPoint());
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, away.toPoint());
        QVERIFY(window.roi().shapes != before.shapes);
    }

    // ⚑ The file under the name that was given held every point at 0, 0, 0, moved by nothing, and solved.
    void sides_of_another_way_of_measuring_do_not_reach_the_files_of_this_one()
    {
        MainWindow window;
        window.openBoardFile(QStringLiteral(SURVIEW_TEST_FIXTURES "/board-BA0670A5.json"));
        window.addStates(m_dir.filePath("states"));
        QVERIFY(window.addSide(m_dir.filePath("states/a/p3.png")));
        showing<QCheckBox>(&window, carriedCameraLabel())->click();
        pair(window);
        measure(window);
        QVERIFY(window.exportFieldTo(m_dir.filePath("plain.vtu")));
        QVERIFY(window.exportFieldCsvTo(m_dir.filePath("plain.csv")));
        QVERIFY(QFile::exists(m_dir.filePath("plain_0001.csv")));
        QVERIFY(QDir(m_dir.path()).entryList({"plain_side*"}).isEmpty());
        QVERIFY(!logText(&window).contains("left out of the export"));
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(qPrintable(m_dir.filePath("plain_0001.vtu")));
        reader->Update();
        double bounds[6];
        reader->GetOutput()->GetBounds(bounds);
        QVERIFY(bounds[1] > 100);
    }

    void another_reference_photograph_takes_the_field_with_it()
    {
        MainWindow window;
        pair(window);
        measure(window);
        auto *view = window.findChild<ImageViewport *>();
        window.openReferenceImage(m_reference);         // the same one
        QCOMPARE(window.measuredFrames(), 3);
        window.openReferenceImage(QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_reference_glare.tif"));
        QVERIFY(!view->hasField());
        QCOMPARE(window.measuredFrames(), 0);
        QVERIFY(projectRows(&window).filter(QRegularExpression("^Frame ")).isEmpty());
        QVERIFY(logText(&window).contains("measured on another reference image"));
    }

    void a_mark_begun_on_one_photograph_is_not_ended_on_another()
    {
        MainWindow window;
        pair(window);
        auto *view = window.findChild<ImageViewport *>();
        action(&window, "Extensometer")->trigger();
        QVERIFY(view->isPlacingExtensometer());
        click(view, {80, 80});
        pick(&window, "load_2.tif");
        QVERIFY(!view->isPlacingExtensometer());
        action(&window, "Mark Landmark")->trigger();
        QVERIFY(view->isPlacingLandmark());
        QCOMPARE(view->record().fileName, QString("shift_reference.tif"));
        pick(&window, "load_1.tif");
        QVERIFY(!view->isPlacingLandmark());
    }

    void a_new_project_has_no_curves_or_gauges_of_the_last_one()
    {
        MainWindow window;
        pair(window);
        measure(window);
        auto *view = window.findChild<ImageViewport *>();
        action(&window, "Extensometer")->trigger();
        click(view, {80, 100});
        click(view, {180, 100});
        QCOMPARE(view->gaugesShown(), 1);
        auto *plot = window.findChild<PlotPanel *>();
        QVERIFY(!plot->currentSeries().points.isEmpty());
        action(&window, "New Project")->trigger();
        QCOMPARE(view->gaugesShown(), 0);
        QVERIFY(plot->currentSeries().points.isEmpty());
    }

    // ⚑ Two examples of one size opened after each other were measured as one sequence.
    // With a gauge half placed, a shape could be begun as well: two bars on the picture, and the clicks
    // meant for the shape went to the gauge.
    void a_shape_begun_ends_a_gauge_half_placed_and_escape_ends_either()
    {
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.openReferenceImage(QStringLiteral(SURVIEW_TEST_FIXTURES "/shift_reference.tif"));
        auto *view = window.findChild<ImageViewport *>();
        view->beginExtensometerPlacement();
        QVERIFY(view->isPlacingExtensometer());
        QTest::keyClick(view, Qt::Key_Escape);
        QVERIFY(!view->isPlacingExtensometer());

        view->beginLandmarkPlacement();
        QVERIFY(view->isPlacingLandmark());
        view->beginShapeDrawing(RegionShape::Rectangle, RegionShape::Add);
        QVERIFY(view->isDrawingRoi() && !view->isPlacingExtensometer());
        QTest::keyClick(view, Qt::Key_Escape);
        QVERIFY(!view->isDrawingRoi());
    }

    // Without strain, a curve of strain was explained by an extensometer nobody had placed; and one frame
    // alone lost what is said of its force.
    void the_plot_says_why_a_curve_is_empty_and_what_one_frame_lacks()
    {
        PlotPanel panel;
        CorrelationResult one;
        one.gridColumns = 1, one.gridRows = 1, one.step = 5;
        CorrelationPoint p;
        p.converged = true;
        p.u = 1.f;
        one.points.append(p);
        one.converged = 1;
        panel.setFrames({one});
        auto *choice = panel.findChildren<QComboBox *>().at(0), *against = panel.findChildren<QComboBox *>().at(1);
        const auto says = [&](const QString &what) {
            for (QLabel *label : panel.findChildren<QLabel *>())
                if (label->text().contains(what))
                    return true;
            return false;
        };
        choice->setCurrentIndex(choice->findText("Strain", Qt::MatchContains));
        QVERIFY(choice->currentText().contains("train"));
        QVERIFY(says("Strain was not fitted") && !says("xtensometer"));
        one.strainRequested = true;
        panel.setFrames({one});
        QVERIFY(says("Strain was fitted at no point") && !says("xtensometer"));

        FrameForces forces;
        forces.frames.append({true, 120.0});
        panel.setTimesAndForces({}, forces);
        choice->setCurrentIndex(0);
        against->setCurrentIndex(against->findText("Force"));
        QVERIFY(says("over 1 frame."));
        QVERIFY(says("The force on the reference image is not known"));
        // a gauge that cannot be read is still explained as one
        Extensometer gauge;
        gauge.name = "G";
        gauge.ax = 50, gauge.bx = 90;
        panel.setExtensometers({gauge});
        choice->setCurrentIndex(choice->findText("G,", Qt::MatchStartsWith));
        QVERIFY(says("An extensometer needs all"));
    }

    // On GitHub's Windows screen, 1024 wide, the panels together asked for some 1120, and the right
    // edge of the Point panel lay off the screen (2026-12-31).
    void every_panel_fits_a_small_screen()
    {
        MainWindow window;
        pair(window);
        const auto fits = [&window](const QString &when) {
            QCoreApplication::processEvents();
            window.resize(1008, 680);
            QTest::qWait(100);
            QStringList asked;
            for (QDockWidget *dock : window.findChildren<QDockWidget *>())
                asked << QString("%1 %2").arg(dock->windowTitle()).arg(dock->minimumSizeHint().width());
            for (QToolBar *bar : window.findChildren<QToolBar *>())
                asked << QString("%1 %2").arg(bar->windowTitle()).arg(bar->minimumSizeHint().width());
            // Windows' own font is about a tenth wider than the one here.
            const int least = window.minimumSizeHint().width();
            QVERIFY2(least <= 920 && window.width() == 1008,
                     qPrintable(QString("%1: at least %2, is %3 wide; %4").arg(when).arg(least).arg(window.width()).arg(asked.join(", "))));
            for (QDockWidget *dock : window.findChildren<QDockWidget *>())
                if (dock->isVisible() && !dock->visibleRegion().isEmpty())
                    QVERIFY2(dock->mapTo(&window, QPoint(dock->width(), 0)).x() <= window.width(), qPrintable(dock->windowTitle()));
        };
        fits("before a run");
        measure(window);
        fits("after a run");
        for (QDockWidget *dock : window.findChildren<QDockWidget *>()) {
            dock->raise();
            fits(dock->windowTitle() + " in front");
        }
        if (const QString picture = qEnvironmentVariable("SURVIEW_SMALL_SCREEN"); !picture.isEmpty())
            window.grab().save(picture);
    }

    void an_example_is_opened_by_itself()
    {
        MainWindow window;
        QMenu *examples = action(&window, "Open Example")->menu();
        QList<QAction *> two;
        for (QAction *one : examples->actions())
            if (one->data().toStringList().size() > 1)
                two << one;
        QVERIFY(two.size() >= 2);
        two.at(0)->trigger();
        draw(window, {60, 60}, {200, 180});
        two.at(1)->trigger();
        const QStringList frames = two.at(1)->data().toStringList();
        const QString listed = projectRows(&window).filter("Target images").value(0);
        QVERIFY2(listed.contains(QString::number(frames.size() - 1)), qPrintable(listed));
        QVERIFY(!window.roi().isValid());
    }

    // From PatternFab's file to the words of the report, and back out of a saved project.
    void a_planned_pattern_sets_the_subset_and_is_held_to_its_goal()
    {
        const QString path = m_dir.filePath("goal.svproj");
        {
            MainWindow window;
            pair(window);
            auto *note = window.findChild<QLabel *>("goalNote");
            QVERIFY(action(&window, "Open Measurement Goal") && note && !note->isVisibleTo(&window));
            QVERIFY(window.openGoalFrom(QStringLiteral(SURVIEW_TEST_FIXTURES "/patternfab-goal.json")));
            QCOMPARE(radius(window)->value(), 8);
            QVERIFY(note->isVisibleTo(&window));
            QCOMPARE(note->text(), QString("Goal: to see movements from 2 µm (patternfab-goal.json)."));
            draw(window, {60, 60}, {130, 130});
            measure(window);
            QVERIFY2(logText(&window).contains("Goal met: movements from 2 µm") || logText(&window).contains("Goal missed: movements from 2 µm"),
                     qPrintable(logText(&window)));
            QVERIFY(logText(&window).contains("with 8 px."));
            QVERIFY(logText(&window).contains("no scale"));
            radius(window)->setValue(11);
            QVERIFY2(note->text().contains("planned for a subset radius of 8 px"), qPrintable(note->text()));
            QVERIFY(window.saveProjectTo(path));
        }
        MainWindow window;
        QVERIFY(window.openProjectFrom(path));
        auto *note = window.findChild<QLabel *>("goalNote");
        QVERIFY(note->isVisibleTo(&window));
        QVERIFY(note->text().contains("planned for a subset radius of 8 px"));
        QCOMPARE(radius(window)->value(), 11);
        QVERIFY(QMetaObject::invokeMethod(&window, "newProject"));
        QVERIFY(!note->isVisibleTo(&window));
    }

    // What is saved is the map on screen, with its scale, and a change of map goes along.
    void the_map_is_made_ready_for_an_article()
    {
        MainWindow window;
        QAction *open = action(&window, "Picture for an Article");
        QVERIFY(open && !open->isEnabled());
        pair(window);
        draw(window, {60, 60}, {130, 130});
        measure(window);
        QVERIFY(open->isEnabled());
        open->trigger();
        auto *figure = window.findChild<FigureWindow *>();
        QVERIFY(figure && figure->isVisible());
        auto *view = window.findChild<ImageViewport *>();
        const FigureContent drawn = view->figure();
        QCOMPARE(drawn.photograph.size(), QImage(m_reference).size());
        double lowest = 0.0, highest = 0.0;
        QVERIFY(view->scaleRange(lowest, highest));
        // a movement that is the same everywhere has its scale widened a little
        QVERIFY2(std::abs(drawn.lowest - lowest) < 0.01 && std::abs(drawn.highest - highest) < 0.01,
                 qPrintable(QString("%1 %2, %3 %4").arg(drawn.lowest).arg(lowest).arg(drawn.highest).arg(highest)));
        // the photograph is as dark and as bright as on screen: its extremes are black and white
        int darkest = 255, brightest = 0;
        for (int y = 0; y < drawn.photograph.height(); y++)
            for (int x = 0; x < drawn.photograph.width(); x++) {
                darkest = std::min(darkest, qGray(drawn.photograph.pixel(x, y)));
                brightest = std::max(brightest, qGray(drawn.photograph.pixel(x, y)));
            }
        QCOMPARE(darkest, 0);
        QCOMPARE(brightest, 255);

        auto *preview = figure->findChild<QLabel *>("figurePreview");
        QVERIFY(!preview->pixmap().isNull());
        const double before = double(preview->pixmap().width()) / preview->pixmap().height();
        showing<QCheckBox>(figure, "Smooth between")->setChecked(false);
        FigureLook look = figure->look();
        QVERIFY(!look.smooth);
        look.widthMm = 60;
        look.dotsPerInch = 300;
        look.bar = FigureLook::NoBar;
        figure->setLook(look);
        QCOMPARE(figure->look(), look);
        const double after = double(preview->pixmap().width()) / preview->pixmap().height();
        QVERIFY(after < before);
        const QString path = m_dir.filePath("figure.png");
        QVERIFY(figure->saveTo(path));
        const QImage saved(path);
        QCOMPARE(saved.width(), 709);
        QVERIFY(std::abs(double(saved.width()) / saved.height() - after) < 0.01);
        QVERIFY(logText(&window).contains("figure.png"));
        // no scale was marked, so no length can be drawn, and the window says what to do
        QVERIFY(!showing<QCheckBox>(figure, "Length bar")->isEnabled());
        QVERIFY(showing<QLabel>(figure, "mark a known length"));

        for (QComboBox *choice : window.findChildren<QComboBox *>())
            if (const int second = choice->findText(fieldChannelName(FieldChannel::DisplacementY)); second >= 0)
                choice->setCurrentIndex(second);
        QVERIFY(showing<QLabel>(figure, fieldChannelName(FieldChannel::DisplacementY)));
        look.widthMm = 400;
        look.part = FigureLook::AroundTheMap;
        QVERIFY(!showing<QLabel>(figure, "higher than a page"));
        figure->setLook(look);
        QVERIFY(showing<QLabel>(figure, "higher than a page"));
        for (QComboBox *choice : window.findChildren<QComboBox *>())
            if (const int strain = choice->findText(fieldChannelName(FieldChannel::StrainXX)); strain >= 0)
                choice->setCurrentIndex(strain);
        QVERIFY2(view->figure().unit.isEmpty(), qPrintable(view->figure().unit));
        if (const QByteArray to = qgetenv("SURVIEW_FIGURE"); !to.isEmpty()) {
            figure->setLook(FigureLook());
            QVERIFY(figure->grab().save(QString::fromLocal8Bit(to)));
        }
    }

    void a_region_is_not_put_on_another_photograph_when_its_own_is_gone()
    {
        const QString path = m_dir.filePath("gone.svproj");
        {
            MainWindow window;
            window.addStates(m_dir.filePath("states"));
            draw(window, {60, 60}, {200, 180});
            QVERIFY(window.addSide(m_dir.filePath("states/a/p2.png")));
            draw(window, {100, 70}, {220, 190});
            QVERIFY(window.saveProjectTo(path));
        }
        const QString first = m_dir.filePath("states/a/p1.png"), second = m_dir.filePath("states/a/p2.png");
        QVERIFY(QFile::rename(first, first + ".away"));
        {
            // The side that is left keeps what is its own.
            MainWindow window;
            QVERIFY(window.openProjectFrom(path));
            QCOMPARE(projectRows(&window).filter("Side 1: p2.png").size(), 1);
            QVERIFY(projectRows(&window).filter("Side 2").isEmpty());
            QCOMPARE(window.roi().bounds().left(), 100);
            QVERIFY(logText(&window).contains("p1.png"));
        }
        QVERIFY(QFile::rename(second, second + ".away"));
        {
            MainWindow window;
            QVERIFY(window.openProjectFrom(path));
            QCOMPARE(projectRows(&window).filter("Side 1: p3.png, no region").size(), 1);
            QVERIFY(!window.roi().isValid());
        }
        // ⚑ Without the first state every movement would be counted from the second.
        for (const char *name : {"p3.png", "p4.png"})
            QVERIFY(QFile::rename(m_dir.filePath(QString("states/a/") + name), m_dir.filePath(QString("states/a/") + name + ".away")));
        {
            MainWindow window;
            QVERIFY(window.openProjectFrom(path));
            QVERIFY(projectRows(&window).filter("first state").isEmpty());
            QVERIFY(logText(&window).contains("the first state"));
            QVERIFY(!window.roi().isValid());
        }
        for (const char *name : {"p1.png", "p2.png", "p3.png", "p4.png"})
            QVERIFY(QFile::rename(m_dir.filePath(QString("states/a/") + name + ".away"), m_dir.filePath(QString("states/a/") + name)));
    }

    // The reference's force is that of the first state, whichever of its photographs is looked at.
    void the_force_of_the_first_state_is_the_same_from_every_side()
    {
        MainWindow window;
        window.addStates(m_dir.filePath("states"));
        QVERIFY(window.addSide(m_dir.filePath("states/a/p3.png")));
        window.openReferenceImage(m_dir.filePath("states/a/p1.png"));       // a side already, and shown as that
        QCOMPARE(projectRows(&window).filter("Side 1: p1.png, no region - shown").size(), 1);
        QCOMPARE(projectRows(&window).filter("Side 2: p3.png").size(), 1);
        for (QComboBox *choice : window.findChildren<QComboBox *>())
            if (const int typed = choice->findText("Typed", Qt::MatchContains); typed >= 0)
                choice->setCurrentIndex(typed);
        QTableWidget *forces = nullptr;
        for (QTableWidget *table : window.findChildren<QTableWidget *>())
            if (table->rowCount() == 3 && table->item(0, 0) && table->item(0, 0)->text().startsWith("Reference"))
                forces = table;
        QVERIFY(forces);
        forces->item(0, 1)->setText("25");
        QCOMPARE(forces->item(0, 1)->text(), QString("25"));
        pick(&window, "Side 2:");
        QCOMPARE(forces->item(0, 1)->text(), QString("25"));
        forces->item(0, 1)->setText("30");
        pick(&window, "Side 1:");
        QCOMPARE(forces->item(0, 1)->text(), QString("30"));
    }

    // Marks followed first and the map measured afterwards, on a target that is the reference moved by 3 px.
    void the_marks_are_held_against_the_map_as_soon_as_there_is_one_and_no_longer_than_that()
    {
        const QString fixtures = QStringLiteral(SURVIEW_TEST_FIXTURES) + '/';
        MainWindow window;
        window.openReferenceImage(fixtures + "shift_reference.tif");
        window.addTargetImages({fixtures + "shift_target.tif"});
        action(&window, "Follow Separate Marks")->trigger();
        auto *marks = window.findChild<MarksWindow *>();
        QVector<Mark> chosen;
        for (const QPointF &at : {QPointF(60, 50), {170, 55}, {115, 105}}) {
            Mark mark;
            mark.name = nextMarkName(chosen);
            mark.kind = Mark::Patch;
            mark.at = at;
            mark.radius = 12;
            chosen.append(mark);
        }
        marks->setMarks(chosen, {});
        showing<QPushButton>(marks, "Follow")->click();
        QTRY_VERIFY(!marks->isBusy());
        QVERIFY(showing<QLabel>(marks, "Strain between the marks, in 1 of 1"));
        QVERIFY(!showing<QLabel>(marks, "full map"));
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!marks->mapStrains().frames.isEmpty() && marks->mapStrains().any(), 60000);
        QVERIFY(showing<QLabel>(marks, "Held against the full map, in one triangle of photograph 1"));
        QVERIFY(showing<QLabel>(marks, "Nowhere is that more"));
        QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 60000);
        draw(window, {40, 30}, {150, 120});      // which throws the map away
        QVERIFY(!showing<QLabel>(marks, "Held against the full map"));
        QVERIFY(!marks->mapStrains().any());
    }

    void separate_marks_outlast_a_look_at_another_side()
    {
        MainWindow window;
        window.openReferenceImage(m_dir.filePath("states/a/p1.png"));
        action(&window, "Follow Separate Marks")->trigger();
        auto *marks = window.findChild<MarksWindow *>();
        Mark mark;
        mark.name = "M1";
        mark.at = {100, 100};
        mark.radius = 8;
        marks->setMarks({mark}, {});
        window.addStates(m_dir.filePath("states"));
        QVERIFY(window.addSide(m_dir.filePath("states/a/p3.png")));
        QCOMPARE(marks->marks().size(), qsizetype(1));
        pick(&window, "Side 1:");
        showing<QCheckBox>(&window, carriedCameraLabel())->click();
        QCOMPARE(marks->marks().size(), qsizetype(1));
    }
};

QTEST_MAIN(TestWindowState)
#include "test_window_state.moc"
