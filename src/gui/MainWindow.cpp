#include "MainWindow.h"

#include "CollapsibleSection.h"
#include "PanelScrollArea.h"
#include "CalibrationWindow.h"
#include "VolumeWindow.h"
#include "MarksWindow.h"
#include "RadiographWindow.h"
#include "FlipWindow.h"
#include "ImageViewport.h"
#include "PlotPanel.h"
#include "PointPanel.h"
#include "RecordPanel.h"
#include "core/StereoRunner.h"
#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/FieldLayout.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QAbstractSpinBox>
#include <QClipboard>
#include <QComboBox>
#include <QCursor>
#include <QDockWidget>
#include <QEvent>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QTextCursor>
#include <QThread>
#include <QTime>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

// ⚑ Keeps the mouse wheel from editing a setting while a panel is being
// scrolled. A Qt spin box or combo box takes the wheel whether or not it has
// focus, so on a panel taller than its dock -- which the Analysis panel is --
// scrolling down to READ it silently changes whatever control the pointer
// passes over. Found by screenshot on 2026-09-02: scrolling once moved the
// strain subregion from 25.0 px to 11.0 px, and the subset radius from 16 px to
// 11 px, with nothing on screen to say a setting had moved.
//
// The wheel is not taken away, it is made deliberate: a control the user has
// clicked into has focus and keeps it. What is refused is the wheel arriving at
// a control the user was only scrolling past, which is then passed to the
// scroll area, so the panel scrolls as intended.
class WheelGuard : public QObject
{
public:
    using QObject::QObject;

    // Refuse the wheel on every scrollable control under `root`, now and for
    // any control added to it later.
    static void protect(QWidget *root)
    {
        auto *guard = new WheelGuard(root);
        const auto spins = root->findChildren<QAbstractSpinBox *>();
        for (QAbstractSpinBox *spin : spins) {
            spin->setFocusPolicy(Qt::StrongFocus);
            spin->installEventFilter(guard);
        }
        const auto combos = root->findChildren<QComboBox *>();
        for (QComboBox *combo : combos) {
            combo->setFocusPolicy(Qt::StrongFocus);
            combo->installEventFilter(guard);
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel)
            return QObject::eventFilter(watched, event);

        // ⚑ Asks whether the user put focus HERE, not whether this window is
        // the active one. hasFocus() is false for a focused control in an
        // inactive window, which would make a control stop taking the wheel the
        // moment the application lost focus -- and made the walkthrough case
        // fail, since a window shown under a bare X server is never activated.
        auto *widget = qobject_cast<QWidget *>(watched);
        const bool userFocusedThis =
            widget && widget->window() && widget->window()->focusWidget() == widget;
        if (widget && !userFocusedThis) {
            // Ignored rather than accepted, so it travels on to the scroll area
            // and the panel moves, which is what the user was asking for.
            event->ignore();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }
};

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    // The window carries the application's own icon, from the resource compiled
    // into the binary. Set here rather than only in main(): a window is what a
    // desktop's task list shows, and this is also the only place a test can ask
    // whether it was set at all.
    //
    // ⚑ Q_INIT_RESOURCE FIRST, and it is not ceremony. The resource lives in a
    // STATIC library, and a linker discards any object of one that nothing
    // references -- so without this the icon is compiled, packaged, and then
    // silently absent at run time, out of a perfectly ordinary-looking build.
    // ⚑ ...and NOT from inside an anonymous namespace, which is where this
    // first went: the macro declares the generated function at the enclosing
    // namespace scope, so there it resolved to a symbol nothing defines and the
    // link failed outright. Here it names the one the resource compiler wrote.
    Q_INIT_RESOURCE(surview);
    setWindowIcon(QIcon(QStringLiteral(":/surview.png")));

    setWindowTitle(tr("SurView DIC"));

    // ⚑ The dividers between docks are draggable, and at Qt's default width
    // they are four pixels of nothing: a reader has no way to know the panels
    // can be resized at all, and hunting for the band that takes the cursor is
    // a game. Wider, tinted, and brighter under the pointer -- the affordance
    // is the point, not the decoration.
    setStyleSheet(QStringLiteral(
        "QMainWindow::separator { background: #c8cdd3; width: 7px; height: 7px; }"
        "QMainWindow::separator:hover { background: #4aa3e0; }"));
    resize(1360, 860);

    m_viewport = new ImageViewport(this);
    setCentralWidget(m_viewport);

    connect(m_viewport, &ImageViewport::roiDrawn, this, &MainWindow::onRoiDrawn);
    // Said in both places a reader looks: the status bar, which is where the
    // window answers a gesture, and the log, which is where the session's own
    // account of itself is kept.
    connect(m_viewport, &ImageViewport::editRefused, this,
            [this](const QString &reason) {
                statusBar()->showMessage(reason, 6000);
                log(reason);
            });
    connect(m_viewport, &ImageViewport::shapeDrawn, this, &MainWindow::onShapeDrawn);
    connect(m_viewport, &ImageViewport::extensometerPlaced, this,
            &MainWindow::onExtensometerPlaced);
    connect(m_viewport, &ImageViewport::probePlaced, this, &MainWindow::onProbePlaced);
    connect(m_viewport, &ImageViewport::knownLengthPlaced, this,
            &MainWindow::onKnownLengthPlaced);
    connect(m_viewport, &ImageViewport::landmarkPlaced, this, &MainWindow::onLandmarkPlaced);
    connect(m_viewport, &ImageViewport::fieldChannelChanged, this,
            [this](FieldChannel) {
                updateProfileContext();
                updateSurface();
            });
    connect(m_viewport, &ImageViewport::extensometerPlacingChanged, this,
            [this](bool) { updateActionStates(); });
    connect(m_viewport, &ImageViewport::openExampleRequested, this, [this] {
        // The menu's own list, raised where the reader is standing. Built from
        // what is on disk, so an AppImage that carries the examples offers them
        // and a build that does not says so in the same words either way.
        // ⚑ popup(), not exec(). exec() runs a nested event loop and blocks
        // until the menu is dismissed, so anything that raises this from a
        // button press -- a test included -- stops dead inside the click it was
        // handling. popup() returns immediately and the menu still works.
        if (m_exampleMenu)
            m_exampleMenu->popup(QCursor::pos());
    });
    connect(m_viewport, &ImageViewport::importReferenceRequested, this,
            &MainWindow::importReferenceImage);
    connect(m_viewport, &ImageViewport::fieldPointHovered, this,
            &MainWindow::onFieldPointHovered);
    connect(m_viewport, &ImageViewport::fieldPointPicked, this,
            &MainWindow::onFieldPointPicked);
    // While a boundary is being placed the pipeline controls would compete with
    // the mode's own bar for the same decision, so they follow it.
    connect(m_viewport, &ImageViewport::roiDrawingChanged, this,
            [this](bool) { updateActionStates(); });

    createActions();
    createMenus();
    createToolBar();
    createDockPanels();
    createStatusBar();

    updateActionStates();
    log(tr("SurView DIC ready. Import a reference image to begin."));
    startFromDefaults();
}

MainWindow::~MainWindow()
{
    // ⚑ A run outlives the window otherwise. Qt destroys the QThread with its
    // parent while the worker is still inside a solve, which aborts the process
    // with "QThread: Destroyed while thread is still running" -- so closing the
    // application mid-correlation crashed it. Found by a walkthrough test that
    // failed early and left a sequence running.
    if (m_runner)
        m_runner->cancel();
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

void MainWindow::createActions()
{
    // Placeholder actions (project I/O, export) report that they are not yet
    // wired rather than silently doing nothing -- an honest scaffold.
    // ⚑ An icon beside every name, never instead of one. Half the toolbar had
    // pictures and half was bare words, which reads as two toolbars and gives
    // the eye nothing to aim at; an icon ALONE would be worse, because it is a
    // thing you have to already know.
    // ⚑ Drawn rather than borrowed. Every arrow in the standard set is already
    // the Run button's triangle at a different angle, and two toolbar entries
    // wearing the same picture is worse than one wearing none. A gauge IS two
    // anchors and the span between them, so the icon can simply be that.
    QPixmap gaugeIcon(20, 20);
    gaugeIcon.fill(Qt::transparent);
    {
        QPainter paint(&gaugeIcon);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink = palette().color(QPalette::WindowText);
        paint.setPen(QPen(ink, 1.6));
        paint.drawLine(4, 10, 16, 10);
        paint.setBrush(ink);
        paint.drawEllipse(QPointF(4, 10), 2.6, 2.6);
        paint.drawEllipse(QPointF(16, 10), 2.6, 2.6);
    }

    // ⚑ Drawn, not borrowed, and found by looking at the toolbar: the obvious
    // standard icon here is the same cross Clear ROI already wears, so the
    // action that ADDS to a region and the one that DESTROYS it appeared
    // identical. A hole is an outline with a bite taken out of it, so the icon
    // can simply be that.
    QPixmap holeIcon(20, 20);
    holeIcon.fill(Qt::transparent);
    {
        QPainter paint(&holeIcon);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink = palette().color(QPalette::WindowText);
        paint.setPen(QPen(ink, 1.6));
        paint.setBrush(Qt::NoBrush);
        paint.drawRect(3, 3, 14, 14);
        paint.setBrush(ink);
        paint.drawEllipse(QPointF(10, 10), 3.4, 3.4);
    }

    // ⚑ The region is built from shapes, each added or cut, applied in order
    // (core/Roi.h). Two drop-down buttons rather than six: the toolbar already
    // runs off the edge of a narrow window, and "add" and "cut" are the two
    // decisions a reader is making -- the shape is the detail under each.
    QPixmap addIcon(20, 20);
    addIcon.fill(Qt::transparent);
    {
        QPainter paint(&addIcon);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink = palette().color(QPalette::WindowText);
        paint.setPen(QPen(ink, 1.6));
        paint.drawRect(2, 5, 11, 11);
        paint.drawLine(15, 4, 15, 12);
        paint.drawLine(11, 8, 19, 8);
    }
    const struct {
        RegionShape::Kind kind;
        const char *add;
        const char *cut;
        const char *ground;
    } kinds[] = {
        {RegionShape::Rectangle, QT_TR_NOOP("Add Rectangle"), QT_TR_NOOP("Cut Rectangle"),
         QT_TR_NOOP("Ground Rectangle")},
        {RegionShape::Ellipse, QT_TR_NOOP("Add Ellipse"), QT_TR_NOOP("Cut Ellipse"),
         QT_TR_NOOP("Ground Ellipse")},
        {RegionShape::Polygon, QT_TR_NOOP("Add Polygon"), QT_TR_NOOP("Cut Polygon"),
         QT_TR_NOOP("Ground Polygon")},
    };
    auto *addMenu = new QMenu(this);
    auto *cutMenu = new QMenu(this);
    auto *groundMenu = new QMenu(this);
    for (const auto &entry : kinds) {
        const RegionShape::Kind kind = entry.kind;
        QAction *add = addMenu->addAction(tr(entry.add));
        connect(add, &QAction::triggered, this,
                [this, kind] {
                    leaveRightImage();
                    m_viewport->beginShapeDrawing(kind, RegionShape::Add);
                });
        m_actAddShape.append(add);
        QAction *cut = cutMenu->addAction(tr(entry.cut));
        connect(cut, &QAction::triggered, this,
                [this, kind] {
                    leaveRightImage();
                    m_viewport->beginShapeDrawing(kind, RegionShape::Cut);
                });
        m_actCutShape.append(cut);
        QAction *ground = groundMenu->addAction(tr(entry.ground));
        connect(ground, &QAction::triggered, this,
                [this, kind] {
                    leaveRightImage();
                    m_viewport->beginShapeDrawing(kind, RegionShape::Ground);
                });
        m_actGroundShape.append(ground);
    }

    // In with the shapes, so it is live, and says why it is not, as they are.
    QAction *markers = groundMenu->addAction(markCodeMarkersLabel());
    markers->setStatusTip(tr("Find the printed code markers in the reference and mark each as "
                             "ground, except any on the region measured"));
    connect(markers, &QAction::triggered, this, &MainWindow::markCodeMarkers);
    m_actGroundShape.append(markers);

    m_actAddToRegion = new QAction(QIcon(addIcon), tr("Add to Region"), this);
    m_actAddToRegion->setStatusTip(
        tr("Draw a rectangle, ellipse or polygon on the image and add it to the "
           "region measured"));
    m_actAddToRegion->setMenu(addMenu);

    m_actCutFromRegion = new QAction(QIcon(holeIcon), tr("Cut from Region"), this);
    m_actCutFromRegion->setStatusTip(
        tr("Draw a rectangle, ellipse or polygon to take out of the region: a hole "
           "through the specimen, or anywhere the pattern cannot be trusted"));
    m_actCutFromRegion->setMenu(cutMenu);

    // ⚑ Ground: the engineer's sign for a fixed support, a line with hatching
    // under it, which is what stationary ground is to the alignment. Not part
    // of the region measured (core/Roi.h), so a tool of its own rather than a
    // third entry under Add.
    QPixmap groundIcon(20, 20);
    groundIcon.fill(Qt::transparent);
    {
        QPainter paint(&groundIcon);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink = palette().color(QPalette::WindowText);
        paint.setPen(QPen(ink, 1.8));
        paint.drawLine(2, 8, 18, 8);
        paint.setPen(QPen(ink, 1.2));
        for (int x = 4; x <= 18; x += 4)
            paint.drawLine(x, 9, x - 4, 16);
    }
    m_actMarkGround = new QAction(QIcon(groundIcon), markGroundLabel(), this);
    m_actMarkGround->setMenu(groundMenu);

    // ⚑ In the ground's own menu, since it answers the same need where no
    // ground can be marked: what the camera's scale is (core/Roi.h).
    m_actMarkKnownLength = new QAction(markKnownLengthLabel(), this);
    m_actMarkKnownLength->setStatusTip(
        tr("Click the two ends of a length you know, such as a scale bar or two "
           "fiducials. Its real length gives the exported field a scale. Between "
           "separate sessions, where no ground is marked, the camera's scale is taken "
           "from it, so it must be a length that did not change."));
    connect(m_actMarkKnownLength, &QAction::triggered, this,
            [this] {
                showReferenceToMark();
                m_viewport->beginKnownLengthPlacement(acrossSessions());
            });
    m_actRemoveKnownLength = new QAction(removeKnownLengthLabel(), this);
    m_actRemoveKnownLength->setStatusTip(tr("Take the known length off the reference"));
    connect(m_actRemoveKnownLength, &QAction::triggered, this,
            &MainWindow::removeKnownLength);

    m_actMarkLandmark = new QAction(tr("Mark Landmark"), this);
    m_actMarkLandmark->setStatusTip(
        tr("Click a place that can also be found on the part, to export it by name"));
    connect(m_actMarkLandmark, &QAction::triggered, this,
            [this] {
                showReferenceToMark();
                m_viewport->beginLandmarkPlacement();
            });
    m_actRemoveLandmark = new QAction(tr("Remove Landmark"), this);
    m_actRemoveLandmark->setStatusTip(
        tr("Take the landmark selected in the Analysis panel's list off the reference"));
    connect(m_actRemoveLandmark, &QAction::triggered, this,
            &MainWindow::removeSelectedLandmark);

    groundMenu->addSeparator();
    groundMenu->addAction(m_actMarkKnownLength);
    groundMenu->addAction(m_actRemoveKnownLength);

    m_actRemoveShape = new QAction(tr("Remove Shape"), this);
    m_actRemoveShape->setStatusTip(
        tr("Take the shape selected in the project list out of the region"));
    connect(m_actRemoveShape, &QAction::triggered, this, &MainWindow::removeSelectedShape);

    m_actExtensometer = new QAction(QIcon(gaugeIcon), tr("Extensometer"), this);
    m_actExtensometer->setStatusTip(
        tr("Place a virtual extensometer: two points whose changing distance "
           "is plotted against frame"));
    connect(m_actExtensometer, &QAction::triggered, this,
            [this] {
                leaveRightImage();
                m_viewport->beginExtensometerPlacement();
            });

    // A line with a tick at each sample, which is what is drawn on the image.
    QPixmap probeIcon(20, 20);
    probeIcon.fill(Qt::transparent);
    {
        QPainter paint(&probeIcon);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink = palette().color(QPalette::WindowText);
        paint.setPen(QPen(ink, 1.6));
        paint.drawLine(3, 15, 17, 5);
        paint.setPen(QPen(ink, 1.2));
        for (int i = 0; i <= 3; i++) {
            const double x = 3.0 + 14.0 * i / 3.0;
            const double y = 15.0 - 10.0 * i / 3.0;
            paint.drawLine(QPointF(x - 1.7, y - 2.4), QPointF(x + 1.7, y + 2.4));
        }
    }

    m_actProbe = new QAction(QIcon(probeIcon), tr("Line Probe"), this);
    m_actProbe->setStatusTip(
        tr("Draw a line on the specimen and plot the map on screen along it"));
    m_actProbe->setToolTip(
        tr("Line probe: two clicks draw a line, and the Plot panel shows the map "
           "on screen along it, for the frame on screen"));
    connect(m_actProbe, &QAction::triggered, this,
            [this] {
                leaveRightImage();
                m_viewport->beginProbePlacement();
            });

    m_actAutoRoi = new QAction(
        style()->standardIcon(QStyle::SP_FileDialogContentsView), tr("Auto-detect ROI"), this);
    m_actAutoRoi->setStatusTip(
        tr("Propose a region by segmenting the speckled area of the image"));
    connect(m_actAutoRoi, &QAction::triggered, this, &MainWindow::detectRoi);

    m_actClearRoi = new QAction(
        style()->standardIcon(QStyle::SP_DialogResetButton), tr("Clear ROI"), this);
    m_actClearRoi->setStatusTip(
        tr("Discard the region, so the next run measures the whole image"));
    connect(m_actClearRoi, &QAction::triggered, this, &MainWindow::clearRoi);

    m_actRun = new QAction(
        style()->standardIcon(QStyle::SP_MediaPlay), tr("Run Correlation"), this);
    connect(m_actRun, &QAction::triggered, this, &MainWindow::runCorrelation);

    m_actStop = new QAction(
        style()->standardIcon(QStyle::SP_MediaStop), tr("Stop"), this);
    m_actStop->setEnabled(false);
    connect(m_actStop, &QAction::triggered, this, &MainWindow::stopCorrelation);

    m_actExport = new QAction(
        style()->standardIcon(QStyle::SP_DialogSaveButton),
        tr("Export Results (.vtu)…"), this);
    m_actExport->setStatusTip(
        tr("Write displacement/strain fields as VTK data for ParaView / FreeCAD"));
    connect(m_actExport, &QAction::triggered, this, &MainWindow::exportField);

    m_actExportCsv = new QAction(
        style()->standardIcon(QStyle::SP_FileIcon),
        tr("Export Results as Table (.csv)…"), this);
    m_actExportCsv->setStatusTip(
        tr("Write the same fields as a plain table any spreadsheet opens"));
    connect(m_actExportCsv, &QAction::triggered, this, &MainWindow::exportFieldCsv);

    m_actFlip = new QAction(tr("Flip Between Photographs…"), this);
    m_actFlip->setStatusTip(tr("See the reference and the target in the same place, one at a time, lined up "
                               "if the camera was moved between them"));
    connect(m_actFlip, &QAction::triggered, this, [this] {
        if (!m_flipWindow)
            m_flipWindow = new FlipWindow(this);
        m_flipWindow->show();
        updateFlip();
        m_flipWindow->raise();
        m_flipWindow->activateWindow();
    });
    m_actSurface = new QAction(tr("Show the Surface in 3D…"), this);
    m_actSurface->setStatusTip(tr("Turn the surface that was measured in 3D, and look at it from any side"));
    connect(m_actSurface, &QAction::triggered, this, &MainWindow::showSurface);
    m_actRelief = new QAction(tr("Show Strain as a Relief…"), this);
    m_actRelief->setStatusTip(tr("The strain map as a graph that can be turned: the more strain, the taller"));
    connect(m_actRelief, &QAction::triggered, this, &MainWindow::showRelief);

    // ⚑ Present from the first window, disabled and explaining itself, not
    // conjured once a synthetic example happens to be loaded. A capability that
    // appears only after an invisible precondition is met is one nobody can
    // find on purpose.
    m_actCompare = new QAction(
        style()->standardIcon(QStyle::SP_FileDialogInfoView),
        tr("Compare with the Known Answer…"), this);
    m_actCompare->setStatusTip(
        tr("Put the measured field beside the answer the example states, and the "
           "difference between them"));
    connect(m_actCompare, &QAction::triggered, this,
            &MainWindow::compareWithKnownAnswer);
}

void MainWindow::createMenus()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));

    QAction *actNew = fileMenu->addAction(tr("&New Project"));
    connect(actNew, &QAction::triggered, this, &MainWindow::newProject);
    QAction *actOpen = fileMenu->addAction(tr("&Open Project…"));
    connect(actOpen, &QAction::triggered, this, &MainWindow::openProject);
    QAction *actSave = fileMenu->addAction(tr("&Save Project…"));
    connect(actSave, &QAction::triggered, this, &MainWindow::saveProjectAs);

    fileMenu->addSeparator();
    // What a new project starts from. Beside the project entries because that is
    // what it governs; the role puts it in the application menu on macOS.
    QAction *actSettings = fileMenu->addAction(tr("Se&ttings…"));
    actSettings->setMenuRole(QAction::PreferencesRole);
    actSettings->setToolTip(tr("The settings a new project starts from"));
    connect(actSettings, &QAction::triggered, this, &MainWindow::openSettings);

    fileMenu->addSeparator();

    QAction *importRef = fileMenu->addAction(
        style()->standardIcon(QStyle::SP_FileDialogStart),
        tr("Import &Reference Image…"));
    connect(importRef, &QAction::triggered, this,
            &MainWindow::importReferenceImage);
    QAction *importTgt =
        fileMenu->addAction(tr("Import &Target Image(s)…"));
    connect(importTgt, &QAction::triggered, this,
            &MainWindow::importTargetImages);
    QMenu *right = fileMenu->addMenu(tr("Second Camera"));
    m_cameraActions << right->addAction(tr("Open Camera Calibration…"))
                    << right->addAction(tr("Import Right Reference Image…"))
                    << right->addAction(tr("Import Right Target Image(s)…"));
    connect(m_cameraActions.at(0), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open camera calibration"), QString(),
                                                          tr("Camera calibrations (*.calibration.json);;All files (*)"));
        if (!path.isEmpty())
            openCameraCalibration(path);
    });
    const QString images = tr("Images (*.tif *.tiff *.png *.jpg *.jpeg *.bmp);;All files (*)");
    connect(m_cameraActions.at(1), &QAction::triggered, this, [this, images] {
        const QString path =
            QFileDialog::getOpenFileName(this, tr("Import the right camera's reference image"), QString(), images);
        if (!path.isEmpty())
            openRightReferenceImage(path);
    });
    connect(m_cameraActions.at(2), &QAction::triggered, this, [this, images] {
        addRightTargetImages(
            QFileDialog::getOpenFileNames(this, tr("Import the right camera's target images"), QString(), images));
    });
    QMenu *around = fileMenu->addMenu(tr("One Camera, Carried Around"));
    m_carriedActions << around->addAction(tr("Open Calibration Board…")) << around->addAction(tr("Add States from a Folder…"));
    connect(m_carriedActions.at(0), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open calibration board"), QString(), tr("Calibration boards (*.json)"));
        if (!path.isEmpty())
            openBoardFile(path);
    });
    connect(m_carriedActions.at(1), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, tr("Add a folder of photographs, or one with a folder for each state"));
        if (!path.isEmpty())
            addStates(path);
    });
    m_carriedActions << around->addAction(tr("Add This Side")) << around->addAction(tr("Remove This Side"));
    connect(m_carriedActions.at(2), &QAction::triggered, this, &MainWindow::addSelectedSide);
    connect(m_carriedActions.at(3), &QAction::triggered, this, &MainWindow::removeSide);

    fileMenu->addSeparator();
    // ⚑ Before the Import entries, not after the exports: opening an example is
    // the fastest way to have something on screen, and it is the entry a reader
    // with no speckle images of their own needs first.
    m_exampleMenu = fileMenu->addMenu(tr("Open Example"));
    buildExampleMenu(m_exampleMenu);
    m_inputActions << actNew << actOpen << importRef << importTgt << m_exampleMenu->menuAction() << m_cameraActions
                   << m_carriedActions.at(0) << m_carriedActions.at(1);
    fileMenu->addSeparator();

    fileMenu->addAction(m_actExport);
    fileMenu->addAction(m_actExportCsv);
    fileMenu->addSeparator();

    QAction *quit = fileMenu->addAction(tr("&Quit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    // View menu (dock toggles are appended in createDockPanels()).
    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));
    // Zooming is one turn of the wheel; without this, coming back out to the
    // whole image had no command at all.
    QAction *fitImage = viewMenu->addAction(tr("Fit Image to Window"));
    fitImage->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    fitImage->setStatusTip(tr("Show the whole image, clear of the bars over it"));
    connect(fitImage, &QAction::triggered, m_viewport, &ImageViewport::fitImageToWindow);
    viewMenu->addSeparator();

    // Analysis -- the DIC core pipeline.
    QMenu *analysisMenu = menuBar()->addMenu(tr("&Analysis"));
    QMenu *addSub = analysisMenu->addMenu(m_actAddToRegion->icon(), tr("Add to Region"));
    addSub->addActions(m_actAddShape);
    QMenu *cutSub = analysisMenu->addMenu(m_actCutFromRegion->icon(), tr("Cut from Region"));
    cutSub->addActions(m_actCutShape);
    m_actCutCracks = analysisMenu->addAction(cutAlongCracksLabel());
    m_actCutCracks->setStatusTip(tr("Cut the region along the orange lines, so each side is measured for itself"));
    connect(m_actCutCracks, &QAction::triggered, this, &MainWindow::cutAlongCracks);
    QMenu *groundSub = analysisMenu->addMenu(m_actMarkGround->icon(), markGroundLabel());
    groundSub->addActions(m_actGroundShape);
    groundSub->addSeparator();
    groundSub->addAction(m_actMarkKnownLength);
    groundSub->addAction(m_actRemoveKnownLength);
    analysisMenu->addAction(m_actMarkLandmark);
    analysisMenu->addAction(m_actRemoveLandmark);
    analysisMenu->addAction(m_actRemoveShape);
    analysisMenu->addAction(m_actAutoRoi);
    analysisMenu->addAction(m_actClearRoi);
    analysisMenu->addSeparator();
    QAction *settings = analysisMenu->addAction(tr("Correlation Settings…"));
    connect(settings, &QAction::triggered, this,
            [this] { notImplemented(tr("Correlation settings dialog")); });
    analysisMenu->addSeparator();
    analysisMenu->addAction(m_actRun);
    analysisMenu->addAction(m_actStop);
    analysisMenu->addSeparator();
    analysisMenu->addAction(m_actCompare);
    analysisMenu->addAction(m_actSurface);
    analysisMenu->addAction(m_actRelief);
    analysisMenu->addAction(m_actFlip);
    analysisMenu->addSeparator();
    QAction *separate = analysisMenu->addAction(tr("Follow Separate Marks…"));
    separate->setStatusTip(tr("Dots, code markers and the islands of a cut sticker, each followed on its own"));
    connect(separate, &QAction::triggered, this, [this] {
        marksWindow()->show();
        marksWindow()->raise();
        marksWindow()->activateWindow();
    });
    QAction *calibrate = analysisMenu->addAction(tr("Calibrate Two Cameras…"));
    calibrate->setStatusTip(tr("Find two cameras from photographs of a calibration board"));
    connect(calibrate, &QAction::triggered, this, [this] {
        if (!m_calibration) {
            m_calibration = new CalibrationWindow(this);
            connect(m_calibration, &CalibrationWindow::said, this, [this](const QString &what) { log(what); });
        }
        m_calibration->show();
        m_calibration->raise();
        m_calibration->activateWindow();
    });
    QAction *inside = analysisMenu->addAction(tr("Measure Inside a Specimen…"));
    inside->setStatusTip(tr("Movement and strain of the material's interior, from CT volumes"));
    connect(inside, &QAction::triggered, this, [this] {
        volumeWindow()->show();
        m_volumes->raise();
        m_volumes->activateWindow();
    });
    QAction *shadows = analysisMenu->addAction(tr("Strain from Two Radiographs…"));
    shadows->setStatusTip(tr("For long tests in a CT scanner: one scan, then two radiographs of each visit"));
    connect(shadows, &QAction::triggered, this, [this] {
        radiographWindow()->show();
        m_radiographs->raise();
        m_radiographs->activateWindow();
    });

    QMenu *helpMenu = menuBar()->addMenu(tr("&Help"));
    QAction *about = helpMenu->addAction(tr("&About SurView DIC"));
    connect(about, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::createToolBar()
{
    QToolBar *toolbar = addToolBar(tr("Pipeline"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    QAction *importRef = toolbar->addAction(
        style()->standardIcon(QStyle::SP_FileDialogStart), tr("Reference"));
    importRef->setToolTip(tr("Import reference (undeformed) image"));
    connect(importRef, &QAction::triggered, this,
            &MainWindow::importReferenceImage);

    QAction *importTgt = toolbar->addAction(
        style()->standardIcon(QStyle::SP_FileIcon), tr("Target"));
    importTgt->setToolTip(tr("Import target (deformed) image(s)"));
    connect(importTgt, &QAction::triggered, this,
            &MainWindow::importTargetImages);

    toolbar->addSeparator();
    toolbar->addAction(m_actAddToRegion);
    toolbar->addAction(m_actCutFromRegion);
    toolbar->addAction(m_actMarkGround);
    // A press opens the menu of shapes; there is no default shape to guess.
    for (QAction *action : {m_actAddToRegion, m_actCutFromRegion, m_actMarkGround}) {
        if (auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)))
            button->setPopupMode(QToolButton::InstantPopup);
    }
    toolbar->addAction(m_actAutoRoi);
    toolbar->addAction(m_actClearRoi);
    toolbar->addSeparator();
    toolbar->addAction(m_actRun);
    toolbar->addAction(m_actStop);
    toolbar->addSeparator();
    toolbar->addAction(m_actExtensometer);
    toolbar->addAction(m_actProbe);
    toolbar->addAction(m_actCompare);
}

void MainWindow::createDockPanels()
{
    QMenu *viewMenu = nullptr;
    for (QAction *action : menuBar()->actions()) {
        if (action->text() == tr("&View"))
            viewMenu = action->menu();
    }

    auto addDock = [&](const QString &title, QWidget *content,
                       Qt::DockWidgetArea area) {
        auto *dock = new QDockWidget(title, this);
        dock->setWidget(content);
        addDockWidget(area, dock);
        if (viewMenu)
            viewMenu->addAction(dock->toggleViewAction());
        return dock;
    };

    // The two pillars are seated in the geometry: what was recorded on the
    // left, what is interpreted from it on the right.
    QDockWidget *project = addDock(tr("Project"), createProjectPanel(),
                                   Qt::LeftDockWidgetArea);
    QDockWidget *record = addDock(tr("Record"), createRecordPanel(),
                                  Qt::LeftDockWidgetArea);
    splitDockWidget(project, record, Qt::Vertical);
    resizeDocks({project, record}, {200, 560}, Qt::Vertical);

    // ⚑ Inside a scroll area, because the panel is taller than the dock and
    // getting taller. Mounted directly, Qt shrank its word-wrapped notes below
    // the height their text needs and the widgets below drew straight over
    // them: the Reference group's own explanation was cut off mid-sentence with
    // a checkbox on top of it. A wrapped QLabel reports a single line as its
    // minimum, so nothing about that is loud -- the panel simply looks broken,
    // and only at the sizes where it is.
    auto *analysis = new PanelScrollArea;
    QWidget *analysisPanel = createAnalysisPanel();
    WheelGuard::protect(analysisPanel);
    analysis->setWidget(analysisPanel);
    // ⚑ The scrollbar is always there, whether or not it is needed. Left to
    // appear on demand it takes its width out of a panel that has already laid
    // its word-wrapped notes out, and the last line of the speckle estimate was
    // clipped mid-word against the right edge -- text that is on screen and
    // unreadable, which is worse than text that is absent. Reserving the space
    // costs 15 px and cannot go wrong.
    analysis->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    QDockWidget *analysisDock = addDock(tr("Analysis"), analysis,
                                       Qt::RightDockWidgetArea);

    // The readout sits under the settings that produced the field, on the
    // interpretation side of the window, where a reader is already looking
    // when they ask what a point measured.
    m_point = new PointPanel;
    auto *pointScroll = new PanelScrollArea;
    pointScroll->setWidget(m_point);
    QDockWidget *pointDock = addDock(tr("Point"), pointScroll,
                                     Qt::RightDockWidgetArea);
    splitDockWidget(analysisDock, pointDock, Qt::Vertical);
    // The plot sits along the bottom beside the log, where it is WIDE. A curve
    // against frame is a wide, short picture, and in a right-hand dock it would
    // be a tall narrow one with a dozen frames crammed into 300 px.
    m_plot = new PlotPanel;
    connect(m_plot, &PlotPanel::exportRequested, this,
            &MainWindow::exportPlotData);
    QDockWidget *logDock = addDock(tr("Log"), createLogPanel(),
                                   Qt::BottomDockWidgetArea);
    QDockWidget *plotDock = addDock(tr("Plot"), m_plot, Qt::BottomDockWidgetArea);
    splitDockWidget(logDock, plotDock, Qt::Horizontal);
    resizeDocks({logDock, plotDock}, {420, 700}, Qt::Horizontal);
}

QWidget *MainWindow::createProjectPanel()
{
    auto *tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    m_projectTree = tree;
    connect(tree, &QTreeWidget::itemSelectionChanged, this,
            &MainWindow::showSelectedImage);
    // Remove Shape follows the selection, so it is live exactly when a shape is
    // selected and says why when it is not.
    connect(tree, &QTreeWidget::itemSelectionChanged, this,
            &MainWindow::updateActionStates);

    m_referenceItem = new QTreeWidgetItem(tree);
    m_referenceItem->setText(0, tr("Reference image - none"));

    m_targetsItem = new QTreeWidgetItem(tree);
    m_targetsItem->setText(0, tr("Target images - none"));

    // Only while measuring with two cameras; filled by updateCameras().
    m_rightItem = new QTreeWidgetItem(tree);
    m_rightItem->setText(0, tr("Right camera"));
    m_rightItem->setHidden(true);
    m_statesItem = new QTreeWidgetItem(tree);
    m_statesItem->setText(0, tr("States, photographed with one camera"));
    m_statesItem->setHidden(true);
    m_sidesItem = new QTreeWidgetItem(tree);
    m_sidesItem->setHidden(true);

    m_roiItem = new QTreeWidgetItem(tree);
    m_roiItem->setText(0, tr("Region of interest - none (whole image)"));

    m_resultsItem = new QTreeWidgetItem(tree);
    m_resultsItem->setText(0, tr("Results - none"));

    tree->expandAll();
    return tree;
}

QWidget *MainWindow::createRecordPanel()
{
    m_record = new RecordPanel;
    m_record->setMinimumWidth(300);
    return m_record;
}

MarksWindow *MainWindow::marksWindow()
{
    if (!m_marks) {
        m_marks = new MarksWindow(this);
        connect(m_marks, &MarksWindow::said, this, [this](const QString &what) { log(what); });
        connect(m_marks, &MarksWindow::curvesChanged, this, &MainWindow::updateMarkCurves);
        updateMarks();
        updateMarkMaps();
    }
    return m_marks;
}

VolumeWindow *MainWindow::volumeWindow()
{
    if (!m_volumes) {
        m_volumes = new VolumeWindow(this);
        connect(m_volumes, &VolumeWindow::said, this, [this](const QString &what) { log(what); });
        connect(m_volumes, &VolumeWindow::curvesChanged, this, [this] {
            m_plot->setCurves(PlotPanel::Source::Volumes, m_volumes->curves(), m_volumes->times(), m_volumes->forces());
        });
    }
    return m_volumes;
}

RadiographWindow *MainWindow::radiographWindow()
{
    if (!m_radiographs) {
        m_radiographs = new RadiographWindow(this);
        connect(m_radiographs, &RadiographWindow::said, this, [this](const QString &what) { log(what); });
        connect(m_radiographs, &RadiographWindow::curvesChanged, this, [this] {
            m_plot->setCurves(PlotPanel::Source::Radiographs, m_radiographs->curves(), m_radiographs->times(), m_radiographs->forces());
        });
    }
    return m_radiographs;
}

void MainWindow::updateMarks()
{
    if (!m_marks)
        return;
    QStringList targets;
    for (const ImageRecord &target : m_targetRecords)
        targets << target.filePath;
    MarkCameras cameras;
    if (twoCameras()) {
        const TwoCameraPlan plan = twoCameraPlan();
        cameras.on = true;
        cameras.problem = plan.refusal;
        cameras.calibration = m_cameras;
        cameras.reference = m_rightReference;
        for (int i = 0; i < m_targetRecords.size(); i++) {
            const int right = plan.partnerOf(i);
            cameras.targets << (right >= 0 ? m_rightTargets.at(right).filePath : QString());
        }
    }
    if (carriedCamera()) {
        cameras.on = true;
        cameras.problem = tr("Separate marks cannot be followed with one camera carried around.");
    }
    m_marks->setCameras(cameras);
    // ⚑ Not then: a look at another side would be another reference, which takes the marks off.
    if (!carriedCamera())
        m_marks->setPhotographs(m_referenceRecord, targets);
}

QWidget *MainWindow::createLogPanel()
{
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(4, 4, 4, 4);
    column->setSpacing(4);

    // A sequence run writes a log worth searching and worth pasting into a
    // note, and the panel offered only scrolling.
    auto *row = new QHBoxLayout;
    m_logFilter = new QLineEdit;
    m_logFilter->setPlaceholderText(tr("Filter the log - type a word"));
    m_logFilter->setClearButtonEnabled(true);
    row->addWidget(m_logFilter, 1);
    // ⚑ A narrowed log says so. Without the count, a filtered log reads as the
    // whole of it, and the lines that did not match look as though they never
    // happened.
    m_logCount = new QLabel;
    m_logCount->setStyleSheet(QStringLiteral("color: #55616d;"));
    m_logCount->hide();
    row->addWidget(m_logCount);
    auto *copy = new QPushButton(tr("Copy"));
    copy->setToolTip(tr("Copy the lines shown, to paste into a note"));
    row->addWidget(copy);
    column->addLayout(row);

    // ⚑ No line limit. It used to keep the last 1000 lines and drop the rest
    // without a word, and the lines a long sequence loses first are its
    // opening ones: the settings it was measured under.
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    column->addWidget(m_log, 1);

    connect(m_logFilter, &QLineEdit::textChanged, this, &MainWindow::refilterLog);
    connect(copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(m_log->toPlainText());
        statusBar()->showMessage(tr("Copied %1 log line(s)").arg(m_log->blockCount()), 3000);
    });
    return panel;
}

void MainWindow::refilterLog()
{
    const QString word = m_logFilter->text().trimmed();
    QStringList shown;
    for (const QString &line : std::as_const(m_logLines)) {
        if (word.isEmpty() || line.contains(word, Qt::CaseInsensitive))
            shown << line;
    }
    m_log->setPlainText(shown.join(QLatin1Char('\n')));
    m_log->moveCursor(QTextCursor::End);
    m_logCount->setText(tr("%1 of %2 lines").arg(shown.size()).arg(m_logLines.size()));
    m_logCount->setVisible(!word.isEmpty());
}

void MainWindow::createStatusBar()
{
    m_progress = new QProgressBar;
    m_progress->setMaximumWidth(180);
    m_progress->setTextVisible(true);
    m_progress->hide();
    statusBar()->addPermanentWidget(m_progress);

    m_stageLabel = new QLabel(tr("No project"));
    statusBar()->addPermanentWidget(m_stageLabel);
    statusBar()->showMessage(tr("Ready"));
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this, tr("About SurView DIC"),
        tr("<b>SurView DIC</b><br>"
           "A cross-platform GUI for Digital Image Correlation, wrapping the "
           "OpenCorr engine and built on Qt + VTK.<br><br>"
           "LGPL-2.1-or-later."));
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void MainWindow::log(const QString &message)
{
    const QString line = QStringLiteral("[%1] %2").arg(
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), message);
    m_logLines << line;
    const QString word = m_logFilter ? m_logFilter->text().trimmed() : QString();
    if (word.isEmpty() || line.contains(word, Qt::CaseInsensitive))
        m_log->appendPlainText(line);
    if (m_logCount && !word.isEmpty()) {
        m_logCount->setText(tr("%1 of %2 lines").arg(m_log->blockCount()).arg(m_logLines.size()));
    }
}

void MainWindow::notImplemented(const QString &feature)
{
    statusBar()->showMessage(tr("%1 - not yet implemented").arg(feature), 4000);
}

void MainWindow::updateActionStates()
{
    // Called whenever the images change, which is what the times and marks follow.
    updateMarks();
    if (m_frameTimeSection)
        updateFrameTimes();
    if (m_scaleSection)
        updateScale();
    if (m_camerasSection && m_scaleSection)
        updateCameras();

    const bool hasImage = m_viewport->hasImage();
    const bool running = m_workerThread != nullptr;
    const bool drawing = m_viewport->isDrawingRoi();
    const bool hasReference = m_referenceRecord.isValid();
    // ⚑ Results come in by number, and belong to the photographs and the region the run began with.
    for (QAction *input : m_inputActions)
        input->setEnabled(!running);
    m_viewport->setRegionLocked(running);
    // Asked of the same planner the run itself uses, so Run cannot be enabled
    // for a project the run would then refuse, nor disabled for one it would
    // accept. Before this there were two answers to the same question.
    const TwoCameraPlan pairs = twoCameras() ? twoCameraPlan() : TwoCameraPlan();
    const CarriedPlan around = carriedCamera() ? carriedPlan() : CarriedPlan();
    const bool hasPair =
        carriedCamera() ? !around.isEmpty()
        : twoCameras() ? !pairs.isEmpty()
                     : hasReference
                           && !planSequence(m_referenceRecord, m_targetRecords, acrossSessions()).isEmpty();

    // While a boundary is being placed, the viewport's own bar is the control
    // surface. Leaving these live would offer two ways to decide the same
    // thing, one of which the user cannot see they are already inside.
    m_actAddToRegion->setEnabled(hasImage && !running && !drawing);
    for (QAction *add : m_actAddShape)
        add->setEnabled(hasImage && !running && !drawing);
    m_actAddToRegion->setToolTip(
        drawing ? tr("A shape is being drawn - use the bar on the image")
                : (hasImage ? tr("Add a rectangle, ellipse or polygon to the region")
                            : tr("Import an image first")));

    m_actAutoRoi->setEnabled(hasImage && !running && !drawing);
    m_actAutoRoi->setToolTip(
        hasImage ? tr("Propose a region by segmenting the speckled area")
                 : tr("Import an image first"));

    m_actClearRoi->setEnabled((m_roi.hasShapes() || m_roi.knownLength.marked) && !running
                              && !drawing);
    // A cut needs a region to cut from, so the action is dead until there is
    // one -- and says so through being disabled rather than by failing when
    // pressed.
    const bool canCut = m_roi.isValid() && !running && !drawing;
    m_actCutFromRegion->setEnabled(canCut);
    for (QAction *cut : m_actCutShape)
        cut->setEnabled(canCut);
    m_actCutFromRegion->setToolTip(
        m_roi.isValid() ? tr("Cut a rectangle, ellipse or polygon out of the region")
                        : tr("Add something to the region first, to have something to cut"));
    if (m_actCutCracks)
        m_actCutCracks->setEnabled(m_hasResult && !m_result.cracks.isEmpty() && !running && !drawing);
    // Ground is only for aligning a target from a separate session and for two cameras, so the
    // tool is live only with one of those on -- and says which switch while it is not.
    const bool across = groundHasAUse();
    const bool canGround = hasImage && across && !running && !drawing;
    m_actMarkGround->setEnabled(canGround);
    for (QAction *ground : m_actGroundShape)
        ground->setEnabled(canGround);
    const bool placing = m_viewport && m_viewport->isPlacingExtensometer();
    // Not only between separate sessions: any length gives an export its scale.
    const bool canMark = hasReference && hasImage && !running && !drawing && !placing;
    m_actMarkKnownLength->setEnabled(canMark);
    m_actMarkLandmark->setEnabled(canMark);
    m_actRemoveLandmark->setEnabled(m_landmarkTable && !m_landmarkTable->selectedItems().isEmpty()
                                    && !running && !drawing);
    m_actRemoveKnownLength->setEnabled(m_roi.knownLength.marked && !running && !drawing);
    // ⚑ The status bar too, and with the reason: a greyed tool's tooltip is
    // not shown on every platform, and the status line is what a hover is
    // certain to change. Found by screenshot, where hovering the greyed tool
    // said what it was for and nothing about how to make it available.
    const QString groundPurpose = twoCameras()
        ? tr("Draw a rectangle, ellipse or polygon over ground that stood still through the test, such as "
             "the bench or the frame: it puts the two cameras back where one was knocked or both were set up "
             "again. Ground is not measured.")
        : tr("Draw a rectangle, ellipse or polygon over ground that did not move "
           "between the two sessions, such as the bench or a fixture: a target from "
           "a separate session is aligned on it. Ground is not measured. Where there is "
           "none, %1 in its menu marks a length that did not change.")
            .arg(markKnownLengthLabel());
    m_actMarkGround->setStatusTip(across ? groundPurpose
                                         : tr("%1 %2").arg(markGroundUnavailableNote(),
                                                           groundPurpose));
    m_actMarkGround->setToolTip(
        drawing      ? tr("A shape is being drawn - use the bar on the image")
        : !hasImage  ? tr("Import an image first")
        : !across    ? markGroundUnavailableNote()
        : twoCameras() ? tr("Mark ground that stood still; it tells where the two cameras stand")
                     : tr("Mark ground that did not move between the sessions; the "
                          "target is aligned on it"));
    const bool shapeSelected = selectedShapeIndex() >= 0;
    m_actRemoveShape->setEnabled(shapeSelected && !running && !drawing);
    m_actRemoveShape->setToolTip(shapeSelected
                                     ? tr("Take the selected shape out of the region")
                                     : tr("Select a shape in the project list first"));
    m_actClearRoi->setToolTip(m_roi.isValid()
                                  ? tr("Discard the region and measure the "
                                       "whole image")
                                  : tr("No region is defined"));

    // Run needs a reference AND a target that matches it. The tooltip says
    // which of the two is missing, so the disabled button explains itself
    // instead of merely refusing.
    m_actRun->setEnabled(hasPair && !running && !drawing);
    if (drawing)
        m_actRun->setToolTip(tr("Close or cancel the region being defined first"));
    else if (running)
        m_actRun->setToolTip(tr("A correlation is already running"));
    else if (carriedCamera() && !hasPair)
        m_actRun->setToolTip(around.refusal);
    else if (twoCameras() && !hasPair)
        m_actRun->setToolTip(pairs.refusal);
    else if (!hasReference)
        m_actRun->setToolTip(tr("Import a reference image first"));
    else if (!hasPair)
        m_actRun->setToolTip(
            tr("Import a target image that matches the reference"));
    else
        m_actRun->setToolTip(m_roi.isValid()
                                 ? tr("Run DIC correlation inside the region")
                                 : tr("Run DIC correlation over the whole image - "
                                      "no region is drawn"));

    m_actStop->setEnabled(running);

    m_actExport->setEnabled(m_hasResult && !running);
    m_actExportCsv->setEnabled(m_hasResult && !running);
    m_actExportCsv->setToolTip(
        running       ? tr("Wait for the correlation to finish")
        : m_hasResult ? tr("Write the measured field as a plain table, with the "
                           "provenance in a commented header. Anything that was "
                           "not measured is an empty cell, never a zero")
                      : tr("Run a correlation first: there is no field to export"));
    const KnownAnswer answer = knownAnswerForDisplayedFrame();
    m_actCompare->setEnabled(m_hasResult && answer.valid && !running);
    const bool surface = m_hasResult && m_result.twoCameras.used;
    m_actSurface->setEnabled(surface);
    const bool strain = m_hasResult && m_result.hasStrain();
    m_actRelief->setEnabled(strain);
    m_actRelief->setToolTip(strain        ? tr("The strain map as a graph that can be turned: the more strain, the taller")
                            : m_hasResult ? tr("Strain was not fitted in this frame")
                                          : tr("Measure a frame first"));
    const bool elsewhere = m_hasResult && m_result.twoCameras.carried;
    m_actFlip->setEnabled(m_hasResult && m_displayedFrame >= 0 && !elsewhere);
    m_actFlip->setToolTip(m_actFlip->isEnabled() ? tr("See the reference and the target one at a time")
                          : elsewhere            ? tr("The photographs of a later state are taken from other places")
                                                 : tr("Measure a frame first"));
    m_actSurface->setToolTip(surface       ? tr("Turn the measured surface and look at it from any side")
                             : m_hasResult ? tr("One camera measures no depth, so there is no surface to show")
                                           : tr("Measure in 3D first, with two cameras or with one carried around"));
    updateSurface();
    m_actCompare->setToolTip(
        running      ? tr("Wait for the correlation to finish")
        : !m_hasResult ? tr("Run a correlation first: there is no field to "
                            "compare with an answer")
        : !answer.valid ? tr("This data states no answer of its own, so there is "
                             "nothing to compare against. The synthetic examples "
                             "that ship with SurView each carry a ground_truth.json "
                             "beside their images")
                        : tr("Put the measured field beside the answer %1 states "
                             "for this frame, and the difference between them")
                              .arg(answer.set));

    m_actExport->setToolTip(
        running    ? tr("Wait for the correlation to finish")
        : m_hasResult && m_frames.size() > 1
            ? tr("Write every measured frame to its own VTK .vtu file, and a .pvd "
                 "that opens them in ParaView as one animation")
        : m_hasResult ? tr("Write the measured field to a VTK .vtu file, which "
                           "ParaView and FreeCAD open directly")
                      : tr("Run a correlation first: there is no field to export"));
}
