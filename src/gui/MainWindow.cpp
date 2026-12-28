#include "MainWindow.h"

#include "CollapsibleSection.h"
#include "NoteLabel.h"
#include "PanelScrollArea.h"
#include "CalibrationWindow.h"
#include "VolumeWindow.h"
#include "MarksWindow.h"
#include "ComparisonWindow.h"
#include "FlipWindow.h"
#include "ReliefWindow.h"
#include "SurfaceWindow.h"
#include "ImageViewport.h"
#include "PlotPanel.h"
#include "PointPanel.h"
#include "RecordPanel.h"
#include "SettingsWindow.h"
#include "core/CalibrationFile.h"
#include "core/StereoRunner.h"
#include "core/Defaults.h"
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/FieldExport.h"
#include "core/FieldLayout.h"
#include "core/ImageDecode.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/SpatialResolution.h"
#include "core/StrainError.h"
#include "core/StrainFit.h"

#include <QDateTimeEdit>
#include <QTimeZone>
#include <QApplication>
#include <QCursor>
#include <QIcon>
#include <QCoreApplication>
#include <QPainter>
#include <QMenu>
#include <QEventLoop>
#include <QCheckBox>
#include <QAbstractSpinBox>
#include <QEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QCryptographicHash>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QGuiApplication>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QHBoxLayout>
#include <QTextCursor>
#include <QPushButton>
#include <QClipboard>
#include <QLineEdit>
#include <QProgressBar>
#include <QStandardItemModel>
#include <QThread>
#include <QSet>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QTime>
#include <QToolBar>
#include <QToolButton>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

// The project list's region entry marks each shape line with its index.
constexpr int kShapeRole = Qt::UserRole + 41;

namespace {

// A count says what it counts, inside the box where the number is read, and in
// the right number: a fixed " iterations" suffix reads "1 iterations".
void countIn(QSpinBox *box, const QString &one, const QString &many)
{
    const auto apply = [box, one, many](int value) {
        box->setSuffix(QLatin1Char(' ') + (value == 1 ? one : many));
    };
    apply(box->value());
    QObject::connect(box, &QSpinBox::valueChanged, box, apply);
}

// Which record a project-tree item stands for, and which one of them, so a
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

// selection can be resolved back to the record it names.
constexpr int kRecordKindRole  = Qt::UserRole;
constexpr int kRecordIndexRole = Qt::UserRole + 1;
constexpr int kStateRole = Qt::UserRole + 40;      // of a photograph of a state: which state

enum RecordKind { None = 0, Reference = 1, Target = 2, Frame = 3, RightReference = 4, RightTarget = 5, StatePhoto = 6, SideRow = 7 };

}  // namespace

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

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// Dock panels -- laid out along the DIC pipeline (project ▸ parameters ▸ log)
// ---------------------------------------------------------------------------

void MainWindow::buildExampleMenu(QMenu *menu)
{
    const QVector<ExampleSet> sets =
        findExamples(exampleSearchPaths(QCoreApplication::applicationDirPath()));

    if (sets.isEmpty()) {
        // Said rather than left empty: an empty submenu reads as a broken
        // feature, where a disabled line naming what is missing reads as a
        // build without its example data.
        QAction *none = menu->addAction(tr("No example data found beside this build"));
        none->setEnabled(false);
        return;
    }

    // Headed by family, because two sets can carry the same name: the real
    // rotation plate and the synthetic rotation both do, and side by side as
    // two identical words they are a choice nobody can make. The difference is
    // the one that matters most here, so it is the heading.
    QString shownGroup;
    for (const ExampleSet &set : sets) {
        if (set.group != shownGroup) {
            shownGroup = set.group;
            if (menu->actions().size() > 0)
                menu->addSeparator();
            QAction *heading = menu->addAction(
                set.group.compare(QStringLiteral("Synthetic"), Qt::CaseInsensitive) == 0
                    ? tr("Synthetic, with an exactly known answer")
                    : tr("Real experiments"));
            heading->setEnabled(false);
        }

        QAction *action = menu->addAction(set.name);
        action->setToolTip(set.summary);
        action->setStatusTip(set.summary);
        action->setData(set.frames);
        connect(action, &QAction::triggered, this, &MainWindow::openExample);
    }
    // Tooltips on menu items are off by default in Qt, and the frame count is
    // the thing that says whether this is a pair or a sequence.
    menu->setToolTipsVisible(true);
}

Project MainWindow::currentProject() const
{
    Project project;
    for (const ImageRecord &target : m_targetRecords)
        project.targetPaths << target.filePath;
    if (twoCameras()) {
        Project::View right;
        right.referencePath = m_rightReference.filePath;
        for (const ImageRecord &target : m_rightTargets)
            right.targetPaths << target.filePath;
        project.otherViews = {right};
        project.calibrationPath = m_camerasPath;
    }
    if (carriedCamera()) {
        project.carried = true;
        project.targetPaths.clear();
        for (const CarriedState &state : m_states)
            project.states.append(state.paths());
        project.boardPath = m_boardPath;
        project.checkLengthX = m_board.isOpen() ? m_boardLengthX->value() : 0.0;
        project.checkLengthY = m_board.isOpen() ? m_boardLengthY->value() : 0.0;
    }
    // Whichever side is on screen, the project's own is the first.
    const QVector<Side> sides = carriedCamera() ? allSides() : QVector<Side>{allSides().at(m_side)};
    const Side &first = sides.first();
    project.referencePath = first.reference.filePath;
    for (const Side &side : sides.mid(1))
        project.otherSides.append({side.reference.filePath, side.roi, side.gauges, side.probe, side.landmarks});
    project.roi = first.roi;
    project.settings = currentSettings();
    project.referenceUpdate = currentReferencePolicy();
    project.frameTimes = currentFrameTimeSettings();
    project.frameForces = currentFrameForceSettings();
    project.extensometers = first.gauges;
    project.landmarks = first.landmarks;
    project.markerSideMm = m_markerSideMm;
    project.probe = first.probe;
    if (m_marks) {
        project.marks = m_marks->marks();
        project.markGauges = m_marks->gauges();
    }
    if (m_volumes)
        project.volumes = m_volumes->session();
    return project;
}

void MainWindow::applySettings(const CorrelationSettings &settings,
                               const ReferenceUpdatePolicy &policy)
{
    for (int i = 0; i < m_solver->count(); i++) {
        if (m_solver->itemData(i).toInt() == int(settings.solver))
            m_solver->setCurrentIndex(i);
    }
    for (int i = 0; i < m_shape->count(); i++) {
        if (m_shape->itemData(i).toInt() == settings.shapeOrder)
            m_shape->setCurrentIndex(i);
    }
    m_subsetRadius->setValue(settings.subsetRadius);
    m_gridStep->setValue(settings.gridStep);
    m_maxIterations->setValue(settings.maxIterations);
    m_convergence->setValue(settings.convergence);
    m_maskAtCuts->setChecked(settings.maskAtCuts);
    m_leaveOutChanged->setChecked(settings.leaveOutChanged);
    m_perVisit->setValue(settings.photographsPerVisit);
    m_minValidShare->setValue(qRound(settings.minValidShare * 100.0));

    m_strainEnabled->setChecked(settings.strainEnabled);
    m_strainRadius->setValue(settings.strainRadius);
    m_strainMinPoints->setValue(settings.strainMinPoints);
    for (int i = 0; i < m_strainMeasure->count(); i++) {
        if (m_strainMeasure->itemData(i).toInt() == int(settings.strainMeasure))
            m_strainMeasure->setCurrentIndex(i);
    }

    m_reanchorEnabled->setChecked(policy.enabled);
    m_separateSessions->setChecked(settings.separateSessions);
    m_perspective->setChecked(settings.perspective);
    m_tiltAutomatic->setChecked(settings.tiltAutomatic);
    m_reanchorThreshold->setValue(policy.znccThreshold);
    m_reanchorShare->setValue(int(qRound(policy.percentile * 100.0)));

    m_recoveryEnabled->setChecked(settings.recovery.enabled);
    m_recoveryRetryBelow->setValue(settings.recovery.retryBelowZncc);
    m_recoveryReliable->setValue(settings.recovery.reliableZncc);
    m_recoveryRounds->setValue(settings.recovery.maxRounds);
    updateRecoveryControls();
}

void MainWindow::newProject()
{
    clearSession();
    log(tr("New project."));
    startFromDefaults();
}

void MainWindow::startFromDefaults()
{
    const DefaultsLoad loaded = loadDefaults(defaultsPath());
    applySettings(loaded.defaults.settings, loaded.defaults.referenceUpdate);
    if (!loaded.problem.isEmpty()) {
        log(loaded.problem);
        return;
    }
    QStringList differing;
    for (const SettingLine &line : settingLines(loaded.defaults)) {
        if (line.differs())
            differing << tr("%1 %2 (SurView's own %3)").arg(line.label, line.value, line.builtIn);
    }
    if (!differing.isEmpty()) {
        log(tr("Settings start from your saved defaults: %1. File > Settings shows them.")
                .arg(differing.join(QStringLiteral("; "))));
    }
}

void MainWindow::openSettings()
{
    if (!m_settingsWindow) {
        m_settingsWindow = new SettingsWindow(
            [this] {
                RunDefaults current;
                current.settings = currentSettings();
                current.referenceUpdate = currentReferencePolicy();
                return current;
            },
            this);
        connect(m_settingsWindow, &SettingsWindow::defaultsChanged, this,
                [this](const QString &what) { log(what); });
    }
    m_settingsWindow->refresh();
    m_settingsWindow->show();
    m_settingsWindow->raise();
    m_settingsWindow->activateWindow();
}

// The scans of the inside of a specimen stay where only the photographs change.
void MainWindow::clearSession(bool insideToo)
{
    m_projectPath.clear();
    m_referenceRecord = ImageRecord();
    // The prepared speckle belongs to the image that has just gone.
    m_speckleField = SpeckleField();
    m_speckleFieldRadius = 0;
    m_targetRecords.clear();
    m_rightReference = ImageRecord();
    m_rightTargets.clear();
    m_cameras = StereoCalibration();
    m_camerasPath.clear();
    m_camerasSha256.clear();
    m_rightShown = false;
    m_twoCameras->setChecked(false);
    m_states.clear();
    m_board = CalibrationBoard();
    m_boardPath.clear();
    m_boardSha256.clear();
    if (m_carriedCamera->isChecked())
        m_carriedCamera->setChecked(false);
    m_sides = QVector<Side>(1);
    m_side = 0;
    m_roi = RegionOfInterest();
    m_frames.clear();
    m_plannedFrames.clear();
    m_gauges.clear();
    m_viewport->showExtensometers(m_gauges);
    m_landmarks.clear();
    m_markerSideMm = 0.0;
    showLandmarks();
    m_probe = LineProbe();
    m_viewport->showProbe(m_probe, 0);
    m_plot->setProbe(m_probe);
    updatePlot();
    m_displayedFrame = -1;
    m_result = CorrelationResult();
    m_hasResult = false;
    m_pinnedPoint = -1;
    m_pinned = false;
    m_hoveredPixelValid = false;

    m_viewport->clearField();
    m_viewport->clearRoi();
    m_viewport->showMessage(tr("No image loaded"));
    m_record->clear();
    m_point->clear();

    m_referenceItem->setText(0, tr("Reference image - none"));
    m_targetsItem->setText(0, tr("Target images - none"));
    m_targetsItem->takeChildren();
    m_resultsItem->setText(0, tr("Results - none"));
    m_resultsItem->takeChildren();
    if (m_volumes && insideToo)
        m_volumes->setSession({});
    // It describes the images that have just gone, so it goes with them.
    applyFrameTimeSettings(FrameTimeSettings());
    applyFrameForceSettings(FrameForceSettings());
    showRoiInProject();
    updateSpeckleQuality();
    updateActionStates();
}

void MainWindow::openProject()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open project"), QString(),
        tr("SurView project (*.svproj)"));
    if (path.isEmpty())
        return;

    openProjectFrom(path);
}

bool MainWindow::openProjectFrom(const QString &path)
{
    ProjectLoad loaded = loadProject(path);
    if (!loaded.ok()) {
        QMessageBox::warning(this, tr("Could not open project"), loaded.failure);
        log(loaded.failure);
        return false;
    }

    // ⚑ A region and marks are places on one photograph. Where that is gone they go with it, and never onto the next one
    // of the state, which was taken from elsewhere. Another side takes its place where there is one.
    Project &project = loaded.project;
    const bool firstStateGone = project.carried && !project.states.isEmpty() && project.states.first().isEmpty();
    const bool sideGone = project.carried && project.referencePath.isEmpty() && !project.states.isEmpty();
    if (sideGone) {
        const Project::Side next = project.otherSides.isEmpty() || firstStateGone ? Project::Side() : project.otherSides.takeFirst();
        project.referencePath = next.referencePath;
        project.roi = next.roi;
        project.extensometers = next.extensometers;
        project.probe = next.probe;
        project.landmarks = next.landmarks;
    }
    if (firstStateGone) {
        project.states.clear();
        project.otherSides.clear();
    }

    clearSession();
    m_projectPath = path;

    applySettings(loaded.project.settings, loaded.project.referenceUpdate);
    applyFrameTimeSettings(loaded.project.frameTimes);
    applyFrameForceSettings(loaded.project.frameForces);
    m_gauges = loaded.project.extensometers;
    m_viewport->showExtensometers(m_gauges);
    m_probe = loaded.project.probe;
    m_plot->setProbe(m_probe);
    updateProfileContext();
    updatePlot();
    if (!loaded.project.referencePath.isEmpty())
        openReferenceImage(loaded.project.referencePath);
    if (!loaded.project.targetPaths.isEmpty())
        addTargetImages(loaded.project.targetPaths);
    if (!loaded.project.calibrationPath.isEmpty())
        openCameraCalibration(loaded.project.calibrationPath);
    if (!loaded.project.otherViews.isEmpty()) {
        m_twoCameras->setChecked(true);
        const Project::View &right = loaded.project.otherViews.first();
        if (!right.referencePath.isEmpty())
            openRightReferenceImage(right.referencePath);
        addRightTargetImages(right.targetPaths);
        displayRecord(m_referenceRecord);
    }
    if (loaded.project.carried) {
        if (!loaded.project.boardPath.isEmpty()) {
            openBoardFile(loaded.project.boardPath);
            if (loaded.project.checkLengthX > 0 && loaded.project.checkLengthY > 0) {
                m_boardLengthX->setValue(loaded.project.checkLengthX);
                m_boardLengthY->setValue(loaded.project.checkLengthY);
            }
        }
        QVector<CarriedState> states;
        for (const QStringList &paths : loaded.project.states) {
            CarriedState state;
            for (const QString &path : paths)
                state.photos.append(ImageRecord::fromFile(path));
            if (paths.isEmpty())
                continue;
            state.folder = QFileInfo(paths.first()).absolutePath();
            state.name = QFileInfo(state.folder).fileName();
            states.append(state);
        }
        m_carriedCamera->setChecked(true);
        if (!states.isEmpty())
            setStates(states);
    }
    // ⚑ Any shape, ground included, or a known length: ground and a known
    // length each need no region (the whole image is measured), and a test of
    // isValid(), which takes an added shape, reopened either as nothing.
    if (loaded.project.roi.hasShapes() || loaded.project.roi.knownLength.isValid())
        onRoiDrawn(loaded.project.roi);
    // After the reference, whose arrival takes off whatever was marked on the
    // one before. One a hand-edited file spoiled costs itself, not the session.
    for (const Landmark &mark : loaded.project.landmarks) {
        const QString problem =
            landmarkProblem(m_landmarks, -1, mark,
                            QSize(m_referenceRecord.width, m_referenceRecord.height));
        if (problem.isEmpty())
            m_landmarks.append(mark);
        else
            log(tr("A landmark in the project was left out: %1").arg(problem));
    }
    for (const Project::Side &side : loaded.project.otherSides) {
        if (!addSide(side.referencePath))
            continue;
        m_gauges = side.extensometers;
        m_probe = side.probe;
        m_landmarks = side.landmarks;
        if (side.roi.hasShapes())
            onRoiDrawn(side.roi);
    }
    if (m_side != 0)
        showSide(0);
    m_markerSideMm = loaded.project.markerSideMm;
    if (!loaded.project.marks.isEmpty())
        marksWindow()->setMarks(loaded.project.marks, loaded.project.markGauges);
    if (!loaded.project.volumes.isEmpty())
        volumeWindow()->setSession(loaded.project.volumes);
    showLandmarks();
    updateScale();

    log(tr("Opened project %1.").arg(QFileInfo(path).fileName()));
    if (firstStateGone)
        log(tr("  The photographs of the first state are gone. Every movement is counted from it, so no state was opened."));
    else if (sideGone)
        log(tr("  The photograph side 1 was seen on is gone, and its region and marks with it."));

    // ⚑ Said out loud, both of them. An image that has gone missing makes the
    // sequence shorter than the one that was saved, and an image that has
    // CHANGED makes the session measure different pixels under the same name -
    // which is the risk taken on by storing paths rather than pictures, and is
    // only acceptable because it is reported.
    for (const QString &gone : loaded.missing)
        log(tr("  Missing since this project was saved: %1").arg(gone));
    if (!loaded.recordChanged.isEmpty())
        log(tr("  The test record has changed since this project was saved: %1")
                .arg(loaded.recordChanged));
    for (const QString &away : loaded.volumesAway)
        log(tr("  A scan of the inside is not where it was: %1. It stays in the list, and is measured when it is back.").arg(away));
    for (const QString &changed : loaded.changed)
        log(tr("  Changed since this project was saved: %1").arg(changed));

    if (!loaded.missing.isEmpty() || !loaded.changed.isEmpty()) {
        QMessageBox::warning(
            this, tr("The images are not as they were"),
            tr("%1 file(s) are missing and %2 have changed since this project "
               "was saved. The project has opened without them, or with the "
               "files as they are now. See the log for which.")
                .arg(loaded.missing.size())
                .arg(loaded.changed.size()));
    }
    return true;
}

void MainWindow::saveProjectAs()
{
    const QString suggested =
        m_projectPath.isEmpty()
            ? (m_referenceRecord.filePath.isEmpty()
                   ? QString()
                   : QFileInfo(m_referenceRecord.filePath).absolutePath()
                         + QLatin1Char('/')
                         + QFileInfo(m_referenceRecord.fileName).completeBaseName()
                         + QStringLiteral(".svproj"))
            : m_projectPath;

    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save project"), suggested, tr("SurView project (*.svproj)"));
    if (path.isEmpty())
        return;

    saveProjectTo(path);
}

bool MainWindow::saveProjectTo(const QString &path)
{
    const QString refusal = saveProject(path, currentProject());
    if (!refusal.isEmpty()) {
        QMessageBox::warning(this, tr("Could not save project"), refusal);
        log(refusal);
        return false;
    }
    m_projectPath = path;
    log(tr("Saved project to %1.").arg(path));
    statusBar()->showMessage(tr("Project saved"), 4000);
    return true;
}

void MainWindow::openExample()
{
    auto *action = qobject_cast<QAction *>(sender());
    if (!action)
        return;
    const QStringList frames = action->data().toStringList();
    if (frames.size() < 2)
        return;

    // By itself: another example's targets, or a region drawn on something else, would be measured with it.
    clearSession(false);
    openReferenceImage(frames.first());
    addTargetImages(frames.mid(1));
    log(tr("Opened the %1 example: %2").arg(action->text(), action->toolTip()));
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

QWidget *MainWindow::createAnalysisPanel()
{
    // Real OpenCorr correlation parameters, so the panel reads as the actual
    // control surface even before it drives the engine.
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);

    // First, because it decides what is measured at all.
    auto *cameras = new QWidget(panel);
    auto *camerasColumn = new QVBoxLayout(cameras);
    camerasColumn->setContentsMargins(0, 0, 0, 0);
    m_twoCameras = new QCheckBox(twoCamerasLabel());
    camerasColumn->addWidget(m_twoCameras);
    auto *cameraRow = new QHBoxLayout;
    camerasColumn->addLayout(cameraRow);
    for (const QString &text : {tr("Calibration…"), tr("Right reference…"), tr("Right targets…")}) {
        m_cameraButtons.append(new QPushButton(text));
        cameraRow->addWidget(m_cameraButtons.last());
        // The File menu's own three.
        connect(m_cameraButtons.last(), &QPushButton::clicked,
                m_cameraActions.at(m_cameraButtons.size() - 1), &QAction::trigger);
    }
    m_carriedCamera = new QCheckBox(carriedCameraLabel());
    camerasColumn->addWidget(m_carriedCamera);
    auto *carriedRow = new QHBoxLayout;
    camerasColumn->addLayout(carriedRow);
    for (const QString &text : {tr("Board…"), tr("Add States…"), tr("Add This Side"), tr("Remove Side")}) {
        m_carriedButtons.append(new QPushButton(text));
        carriedRow->addWidget(m_carriedButtons.last());
        connect(m_carriedButtons.last(), &QPushButton::clicked, m_carriedActions.at(m_carriedButtons.size() - 1), &QAction::trigger);
    }
    m_carriedButtons.at(1)->setToolTip(tr("A folder with the photographs of one state, or a folder that holds one such folder for each"));
    m_boardLengths = new QWidget(cameras);
    auto *lengths = new QFormLayout(m_boardLengths);
    lengths->setContentsMargins(0, 0, 0, 0);
    m_boardNote = new NoteLabel;
    lengths->addRow(m_boardNote);
    const auto length = [&](const QString &label) {
        auto *box = new QDoubleSpinBox(m_boardLengths);
        box->setRange(1.0, 100000.0);
        box->setDecimals(3);
        box->setSuffix(tr(" mm"));
        box->setKeyboardTracking(false);
        lengths->addRow(label, box);
        return box;
    };
    m_boardLengthX = length(tr("Long check length, as measured"));
    m_boardLengthY = length(tr("Short check length, as measured"));
    camerasColumn->addWidget(m_boardLengths);
    m_camerasNote = new NoteLabel;
    camerasColumn->addWidget(m_camerasNote);
    m_camerasSection = new CollapsibleSection(tr("Cameras"), panel);
    m_camerasSection->setContent(cameras);
    m_camerasSection->setCollapsed(true);
    column->addWidget(m_camerasSection);
    connect(m_twoCameras, &QCheckBox::toggled, this, &MainWindow::onTwoCamerasToggled);
    connect(m_carriedCamera, &QCheckBox::toggled, this, &MainWindow::onCarriedCameraToggled);

    auto *correlation = new QWidget(panel);
    auto *form = new QFormLayout(correlation);
    form->setContentsMargins(0, 0, 0, 0);
    // ⚑ FOLDABLE, because the panel has grown to five groups and a reader
    // looking for one control scrolls past four sets of settings they have
    // already decided about. See gui/CollapsibleSection.h for the rule that
    // makes folding safe: a folded section is still in force, so its header
    // says what it is holding.
    m_correlationSection = new CollapsibleSection(tr("Correlation"), panel);
    m_correlationSection->setContent(correlation);
    column->addWidget(m_correlationSection);

    // Built from offeredSolverChoices() rather than listed here, so the panel
    // cannot offer a solver that nothing measures: the tests walk the same list.
    m_solver = new QComboBox;
    QVector<CorrelationSettings::Solver> seen;
    for (const SolverChoice &choice : offeredSolverChoices()) {
        if (seen.contains(choice.solver))
            continue;
        seen.append(choice.solver);
        m_solver->addItem(solverDisplayName(choice.solver), choice.solver);
    }
    connect(m_solver, &QComboBox::currentIndexChanged, this,
            &MainWindow::updateSolverConstraints);
    m_twoCameraSettingsNote = new NoteLabel;
    m_twoCameraSettingsNote->setText(twoCameraSettingsNote());
    m_twoCameraSettingsNote->hide();
    form->addRow(m_twoCameraSettingsNote);
    form->addRow(tr("Solver"), m_solver);

    m_shape = new QComboBox;
    m_shape->addItem(shapeOrderName(1), 1);
    m_shape->addItem(shapeOrderName(2), 2);
    form->addRow(tr("Shape function"), m_shape);

    m_subsetRadius = new QSpinBox;
    m_subsetRadius->setRange(3, 100);
    m_subsetRadius->setValue(16);
    m_subsetRadius->setSuffix(tr(" px"));
    form->addRow(tr("Subset radius"), m_subsetRadius);

    m_gridStep = new QSpinBox;
    m_gridStep->setRange(1, 100);
    m_gridStep->setValue(5);
    m_gridStep->setSuffix(tr(" px"));
    form->addRow(tr("Grid step"), m_gridStep);

    // ⚑ Beside the radius, not in the results. Subset radius and region are the
    // two things that decide what a run can resolve, they are both chosen right
    // here, and until now neither said anything until the correlation had been
    // sat through.
    m_speckleAdvice = new NoteLabel;
    m_speckleAdvice->setStyleSheet(
        QStringLiteral("color: #55616d; font-size: 11px;"));
    form->addRow(QString(), m_speckleAdvice);

    // ⚑ The other half of the trade the noise floor reports. A larger subset
    // measures movement more finely and detail on the specimen more coarsely,
    // and the panel said only the first. See core/SpatialResolution.h.
    m_displacementResolution = new NoteLabel;
    m_displacementResolution->setStyleSheet(
        QStringLiteral("color: #55616d; font-size: 11px;"));
    form->addRow(QString(), m_displacementResolution);

    // ⚑ The settings drawn at the size they will be measured at. The panel
    // already says what a subset can resolve and how many points a subregion
    // holds; those are the rigorous answers. "Is the pattern inside this box
    // distinct" is a visual question, and only a box over the speckle answers
    // it. Both, not either.
    m_showSubset = new QCheckBox(tr("Show the subset on the image, at this size"));
    m_showSubset->setToolTip(
        tr("Draws the square the engine will correlate, 2 x radius + 1 px "
           "across, at the nearest point the run would measure. It follows the "
           "pointer over the image and stays where you leave it."));
    connect(m_showSubset, &QCheckBox::toggled, this,
            &MainWindow::updateSettingsPreview);
    form->addRow(QString(), m_showSubset);

    m_maxIterations = new QSpinBox;
    m_maxIterations->setRange(1, 100);
    m_maxIterations->setValue(10);
    countIn(m_maxIterations, tr("iteration"), tr("iterations"));
    form->addRow(tr("Max iterations"), m_maxIterations);

    m_convergence = new QDoubleSpinBox;
    m_convergence->setDecimals(4);
    m_convergence->setRange(0.0001, 1.0);
    m_convergence->setSingleStep(0.0001);
    m_convergence->setValue(0.001);
    m_convergence->setPrefix(tr("‖Δp‖ ≤ "));
    form->addRow(tr("Convergence"), m_convergence);

    // Stated, not offered. The engine builds a quintic B-spline interpolator
    // inside every solver and exposes no way to choose another, so a dropdown
    // here would imply a choice that does not exist.
    auto *interpolation = new QLabel(tr("Quintic B-spline"));
    interpolation->setToolTip(
        tr("The engine's solvers interpolate the target subset with a quintic "
           "B-spline and offer no alternative."));
    form->addRow(tr("Interpolation"), interpolation);

    // ⚑ On by default, and so stated beside the switch rather than left to be
    // found: it changes the field beside every cut. The note says what it does
    // for the region and solver as they stand, including why it would do
    // nothing, and that the region's outer edge follows a different rule.
    m_maskAtCuts = new QCheckBox(maskAtCutsLabel());
    m_maskAtCuts->setChecked(CorrelationSettings().maskAtCuts);
    m_maskAtCuts->setToolTip(
        tr("A subset beside a cut is correlated only on the ground clear of the "
           "cut. What shows through a hole does not move with the specimen, and "
           "correlated it pulls the point toward no movement."));
    form->addRow(QString(), m_maskAtCuts);

    m_minValidShare = new QSpinBox;
    m_minValidShare->setRange(1, 100);
    m_minValidShare->setValue(qRound(CorrelationSettings().minValidShare * 100.0));
    m_minValidShare->setSuffix(tr(" %"));
    m_minValidShare->setToolTip(
        tr("A point with less of its subset clear of the cuts than this is refused "
           "rather than measured. The error grows steadily as the share falls; "
           "every point's own share is in its readout and the exported files."));
    form->addRow(minValidShareLabel(), m_minValidShare);

    m_maskingNote = new NoteLabel;
    m_maskingNote->setStyleSheet(QStringLiteral("color: #55616d; font-size: 11px;"));
    form->addRow(QString(), m_maskingNote);

    m_leaveOutChanged = new QCheckBox(leaveOutChangedLabel());
    m_leaveOutChanged->setChecked(CorrelationSettings().leaveOutChanged);
    form->addRow(QString(), m_leaveOutChanged);
    m_leaveOutChangedNote = new NoteLabel;
    m_leaveOutChangedNote->setStyleSheet(QStringLiteral("color: #55616d; font-size: 11px;"));
    m_leaveOutChangedNote->setText(leaveOutChangedNote(m_leaveOutChanged->isChecked()));
    form->addRow(QString(), m_leaveOutChangedNote);
    connect(m_leaveOutChanged, &QCheckBox::toggled, this,
            [this](bool on) { m_leaveOutChangedNote->setText(leaveOutChangedNote(on)); });

    connect(m_maskAtCuts, &QCheckBox::toggled, this, &MainWindow::updateMaskingNote);
    connect(m_maskAtCuts, &QCheckBox::toggled, this, &MainWindow::updateSectionSummaries);
    connect(m_minValidShare, &QSpinBox::valueChanged, this, &MainWindow::updateMaskingNote);
    connect(m_solver, &QComboBox::currentIndexChanged, this, &MainWindow::updateMaskingNote);

    // --- strain --------------------------------------------------------------
    // Its own group, because it is a second measurement rather than another
    // correlation parameter: it runs after the solve, over the solve's own
    // output, and it has a neighbourhood and a failure mode of its own.
    m_strainGroup = new QGroupBox(panel);
    auto *strainColumn = new QVBoxLayout(m_strainGroup);

    m_strainEnabled = new QCheckBox(tr("Fit strain from the displacement field"));
    m_strainEnabled->setChecked(true);
    m_strainEnabled->setToolTip(
        tr("Strain is the gradient of displacement, so it is fitted from the "
           "points around each point rather than measured at it."));
    strainColumn->addWidget(m_strainEnabled);

    auto *strainForm = new QFormLayout;
    strainForm->setContentsMargins(0, 6, 0, 0);

    m_strainRadius = new QDoubleSpinBox;
    m_strainRadius->setDecimals(1);
    m_strainRadius->setRange(1.0, 500.0);
    m_strainRadius->setValue(25.0);
    m_strainRadius->setSuffix(tr(" px"));
    strainForm->addRow(tr("Subregion radius"), m_strainRadius);

    m_strainMinPoints = new QSpinBox;
    m_strainMinPoints->setRange(3, 500);   // three points define a plane
    m_strainMinPoints->setValue(5);
    countIn(m_strainMinPoints, tr("point"), tr("points"));
    strainForm->addRow(tr("Fewest points in the fit"), m_strainMinPoints);

    // Built from offeredStrainMeasures(), the list the tests walk.
    m_strainMeasure = new QComboBox;
    for (const StrainMeasureChoice &choice : offeredStrainMeasures()) {
        m_strainMeasure->addItem(choice.name, int(choice.measure));
        m_strainMeasure->setItemData(m_strainMeasure->count() - 1, choice.note,
                                     Qt::ToolTipRole);
    }
    strainForm->addRow(tr("Strain measure"), m_strainMeasure);

    strainColumn->addLayout(strainForm);

    // Stated rather than adjustable. It decides which measurements the strain
    // field is built from, so leaving it unsaid would make a sparse strain map
    // over a dense displacement map look like a fault.
    auto *floorNote = new QLabel(
        tr("Points correlating below %1 are left out of the fit.")
            .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2));
    floorNote->setWordWrap(true);
    // Set apart by weight, not by colour. palette(mid) was tried first and is
    // near-white on this palette's near-white panel -- the note was on screen
    // and unreadable, which is worse than absent, because nothing indicates
    // there is anything to read. Italic carries "aside" in every palette.
    QFont floorFont = floorNote->font();
    floorFont.setItalic(true);
    floorNote->setFont(floorFont);
    strainColumn->addWidget(floorNote);

    m_showSubregion = new QCheckBox(
        tr("Show the subregion on the image, with the points it fits from"));
    m_showSubregion->setToolTip(
        tr("Draws the circle the strain fit spans, at the nearest point the run "
           "would measure. The points inside it are marked as well once the view "
           "is zoomed in far enough to tell them apart; the count below is exact "
           "either way."));
    connect(m_showSubregion, &QCheckBox::toggled, this,
            &MainWindow::updateSettingsPreview);
    strainColumn->addWidget(m_showSubregion);

    // How many points that is, in words, beside the dots that are which ones.
    // The warning below only speaks when the subregion is too small; this says
    // the number whether or not anything is wrong with it.
    m_subregionCount = new NoteLabel;
    m_subregionCount->setStyleSheet(
        QStringLiteral("color: #55616d; font-size: 11px;"));
    strainColumn->addWidget(m_subregionCount);

    // The virtual strain gauge, beside the count of the points it spans.
    m_strainResolution = new NoteLabel;
    m_strainResolution->setStyleSheet(
        QStringLiteral("color: #55616d; font-size: 11px;"));
    strainColumn->addWidget(m_strainResolution);

    // The live warning. See updateStrainAdvice().
    m_strainAdvice = new NoteLabel;
    m_strainAdvice->setStyleSheet(
        QStringLiteral("color: #b9770e; border: 1px solid #b9770e;"
                       " border-radius: 4px; padding: 6px;"));
    m_strainAdvice->hide();
    strainColumn->addWidget(m_strainAdvice);

    m_strainSection = new CollapsibleSection(tr("Strain"), panel);
    m_strainSection->setContent(m_strainGroup);
    column->addWidget(m_strainSection);

    // --- the reference a sequence measures against --------------------------
    auto *referenceGroup = new QGroupBox(panel);
    auto *referenceColumn = new QVBoxLayout(referenceGroup);

    auto *visits = new QFormLayout;
    m_perVisit = new QSpinBox;
    m_perVisit->setRange(1, 1000);
    m_perVisit->setValue(CorrelationSettings().photographsPerVisit);
    countIn(m_perVisit, tr("photograph"), tr("photographs"));
    visits->addRow(photographsPerVisitLabel(), m_perVisit);
    referenceColumn->addLayout(visits);
    m_perVisitNote = new NoteLabel;
    m_perVisitNote->setText(photographsPerVisitNote(1, 0));
    referenceColumn->addWidget(m_perVisitNote);
    connect(m_perVisit, &QSpinBox::valueChanged, this, [this] {
        updateFrameTimes();
        updateSectionSummaries();
    });

    // Whether the target came from the same session as the reference. Before the rest,
    // because it decides whether that applies at all; and
    // the place a size mismatch sends a reader.
    m_separateSessions = new QCheckBox(separateSessionsLabel());
    m_separateSessions->setChecked(CorrelationSettings().separateSessions);
    referenceColumn->addWidget(m_separateSessions);
    m_separateSessionsNote = new NoteLabel;
    referenceColumn->addWidget(m_separateSessionsNote);
    // A camera that also tilted: beneath the switch it qualifies, live whenever
    // that switch is on. ⚑ Not greyed for want of ground: a project's settings
    // are applied before its region, so a rule that unticked it without ground
    // would untick it on every open. The note says when ground is missing, and
    // a run refuses without it, so nothing hidden is ever in force.
    // Indented under the switch it qualifies, in a column of its own: margins
    // on a checkbox itself move nothing (found by screenshot).
    auto *perspectiveColumn = new QVBoxLayout;
    perspectiveColumn->setContentsMargins(22, 4, 0, 0);
    m_tiltAutomatic = new QCheckBox(tiltAutomaticLabel());
    m_tiltAutomatic->setChecked(CorrelationSettings().tiltAutomatic);
    perspectiveColumn->addWidget(m_tiltAutomatic);
    m_perspective = new QCheckBox(perspectiveLabel());
    m_perspective->setChecked(CorrelationSettings().perspective);
    perspectiveColumn->addWidget(m_perspective);
    m_perspectiveNote = new NoteLabel;
    perspectiveColumn->addWidget(m_perspectiveNote);
    referenceColumn->addLayout(perspectiveColumn);
    referenceColumn->addSpacing(8);

    auto *referenceNote = new QLabel(
        tr("Every frame is measured against the original reference, so the "
           "displacements are directly comparable. Correlation degrades as the "
           "specimen moves away from where it started."));
    referenceNote->setWordWrap(true);
    referenceColumn->addWidget(referenceNote);

    m_reanchorEnabled =
        new QCheckBox(tr("Re-anchor the reference when tracking degrades"));
    m_reanchorEnabled->setChecked(false);
    referenceColumn->addWidget(m_reanchorEnabled);
    m_reanchorUnavailable = new NoteLabel;
    m_reanchorUnavailable->setText(separateSessionsReanchorNote());
    referenceColumn->addWidget(m_reanchorUnavailable);

    auto *reanchorForm = new QFormLayout;
    reanchorForm->setContentsMargins(0, 6, 0, 0);

    m_reanchorThreshold = new QDoubleSpinBox;
    m_reanchorThreshold->setDecimals(2);
    m_reanchorThreshold->setRange(0.10, 0.99);
    m_reanchorThreshold->setSingleStep(0.05);
    m_reanchorThreshold->setValue(0.90);
    m_reanchorThreshold->setPrefix(tr("zncc ≥ "));
    reanchorForm->addRow(tr("Correlation a point must keep"), m_reanchorThreshold);

    m_reanchorShare = new QSpinBox;
    m_reanchorShare->setRange(1, 100);
    m_reanchorShare->setValue(90);
    m_reanchorShare->setSuffix(tr(" %"));
    reanchorForm->addRow(tr("Share of points that must keep it"), m_reanchorShare);

    referenceColumn->addLayout(reanchorForm);

    // The cost, next to the switch. Re-anchoring is the right answer for a
    // specimen that deforms far and the wrong one for a specimen that does not,
    // and the part nobody expects is that it abandons points.
    auto *reanchorCost = new QLabel(
        tr("Once too few points still correlate, later frames are measured "
           "against the current frame instead, and each point's displacement "
           "is carried forward so results stay relative to the original "
           "reference. Any point that could not be measured on that frame is "
           "lost for the rest of the run."));
    reanchorCost->setWordWrap(true);
    QFont costFont = reanchorCost->font();
    costFont.setItalic(true);
    reanchorCost->setFont(costFont);
    referenceColumn->addWidget(reanchorCost);

    m_referenceSection = new CollapsibleSection(tr("Reference"), panel);
    m_referenceSection->setContent(referenceGroup);
    // Folded to start with: it is a refinement with a stated default, and its
    // header says what that default is. The two sections above are the ones a
    // reader has come to the panel to set.
    m_referenceSection->setCollapsed(true);
    column->addWidget(m_referenceSection);

    // --- the second pass at points that failed ------------------------------
    // On by default, and on screen anyway. It changes how a run is conducted,
    // so a user who never opens this group still has to be able to find out
    // why their field is fuller than the solver alone would have made it -- and
    // the run report says how many points it repaired.
    auto *recoveryGroup = new QGroupBox(panel);
    auto *recoveryColumn = new QVBoxLayout(recoveryGroup);

    auto *recoveryNote = new QLabel(
        tr("Most points a solve loses were given a poor starting guess rather "
           "than being unmeasurable. A second pass fits the displacement of the "
           "reliable points around each poor one and solves it again from "
           "there, in rounds, so repair spreads inward from ground that "
           "correlated well."));
    recoveryNote->setWordWrap(true);
    recoveryColumn->addWidget(recoveryNote);

    m_recoveryEnabled =
        new QCheckBox(tr("Try again at points that correlated poorly"));
    m_recoveryEnabled->setChecked(true);
    recoveryColumn->addWidget(m_recoveryEnabled);

    auto *recoveryForm = new QFormLayout;
    recoveryForm->setContentsMargins(0, 6, 0, 0);

    m_recoveryRetryBelow = new QDoubleSpinBox;
    m_recoveryRetryBelow->setDecimals(2);
    m_recoveryRetryBelow->setRange(0.05, 0.99);
    m_recoveryRetryBelow->setSingleStep(0.05);
    m_recoveryRetryBelow->setValue(RecoveryPolicy{}.retryBelowZncc);
    m_recoveryRetryBelow->setPrefix(tr("zncc < "));
    recoveryForm->addRow(tr("Try again below this correlation"),
                         m_recoveryRetryBelow);

    m_recoveryReliable = new QDoubleSpinBox;
    m_recoveryReliable->setDecimals(2);
    m_recoveryReliable->setRange(0.05, 0.99);
    m_recoveryReliable->setSingleStep(0.05);
    m_recoveryReliable->setValue(RecoveryPolicy{}.reliableZncc);
    m_recoveryReliable->setPrefix(tr("zncc ≥ "));
    recoveryForm->addRow(tr("Fit from points at or above"), m_recoveryReliable);

    m_recoveryRounds = new QSpinBox;
    m_recoveryRounds->setRange(1, 100);
    m_recoveryRounds->setValue(RecoveryPolicy{}.maxRounds);
    countIn(m_recoveryRounds, tr("round"), tr("rounds"));
    recoveryForm->addRow(tr("Most rounds to try"), m_recoveryRounds);

    recoveryColumn->addLayout(recoveryForm);

    // Where the neighbourhood comes from, live, so a derived number is never a
    // magic one. Restated whenever the grid step changes.
    m_recoveryNeighbourhood = new QLabel;
    m_recoveryNeighbourhood->setWordWrap(true);
    recoveryColumn->addWidget(m_recoveryNeighbourhood);

    auto *recoveryCost = new QLabel(
        tr("A repaired point is solved again in full, so it carries its own "
           "correlation and is marked as recovered wherever it is reported. An "
           "answer is kept only if it is better than the one it replaces, so "
           "the pass can add points but never spoil them. It costs time in "
           "proportion to how many points need repair."));
    recoveryCost->setWordWrap(true);
    recoveryCost->setFont(costFont);
    recoveryColumn->addWidget(recoveryCost);

    m_recoverySection = new CollapsibleSection(tr("Points that failed"), panel);
    m_recoverySection->setContent(recoveryGroup);
    // ⚑ NOT folded, unlike the Reference section above it, and the difference
    // is the whole rule. Re-anchoring is OFF by default and cannot do anything
    // without being unfolded first, so folding hides a choice nobody has made.
    // The second pass is ON by default and changes the field: a reader who
    // never unfolds it would get a fuller field than the solver alone produced
    // and never learn that it happened, which is exactly the hidden behaviour
    // this application forbids itself. Its own walkthrough case caught this
    // when the section was folded with the rest.
    column->addWidget(m_recoverySection);

    // Last, these two, because they change nothing measured.
    auto *scaleGroup = new QWidget(panel);
    auto *scaleColumn = new QVBoxLayout(scaleGroup);
    scaleColumn->setContentsMargins(0, 0, 0, 0);
    // Buttons on the menu's own actions, so the two can never disagree about
    // what is possible.
    const auto buttonsFor = [&](std::initializer_list<QAction *> actions) {
        auto *row = new QHBoxLayout;
        for (QAction *action : actions) {
            auto *button = new QToolButton;
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            row->addWidget(button);
        }
        row->addStretch(1);
        scaleColumn->addLayout(row);
    };
    buttonsFor({m_actMarkKnownLength, m_actRemoveKnownLength});
    auto *scaleForm = new QFormLayout;
    m_realLength = new QDoubleSpinBox;
    m_realLength->setDecimals(6);
    m_realLength->setRange(0.0, 1000000.0);
    m_realLength->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_realLength->setSuffix(tr(" mm"));
    m_realLength->setSpecialValueText(tr("not given"));
    scaleForm->addRow(tr("Real length"), m_realLength);
    // Or this one: whichever is typed last is the scale, and takes the other off.
    m_markerSide = new QDoubleSpinBox;
    m_markerSide->setDecimals(4);
    m_markerSide->setRange(0.0, 10000.0);
    m_markerSide->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_markerSide->setSuffix(tr(" mm"));
    m_markerSide->setSpecialValueText(tr("not given"));
    // Not at every key: 1 on the way to 12.5 would take the known length off.
    m_markerSide->setKeyboardTracking(false);
    m_markerSide->setToolTip(tr("The side of the black square of the code markers on the "
                                "specimen, without the white border"));
    scaleForm->addRow(tr("Or code marker side"), m_markerSide);
    scaleColumn->addLayout(scaleForm);
    m_scaleNote = new NoteLabel;
    scaleColumn->addWidget(m_scaleNote);
    buttonsFor({m_actMarkLandmark, m_actRemoveLandmark});
    m_landmarkTable = new QTableWidget(0, 3);
    m_landmarkTable->setHorizontalHeaderLabels({tr("Landmark"), tr("x, px"), tr("y, px")});
    m_landmarkTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_landmarkTable->verticalHeader()->hide();
    m_landmarkTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_landmarkTable->setSelectionMode(QAbstractItemView::SingleSelection);
    scaleColumn->addWidget(m_landmarkTable);
    m_landmarkNote = new NoteLabel;
    scaleColumn->addWidget(m_landmarkNote);

    m_scaleSection = new CollapsibleSection(tr("Scale and landmarks"), panel);
    m_scaleSection->setContent(scaleGroup);
    // Folded: neither exists until it is marked.
    m_scaleSection->setCollapsed(true);
    column->addWidget(m_scaleSection);
    connect(m_realLength, &QDoubleSpinBox::valueChanged, this, [this](double millimeters) {
        m_roi.knownLength.millimeters = millimeters;
        if (millimeters > 0.0 && m_markerSideMm > 0.0) {
            m_markerSideMm = 0.0;
            log(tr("The scale is from the known length now, not from the code markers."));
        }
        showRoiInProject();
        updateScale();
    });
    connect(m_markerSide, &QDoubleSpinBox::valueChanged, this, &MainWindow::onMarkerSideTyped);
    connect(m_landmarkTable, &QTableWidget::cellChanged, this, &MainWindow::onLandmarkEdited);
    connect(m_landmarkTable, &QTableWidget::itemSelectionChanged, this,
            &MainWindow::updateActionStates);
    showLandmarks();

    auto *timeGroup = new QWidget(panel);
    m_frameTimeForm = new QFormLayout(timeGroup);
    m_frameTimeForm->setContentsMargins(0, 0, 0, 0);
    m_frameTimeSource = new QComboBox;
    for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources())
        m_frameTimeSource->addItem(choice.name, int(choice.source));
    m_frameTimeForm->addRow(tr("Time of each frame"), m_frameTimeSource);
    m_frameTimePattern = new QLineEdit;
    m_frameTimePattern->setToolTip(
        tr("Matched against the whole file name without its extension. * is anything; "
           "{h}, {min}, {s}, {ms} and {us} are read and added up; {hh}, {mm} and {ss} "
           "are two digits each, as in *_{hh}{mm}{ss}"));
    m_frameTimeForm->addRow(tr("Pattern in the name"), m_frameTimePattern);
    const auto spacing = [](const QString &suffix) {
        auto *box = new QDoubleSpinBox;
        box->setDecimals(6);
        box->setRange(0.000001, 10000000.0);
        box->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
        box->setSuffix(suffix);
        return box;
    };
    m_frameRate = spacing(tr(" frames/s"));
    m_frameTimeForm->addRow(tr("Frame rate"), m_frameRate);
    m_frameInterval = spacing(tr(" s"));
    m_frameTimeForm->addRow(tr("Time between frames"), m_frameInterval);
    m_fromLoading = new QCheckBox(tr("Count from when the load was applied"));
    m_frameTimeForm->addRow(m_fromLoading);
    m_loadedAt = new QDateTimeEdit;
    // No zone and no daylight saving of its own: what is typed is what the
    // camera's clock read, and every hour of the year has to be reachable.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    m_loadedAt->setTimeZone(QTimeZone::utc());
#else
    m_loadedAt->setTimeSpec(Qt::UTC);
#endif
    m_loadedAt->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_loadedAt->setToolTip(tr("As the camera's clock would have shown it. If that clock is "
                              "wrong, give the wrong time it showed"));
    m_frameTimeForm->addRow(tr("Load applied at"), m_loadedAt);
    m_frameTimeNote = new NoteLabel;
    m_frameTimeForm->addRow(m_frameTimeNote);

    m_frameTimeSection = new CollapsibleSection(tr("Frame times"), panel);
    m_frameTimeSection->setContent(timeGroup);
    // Folded: it does nothing until a source is chosen inside it.
    m_frameTimeSection->setCollapsed(true);
    column->addWidget(m_frameTimeSection);

    auto *forceGroup = new QWidget(panel);
    m_forceForm = new QFormLayout(forceGroup);
    m_forceForm->setContentsMargins(0, 0, 0, 0);
    m_forceSource = new QComboBox;
    for (const FrameForceSourceChoice &choice : offeredFrameForceSources())
        m_forceSource->addItem(choice.name, int(choice.source));
    m_forceForm->addRow(tr("Force on each frame"), m_forceSource);
    m_forceRecordButton = new QPushButton;
    m_forceForm->addRow(tr("Test record"), m_forceRecordButton);
    m_forceClock = new QDoubleSpinBox;
    m_forceClock->setDecimals(6);
    // wide enough for a clock that counts from 1970
    m_forceClock->setRange(-4e9, 4e9);
    m_forceClock->setSuffix(tr(" s"));
    m_forceClock->setToolTip(tr("The testing machine and the camera each count from their own "
                                "start. This is what the record's clock read at the moment "
                                "the frame times call 0"));
    m_forceForm->addRow(tr("Record's clock at frame time 0"), m_forceClock);
    m_hungMass = new QDoubleSpinBox;
    m_hungMass->setDecimals(4);
    m_hungMass->setRange(0.0, 1000000.0);
    m_hungMass->setSuffix(tr(" kg"));
    m_hungMass->setToolTip(tr("Everything that hangs from the specimen, hook and grip "
                              "included. Through a lever, the mass times the lever's ratio"));
    m_forceForm->addRow(tr("Hung mass"), m_hungMass);
    m_massOnReference = new QCheckBox(tr("Already hanging in the reference image"));
    m_forceForm->addRow(m_massOnReference);
    m_forceNote = new NoteLabel;
    m_forceForm->addRow(m_forceNote);
    m_forceTable = new QTableWidget(0, 2);
    m_forceTable->setHorizontalHeaderLabels({tr("Frame"), tr("Force, N")});
    m_forceTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_forceTable->verticalHeader()->hide();
    m_forceForm->addRow(m_forceTable);
    m_forcePaste = new QPushButton(tr("Paste Forces from Spreadsheet"));
    m_forcePaste->setToolTip(tr("Fills the list downward from the selected frame, from one "
                                "copied column in newtons"));
    m_forceForm->addRow(m_forcePaste);

    m_forceSection = new CollapsibleSection(tr("Frame forces"), panel);
    m_forceSection->setContent(forceGroup);
    m_forceSection->setCollapsed(true);
    column->addWidget(m_forceSection);
    connect(m_forceSource, &QComboBox::currentIndexChanged, this, &MainWindow::updateFrameTimes);
    connect(m_forceClock, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_hungMass, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_massOnReference, &QCheckBox::toggled, this, &MainWindow::updateFrameTimes);
    connect(m_forceRecordButton, &QPushButton::clicked, this, &MainWindow::chooseTestRecord);
    connect(m_forcePaste, &QPushButton::clicked, this, &MainWindow::pasteFrameForces);
    connect(m_forceTable, &QTableWidget::cellChanged, this, &MainWindow::onFrameForceEdited);
    column->addStretch(1);

    applyFrameTimeSettings(FrameTimeSettings());
    connect(m_frameTimeSource, &QComboBox::currentIndexChanged, this,
            &MainWindow::updateFrameTimes);
    connect(m_frameTimePattern, &QLineEdit::textChanged, this,
            &MainWindow::updateFrameTimes);
    connect(m_frameRate, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_loadedAt, &QDateTimeEdit::dateTimeChanged, this, &MainWindow::updateFrameTimes);
    connect(m_fromLoading, &QCheckBox::toggled, this, &MainWindow::updateFrameTimes);
    connect(m_frameInterval, &QDoubleSpinBox::valueChanged, this,
            &MainWindow::updateFrameTimes);

    connect(m_recoveryEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateRecoveryControls);
    connect(m_gridStep, &QSpinBox::valueChanged, this,
            &MainWindow::updateRecoveryControls);
    updateRecoveryControls();

    connect(m_reanchorEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateReferenceUpdateControls);
    connect(m_separateSessions, &QCheckBox::toggled, this,
            &MainWindow::onSeparateSessionsToggled);
    connect(m_tiltAutomatic, &QCheckBox::toggled, this,
            &MainWindow::updateReferenceUpdateControls);
    connect(m_perspective, &QCheckBox::toggled, this, [this] {
        updateReferenceUpdateControls();
        updateSectionSummaries();
    });
    updateReferenceUpdateControls();

    connect(m_strainEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateStrainAdvice);
    connect(m_strainRadius, &QDoubleSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);
    connect(m_strainMinPoints, &QSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);
    connect(m_gridStep, &QSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);

    // The estimate depends on the radius and on the region, so it follows both.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this,
            &MainWindow::updateSpeckleQuality);
    // And so does the square drawn at that radius.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this,
            &MainWindow::updateSettingsPreview);
    // And the tree's count of the subsets the ground can hold for an alignment,
    // which depends on both, so a stale count is never shown beside new settings.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this, &MainWindow::showRoiInProject);
    connect(m_gridStep, &QSpinBox::valueChanged, this, &MainWindow::showRoiInProject);

    updateSolverConstraints();
    updateStrainAdvice();
    // ⚑ And the speckle estimate's own standing invitation. Without this the
    // line is empty until something else refreshes the panel, so a first-run
    // window shows a blank gap where a line of guidance belongs -- and a blank
    // gap reads as a layout fault rather than as a control waiting for input.
    // Found in a screenshot of the empty workspace, which is the one state the
    // walkthrough suite never looked at.
    updateSpeckleQuality();
    updateMaskingNote();
    updateSectionSummaries();
    return panel;
}

FrameTimeSettings MainWindow::currentFrameTimeSettings() const
{
    FrameTimeSettings settings;
    settings.source = FrameTimeSource(m_frameTimeSource->currentData().toInt());
    settings.pattern = m_frameTimePattern->text();
    settings.framesPerSecond = m_frameRate->value();
    settings.secondsBetween = m_frameInterval->value();
    settings.fromLoading = m_fromLoading->isChecked();
    settings.loadedAt = m_loadedAt->dateTime().toSecsSinceEpoch();
    return settings;
}

void MainWindow::applyFrameTimeSettings(const FrameTimeSettings &settings)
{
    m_frameTimePattern->setText(settings.pattern);
    m_frameRate->setValue(settings.framesPerSecond);
    m_frameInterval->setValue(settings.secondsBetween);
    m_loadedAt->setDateTime(QDateTime::fromSecsSinceEpoch(settings.loadedAt, QTimeZone::utc()));
    m_fromLoading->setChecked(settings.fromLoading);
    m_frameTimeSource->setCurrentIndex(m_frameTimeSource->findData(int(settings.source)));
    updateFrameTimes();
}

void MainWindow::updateFrameTimes()
{
    const bool fromFiles =
        FrameTimeSource(m_frameTimeSource->currentData().toInt()) == FrameTimeSource::ImageMetadata;
    // Starts at the reference image, near the time wanted, and not in 1970.
    const ImageRecord reference = panelReference();
    if (m_loadedAt->dateTime().toSecsSinceEpoch() == 0 && reference.captured.known) {
        const QSignalBlocker blocked(m_loadedAt);
        m_loadedAt->setDateTime(QDateTime::fromSecsSinceEpoch(
            reference.captured.wallSeconds, QTimeZone::utc()));
    }
    m_frameTimeForm->setRowVisible(m_fromLoading, fromFiles);
    m_frameTimeForm->setRowVisible(m_loadedAt, fromFiles && m_fromLoading->isChecked());
    const FrameTimeSettings settings = currentFrameTimeSettings();
    m_frameTimeForm->setRowVisible(m_frameTimePattern,
                                   settings.source == FrameTimeSource::FileName);
    m_frameTimeForm->setRowVisible(m_frameRate, settings.source == FrameTimeSource::FrameRate);
    m_frameTimeForm->setRowVisible(m_frameInterval,
                                   settings.source == FrameTimeSource::FrameInterval);

    // The frames a run would measure now, in its order, so the panel cannot
    // promise a time to a target the run will skip.
    const QVector<int> order = twoCameras() ? twoCameraPlan().order
                                            : planSequence(m_referenceRecord, m_targetRecords, acrossSessions()).order;
    const QVector<TimedFrame> frames = momentsOf(order);
    m_perVisitNote->setText(photographsPerVisitNote(m_perVisit->value(), int(m_targetRecords.size())));
    const FrameTimes times = frameTimes(settings, reference, frames);
    m_frameTimeNote->setText(frameTimesNote(times));
    m_frameTimeSection->setSummary(frameTimesSummary(times));
    if (m_forceSection)
        updateFrameForces(times, frames);
    updatePlotAxes();
}

QVector<TimedFrame> MainWindow::momentsOf(const QVector<int> &order) const
{
    QVector<TimedFrame> moments;
    const int per = carriedCamera() ? 1 : m_perVisit->value();
    for (int index : order) {
        const int visit = visitOf(index + 1, per);
        if (visit > 0 && (moments.isEmpty() || moments.last().place != visit))
            moments.append(TimedFrame{m_targetRecords.at(index), visit});
    }
    return moments;
}

FrameForceSettings MainWindow::currentFrameForceSettings() const
{
    FrameForceSettings settings;
    settings.source = FrameForceSource(m_forceSource->currentData().toInt());
    settings.recordPath = m_testRecordPath;
    settings.recordTimeAtZero = m_forceClock->value();
    settings.typed = m_typedForces;
    settings.massKg = m_hungMass->value();
    settings.massOnReference = m_massOnReference->isChecked();
    return settings;
}

void MainWindow::applyFrameForceSettings(const FrameForceSettings &settings)
{
    m_typedForces = settings.typed;
    m_testRecord = TestRecord();
    m_testRecordPath = settings.recordPath;
    m_forceClock->setValue(settings.recordTimeAtZero);
    m_hungMass->setValue(settings.massKg);
    m_massOnReference->setChecked(settings.massOnReference);
    m_forceSource->setCurrentIndex(m_forceSource->findData(int(settings.source)));
    if (!settings.recordPath.isEmpty()) {
        const QString problem = openTestRecord(settings.recordPath, m_testRecord);
        if (!problem.isEmpty())
            log(tr("The frames' forces could not be read: %1").arg(problem));
    }
    updateFrameTimes();
}

void MainWindow::updateFrameForces(const FrameTimes &times, const QVector<TimedFrame> &frames)
{
    const FrameForceSettings settings = currentFrameForceSettings();
    const ImageRecord reference = panelReference();
    const FrameForces forces =
        frameForces(settings, m_testRecord, times, reference, frames);
    const bool typed = settings.source == FrameForceSource::Typed;
    const bool byTime = settings.source == FrameForceSource::RecordByTime;

    m_forceForm->setRowVisible(m_forceRecordButton,
                               byTime || settings.source == FrameForceSource::RecordByImage);
    m_forceForm->setRowVisible(m_forceClock, byTime);
    const bool hung = settings.source == FrameForceSource::HungMass;
    m_forceForm->setRowVisible(m_hungMass, hung);
    // Not asked where the time of loading answers it.
    m_forceForm->setRowVisible(m_massOnReference, hung && !times.fromLoading);
    m_forceForm->setRowVisible(m_forcePaste, typed && !frames.isEmpty());
    m_forceRecordButton->setText(m_testRecord.isOpen() ? m_testRecord.label
                                                       : tr("Open Test Record…"));

    // A route this record cannot serve stays listed, greyed, with the reason on
    // it: gone, it would read as a thing SurView cannot do.
    auto *model = qobject_cast<QStandardItemModel *>(m_forceSource->model());
    for (const FrameForceSourceChoice &choice : offeredFrameForceSources()) {
        const int row = m_forceSource->findData(int(choice.source));
        const QString why = frameForceUnavailable(choice.source, m_testRecord);
        m_forceSource->setItemText(row, why.isEmpty() ? choice.name
                                                      : tr("%1 (%2)").arg(choice.name, why));
        model->item(row)->setEnabled(why.isEmpty());
    }

    const QSignalBlocker blocked(m_forceTable);
    m_forceImages.clear();
    m_forceTable->setRowCount(frames.isEmpty() ? 0 : int(frames.size()) + 1);
    QLocale numbers = locale();
    numbers.setNumberOptions(QLocale::OmitGroupSeparator);
    for (int row = 0; row < m_forceTable->rowCount(); row++) {
        const ImageRecord &image = row == 0 ? reference : frames.at(row - 1).image;
        m_forceImages << image.sha256;
        const FrameForce &force = row == 0 ? forces.reference : forces.frames.at(row - 1);
        const QString cells[2] = {(row == 0 ? tr("Reference: %1") : tr("%1: %2").arg(row))
                                      .arg(image.fileName),
                                  force.known ? numbers.toString(force.newtons, 'g', 9)
                                              : QString()};
        for (int column = 0; column < 2; column++) {
            QTableWidgetItem *item = m_forceTable->item(row, column);
            if (!item) {
                item = new QTableWidgetItem;
                m_forceTable->setItem(row, column, item);
            }
            item->setText(cells[column]);
            item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled
                           | (typed && column == 1 ? Qt::ItemIsEditable : Qt::NoItemFlags));
        }
    }
    m_forceForm->setRowVisible(m_forceTable,
                               settings.source != FrameForceSource::None && !frames.isEmpty());
    m_forceTable->setFixedHeight(
        m_forceTable->horizontalHeader()->sizeHint().height()
        + std::min(8, m_forceTable->rowCount()) * m_forceTable->verticalHeader()->defaultSectionSize()
        + 4);
    m_forceNote->setText(frameForcesNote(forces));
    m_forceSection->setSummary(frameForcesSummary(forces));
}

// A row of the force list, as the list itself names it.
static QString forceRowName(int row)
{
    return row == 0 ? MainWindow::tr("the reference image") : MainWindow::tr("frame %1").arg(row);
}

void MainWindow::onFrameForceEdited(int row, int column)
{
    if (column != 1 || row < 0 || row >= m_forceImages.size())
        return;
    const QString text = m_forceTable->item(row, column)->text().trimmed();
    double newtons = 0.0;
    if (text.isEmpty()) {
        m_typedForces.remove(m_forceImages.at(row));
    } else if (readNumber(text, newtons)) {
        m_typedForces.insert(m_forceImages.at(row), newtons);
    } else {
        const QString problem = tr("%1 is not a number, so %2 keeps the force it had.")
                                    .arg(text, forceRowName(row));
        log(problem);
        statusBar()->showMessage(problem, 8000);
    }
    updateFrameTimes();
}

void MainWindow::pasteFrameForces()
{
    QString problem;
    const QVector<double> forces =
        pastedForces(QGuiApplication::clipboard()->text(), problem);
    // With nothing selected, from frame 1: a column copied from a test is one
    // force a frame, and begun at the reference it would be off by one all
    // the way down. The selected row, not the current one: Qt makes the first
    // row current as soon as the list takes the keyboard.
    const QList<QTableWidgetItem *> selected = m_forceTable->selectedItems();
    int from = selected.isEmpty() ? 1 : selected.first()->row();
    for (const QTableWidgetItem *item : selected)
        from = std::min(from, item->row());
    // Refused whole rather than in part: a column one row too long is one that
    // starts at the wrong frame.
    if (problem.isEmpty() && from + forces.size() > m_forceImages.size()) {
        problem = tr("%1 forces were copied, and the list has %2 images from %3 on.")
                      .arg(forces.size()).arg(m_forceImages.size() - from)
                      .arg(forceRowName(from));
    }
    if (!problem.isEmpty()) {
        log(tr("Forces not pasted: %1").arg(problem));
        statusBar()->showMessage(problem, 8000);
        return;
    }
    for (int i = 0; i < forces.size(); i++) {
        if (std::isnan(forces.at(i)))
            m_typedForces.remove(m_forceImages.at(from + i));
        else
            m_typedForces.insert(m_forceImages.at(from + i), forces.at(i));
    }
    log(tr("Pasted %1 forces, from %2 to %3.")
            .arg(forces.size())
            .arg(forceRowName(from), forceRowName(from + int(forces.size()) - 1)));
    updateFrameTimes();
}

void MainWindow::chooseTestRecord()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open test record"),
        m_testRecordPath.isEmpty() ? QFileInfo(m_referenceRecord.filePath).absolutePath()
                                   : m_testRecordPath,
        tr("TenSense test record (manifest.tsrec manifest.tfrec *.tsrec *.tfrec)"));
    if (!path.isEmpty())
        openForceRecord(path);
}

bool MainWindow::openForceRecord(const QString &path)
{
    TestRecord record;
    const QString problem = openTestRecord(path, record);
    if (!problem.isEmpty()) {
        // The one open before stays: a wrong pick should not cost it.
        log(problem);
        QMessageBox::warning(this, tr("Could not open the test record"), problem);
        return false;
    }
    m_testRecord = record;
    m_testRecordPath = record.path;
    log(tr("Opened test record %1 for the frames' forces.").arg(record.label));
    updateFrameTimes();
    return true;
}

ReferenceUpdatePolicy MainWindow::currentReferencePolicy() const
{
    ReferenceUpdatePolicy policy;
    policy.enabled = m_reanchorEnabled->isChecked();
    policy.znccThreshold = m_reanchorThreshold->value();
    policy.percentile = m_reanchorShare->value() / 100.0;
    return policy;
}

void MainWindow::updateReferenceUpdateControls()
{
    // Across sessions the reference never re-anchors, and the panel says why
    // beside the switch it greys rather than leaving it to be discovered.
    const bool two = inSpace();
    m_separateSessions->setEnabled(!two);
    const bool across = acrossSessions();
    m_reanchorEnabled->setEnabled(!across && !two);
    m_reanchorUnavailable->setVisible(across);
    m_separateSessionsNote->setText(
        separateSessionsPanelNote(across, m_roi.hasGround(), m_roi.knownLength.isValid()));
    m_perspective->setEnabled(across);
    m_tiltAutomatic->setEnabled(across && !m_perspective->isChecked());
    const QString perspective = 
        perspectiveNote(across, m_roi.hasGround(), m_perspective->isChecked(),
                        m_tiltAutomatic->isChecked());
    m_perspectiveNote->setText(perspective);
    m_perspectiveNote->setVisible(!perspective.isEmpty());

    const bool on = m_reanchorEnabled->isChecked() && !across && !two;
    m_reanchorThreshold->setEnabled(on);
    m_reanchorShare->setEnabled(on);
}

void MainWindow::onSeparateSessionsToggled(bool on)
{
    // Turned off rather than left checked under a greyed box: a choice in force
    // that cannot be changed where it is shown is the hidden state this panel
    // forbids itself. Said in the log, since it is a setting that changed.
    if (on && m_reanchorEnabled->isChecked()) {
        m_reanchorEnabled->setChecked(false);
        log(tr("Re-anchoring turned off: %1").arg(separateSessionsReanchorNote()));
    }
    updateReferenceUpdateControls();
    // The ground's own lines say whether it is in use.
    showRoiInProject();
    updateSectionSummaries();
    refreshTargetPairing();
    updateActionStates();
}

void MainWindow::updateSpeckleQuality()
{
    if (!m_speckleAdvice)
        return;

    if (m_referenceRecord.filePath.isEmpty()) {
        m_speckleAdvice->setText(tr("Import a reference image to see what its "
                                    "speckle can resolve."));
        return;
    }

    // Prepared only when the image or the radius has changed; every other call
    // is asking an image already read about a different boundary.
    const int radius = m_subsetRadius->value();
    if (!m_speckleField.isValid() || m_speckleFieldRadius != radius) {
        m_speckleField = prepareSpeckleField(m_referenceRecord.filePath, radius);
        m_speckleFieldRadius = radius;
    }

    const SpeckleQuality quality = speckleQualityIn(m_speckleField, m_roi);

    if (!quality.measured) {
        m_speckleAdvice->setText(quality.note);
        return;
    }

    // A resolution rather than a score, so it can be put against the movement
    // being measured. A score would need a threshold, and any threshold here
    // would have to be invented.
    m_speckleAdvice->setText(
        tr("This speckle should resolve about %1 px with a %2 px subset%3. %4")
            .arg(quality.resolutionPx, 0, 'g', 2)
            .arg(m_subsetRadius->value())
            .arg(m_roi.isValid() ? tr(", inside the region")
                                 : tr(", over the whole image"))
            .arg(quality.note));
}

void MainWindow::updateStrainAdvice()
{
    // The sub-controls follow the checkbox, so the group always reads as one
    // decision rather than four independent ones.
    const bool on = m_strainEnabled->isChecked();
    m_strainRadius->setEnabled(on);
    m_strainMinPoints->setEnabled(on);
    m_strainMeasure->setEnabled(on);

    // Worked out by core/StrainFit.h, before the run, because the engine will
    // not refuse these settings -- it will quietly fit over a different
    // neighbourhood and return a field that looks exactly as complete as a
    // good one.
    const QString advice = currentSettings().strainWarning();
    m_strainAdvice->setText(advice);
    m_strainAdvice->setVisible(!advice.isEmpty());

    // The drawing is of these same numbers, so it follows them.
    updateSettingsPreview();
    updateSectionSummaries();
}

void MainWindow::updateSettingsPreview()
{
    if (!m_viewport || !m_showSubset || !m_showSubregion)
        return;

    const CorrelationSettings settings = currentSettings();
    m_viewport->setSettingsPreview(m_showSubset->isChecked() && !m_rightShown,
                                   m_showSubregion->isChecked() && !m_rightShown,
                                   settings.subsetRadius, settings.gridStep,
                                   settings.strainEnabled, settings.strainRadius);

    // ⚑ The count and the dots are the same fact stated twice, so they are
    // produced from the same place: this is the number core/StrainFit.h counts,
    // and core/SubsetOverlay.cpp walks the same lattice to decide which points
    // to draw. The wording says "with grid all around it" because a point at an
    // edge or beside a hole genuinely has fewer, and the picture shows that
    // while this number cannot.
    const int held = gridPointsInSubregion(settings.strainRadius, settings.gridStep);
    m_subregionCount->setText(
        tr("A %1 px subregion holds %2 points at a %3 px grid step, for a point "
           "with grid all around it. Zoom in to see which ones.")
            .arg(settings.strainRadius, 0, 'g', 4)
            .arg(held)
            .arg(settings.gridStep));
    m_subregionCount->setVisible(settings.strainEnabled);

    m_displacementResolution->setText(displacementResolutionNote(settings.subsetRadius));
    m_strainResolution->setText(strainResolutionNote(
        settings.strainRadius, settings.gridStep, settings.subsetRadius,
        settings.strainMinPoints));
    m_strainResolution->setVisible(settings.strainEnabled);
}

void MainWindow::updateMaskingNote()
{
    if (!m_maskingNote || !m_maskAtCuts || !m_minValidShare)
        return;
    m_maskingNote->setText(maskingPanelNote(currentSettings(), m_roi));
    // The floor means nothing with masking off, and says so by being greyed.
    m_minValidShare->setEnabled(m_maskAtCuts->isChecked());
}

void MainWindow::updateSectionSummaries()
{
    if (!m_correlationSection)
        return;

    const bool two = inSpace();
    const CorrelationSettings settings = carriedCamera() ? carriedCameraSettings(currentSettings())
                                         : two       ? twoCameraSettings(currentSettings()) : currentSettings();

    // Folded, the section still governs the run, and leaving cuts out changes
    // the field beside every one, so the summary says which way it is set.
    m_correlationSection->setSummary(
        tr("%1, %2 order, %3 px subset, %4 px step, %5")
            .arg(solverDisplayName(settings.solver))
            .arg(settings.shapeOrder == 1 ? tr("first") : tr("second"))
            .arg(settings.subsetRadius)
            .arg(settings.gridStep)
            .arg(settings.maskAtCuts ? tr("cuts left out") : tr("cuts kept in")));

    m_strainSection->setSummary(
        settings.strainEnabled
            ? tr("%1, %2 px subregion")
                  .arg(strainMeasureName(settings.strainMeasure))
                  .arg(settings.strainRadius, 0, 'g', 4)
            : tr("not fitted"));

    const ReferenceUpdatePolicy policy = currentReferencePolicy();
    const QString visits = settings.photographsPerVisit > 1 && !carriedCamera()
                               ? tr("%1 photographs a visit; ").arg(settings.photographsPerVisit) : QString();
    m_referenceSection->setSummary(visits + (
        two ? tr("always the reference image")
        : settings.separateSessions
            ? (m_roi.hasGround() ? (settings.perspective
                                        ? tr("separate sessions, tilted, aligned on the ground marked")
                                        : tr("separate sessions, aligned on the ground marked"))
               : m_roi.knownLength.isValid()
                   ? tr("separate sessions, scale from the known length")
                   : tr("separate sessions, each target aligned to the reference"))
            : policy.enabled
                  ? tr("re-anchors below %1% still tracking").arg(int(policy.percentile * 100.0))
                  : tr("always the original reference")));

    m_recoverySection->setSummary(
        two ? tr("always, from the neighbors")
        : settings.recovery.enabled
            ? tr("second pass below %1, up to %2 rounds")
                  .arg(settings.recovery.retryBelowZncc, 0, 'g', 2)
                  .arg(settings.recovery.maxRounds)
            : tr("no second pass"));
}

void MainWindow::updateSolverConstraints()
{
    if (!m_solver || !m_shape)
        return;

    const auto solver = CorrelationSettings::Solver(m_solver->currentData().toInt());

    CorrelationSettings probe;
    probe.solver = solver;
    probe.shapeOrder = 2;
    const bool secondOrderAvailable = probe.isAvailable();

    // Disabled in place rather than removed: the option still exists in the
    // engine for other solvers, and a control that vanishes teaches nothing
    // about why.
    if (auto *model = qobject_cast<QStandardItemModel *>(m_shape->model())) {
        if (QStandardItem *item = model->item(1)) {
            item->setEnabled(secondOrderAvailable);
            item->setToolTip(secondOrderAvailable ? QString()
                                                  : probe.unavailableReason());
        }
    }
    if (!secondOrderAvailable && m_shape->currentIndex() == 1)
        m_shape->setCurrentIndex(0);
}

void MainWindow::updateRecoveryControls()
{
    m_recoveryEnabled->setEnabled(!inSpace());
    const bool on = m_recoveryEnabled->isChecked() && !inSpace();
    m_recoveryRetryBelow->setEnabled(on);
    m_recoveryReliable->setEnabled(on);
    m_recoveryRounds->setEnabled(on);
    m_recoveryNeighbourhood->setEnabled(on);
    m_recoveryNeighbourhood->setText(
        recoveryNeighbourhoodDerivation(m_gridStep->value()));
}

// ⚑ The photograph time and force are counted from: the first side's, whichever is on screen. Each side has its own of
// the same moment, and by the one shown the same export had other times and no force of its first state.
ImageRecord MainWindow::firstReference() const
{
    const QVector<Side> sides = allSides();
    const Side &first = carriedCamera() || (!m_frames.isEmpty() && m_frames.first().result.twoCameras.carried) ? sides.first()
                                                                                                              : sides.at(m_side);
    return first.frames.isEmpty() ? first.reference : first.frames.first().provenance.reference;
}

ImageRecord MainWindow::panelReference() const
{
    return carriedCamera() ? allSides().first().reference : m_referenceRecord;
}

void MainWindow::measuredTimesAndForces(FrameTimes &times, FrameForces &forces) const
{
    QVector<TimedFrame> timed;
    for (const MeasuredFrame &measured : m_frames)
        timed.append(TimedFrame{measured.provenance.target, measured.provenance.imagePlace});
    if (timed.isEmpty())
        return;
    const ImageRecord reference = firstReference();
    times = frameTimes(currentFrameTimeSettings(), reference, timed);
    forces = frameForces(currentFrameForceSettings(), m_testRecord, times, reference, timed);
}

void MainWindow::updatePlotAxes()
{
    if (!m_plot || !m_forceSource || !m_frameTimeSource)
        return;
    FrameTimes times;
    FrameForces forces;
    measuredTimesAndForces(times, forces);
    m_plot->setTimesAndForces(times, forces);
    updateMarkCurves();
}

MarksWindow *MainWindow::marksWindow()
{
    if (!m_marks) {
        m_marks = new MarksWindow(this);
        connect(m_marks, &MarksWindow::said, this, [this](const QString &what) { log(what); });
        connect(m_marks, &MarksWindow::curvesChanged, this, &MainWindow::updateMarkCurves);
        updateMarks();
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

void MainWindow::updateMarkCurves()
{
    if (!m_marks || !m_plot || !m_forceSource || !m_frameTimeSource)
        return;
    FrameTimes times;
    FrameForces forces;
    QVector<TimedFrame> timed;
    for (int i = 0; i < m_targetRecords.size() && i < m_marks->frames().size(); i++)
        timed.append(TimedFrame{m_targetRecords.at(i), i + 1});
    if (!timed.isEmpty()) {
        times = frameTimes(currentFrameTimeSettings(), m_referenceRecord, timed);
        forces = frameForces(currentFrameForceSettings(), m_testRecord, times, m_referenceRecord, timed);
    }
    m_marks->setFrameTimes(times, forces);
    m_plot->setCurves(PlotPanel::Source::Marks, m_marks->curves(), times, forces);
}

void MainWindow::updatePlot()
{
    if (!m_plot)
        return;
    QVector<CorrelationResult> fields;
    fields.reserve(m_frames.size());
    for (const MeasuredFrame &frame : m_frames)
        fields.append(frame.result);
    m_plot->setFrames(fields);
    updatePlotAxes();
    m_plot->setExtensometers(m_gauges);
}

void MainWindow::onExtensometerPlaced(double ax, double ay, double bx, double by)
{
    Extensometer gauge;
    // Named on placement rather than left to be identified by its coordinates:
    // a legend reading "E1, Engineering strain" can be talked about, and one
    // reading "(412, 88) to (655, 91)" cannot.
    gauge.name = tr("E%1").arg(m_gauges.size() + 1);
    gauge.ax = ax;
    gauge.ay = ay;
    gauge.bx = bx;
    gauge.by = by;

    if (!gauge.isValid()) {
        log(tr("An extensometer needs two different points; that one had no "
               "length and was discarded."));
        return;
    }

    m_gauges.append(gauge);
    m_viewport->showExtensometers(m_gauges);
    updatePlot();
    updateActionStates();

    log(tr("Placed extensometer %1: (%2, %3) to (%4, %5), %6 px long in the "
           "reference image.")
            .arg(gauge.name)
            .arg(ax, 0, 'f', 0)
            .arg(ay, 0, 'f', 0)
            .arg(bx, 0, 'f', 0)
            .arg(by, 0, 'f', 0)
            .arg(gauge.referenceLength(), 0, 'f', 1));

    if (m_frames.isEmpty()) {
        log(tr("  It will read once a sequence has been measured."));
    }
}

void MainWindow::onProbePlaced(double ax, double ay, double bx, double by)
{
    LineProbe probe;
    // One probe at a time, named so the plot and the log can refer to it.
    // Placing another replaces it: a profile is read, compared, and redrawn,
    // where gauges are kept and plotted side by side.
    probe.name = tr("P");
    probe.ax = ax;
    probe.ay = ay;
    probe.bx = bx;
    probe.by = by;
    if (!probe.isValid()) {
        log(tr("A line probe needs two different points; that one had no length "
               "and was discarded."));
        return;
    }

    m_probe = probe;
    m_plot->setProbe(m_probe);
    updateProfileContext();
    m_plot->showProfile();

    const int step = m_hasResult ? m_result.step : m_gridStep->value();
    log(tr("Placed line probe %1: (%2, %3) to (%4, %5), %6 px long, read every "
           "%7 px or closer.")
            .arg(probe.name)
            .arg(ax, 0, 'f', 0)
            .arg(ay, 0, 'f', 0)
            .arg(bx, 0, 'f', 0)
            .arg(by, 0, 'f', 0)
            .arg(probe.length(), 0, 'f', 1)
            .arg(step));
    if (!m_hasResult)
        log(tr("  It will read once a field has been measured."));
}

void MainWindow::updateProfileContext()
{
    const int step = m_hasResult ? m_result.step : m_gridStep->value();
    m_viewport->showProbe(m_probe, step);
    if (m_plot)
        m_plot->setProfileContext(std::max(0, m_displayedFrame), m_viewport->fieldChannel());
}

void MainWindow::onShapeDrawn(const RegionShape &shape)
{
    // A cut with nothing to cut from is refused before it can be drawn; this is
    // the second line of that, for a region cleared while the cut was drawn.
    if (!shape.isValid() || (shape.isCut() && !m_roi.isValid()))
        return;
    // Ground needs no region: with none, the whole image is measured and the
    // target is still aligned on the ground.

    // Added last, which is where a new shape applies: over everything before
    // it. withShapeAdded() makes the region Drawn, and drops the detector's
    // caveat, since a region somebody has added to is no longer its proposal.
    m_roi = withShapeAdded(m_roi, shape);

    m_viewport->showRoi(m_roi);
    showRoiInProject();
    discardStaleResult();
    updateActionStates();

    if (shape.isGround()) {
        log(tr("Marked %1, shape %2 of %3. It is not measured; a target from a "
               "separate session is aligned on it.")
                .arg(shape.describe())
                .arg(m_roi.shapes.size())
                .arg(m_roi.shapes.size()));
        return;
    }
    log(tr("%1 the region: %2. It is shape %3 of %4, applied last.")
            .arg(shape.isCut() ? tr("Cut from") : tr("Added to"))
            .arg(shape.describe())
            .arg(m_roi.shapes.size())
            .arg(m_roi.shapes.size()));
}

const CodeMarkers &MainWindow::referenceMarkers()
{
    if (m_referenceMarkersOf != m_referenceRecord.sha256) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_referenceMarkers = readCodeMarkers(m_referenceRecord.filePath);
        m_referenceMarkersOf = m_referenceRecord.sha256;
        QApplication::restoreOverrideCursor();
    }
    return m_referenceMarkers;
}

void MainWindow::markCodeMarkers()
{
    leaveRightImage();
    const CodeMarkers &read = referenceMarkers();
    const QSize image(m_referenceRecord.width, m_referenceRecord.height);
    QVector<CodeMarker> marked, already, measured;
    const RegionOfInterest ground = groundOf(m_roi);
    for (const CodeMarker &marker : read.found) {
        const auto on = [&marker](const RegionOfInterest &roi) {
            return std::any_of(std::begin(marker.corner), std::end(marker.corner),
                               [&roi](const QPointF &c) {
                                   return regionContains(roi, qRound(c.x()), qRound(c.y()));
                               });
        };
        // One on the specimen moves with it, and says which specimen it is.
        if (m_roi.isValid() && on(m_roi)) {
            measured.append(marker);
        } else if (on(ground)) {
            already.append(marker);
        } else {
            marked.append(marker);
            m_roi = withShapeAdded(m_roi, groundOfMarker(marker, image));
        }
    }
    QStringList said;
    if (!marked.isEmpty())
        said << tr("Marked code markers %1 (%2) as ground. They must stand on something that "
                   "did not move between the sessions.")
                    .arg(markerNumbers(marked), read.family);
    if (!already.isEmpty())
        said << tr("Already on ground: %1.").arg(markerNumbers(already));
    if (!measured.isEmpty())
        said << tr("Left out, since they are in the region measured: %1.")
                    .arg(markerNumbers(measured));
    for (int number : read.repeated)
        said << tr("Number %1 is in the picture more than once, so it is not used.").arg(number);
    if (said.isEmpty())
        said << tr("No code markers were found in the reference. ArUco (4 x 4, 5 x 5, 6 x 6, "
                   "numbers up to 249) and AprilTag 36h11 are read; each needs its white border "
                   "in the picture.");
    if (!marked.isEmpty()) {
        m_viewport->showRoi(m_roi);
        discardStaleResult();
    }
    showRoiInProject();
    updateActionStates();
    log(said.join(QLatin1Char(' ')));
    statusBar()->showMessage(said.first(), 8000);
}

void MainWindow::onKnownLengthPlaced(const QPoint &a, const QPoint &b)
{
    KnownLength known;
    known.marked = true;
    known.a = a;
    known.b = b;
    if (!known.isValid())
        return;
    // ⚑ A new mark starts with no real length. The one typed belonged to the
    // length marked before, and kept it would scale this one wrongly with
    // nothing in the file to show it.
    const bool replaced = m_roi.knownLength.isValid();
    const bool scaled = mmPerPixel(m_roi.knownLength) > 0.0;
    m_roi.knownLength = known;
    showRoiInProject();
    if (knownLengthIsMeasuredWith())
        discardStaleResult();
    updateActionStates();
    log(tr("Marked %1%2.%3 %4")
            .arg(known.describe())
            .arg(replaced ? tr(", in place of the one marked before") : QString())
            .arg(scaled ? tr(" The real length given for that one went with it.") : QString())
            .arg(acrossSessions()
                     ? tr("Where no ground is marked, a target from a separate session takes "
                          "its camera scale from it.")
                     : tr("Type its real length under Scale and landmarks in the Analysis "
                          "panel to give the exported field a scale.")));
    if (!acrossSessions())
        m_scaleSection->setCollapsed(false);
}

bool MainWindow::knownLengthIsMeasuredWith() const
{
    // Only between separate sessions does the run read it. As a scale it
    // describes a field and changes nothing in it, so a field measured without
    // it stays.
    return acrossSessions()
           || (!m_frames.isEmpty() && m_frames.first().provenance.settings.separateSessions);
}

void MainWindow::showReferenceToMark()
{
    // ⚑ A click is read in reference pixels whatever is on screen. On a target,
    // where the same feature has moved, it would be marked off by exactly the
    // displacement being measured.
    if (m_viewport->record().filePath == m_referenceRecord.filePath)
        return;
    m_projectTree->setCurrentItem(m_referenceItem);
    displayRecord(m_referenceRecord);
    log(tr("Showing the reference image, which is where marks are placed."));
}

// ---------------------------------------------------------------------------
// Two cameras
// ---------------------------------------------------------------------------

bool MainWindow::twoCameras() const { return m_twoCameras && m_twoCameras->isChecked(); }

bool MainWindow::carriedCamera() const { return m_carriedCamera && m_carriedCamera->isChecked(); }
bool MainWindow::inSpace() const { return twoCameras() || carriedCamera(); }
CarriedPlan MainWindow::carriedPlan() const
{
    QVector<ImageRecord> references;
    for (const Side &side : allSides())
        references.append(side.reference);
    return planCarried(m_board, m_states, references);
}

bool MainWindow::acrossSessions() const
{
    return m_separateSessions && m_separateSessions->isChecked() && !inSpace();
}

TwoCameraPlan MainWindow::twoCameraPlan() const
{
    return planTwoCameras(m_referenceRecord, m_targetRecords, m_rightReference, m_rightTargets, m_cameras);
}

void MainWindow::showRightImage(const ImageRecord &record)
{
    displayRecord(record);
    m_rightShown = true;
    m_viewport->clearRoi();
    m_viewport->clearField();
    m_viewport->showLandmarks({});
    m_viewport->showExtensometers({});
    m_viewport->showProbe(LineProbe(), 0);
    updateSettingsPreview();
}

void MainWindow::leaveRightImage()
{
    if (!m_rightShown)
        return;
    m_projectTree->setCurrentItem(m_referenceItem);
    // Selecting it shows it, unless it was selected already.
    if (m_rightShown)
        displayRecord(m_referenceRecord);
}

void MainWindow::onTwoCamerasToggled(bool on)
{
    if (on) {
        m_carriedCamera->setChecked(false);
        m_camerasSection->setCollapsed(false);
    } else if (!m_rightTargets.isEmpty() || m_rightReference.isValid())
        log(tr("Measuring with one camera. The right camera's images stay until the project is closed, and are "
               "not saved with it while the switch is off."));
    if (!on)
        leaveRightImage();
    updateActionStates();
}

void MainWindow::openCameraCalibration(const QString &path)
{
    StereoCalibration cameras;
    const QString problem = readCalibration(path, cameras);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, tr("Could not open the calibration"), problem);
        log(problem);
        return;
    }
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (file.open(QIODevice::ReadOnly))
        hash.addData(&file);
    m_cameras = cameras;
    m_camerasPath = QFileInfo(path).absoluteFilePath();
    m_camerasSha256 = QString::fromLatin1(hash.result().toHex());
    log(tr("Opened the calibration of two cameras: %1").arg(QFileInfo(path).fileName()));
    m_twoCameras->setChecked(true);
    updateActionStates();
}

void MainWindow::openRightReferenceImage(const QString &path)
{
    ImageRecord record;
    if (decodeImage(path, record) == nullptr) {
        QMessageBox::warning(this, tr("Import failed"), tr("Could not read the image:\n%1").arg(path));
        log(tr("Failed to load the right reference image: %1").arg(QFileInfo(path).fileName()));
        return;
    }
    m_rightReference = record;
    log(tr("Recorded right reference image: %1 - %2×%3 px, %4, %5, no conversion")
            .arg(record.fileName)
            .arg(record.width)
            .arg(record.height)
            .arg(record.pixelTypeName(), record.channelsText()));
    m_twoCameras->setChecked(true);
    updateActionStates();
}

void MainWindow::addRightTargetImages(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    int added = 0;
    for (const QString &path : paths) {
        const bool listed = std::any_of(m_rightTargets.cbegin(), m_rightTargets.cend(), [&](const ImageRecord &one) {
            return QFileInfo(one.filePath) == QFileInfo(path);
        });
        if (listed) {
            log(tr("Already listed: %1").arg(QFileInfo(path).fileName()));
            continue;
        }
        ImageRecord record;
        if (decodeImage(path, record) == nullptr)
            log(tr("Right target image could not be read: %1").arg(QFileInfo(path).fileName()));
        m_rightTargets.append(record);
        added++;
    }
    std::stable_sort(m_rightTargets.begin(), m_rightTargets.end(), [](const ImageRecord &a, const ImageRecord &b) {
        return precedesInSequence(a.filePath, b.filePath);
    });
    QGuiApplication::restoreOverrideCursor();
    log(added == 1 ? tr("Recorded 1 right target image.") : tr("Recorded %1 right target images.").arg(added));
    m_twoCameras->setChecked(true);
    updateActionStates();
}

// ---------------------------------------------------------------------------
// One camera, carried around
// ---------------------------------------------------------------------------

void MainWindow::onCarriedCameraToggled(bool on)
{
    if (on) {
        m_twoCameras->setChecked(false);
        m_camerasSection->setCollapsed(false);
    } else if (!m_states.isEmpty()) {
        log(tr("No longer measuring with one camera carried around. The states stay until the project is closed, and are not "
               "saved with it while the switch is off."));
    }
    leaveRightImage();
    showStates();
}

void MainWindow::openBoardFile(const QString &path)
{
    CalibrationBoard board;
    const QString problem = readCalibrationBoard(path, board);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, tr("Could not open the board"), problem);
        log(problem);
        return;
    }
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (file.open(QIODevice::ReadOnly))
        hash.addData(&file);
    m_board = board;
    m_boardPath = QFileInfo(path).absoluteFilePath();
    m_boardSha256 = QString::fromLatin1(hash.result().toHex());
    m_boardLengthX->setValue(board.checkLengthX);
    m_boardLengthY->setValue(board.checkLengthY);
    log(tr("Opened calibration board %1.").arg(board.id));
    m_carriedCamera->setChecked(true);
    updateActionStates();
}

void MainWindow::addStates(const QString &folder)
{
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QVector<CarriedState> found = statesIn(folder);
    QGuiApplication::restoreOverrideCursor();
    if (found.isEmpty()) {
        const QString why = tr("There are no photographs in %1, nor in the folders right inside it.").arg(QFileInfo(folder).fileName());
        QMessageBox::warning(this, tr("No photographs"), why);
        log(why);
        return;
    }
    QVector<CarriedState> all = m_states;
    for (const CarriedState &state : found) {
        const bool listed = std::any_of(all.cbegin(), all.cend(), [&](const CarriedState &one) { return one.folder == state.folder; });
        log(listed ? tr("Already listed: %1").arg(state.name) : tr("Added state %1: %2 photographs.").arg(state.name).arg(state.photos.size()));
        if (!listed)
            all.append(state);
    }
    setStates(all);
}

void MainWindow::setStates(QVector<CarriedState> states)
{
    std::stable_sort(states.begin(), states.end(),
                     [](const CarriedState &a, const CarriedState &b) { return precedesInSequence(a.folder, b.folder); });
    m_states = std::move(states);
    // The region is drawn on a photograph of the first state. One chosen before stays.
    if (!m_states.isEmpty() && !m_states.first().paths().contains(m_referenceRecord.filePath))
        openReferenceImage(m_states.first().photos.first().filePath);
    // A folder that comes before the others makes another state the first, and a side of the old one has no picture there.
    keepSide();
    for (int k = int(m_sides.size()) - 1; !m_states.isEmpty() && k >= 0; k--) {
        if (k == m_side || m_states.first().paths().contains(m_sides.at(k).reference.filePath))
            continue;
        log(tr("Side %1, %2, was taken off: it is not a photograph of the first state, %3.")
                .arg(k + 1).arg(m_sides.at(k).reference.fileName, m_states.first().name));
        m_sides.removeAt(k);
        m_side -= k < m_side;
    }
    if (m_carriedCamera->isChecked())
        showStates();
    else
        m_carriedCamera->setChecked(true);
}

// ---------------------------------------------------------------------------
// All round a specimen, a side at a time
// ---------------------------------------------------------------------------

QVector<MainWindow::Side> MainWindow::allSides() const
{
    QVector<Side> sides = m_sides;
    sides[m_side] = {m_referenceRecord, m_roi, m_gauges, m_probe, m_landmarks, m_frames};
    return sides;
}

void MainWindow::keepSide() { m_sides = allSides(); }

int MainWindow::sideOf(const QString &photograph) const
{
    for (int k = 0; k < m_sides.size(); k++)
        if ((k == m_side ? m_referenceRecord : m_sides.at(k).reference).filePath == photograph)
            return k;
    return -1;
}

void MainWindow::takeSide(int side)
{
    const int frame = m_displayedFrame;
    m_side = side;
    const Side one = m_sides.at(side);
    m_referenceRecord = one.reference;
    m_roi = one.roi;
    m_gauges = one.gauges;
    m_probe = one.probe;
    m_landmarks = one.landmarks;
    m_frames = one.frames;
    m_speckleField = SpeckleField();
    m_speckleFieldRadius = 0;
    m_hasResult = false;
    m_result = CorrelationResult();
    m_displayedFrame = -1;
    m_pinnedPoint = -1;
    m_viewport->clearField();

    showReferenceRow();
    displayRecord(m_referenceRecord);
    showRoiInProject();
    showLandmarks();
    m_viewport->showExtensometers(m_gauges);
    m_plot->setProbe(m_probe);
    updatePlot();
    showFrameRows();
    // The moment that was looked at, seen from here.
    if (!m_frames.isEmpty())
        displayFrame(frame >= 0 && frame < m_frames.size() ? frame : int(m_frames.size()) - 1);
    updateProfileContext();
    updateActionStates();
}

void MainWindow::showSide(int side)
{
    if (side < 0 || side >= m_sides.size())
        return;
    if (side == m_side) {
        displayRecord(m_referenceRecord);
        return;
    }
    if (m_workerThread) {
        statusBar()->showMessage(tr("Another side can be shown when the run has finished"), 6000);
        return;
    }
    keepSide();
    takeSide(side);
}

QString MainWindow::photographForASide() const
{
    const QTreeWidgetItem *item = m_projectTree->currentItem();
    if (!item || !item->isSelected() || item->data(0, kRecordKindRole).toInt() != RecordKind::StatePhoto
        || item->data(0, kStateRole).toInt() != 0 || m_states.isEmpty())
        return QString();
    const QString path = m_states.first().paths().value(item->data(0, kRecordIndexRole).toInt());
    return sideOf(path) < 0 ? path : QString();
}

void MainWindow::addSelectedSide()
{
    const QString path = photographForASide();
    if (!path.isEmpty())
        addSide(path);
}

bool MainWindow::addSide(const QString &photograph)
{
    Side side;
    if (m_workerThread || m_states.isEmpty() || !m_states.first().paths().contains(photograph) || sideOf(photograph) >= 0) {
        log(tr("%1 cannot be a side: it has to be a photograph of the first state, and not a side already.")
                .arg(QFileInfo(photograph).fileName()));
        return false;
    }
    if (decodeImage(photograph, side.reference) == nullptr) {
        log(tr("%1 could not be read.").arg(photograph));
        return false;
    }
    m_viewport->cancelRoiDrawing();
    m_viewport->cancelExtensometerPlacement();
    keepSide();
    m_sides.append(side);
    takeSide(int(m_sides.size()) - 1);
    log(tr("Side %1 is seen on %2. Draw its region: it is this side's own, as are its marks and its results.")
            .arg(m_side + 1).arg(side.reference.fileName));
    return true;
}

void MainWindow::removeSide()
{
    if (m_sides.size() < 2 || m_workerThread)
        return;
    m_viewport->cancelRoiDrawing();
    m_viewport->cancelExtensometerPlacement();
    log(tr("Side %1, %2, was removed, with its region and marks.").arg(m_side + 1).arg(m_referenceRecord.fileName));
    keepSide();
    m_sides.removeAt(m_side);
    // ⚑ What was measured names sides by number, and lies along the first one's axes.
    const bool measured = std::any_of(m_sides.cbegin(), m_sides.cend(), [](const Side &side) { return !side.frames.isEmpty(); });
    for (Side &side : m_sides)
        side.frames.clear();
    if (measured)
        log(tr("The results of the other sides went with it: they were measured as one."));
    takeSide(std::max(0, m_side - 1));
}

void MainWindow::showStates()
{
    const bool on = carriedCamera();
    // ⚑ Each later state is a target, as its first photograph: that gives a frame its time and its
    // force, and its place in every list. None of them is measured as a target by itself.
    if (on || !m_states.isEmpty()) {
        if (on && !m_states.isEmpty() && m_statesItem->isHidden() && !m_targetRecords.isEmpty())
            log(tr("The target images were taken off the list: each state is one now."));
        m_targetRecords.clear();
        m_targetsItem->takeChildren();
        m_targetsItem->setText(0, tr("Target images - none"));
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        for (int i = 1; on && i < m_states.size(); i++) {
            ImageRecord record;
            if (decodeImage(m_states.at(i).photos.first().filePath, record) == nullptr)
                log(tr("%1 could not be read.").arg(m_states.at(i).photos.first().filePath));
            record.fileName = m_states.at(i).name;
            m_targetRecords.append(record);
        }
        QGuiApplication::restoreOverrideCursor();
    }
    m_statesItem->setHidden(!on);
    m_sidesItem->setHidden(!on || m_states.isEmpty());
    m_targetsItem->setHidden(on);
    // Not while one of them may be handling a click: this comes from the panel and the menu only.
    qDeleteAll(m_statesItem->takeChildren());
    new QTreeWidgetItem(m_statesItem);      // the board
    for (int i = 0; i < m_states.size(); i++) {
        auto *item = new QTreeWidgetItem(m_statesItem);
        for (int k = 0; k < m_states.at(i).photos.size(); k++) {
            auto *photo = new QTreeWidgetItem(item);
            photo->setText(0, m_states.at(i).photos.at(k).fileName);
            photo->setData(0, kRecordKindRole, RecordKind::StatePhoto);
            photo->setData(0, kStateRole, i);
            photo->setData(0, kRecordIndexRole, k);
        }
    }
    m_statesItem->setExpanded(true);
    updateActionStates();
}

void MainWindow::updateCarriedCamera()
{
    const bool on = carriedCamera(), free = !m_workerThread;
    const CarriedPlan plan = on ? carriedPlan() : CarriedPlan();
    m_carriedCamera->setEnabled(free);
    const bool open = free && !m_viewport->isDrawingRoi();
    const QString another = on ? photographForASide() : QString();
    for (int k = 0; k < 2; k++)
        m_carriedButtons.at(k)->setEnabled(on && free);
    const QString add = another.isEmpty() ? tr("To measure all round a specimen: first pick a photograph of the first state, in the project "
                                               "list, that faces another side")
                                          : tr("Measure the side that %1 faces as well").arg(QFileInfo(another).fileName());
    const QString remove = m_sides.size() < 2 ? tr("There is only one side")
                                              : tr("Take side %1 off, with its region and marks").arg(m_side + 1);
    const std::pair<bool, QString> offered[] = {{on && open && !another.isEmpty(), add}, {on && open && m_sides.size() > 1, remove}};
    for (int k = 0; k < 2; k++) {
        m_carriedButtons.at(2 + k)->setEnabled(offered[k].first);
        m_carriedButtons.at(2 + k)->setToolTip(offered[k].second);
        m_carriedActions.at(2 + k)->setEnabled(offered[k].first);
        m_carriedActions.at(2 + k)->setStatusTip(offered[k].second);
    }
    m_boardLengths->setVisible(on);
    m_boardNote->setText(boardNote(m_board));
    for (QDoubleSpinBox *box : {m_boardLengthX, m_boardLengthY})
        box->setEnabled(free && m_board.isOpen());
    if (!on)
        return;
    m_camerasNote->setText(carriedCameraNote(true, plan, m_states, m_referenceRecord));
    m_camerasSection->setSummary(plan.refusal.isEmpty() ? tr("one camera carried around, %1 states").arg(m_states.size())
                                                        : tr("one camera carried around, not ready"));
    if (m_statesItem->childCount() != m_states.size() + 1)
        return;
    m_statesItem->child(0)->setText(0, m_board.isOpen() ? tr("Calibration board - %1").arg(m_board.id) : tr("Calibration board - none"));
    for (int i = 0; i < m_states.size(); i++) {
        QTreeWidgetItem *item = m_statesItem->child(i + 1);
        const CarriedState &state = m_states.at(i);
        const QString what = i == 0 ? tr("%1 - the first state, %2 photographs") : tr("%1 - %2 photographs");
        const QString why = plan.skipped.value(i);
        item->setText(0, why.isEmpty() ? what.arg(state.name).arg(state.photos.size()) : tr("%1 - skipped: %2").arg(state.name, why));
        item->setIcon(0, why.isEmpty() ? QIcon() : style()->standardIcon(QStyle::SP_MessageBoxWarning));
        for (int k = 0; k < item->childCount(); k++) {
            const int side = sideOf(state.photos.at(k).filePath);
            item->child(k)->setText(0, side < 0 ? state.photos.at(k).fileName
                                       : m_sides.size() == 1 ? tr("%1 - the reference image").arg(state.photos.at(k).fileName)
                                                             : tr("%1 - side %2").arg(state.photos.at(k).fileName).arg(side + 1));
        }
    }
    const QVector<Side> sides = allSides();
    m_sidesItem->setText(0, sides.size() == 1 ? tr("Sides - one") : tr("Sides - %1").arg(sides.size()));
    // Rewritten in place: one of these rows may be handling the click that brought us here.
    while (m_sidesItem->childCount() < sides.size())
        new QTreeWidgetItem(m_sidesItem);
    // ⚑ And quietly: a selected row that goes selects another, which would come back in here.
    const QSignalBlocker blocked(m_projectTree);
    while (m_sidesItem->childCount() > sides.size())
        delete m_sidesItem->takeChild(m_sidesItem->childCount() - 1);
    for (int k = 0; k < sides.size(); k++) {
        QTreeWidgetItem *row = m_sidesItem->child(k);
        row->setData(0, kRecordKindRole, RecordKind::SideRow);
        row->setData(0, kRecordIndexRole, k);
        QString text = tr("Side %1: %2").arg(k + 1).arg(sides.at(k).reference.fileName);
        if (!sides.at(k).roi.isValid())
            text += tr(", no region");
        if (!sides.at(k).frames.isEmpty())
            text += tr(", measured");
        if (k == m_side && sides.size() > 1)
            text += tr(" - shown");
        row->setText(0, text);
        row->setToolTip(0, text);
    }
    m_sidesItem->setExpanded(true);
}

void MainWindow::updateCameras()
{
    const bool two = twoCameras();
    const TwoCameraPlan plan = two ? twoCameraPlan() : TwoCameraPlan();
    for (QPushButton *button : m_cameraButtons)
        button->setEnabled(two && !m_workerThread);
    m_twoCameras->setEnabled(!m_workerThread);
    m_camerasNote->setText(twoCamerasNote(two, plan) + (two ? QString() : QStringLiteral("\n\n") + carriedCameraNote(false, {}, {}, {})));
    m_camerasSection->setSummary(!two                     ? tr("one camera")
                                 : plan.refusal.isEmpty() ? tr("two cameras, %1").arg(QFileInfo(m_camerasPath).fileName())
                                                          : tr("two cameras, not ready"));
    updateCarriedCamera();
    m_twoCameraSettingsNote->setText(carriedCamera() ? carriedCameraSettingsNote() : twoCameraSettingsNote());
    m_twoCameraSettingsNote->setVisible(inSpace());
    m_solver->setEnabled(!inSpace());
    m_shape->setEnabled(!inSpace());
    m_leaveOutChanged->setEnabled(!carriedCamera());
    m_perVisit->setEnabled(!carriedCamera());
    updateReferenceUpdateControls();
    updateRecoveryControls();
    updateSectionSummaries();

    if (m_referenceRecord.isValid()) {
        m_referenceItem->setText(0, (two ? tr("Left reference image - %1 (%2×%3)") : tr("Reference image - %1 (%2×%3)"))
                                        .arg(m_referenceRecord.fileName)
                                        .arg(m_referenceRecord.width)
                                        .arg(m_referenceRecord.height));
    }
    refreshTargetPairing();

    // Rows are rewritten and never replaced while one may be handling a click.
    m_rightItem->setHidden(!two);
    const int rows = 2 + int(m_rightTargets.size());
    while (m_rightItem->childCount() < rows)
        new QTreeWidgetItem(m_rightItem);
    while (m_rightItem->childCount() > rows)
        delete m_rightItem->takeChild(m_rightItem->childCount() - 1);
    m_rightItem->child(0)->setText(0, m_cameras.isValid()
                                          ? tr("Calibration - %1").arg(QFileInfo(m_camerasPath).fileName())
                                          : tr("Calibration - none"));
    m_rightItem->child(1)->setText(0, m_rightReference.isValid()
                                          ? tr("Right reference image - %1 (%2×%3)")
                                                .arg(m_rightReference.fileName)
                                                .arg(m_rightReference.width)
                                                .arg(m_rightReference.height)
                                          : tr("Right reference image - none"));
    m_rightItem->child(1)->setData(0, kRecordKindRole,
                                   m_rightReference.isValid() ? RecordKind::RightReference : RecordKind::None);
    for (int i = 0; i < m_rightTargets.size(); i++) {
        const ImageRecord &record = m_rightTargets.at(i);
        QTreeWidgetItem *item = m_rightItem->child(i + 2);
        const bool alone = plan.rightAlone.contains(record.fileName);
        const QString why = !record.isValid() ? tr("could not be read")
                            : alone           ? tr("no left image with the same number")
                                              : QString();
        item->setText(0, why.isEmpty() ? record.fileName : tr("%1 - %2").arg(record.fileName, why));
        item->setIcon(0, why.isEmpty() ? QIcon() : style()->standardIcon(QStyle::SP_MessageBoxWarning));
        item->setData(0, kRecordKindRole, RecordKind::RightTarget);
        item->setData(0, kRecordIndexRole, i);
    }
    if (two)
        m_rightItem->setExpanded(true);
}

void MainWindow::onLandmarkPlaced(const QPoint &at)
{
    const Landmark mark{nextLandmarkName(m_landmarks), double(at.x()), double(at.y())};
    m_landmarks.append(mark);
    showLandmarks();
    m_scaleSection->setCollapsed(false);
    m_landmarkTable->selectRow(int(m_landmarks.size()) - 1);
    log(tr("Marked landmark %1 at (%2, %3). Double-click it in the Analysis panel to give "
           "it the name the part uses.").arg(mark.name).arg(at.x()).arg(at.y()));
}

void MainWindow::onLandmarkEdited(int row, int column)
{
    if (row < 0 || row >= m_landmarks.size())
        return;
    Landmark edited = m_landmarks.at(row);
    const QString text = m_landmarkTable->item(row, column)->text().simplified();
    QString problem;
    if (column == 0) {
        edited.name = text;
    } else {
        double value = 0.0;
        if (!readNumber(text, value))
            problem = tr("%1 is not a number.").arg(text);
        (column == 1 ? edited.x : edited.y) = value;
    }
    if (problem.isEmpty()) {
        problem = landmarkProblem(m_landmarks, row, edited,
                                  QSize(m_referenceRecord.width, m_referenceRecord.height));
    }
    if (problem.isEmpty()) {
        m_landmarks[row] = edited;
    } else {
        log(tr("Landmark %1 was not changed: %2").arg(m_landmarks.at(row).name, problem));
        statusBar()->showMessage(problem, 8000);
    }
    // Either way: what was typed is shown as it was taken, or put back.
    showLandmarks();
    m_landmarkTable->selectRow(row);
}

void MainWindow::removeSelectedLandmark()
{
    const int row = m_landmarkTable->currentRow();
    if (row < 0 || row >= m_landmarks.size())
        return;
    log(tr("Removed landmark %1.").arg(m_landmarks.at(row).name));
    m_landmarks.removeAt(row);
    showLandmarks();
}

void MainWindow::showLandmarks()
{
    m_viewport->showLandmarks(m_landmarks);
    if (!m_landmarkTable)
        return;
    const QSignalBlocker blocked(m_landmarkTable);
    QLocale numbers = locale();
    numbers.setNumberOptions(QLocale::OmitGroupSeparator);
    m_landmarkTable->setRowCount(int(m_landmarks.size()));
    for (int row = 0; row < m_landmarks.size(); row++) {
        const Landmark &mark = m_landmarks.at(row);
        const QString cells[3] = {mark.name, numbers.toString(mark.x, 'g', 9),
                                  numbers.toString(mark.y, 'g', 9)};
        for (int column = 0; column < 3; column++)
            m_landmarkTable->setItem(row, column, new QTableWidgetItem(cells[column]));
    }
    // As tall as its rows, up to a few: the panel around it already scrolls.
    m_landmarkTable->setVisible(!m_landmarks.isEmpty());
    const int rows = std::min(6, int(m_landmarks.size()));
    m_landmarkTable->setFixedHeight(
        m_landmarkTable->horizontalHeader()->sizeHint().height()
        + rows * m_landmarkTable->verticalHeader()->defaultSectionSize() + 4);
    updateActionStates();
}

MarkerScale MainWindow::currentMarkerScale()
{
    if (m_markerSideMm <= 0.0 || !m_referenceRecord.isValid() || inSpace())
        return MarkerScale();
    return markerScale(referenceMarkers(), m_roi, m_markerSideMm);
}

bool MainWindow::hasScale()
{
    return mmPerPixel(m_roi.knownLength) > 0.0 || currentMarkerScale().isValid();
}

void MainWindow::onMarkerSideTyped(double millimeters)
{
    m_markerSideMm = millimeters;
    if (millimeters > 0.0 && m_roi.knownLength.millimeters > 0.0) {
        m_roi.knownLength.millimeters = 0.0;
        log(tr("The scale is from the code markers now, not from the known length."));
        showRoiInProject();
    }
    updateScale();
    if (millimeters > 0.0) {
        const MarkerScale scale = currentMarkerScale();
        log(scale.isValid() ? scaleStatement(scale) : noMarkerScaleNote(referenceMarkers()));
    }
}

void MainWindow::updateScale()
{
    const KnownLength &known = m_roi.knownLength;
    {
        const QSignalBlocker blocked(m_realLength);
        m_realLength->setValue(known.millimeters);
    }
    m_realLength->setEnabled(known.isValid());
    {
        const QSignalBlocker blocked(m_markerSide);
        m_markerSide->setValue(m_markerSideMm);
    }
    m_markerSide->setEnabled(m_referenceRecord.isValid() && !inSpace());
    const MarkerScale markers = currentMarkerScale();
    m_scaleNote->setText(carriedCamera() ? tr("The calibration board gives the millimeters, so a known length is not used.")
                         : twoCameras() ? tr("With two cameras the calibration gives the millimeters, so a known "
                                           "length is not used.")
                         : markers.isValid()    ? scaleNote(markers)
                         : m_markerSideMm > 0.0 ? noMarkerScaleNote(referenceMarkers())
                                                : scaleNote(known));
    m_landmarkNote->setText(landmarksNote(int(m_landmarks.size())));
    const double scale = markers.isValid() ? mmPerPixel(markers) : mmPerPixel(known);
    m_scaleSection->setSummary(
        tr("%1, %2")
            .arg(carriedCamera() ? tr("mm from the board")
                 : twoCameras() ? tr("mm from the calibration")
                 : scale > 0.0 ? tr("1 px = %1 mm").arg(scale, 0, 'g', 4) : tr("no scale"))
            .arg(m_landmarks.isEmpty()     ? tr("no landmarks")
                 : m_landmarks.size() == 1 ? tr("1 landmark")
                                           : tr("%1 landmarks").arg(m_landmarks.size())));
}

void MainWindow::removeKnownLength()
{
    if (!m_roi.knownLength.marked)
        return;
    m_roi.knownLength = KnownLength();
    showRoiInProject();
    if (knownLengthIsMeasuredWith())
        discardStaleResult();
    updateActionStates();
    log(tr("Known length removed."));
}

int MainWindow::selectedShapeIndex() const
{
    if (!m_projectTree)
        return -1;
    const QList<QTreeWidgetItem *> selected = m_projectTree->selectedItems();
    if (selected.size() != 1 || selected.first()->parent() != m_roiItem)
        return -1;
    const QVariant index = selected.first()->data(0, kShapeRole);
    return index.isValid() ? index.toInt() : -1;
}

void MainWindow::removeSelectedShape()
{
    const int index = selectedShapeIndex();
    if (index < 0 || index >= m_roi.shapes.size())
        return;
    const QString removed = m_roi.shapes.at(index).describe();
    m_roi = withShapeRemoved(m_roi, index);

    discardStaleResult();
    showRoiInProject();
    updateActionStates();
    // A region whose last added shape was removed is no region at all, and the
    // next run measures the whole image; said, so it is not discovered later.
    log(m_roi.isValid()
            ? tr("Removed shape %1 (%2) from the region; %3.")
                  .arg(index + 1).arg(removed).arg(regionSummary(m_roi))
            : tr("Removed shape %1 (%2). Nothing is added to the region any more, "
                 "so the next run measures the whole image.")
                  .arg(index + 1).arg(removed));
}

void MainWindow::clearExtensometers()
{
    if (m_gauges.isEmpty())
        return;
    m_gauges.clear();
    m_viewport->showExtensometers(m_gauges);
    updatePlot();
    updateActionStates();
    log(tr("Removed every extensometer."));
}

void MainWindow::exportPlotData()
{
    const Series series = m_plot->currentSeries();
    if (series.measuredCount() == 0) {
        QMessageBox::information(
            this, tr("Nothing to write"),
            tr("The plotted curve has no readable frame in it."));
        return;
    }

    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save plot data"),
        QStringLiteral("%1.csv").arg(series.name).replace(QLatin1Char(' '),
                                                          QLatin1Char('_')),
        tr("Comma-separated values (*.csv)"));
    if (path.isEmpty())
        return;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Could not write"), file.errorString());
        return;
    }

    QTextStream out(&file);
    // ⚑ Every reading gets a row, including the ones that do not exist, whose
    // value cell is EMPTY rather than zero; see seriesCsv().
    out << seriesCsv(series);
    out.flush();
    if (file.error() != QFileDevice::NoError) {
        QMessageBox::warning(this, tr("Could not finish writing"),
                             file.errorString());
        return;
    }
    file.close();

    log((series.axis == SeriesAxis::Distance
             ? tr("Wrote %1 to %2 (%3 of %4 samples readable).")
             : tr("Wrote %1 to %2 (%3 of %4 frames readable)."))
            .arg(series.name, path)
            .arg(series.measuredCount())
            .arg(series.points.size()));
}

CorrelationSettings MainWindow::currentSettings() const
{
    CorrelationSettings settings;
    settings.solver = CorrelationSettings::Solver(m_solver->currentData().toInt());
    settings.shapeOrder = m_shape->currentData().toInt();
    settings.subsetRadius = m_subsetRadius->value();
    settings.gridStep = m_gridStep->value();
    settings.maxIterations = m_maxIterations->value();
    settings.convergence = m_convergence->value();
    settings.maskAtCuts = m_maskAtCuts->isChecked();
    settings.minValidShare = m_minValidShare->value() / 100.0;
    settings.leaveOutChanged = m_leaveOutChanged->isChecked();
    settings.photographsPerVisit = m_perVisit->value();
    settings.separateSessions = m_separateSessions && m_separateSessions->isChecked();
    settings.perspective = m_perspective && m_perspective->isChecked();
    settings.tiltAutomatic = !m_tiltAutomatic || m_tiltAutomatic->isChecked();

    settings.strainEnabled = m_strainEnabled->isChecked();
    settings.strainRadius = m_strainRadius->value();
    settings.strainMinPoints = m_strainMinPoints->value();
    settings.strainMeasure = StrainMeasure(m_strainMeasure->currentData().toInt());

    settings.recovery.enabled = m_recoveryEnabled->isChecked();
    settings.recovery.retryBelowZncc = m_recoveryRetryBelow->value();
    settings.recovery.reliableZncc = m_recoveryReliable->value();
    settings.recovery.maxRounds = m_recoveryRounds->value();
    return settings;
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

// ---------------------------------------------------------------------------
// Slots
// ---------------------------------------------------------------------------

void MainWindow::importReferenceImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import Reference Image"), QString(),
        tr("Images (*.tif *.tiff *.png *.jpg *.jpeg *.bmp);;All files (*)"));
    if (path.isEmpty())
        return;

    openReferenceImage(path);
}

void MainWindow::openReferenceImage(const QString &path)
{
    const QString name = QFileInfo(path).fileName();
    // One that is a side already is shown, and not made a side twice.
    if (const int side = carriedCamera() ? sideOf(path) : -1; side >= 0 && side != m_side) {
        showSide(side);
        return;
    }
    if (!m_viewport->loadImage(path)) {
        QMessageBox::warning(
            this, tr("Import failed"),
            tr("Could not read the image:\n%1").arg(path));
        log(tr("Failed to load reference image: %1").arg(name));
        return;
    }
    m_rightShown = false;

    // ⚑ Another picture: the camera may stand elsewhere, so a scale and landmarks
    // read off the last one would be wrong here and look right. The marked ends
    // stay, as the region does, for a specimen photographed the same way.
    if (m_referenceRecord.isValid() && m_viewport->record().sha256 != m_referenceRecord.sha256
        && (mmPerPixel(m_roi.knownLength) > 0.0 || m_markerSideMm > 0.0
            || !m_landmarks.isEmpty())) {
        m_roi.knownLength.millimeters = 0.0;
        m_markerSideMm = 0.0;
        m_landmarks.clear();
        showLandmarks();
        showRoiInProject();
        log(tr("The scale and landmarks marked on the last reference image were taken off: "
               "they describe that picture. Mark them again on this one."));
    }
    if (m_referenceRecord.isValid() && m_viewport->record().sha256 != m_referenceRecord.sha256)
        discardStaleResult(tr("Previous displacement field discarded - it was measured on another reference image."));
    m_referenceRecord = m_viewport->record();
    // A new reference means the prepared speckle describes the wrong picture.
    m_speckleField = SpeckleField();
    m_speckleFieldRadius = 0;
    const ImageRecord &record = m_referenceRecord;
    m_record->setRecord(record);
    updateSpeckleQuality();

    showReferenceRow();
    m_stageLabel->setText(tr("Reference loaded"));
    statusBar()->showMessage(tr("Loaded %1").arg(name), 4000);
    log(tr("Loaded reference image: %1 - %2×%3 px, %4, %5, no conversion")
            .arg(name)
            .arg(record.width)
            .arg(record.height)
            .arg(record.pixelTypeName(), record.channelsText()));
    updateActionStates();
}

void MainWindow::showReferenceRow()
{
    m_referenceItem->setText(0, (twoCameras() ? tr("Left reference image - %1 (%2×%3)")
                                              : tr("Reference image - %1 (%2×%3)"))
                                    .arg(m_referenceRecord.fileName)
                                    .arg(m_referenceRecord.width)
                                    .arg(m_referenceRecord.height));
    m_referenceItem->setData(0, kRecordKindRole, RecordKind::Reference);
}

void MainWindow::importTargetImages()
{
    addTargetImages(QFileDialog::getOpenFileNames(
        this, tr("Import Target Image(s)"), QString(),
        tr("Images (*.tif *.tiff *.png *.jpg *.jpeg *.bmp);;All files (*)")));
}

void MainWindow::addTargetImages(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    if (carriedCamera()) {
        QMessageBox::information(this, tr("Measuring with states"),
                                 tr("With one camera carried around, the later photographs are added as states: Add States on the "
                                    "Analysis panel."));
        return;
    }

    // Each target is decoded and recorded on the way in, exactly as the
    // reference is. Reading every file costs time on a long sequence, and that
    // is the intended trade: an image we have not read is an image we cannot
    // make any truthful statement about, and the record is the foundation the
    // measurement stands on.
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);

    int recorded = 0;
    int unreadable = 0;
    int mismatched = 0;
    // Why each mismatched target cannot be measured, for the warning: a count
    // alone sends a reader to the log to find out what to do about it.
    QStringList reasons;

    // Built detached and parented once the whole list has been put in frame
    // order, so the tree never shows an order the run would not follow.
    QVector<QTreeWidgetItem *> pending;

    for (const QString &path : paths) {
        const QString name = QFileInfo(path).fileName();

        ImageRecord record;
        const bool decoded = decodeImage(path, record) != nullptr;

        m_targetRecords.append(record);
        auto *item = new QTreeWidgetItem;
        item->setData(0, kRecordKindRole, RecordKind::Target);

        if (!decoded) {
            // Kept in the list rather than dropped: it was named as a target,
            // and silently omitting it would leave the count disagreeing with
            // what was selected.
            ++unreadable;
            pending.append(item);
            item->setText(0, tr("%1 - could not be read").arg(name));
            item->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxCritical));
            log(tr("Target image could not be read: %1").arg(name));
            continue;
        }

        ++recorded;
        const PairCompatibility pairing = compareToReference(
            m_referenceRecord, record, acrossSessions());
        markTargetPairing(item, record, pairing);

        if (pairing.matches()) {
            log(tr("Recorded target image: %1 - %2×%3 px, %4, %5, no conversion")
                    .arg(name)
                    .arg(record.width)
                    .arg(record.height)
                    .arg(record.pixelTypeName(), record.channelsText()));
        } else {
            ++mismatched;
            log(tr("Recorded target image: %1 - does not match the reference: %2")
                    .arg(name, pairing.mismatches.join(QStringLiteral("; "))));
            reasons << tr("%1: %2").arg(name, pairing.mismatches.join(QStringLiteral("; ")));
        }
        pending.append(item);
    }

    // ⚑ Sorted into FRAME order, not kept in the order the files were chosen.
    // A sequence is a time axis: measured 1, 10, 11, 2 because that is how
    // strings sort, every field is correct and the series they form is
    // nonsense, and nothing on screen could reveal it. The list the project
    // shows is the order the run will use, which is what makes it checkable.
    rebuildTargetList(pending);

    QGuiApplication::restoreOverrideCursor();

    // "recorded" means the pixels were read; a file we could not decode is
    // listed but not recorded, and the heading has to keep those apart rather
    // than folding both into one flattering total.
    // Counted from the records themselves, not from this batch's tally, so the
    // heading stays right across repeated imports. A record whose pixels could
    // not be read holds provenance only, and is not valid.
    const int listed = m_targetRecords.size();
    int readable = 0;
    for (const ImageRecord &target : m_targetRecords) {
        if (target.isValid())
            ++readable;
    }
    m_targetsItem->setText(0, readable == listed
                                  ? tr("Target images - %1 recorded").arg(listed)
                                  : tr("Target images - %1 of %2 recorded")
                                        .arg(readable)
                                        .arg(listed));
    m_targetsItem->setExpanded(true);

    // Say what happened in one line, including the parts that went wrong --
    // a count of successes alone would read as a clean import. Written with
    // explicit singular/plural rather than tr()'s %n, which only selects a
    // plural form when a translation catalogue supplies one; untranslated, the
    // source string prints verbatim and "1 do not match" ships.
    QStringList summary;
    summary << (recorded == 1 ? tr("1 target image recorded")
                              : tr("%1 target images recorded").arg(recorded));
    if (mismatched > 0) {
        summary << (mismatched == 1
                        ? tr("1 does not match the reference")
                        : tr("%1 do not match the reference").arg(mismatched));
    }
    if (unreadable > 0) {
        summary << (unreadable == 1 ? tr("1 could not be read")
                                    : tr("%1 could not be read").arg(unreadable));
    }
    statusBar()->showMessage(summary.join(tr(", ")), 6000);

    if (mismatched > 0 || unreadable > 0) {
        QStringList text = summary;
        if (!reasons.isEmpty())
            text << QString() << reasons;
        QMessageBox::warning(this, tr("Target images imported"),
                             text.join(QStringLiteral("\n")));
    }

    updateActionStates();
}

// Show a record in the record panel, and its pixels in the viewport. The
// viewport re-reads the file rather than holding every frame's pixels in
// memory; the record it produces is used only for the display mapping, since
// everything else was already recorded at import.
void MainWindow::displayRecord(const ImageRecord &record)
{
    // A record we hold but cannot display: still report it, and say why the
    // viewport is empty rather than leaving the previously shown image up,
    // which would read as this selection's pixels.
    if (!record.isValid()) {
        m_viewport->showMessage(
            tr("%1\n\ncould not be read - recorded, but no pixels to show")
                .arg(record.fileName));
        m_record->setRecord(record);
        return;
    }

    if (m_rightShown) {
        m_rightShown = false;
        updateSettingsPreview();
        m_viewport->showExtensometers(m_gauges);
        updateProfileContext();
        if (m_hasResult)
            m_viewport->showField(m_result);
    }

    ImageRecord shown = record;
    if (m_viewport->loadImage(record.filePath)) {
        const ImageRecord &displayed = m_viewport->record();
        shown.displayed  = displayed.displayed;
        shown.displayMin = displayed.displayMin;
        shown.displayMax = displayed.displayMax;
    }

    // The boundary belongs to the reference image's pixel grid, so it is drawn
    // over an image that shares that grid and withheld from one that does not:
    // an outline over a differently sized picture would point at pixels it was
    // never about.
    const bool fits = record.isValid() && record.width == m_referenceRecord.width
                      && record.height == m_referenceRecord.height;
    m_viewport->showLandmarks(fits ? m_landmarks : QVector<Landmark>());
    if (fits && (m_roi.hasShapes() || m_roi.knownLength.isValid()))
        m_viewport->showRoi(m_roi);
    else
        m_viewport->clearRoi();

    m_record->setRecord(shown);

    // A different picture is a different set of pixels, so a reading taken on
    // the last one says nothing about this one. The panel goes back to its
    // invitation, which now names the gesture that works immediately.
    m_pinned = false;
    m_hoveredPixelValid = false;
    showPoint(-1, QPoint(), false);
}

void MainWindow::markTargetPairing(QTreeWidgetItem *item, const ImageRecord &record,
                                   const PairCompatibility &pairing)
{
    if (pairing.matches()) {
        item->setText(0, tr("%1 (%2×%3)")
                             .arg(record.fileName)
                             .arg(record.width)
                             .arg(record.height));
        item->setIcon(0, QIcon());
        item->setToolTip(0, QString());
        return;
    }
    // The reason is stated in the log and the tooltip, but this panel is narrow
    // enough to truncate the text -- so the item also carries an icon, which
    // survives any width.
    item->setText(0, tr("%1 (%2×%3) - does not match the reference")
                         .arg(record.fileName)
                         .arg(record.width)
                         .arg(record.height));
    item->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
    item->setToolTip(0, pairing.mismatches.join(QStringLiteral("\n")));
}

void MainWindow::refreshTargetPairing()
{
    // A target of another size is measurable across sessions and not within
    // one, so the list follows the switch rather than the moment of import.
    if (!m_targetsItem)
        return;
    const TwoCameraPlan plan = twoCameras() ? twoCameraPlan() : TwoCameraPlan();
    for (int i = 0; i < m_targetsItem->childCount(); i++) {
        QTreeWidgetItem *item = m_targetsItem->child(i);
        const int index = item->data(0, kRecordIndexRole).toInt();
        if (index < 0 || index >= m_targetRecords.size())
            continue;
        const ImageRecord &record = m_targetRecords.at(index);
        if (!record.isValid())
            continue;
        if (const int right = plan.partnerOf(index); right >= 0) {
            markTargetPairing(item, record, PairCompatibility());
            item->setText(0, tr("%1 with %2").arg(record.fileName, m_rightTargets.at(right).fileName));
            continue;
        }
        if (plan.skipped.contains(index)) {
            item->setText(0, tr("%1 - skipped: %2").arg(record.fileName, plan.skipped.value(index)));
            item->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
            item->setToolTip(0, plan.skipped.value(index));
            continue;
        }
        markTargetPairing(item, record,
                          compareToReference(m_referenceRecord, record, acrossSessions()));
    }
}

void MainWindow::rebuildTargetList(QVector<QTreeWidgetItem *> pending)
{
    // Everything already listed, plus what just arrived, in one list parallel
    // to m_targetRecords.
    QVector<QTreeWidgetItem *> items;
    while (m_targetsItem->childCount() > 0)
        items.append(m_targetsItem->takeChild(0));
    items += pending;

    QVector<int> order(items.size());
    for (int i = 0; i < order.size(); i++)
        order[i] = i;

    // By the name each record carries, using the same comparison the run
    // itself will use, so the list and the measurement cannot disagree.
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        return precedesInSequence(m_targetRecords.at(a).filePath,
                                  m_targetRecords.at(b).filePath);
    });

    QVector<ImageRecord> ordered;
    ordered.reserve(m_targetRecords.size());
    for (int i : order) {
        ordered.append(m_targetRecords.at(i));
        QTreeWidgetItem *item = items.at(i);
        item->setData(0, kRecordIndexRole, int(ordered.size()) - 1);
        m_targetsItem->addChild(item);
    }
    m_targetRecords = ordered;
}

const CorrelationResult &MainWindow::frameResult(int frame) const
{
    static const CorrelationResult nothing;
    if (frame < 0 || frame >= m_frames.size())
        return nothing;
    return m_frames.at(frame).result;
}

void MainWindow::showPoint(int index, const QPoint &pixel, bool pixelValid)
{
    // The camera half. Available from the moment an image is on screen, which
    // is before any correlation exists and is when the question it answers --
    // is this exposed properly, does the speckle here carry contrast -- is
    // actually being asked.
    QVector<ReadoutLine> camera;
    if (m_viewport->hasImage()) {
        const QVector<double> values =
            pixelValid ? m_viewport->sampleImageAt(pixel.x(), pixel.y())
                       : QVector<double>();
        camera = pixelReadoutLines(
            pixelReading(m_viewport->record(), pixel.x(), pixel.y(), values),
            m_viewport->record());
    }

    if (camera.isEmpty() && !m_hasResult) {
        m_point->clear();
        return;
    }
    m_point->showReading(camera, m_hasResult ? pointReadout(m_result, index)
                                             : PointReadout(),
                         m_hasResult, m_pinned);
}

void MainWindow::onFieldPointHovered(const QPointF &imagePixel, bool insideImage)
{
    m_hoveredPixel = imagePixel.toPoint();
    m_hoveredPixelValid = insideImage;

    // A pinned reading is not disturbed by the pointer. That is the whole
    // point of pinning: a readout that follows the pointer cannot be read and
    // written down at the same time, because looking away erases it.
    if (m_pinned)
        return;

    if (!insideImage) {
        showPoint(-1, imagePixel.toPoint(), false);
        return;
    }
    showPoint(m_rightShown ? -1
                           : pointNearestTo(m_result, float(imagePixel.x()),
                                            float(imagePixel.y())),
              imagePixel.toPoint(), true);
}

void MainWindow::onFieldPointPicked(const QPointF &imagePixel)
{
    // ⚑ Pinning needs an IMAGE, not a result. The camera reading is worth
    // holding still for exactly the same reason a measured one is, and a click
    // that did nothing until a correlation had been run would be a gesture the
    // panel invites and the window refuses.
    if (!m_viewport->hasImage())
        return;

    const QPoint pixel = imagePixel.toPoint();
    const int index = m_hasResult && !m_rightShown ? pointNearestTo(m_result, float(imagePixel.x()),
                                                   float(imagePixel.y()))
                                  : -1;

    // Clicking the pinned reading again releases it; clicking elsewhere moves
    // the pin there.
    //
    // ⚑ FOUND BY DRIVING THE APPLICATION, not by a test. Asking "is this the
    // pinned POINT" alone made every click release the pin while no field
    // existed: with nothing measured both indices are -1, so any two pixels
    // compared equal and clicks merely toggled the same reading on and off.
    // The pixel is what identifies a camera reading; the point index only means
    // anything once there is a field for it to index into.
    const bool sameReading =
        pixel == m_pinnedPixel || (m_hasResult && index >= 0 && index == m_pinnedPoint);
    if (m_pinned && sameReading) {
        m_pinned = false;
        m_pinnedPoint = -1;
        showPoint(index, pixel, true);
        return;
    }

    m_pinned = true;
    m_pinnedPixel = pixel;
    m_pinnedPoint = index;
    showPoint(index, pixel, true);
}

void MainWindow::displayFrame(int frame)
{
    if (frame < 0 || frame >= m_frames.size())
        return;

    // Whether this is a DIFFERENT frame, asked before m_displayedFrame moves.
    // Re-displaying the frame already on screen happens for reasons that have
    // nothing to do with the reading -- the project tree re-selecting the same
    // node, a run finishing on the frame already shown -- and throwing the
    // pinned point away then would erase a reading nobody asked to erase.
    const bool frameChanged = frame != m_displayedFrame;

    m_displayedFrame = frame;
    m_result = m_frames.at(frame).result;
    m_hasResult = m_result.converged > 0;
    leaveRightImage();

    if (m_hasResult)
        m_viewport->showField(m_result);
    else
        m_viewport->clearField();
    // After it: a run of the other kind changes the map on screen.
    updateProfileContext();

    // ⚑ The pin is an index into the result that WAS displayed. Carried across
    // a frame change it would keep reading, in the same authoritative panel, a
    // different point of a different frame.
    if (frameChanged) {
        m_pinnedPoint = -1;
        m_pinned = false;
        showPoint(-1, m_hoveredPixel, m_hoveredPixelValid);
    }

    updateActionStates();
}

void MainWindow::showSelectedImage()
{
    const QList<QTreeWidgetItem *> selected = m_projectTree->selectedItems();
    if (selected.isEmpty())
        return;

    // Corners are placed against the pixels on screen. Changing which image is
    // on screen mid-boundary would leave the ones already placed referring to a
    // picture the user is no longer looking at, so the mode ends here. A mark's
    // two ends no less.
    m_viewport->cancelRoiDrawing();
    m_viewport->cancelExtensometerPlacement();

    const QTreeWidgetItem *item = selected.first();
    const int kind = item->data(0, kRecordKindRole).toInt();

    if (kind == RecordKind::Reference) {
        displayRecord(m_referenceRecord);
    } else if (kind == RecordKind::Target) {
        const int index = item->data(0, kRecordIndexRole).toInt();
        if (index >= 0 && index < m_targetRecords.size())
            displayRecord(m_targetRecords.at(index));
    } else if (kind == RecordKind::RightReference) {
        showRightImage(m_rightReference);
    } else if (kind == RecordKind::RightTarget) {
        const int index = item->data(0, kRecordIndexRole).toInt();
        if (index >= 0 && index < m_rightTargets.size())
            showRightImage(m_rightTargets.at(index));
    } else if (kind == RecordKind::StatePhoto) {
        const int state = item->data(0, kStateRole).toInt(), index = item->data(0, kRecordIndexRole).toInt();
        if (state < m_states.size() && index < m_states.at(state).photos.size()) {
            const QString path = m_states.at(state).photos.at(index).filePath;
            ImageRecord record;
            if (const int side = sideOf(path); side >= 0)
                showSide(side);
            else if (decodeImage(path, record) != nullptr)
                showRightImage(record);
            else
                log(tr("%1 could not be read.").arg(path));
        }
    } else if (kind == RecordKind::SideRow) {
        showSide(item->data(0, kRecordIndexRole).toInt());
    } else if (kind == RecordKind::Frame) {
        // A measured frame of the sequence. Picking it puts that frame's field
        // on screen: a sequence nobody can step through measured itself for
        // nothing.
        displayFrame(item->data(0, kRecordIndexRole).toInt());
    }
    // Anything else (ROIs, results) has no record to show; leave the panel on
    // whatever it was showing rather than blanking it for a non-image node.
    if (carriedCamera())
        updateCarriedCamera();      // whether what is picked can be another side
}

// ---------------------------------------------------------------------------
// Region of interest
// ---------------------------------------------------------------------------

// A field belongs to the region it was measured over. Once that region is
// replaced, leaving the field on screen underneath a different boundary invites
// reading the two together, which is a claim about points that were never
// measured inside it. It is dropped rather than annotated: there is no export
// yet, so nothing is lost that a re-run does not reproduce.
void MainWindow::discardStaleResult(const QString &why)
{
    if (!m_hasResult && m_frames.isEmpty())
        return;

    // ⚑ The list with it: a frame still in it could be picked, and its field came back under the new region.
    m_frames.clear();
    showFrameRows();
    updatePlot();
    m_displayedFrame = -1;
    m_hasResult = false;
    m_result = CorrelationResult();
    m_viewport->clearField();
    m_pinnedPoint = -1;
    m_pinned = false;
    // Not clear(): the image is still on screen, so what the camera recorded
    // is still readable. Only the measurement is gone.
    showPoint(-1, m_hoveredPixel, m_hoveredPixelValid);
    m_resultsItem->setText(0, tr("Results - none"));
    m_resultsItem->setToolTip(0, QString());
    log(!why.isEmpty() ? why
                       : tr("Previous displacement field discarded - it was measured over a "
                            "different region, and showing it beside this one would invite "
                            "reading them as the same measurement."));
}

void MainWindow::showRoiInProject()
{
    // Every route that changes the region passes through here, so the estimate
    // follows the region without each of those routes having to remember to
    // refresh it. The masking note too: whether there are cuts to mask is a
    // property of the region.
    updateSpeckleQuality();
    updateMaskingNote();
    // And the switch's note, which says what the alignment is fitted on.
    if (m_separateSessions && m_reanchorUnavailable) {
        updateReferenceUpdateControls();
        updateSectionSummaries();
    }

    if (!m_roi.hasShapes() && !m_roi.knownLength.isValid()) {
        m_roiItem->setText(0, tr("Region of interest - none (whole image)"));
        m_roiItem->setToolTip(0, QString());
        qDeleteAll(m_roiItem->takeChildren());
        m_viewport->clearRoi();
        return;
    }

    const QRect box = m_roi.bounds();
    // ⚑ The tree says the corners can be dragged, because nothing else does.
    // The handles look grabbable and the cursor changes over one, but a reader
    // has to be over a corner already to learn that, and a capability nobody
    // has a reason to look for is one this project treats as absent.
    //
    // ⚑ AND IT HAS TO FIT. Written as one line it did not: at the dock's own
    // width the item elided to "Region of interest - drawn by hand, 4 corn...",
    // so the sentence that carries the whole affordance was the half thrown
    // away, and the comment above was asserting something the screen did not
    // do. Found by driving the application and looking at it, which is the only
    // thing that can find it -- the text is present in the item either way, so
    // no test of the item's text can see the panel eat it.
    //
    // So the facts go on the parent, short enough to survive, and the rest on
    // children of their own. They are expanded below rather than left folded,
    // for the reason the Analysis panel folds nothing that acts: a hint nobody
    // can see is a hint nobody has.
    int shapes = 0;
    int grounds = 0;
    for (const RegionShape &shape : m_roi.shapes) {
        if (shape.isValid())
            (shape.isGround() ? grounds : shapes)++;
    }
    // Ground is listed here, numbered with the rest, but is no part of what is
    // measured: with nothing added the whole image is, and the line says so.
    QString summary = !m_roi.isValid() ? tr("Region of interest - none (whole image)")
                      : (shapes == 1 ? tr("Region of interest - 1 shape, %1")
                                     : tr("Region of interest - %1 shapes, %2").arg(shapes))
                            .arg(m_roi.originText());
    if (grounds > 0)
        summary += grounds == 1 ? tr(", 1 ground") : tr(", %1 ground").arg(grounds);
    if (m_roi.knownLength.isValid())
        summary += tr(", known length");
    m_roiItem->setText(0, summary);
    const bool groundInUse = groundHasAUse();

    qDeleteAll(m_roiItem->takeChildren());
    // ⚑ THE SHAPES, NUMBERED IN THE ORDER THEY APPLY. Order decides what a
    // shape drawn over another does (core/Roi.h), so it is shown rather than
    // being a rule a reader has to know. Each line can be selected, which is
    // what Remove Shape acts on.
    for (int i = 0; i < m_roi.shapes.size(); i++) {
        const RegionShape &shape = m_roi.shapes.at(i);
        if (!shape.isValid())
            continue;
        auto *line = new QTreeWidgetItem(m_roiItem);
        line->setData(0, kShapeRole, i);
        if (shape.isGround()) {
            // ⚑ Whether it is in use is on the line itself, and FIRST: ground
            // marked while the switch is off does nothing and must not look as
            // if it did, and at the dock's width the end of a line is the part
            // that is elided. The reason is a short line of its own below.
            line->setText(0, groundInUse
                                 ? tr("%1. %2").arg(i + 1).arg(shape.describe())
                                 : tr("%1. not used: %2").arg(i + 1).arg(shape.describe()));
            line->setToolTip(0, twoCameras() ? tr("Ground: stood still through the test. It tells where the two cameras "
                                                  "stand at every moment, if they were moved. Not measured.")
                                : tr("Ground: did not move between the sessions. A target "
                                   "from a separate session is aligned on it. Not "
                                   "measured, and not part of the region's order."));
            continue;
        }
        line->setText(0, tr("%1. %2").arg(i + 1).arg(shape.describe()));
        line->setToolTip(0, shape.isCut()
                                ? tr("Cut: removes what it covers from everything before it")
                                : tr("Added: everything it covers is measured, unless a later cut "
                                     "removes it"));
    }
    // ⚑ EVERY GESTURE THE REGION ANSWERS TO, in words, because none of them is
    // visible on the image itself. The handles look grabbable once the pointer
    // is over one and the cursor changes, but a reader has no reason to try an
    // edge or a right-click, and a capability nobody has a reason to look for
    // is one this project treats as absent.
    if (m_roi.hasGround() && !groundInUse) {
        auto *line = new QTreeWidgetItem(m_roiItem);
        line->setText(0, tr("Ground unused: separate sessions off"));
        line->setToolTip(0, markGroundUnavailableNote());
    }
    // ⚑ Ground drawn over the region measured is said while it is drawn, not
    // only in the report afterwards: it is taken as stationary and measured as
    // moving, which is right only for a stretch of bench measured on purpose.
    if (m_roi.hasGround() && groundInUse) {
        const GroundOverlap overlap = groundInsideRegion(m_roi);
        // Ground too small to hold the alignment's subsets: refused after the
        // fact otherwise, with nothing on screen to predict it. Found by
        // screenshot, drawing ground narrower than one subset.
        if (twoCameras() && m_referenceRecord.width > 0 && m_subsetRadius) {
            const QSize image(m_referenceRecord.width, m_referenceRecord.height);
            const int fits = int(groundPlaces(m_roi, m_subsetRadius->value(), image).size());
            if (fits < kMinGroundSubsets) {
                auto *line = new QTreeWidgetItem(m_roiItem);
                line->setText(0, tr("Ground fits %1 of %2 subsets needed").arg(fits).arg(kMinGroundSubsets));
                line->setToolTip(0, tooFewGroundSubsetsNote(fits, m_subsetRadius->value()));
                line->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
            }
        } else if (m_referenceRecord.width > 0 && m_subsetRadius && m_gridStep) {
            const QSize image(m_referenceRecord.width, m_referenceRecord.height);
            const QRect fitBounds = groundOf(m_roi).bounds().intersected(QRect(QPoint(0, 0), image));
            const int radius = m_subsetRadius->value();
            const int fits = groundSubsetCount(m_roi, radius,
                                               alignmentStep(m_gridStep->value(), fitBounds), image);
            // Code markers are correlated with a subset that fits on them, so
            // ground of nothing else serves as well.
            const CodeMarkers none;
            const CodeMarkers &markers = fits < kMinGroundSubsets ? referenceMarkers() : none;
            const QVector<CodeMarker> standing =
                markersOnGround(markers, markers, groundOf(m_roi)).reference;
            if (markersCanAlign(standing)) {
                auto *line = new QTreeWidgetItem(m_roiItem);
                line->setText(0, tr("Aligns on code markers %1").arg(markerNumbers(standing)));
                line->setToolTip(0, tr("The ground itself has no room for the run's own "
                                       "subsets, so the target is aligned on the markers "
                                       "standing on it that it shows as well."));
            } else if (fits < kMinGroundSubsets) {
                auto *line = new QTreeWidgetItem(m_roiItem);
                line->setText(0, tr("Ground fits %1 of %2 subsets needed")
                                     .arg(fits).arg(kMinGroundSubsets));
                line->setToolTip(0, tooFewGroundSubsetsNote(fits, radius));
                line->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
            }
        }
        if (overlap.insideRegion > 0) {
            auto *line = new QTreeWidgetItem(m_roiItem);
            line->setText(0, tr("Ground inside region: %1 px").arg(overlap.insideRegion));
            line->setToolTip(0, groundOverlapNote());
            line->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
        }
    }
    // The known length, not numbered: it is not a shape and has no place in
    // the order. Whether it is used comes first on the line, as for ground,
    // and why not on a line of its own.
    if (m_roi.knownLength.isValid()) {
        const bool aligned = acrossSessions() && !m_roi.hasGround();
        const bool used = aligned || mmPerPixel(m_roi.knownLength) > 0.0;
        auto *line = new QTreeWidgetItem(m_roiItem);
        line->setText(0, used ? m_roi.knownLength.describe()
                              : tr("not used: %1").arg(m_roi.knownLength.describe()));
        line->setToolTip(0, tr("With a real length given, it gives the exported field a "
                               "scale. Between separate sessions, where no ground is "
                               "marked, a target takes its camera scale from it. %1 "
                               "takes it off.").arg(removeKnownLengthLabel()));
        const int inside = knownLengthEndsInsideRegion(m_roi);
        if (aligned && inside > 0) {
            auto *warn = new QTreeWidgetItem(m_roiItem);
            warn->setText(0, inside == 1 ? tr("Known length: an end is in the region")
                                         : tr("Known length: both ends are in the region"));
            warn->setToolTip(0, knownLengthInsideNote());
            warn->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
        }
        if (!used) {
            auto *why = new QTreeWidgetItem(m_roiItem);
            why->setText(0, acrossSessions()
                                ? tr("Known length unused: the ground gives the scale")
                                : tr("Known length unused: no real length given"));
            why->setToolTip(0, acrossSessions()
                                   ? tr("Ground measures the camera's scale itself, from "
                                        "far more of the picture than two points.")
                                   : tr("Type its real length under Scale and landmarks in "
                                        "the Analysis panel."));
        }
    }
    QStringList gestures;
    if (m_roi.hasShapes())
        gestures << tr("Drag a corner to move it");
    // Ground does not move with the region (core/Roi.h), so with nothing but
    // ground there is no region to drag.
    if (m_roi.isValid())
        gestures << tr("Drag inside it to move the whole region");
    if (m_roi.hasShapes()) {
        gestures << tr("Double-click a polygon edge to add a corner")
                 << tr("Right-click a polygon corner to take it out")
                 << tr("Select a shape above, then Analysis > Remove Shape");
    }
    for (const QString &gesture : gestures) {
        auto *line = new QTreeWidgetItem(m_roiItem);
        line->setText(0, gesture);
    }
    if (m_roi.isValid()) {
        auto *extent = new QTreeWidgetItem(m_roiItem);
        extent->setText(0, tr("%1 x %2 px box").arg(box.width()).arg(box.height()));
    }
    m_roiItem->setExpanded(true);

    // What the region does NOT do sits beside it rather than in a manual. Both
    // sentences are easy to assume wrongly, and assuming either one wrongly
    // changes how the resulting field should be read.
    QStringList notes;
    notes << (m_roi.isValid() ? tr("%1, %2 x %3 px box. Drag a corner to adjust it.")
                                    .arg(summary).arg(box.width()).arg(box.height())
                              : tr("%1. Drag a corner to adjust it.").arg(summary));
    notes << regionSummary(m_roi);
    if (m_roi.hasGround())
        notes << groundSummary(m_roi);
    if (m_roi.knownLength.isValid())
        notes << m_roi.knownLength.describe();
    notes << tr("Selects the point centres that get measured. Each subset still "
                "reaches up to its radius beyond the boundary, so pixels just "
                "outside it contribute to the points near its edge.");
    if (!m_roi.limitation.isEmpty())
        notes << m_roi.limitation;
    m_roiItem->setToolTip(0, notes.join(QStringLiteral("\n\n")));

    m_viewport->showRoi(m_roi);
}

void MainWindow::onRoiDrawn(const RegionOfInterest &roi)
{
    if (m_workerThread) {       // a drag that began before the run did
        m_viewport->showRoi(m_roi);
        return;
    }
    discardStaleResult();
    m_roi = roi;
    showRoiInProject();

    const QRect box = m_roi.bounds();
    log(tr("Region of interest adjusted - %1, bounding box "
           "%2×%3 px at (%4, %5). Point centres are taken inside it; each "
           "subset still reaches up to its radius beyond it.")
            .arg(regionSummary(m_roi))
            .arg(box.width())
            .arg(box.height())
            .arg(box.left())
            .arg(box.top()));
    statusBar()->showMessage(tr("Region of interest defined"), 4000);
    updateActionStates();
}

void MainWindow::detectRoi()
{
    if (!m_referenceRecord.isValid())
        return;

    // The proposal is made from the REFERENCE image whatever is on screen: the
    // region applies to the reference's pixel grid, and detecting from a
    // deformed target would propose a boundary around a shape that has already
    // moved.
    // The detector runs on this thread, so the window is unresponsive while it
    // works -- half a second on a small image, longer on a large one. The
    // message and the cursor are therefore flushed to screen BEFORE the work
    // starts; set and then blocked on, they would only appear once it finished,
    // which is the one moment they are no longer wanted. The action is disabled
    // across that flush so the pending events cannot start a second pass.
    m_actAutoRoi->setEnabled(false);
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(tr("Looking for the speckled region…"));
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    const RoiDetection detection =
        detectSpeckleRegion(m_referenceRecord.filePath);

    QGuiApplication::restoreOverrideCursor();
    updateActionStates();

    if (!detection.found) {
        log(tr("Auto-detect found no region: %1").arg(detection.reason));
        statusBar()->showMessage(tr("No region detected"), 6000);
        QMessageBox::information(this, tr("No region detected"),
                                 detection.reason);
        return;
    }

    discardStaleResult();
    // The detector proposes the region measured; ground marked by hand is not
    // part of that proposal, and stays.
    m_roi = withMeasuredShapesReplaced(m_roi, detection.roi);
    showRoiInProject();

    const QRect box = m_roi.bounds();
    log(tr("Region of interest detected in %1 s - %2, bounding box "
           "%3×%4 px at (%5, %6), from %7.")
            .arg(detection.secondsElapsed, 0, 'f', 1)
            .arg(regionSummary(m_roi))
            .arg(box.width())
            .arg(box.height())
            .arg(box.left())
            .arg(box.top())
            .arg(m_referenceRecord.fileName));
    // The detector's own limitation travels with the proposal into the log,
    // where the run that used it is also recorded -- not only into a tooltip
    // that the record of this session will not keep.
    log(tr("  %1").arg(m_roi.limitation));
    statusBar()->showMessage(
        tr("Region detected - check it, and redraw it by hand if it is wrong"),
        8000);
    updateActionStates();
}

void MainWindow::clearRoi()
{
    if (!m_roi.hasShapes() && !m_roi.knownLength.marked)
        return;

    discardStaleResult();
    const bool hadGround = m_roi.hasGround() || m_roi.knownLength.marked;
    const bool hadScale = mmPerPixel(m_roi.knownLength) > 0.0;
    m_roi = RegionOfInterest();
    showRoiInProject();
    log(hadGround ? tr("Region of interest and what was marked for separate sessions "
                       "cleared - the next run measures the whole image.")
                  : tr("Region of interest cleared - the next run measures the whole image."));
    if (hadScale)
        log(tr("  The known length and the scale it gave went with it."));
    statusBar()->showMessage(tr("Region of interest cleared"), 4000);
    updateActionStates();
}

void MainWindow::runCorrelation()
{
    if (m_workerThread)
        return;  // already running

    // Which targets can be measured, in which order, and why the rest cannot.
    // Worked out by core/Sequence.h rather than here, so the same judgement is
    // testable without a window.
    const bool two = twoCameras();
    SequencePlan plan;
    TwoCameraPlan pairs;
    const bool carried = carriedCamera();
    CarriedPlan around;
    if (carried) {
        around = carriedPlan();
        for (int state : around.order)
            plan.order << state - 1;        // the first state is nobody's target
        for (auto it = around.skipped.cbegin(); it != around.skipped.cend(); ++it)
            plan.skipped.insert(it.key() - 1, it.value());
    } else if (two) {
        pairs = twoCameraPlan();
        plan.order = pairs.order;
        plan.skipped = pairs.skipped;
    } else {
        plan = planSequence(m_referenceRecord, m_targetRecords, acrossSessions());
    }

    if (plan.isEmpty()) {
        QMessageBox::warning(
            this, tr("Nothing to correlate"),
            carried ? around.refusal
            : two ? pairs.refusal
            : m_targetRecords.isEmpty()
                ? tr("No target image has been imported. Correlation compares "
                     "the same pixel grid before and after deformation.")
                : tr("None of the %1 imported target images can be correlated "
                     "against the reference. The log lists the reason for each.")
                      .arg(m_targetRecords.size()));
        for (auto it = plan.skipped.constBegin(); it != plan.skipped.constEnd(); ++it) {
            log(tr("  %1 cannot be measured: %2")
                    .arg(m_targetRecords.at(it.key()).fileName, it.value()));
        }
        return;
    }

    const CorrelationSettings settings = carriedCamera() ? carriedCameraSettings(currentSettings())
                                         : inSpace() ? twoCameraSettings(currentSettings()) : currentSettings();
    if (!settings.isAvailable()) {
        QMessageBox::warning(this, tr("Settings not available"),
                             settings.unavailableReason());
        return;
    }

    if (!carried && settings.photographsPerVisit > 1 && momentsOf(plan.order).isEmpty()) {
        QMessageBox::warning(this, tr("Nothing to correlate"),
                             photographsPerVisitNote(settings.photographsPerVisit, int(m_targetRecords.size())));
        return;
    }

    // Which targets were used is part of the result. Named in full, in frame
    // order, because a sequence that quietly measured a different set than the
    // one on screen would be unattributable.
    QStringList targetPaths;
    QStringList frameNames;
    for (int index : plan.order) {
        targetPaths << m_targetRecords.at(index).filePath;
        frameNames << m_targetRecords.at(index).fileName;
    }

    log(targetPaths.size() == 1
            ? tr("Correlating %1 against %2 - %3, %4, subset radius %5 px, "
                 "grid step %6 px, %7")
                  .arg(m_referenceRecord.fileName, frameNames.first(),
                       solverDisplayName(settings.solver), shapeOrderName(settings.shapeOrder))
                  .arg(settings.subsetRadius)
                  .arg(settings.gridStep)
                  .arg(m_roi.isValid() ? tr("inside the region of interest (%1)")
                                             .arg(m_roi.originText())
                                       : tr("whole image"))
            : tr("Correlating a %1 frame sequence against %2 - %3, %4, subset "
                 "radius %5 px, grid step %6 px, %7")
                  .arg(targetPaths.size())
                  .arg(m_referenceRecord.fileName, solverDisplayName(settings.solver),
                       shapeOrderName(settings.shapeOrder))
                  .arg(settings.subsetRadius)
                  .arg(settings.gridStep)
                  .arg(m_roi.isValid() ? tr("inside the region of interest (%1)")
                                             .arg(m_roi.originText())
                                       : tr("whole image")));

    const QVector<Side> sides = allSides();
    QStringList rightPaths;
    if (two) {
        log(tr("  With two cameras, %1, and the right camera's reference %2.")
                .arg(QFileInfo(m_camerasPath).fileName(), m_rightReference.fileName));
        for (int i = 0; i < pairs.order.size(); i++) {
            const ImageRecord &right = m_rightTargets.at(pairs.partner.at(i));
            rightPaths << right.filePath;
            log(tr("  %1 with %2").arg(frameNames.at(i), right.fileName));
        }
    }

    if (carried) {
        log(tr("  With one camera carried around and board %1. The first state, %2, has %3 photographs.")
                .arg(m_board.id, m_states.first().name).arg(m_states.first().photos.size()));
        log(tr("  %1").arg(carriedCameraLimitation()));
        for (int k = 0; sides.size() > 1 && k < sides.size(); k++) {
            log(tr("  Side %1 of %2 is seen on %3. Region: %4.").arg(k + 1).arg(sides.size())
                    .arg(sides.at(k).reference.fileName, sides.at(k).roi.isValid() ? regionSummary(sides.at(k).roi) : tr("none, the whole picture")));
        }
    }

    if (carried && sides.size() > 1)
        ;       // said for each
    else if (!m_roi.isValid())
        log(tr("  %1").arg(wholeImageMeasuredNote()));
    else
        log(tr("  Region: %1.").arg(regionSummary(m_roi)));
    log(tr("  %1").arg(displacementResolutionNote(settings.subsetRadius)));

    if (targetPaths.size() > 1) {
        // ⚑ Said out loud, because a sequence that stops correlating halfway
        // through looks exactly like a specimen that stopped deforming.
        log(tr("  Frame order: %1").arg(frameNames.join(QStringLiteral(", "))));
        if (settings.photographsPerVisit > 1)
            log(tr("  %1 photographs of each visit. %2").arg(settings.photographsPerVisit)
                    .arg(photographsPerVisitNote(settings.photographsPerVisit, int(m_targetRecords.size()))));
        log(tr("  Every frame is measured against %1, never against the frame "
               "before it, so the displacements are directly comparable - and "
               "correlation degrades as the specimen moves away from where it "
               "started.")
                .arg(m_referenceRecord.fileName));
    }

    // Named rather than passed over: a run that measured 9 of 12 imported
    // frames has to say which three it left out and why.
    for (auto it = plan.skipped.constBegin(); it != plan.skipped.constEnd(); ++it) {
        log(tr("  Skipping %1: %2")
                .arg(m_targetRecords.at(it.key()).fileName, it.value()));
    }

    if (settings.strainEnabled) {
        log(tr("  Strain: %1, fitted over a %2 px subregion, at least %3 points, "
               "excluding anything correlating below %4")
                .arg(strainMeasureName(settings.strainMeasure))
                .arg(settings.strainRadius, 0, 'g', 4)
                .arg(settings.strainMinPoints)
                .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2));
        const QString advice = settings.strainWarning();
        if (!advice.isEmpty())
            log(tr("  %1").arg(advice));
        log(tr("  %1").arg(strainResolutionNote(settings.strainRadius,
                                                settings.gridStep,
                                                settings.subsetRadius,
                                                settings.strainMinPoints)));
    } else {
        log(tr("  Strain: not fitted."));
    }

    m_hasResult = false;
    m_displayedFrame = -1;
    m_frames.clear();
    for (Side &side : m_sides)
        side.frames.clear();
    m_viewport->clearField();
    showFrameRows();

    // Provenance captured here, per frame, from the very values handed to the
    // runner. Read back from the panel at export time it would state, with a
    // SHA-256 beside it, a configuration that never measured anything.
    m_plannedFrames.clear();
    m_visit.clear();
    m_visitPhotos.clear();
    m_referenceVisit.clear();
    m_referenceVisitPhotos.clear();
    for (int index : plan.order) {
        FieldProvenance provenance;
        provenance.reference = m_referenceRecord;
        provenance.target = m_targetRecords.at(index);
        provenance.settings = settings;
        if (two) {
            provenance.rightReference = m_rightReference;
            provenance.rightTarget = m_rightTargets.at(pairs.partnerOf(index));
            provenance.calibrationPath = m_camerasPath;
            provenance.calibrationSha256 = m_camerasSha256;
        }
        if (carried) {
            provenance.referencePhotographs = m_states.first().photos;
            provenance.photographs = m_states.at(index + 1).photos;
            provenance.boardPath = m_boardPath;
            provenance.boardSha256 = m_boardSha256;
            provenance.checkLengthX = m_boardLengthX->value();
            provenance.checkLengthY = m_boardLengthY->value();
        }
        provenance.frame = int(m_plannedFrames.size()) + 1;
        provenance.imagePlace = index + 1;
        provenance.applicationVersion = QStringLiteral(SURVIEW_VERSION);
        provenance.enginePin = QStringLiteral(SURVIEW_OPENCORR_PIN);
        m_plannedFrames.append(provenance);
    }

    m_workerThread = new QThread(this);
    OneCameraJob job;
    QVector<CarriedRunner::Side> round;
    if (carried) {
        job.board = m_board;
        job.checkLengthX = m_boardLengthX->value();
        job.checkLengthY = m_boardLengthY->value();
        job.states << m_states.first().paths();
        for (int state : around.order)
            job.states << m_states.at(state).paths();
        for (int k = 0; k < sides.size(); k++) {
            const ImageRecord &picture = sides.at(k).reference;
            round.append({around.sidePhotos.at(k), QSize(picture.width, picture.height), sides.at(k).roi});
        }
    }
    m_runner = carried ? new CarriedRunner(settings, round, job)
               : two ? new StereoRunner(settings, m_roi, m_cameras, m_referenceRecord.filePath,
                                      m_rightReference.filePath, targetPaths, rightPaths)
                   : new SequenceRunner(settings, m_roi, m_referenceRecord.filePath,
                                        targetPaths, currentReferencePolicy());
    m_runner->moveToThread(m_workerThread);

    connect(m_workerThread, &QThread::started, m_runner, &SequenceRunner::run);
    connect(m_runner, &SequenceRunner::frameProgress, this,
            &MainWindow::onFrameProgress);
    connect(m_runner, &SequenceRunner::frameFinished, this,
            &MainWindow::onFrameFinished);
    connect(m_runner, &SequenceRunner::finished, this,
            &MainWindow::onSequenceFinished);
    connect(m_runner, &SequenceRunner::referenceReanchored, this,
            [this](int frame, int pointsLost) {
                // Never silent: after this, every later frame is compared
                // against a different picture, and a reader who does not know
                // that cannot judge the numbers.
                log(tr("  Frame %1: too little of the field was still tracking, "
                       "so the reference re-anchored to %2.%3")
                        .arg(frame + 1)
                        .arg(frame < m_plannedFrames.size()
                                 ? m_plannedFrames.at(frame).target.fileName
                                 : QString())
                        .arg(pointsLost > 0
                                 ? tr(" %1 point(s) could not be measured on that "
                                      "frame and are lost for the rest of the run.")
                                       .arg(pointsLost)
                                 : QString()));
            });

    connect(m_runner, &SequenceRunner::failed, this,
            &MainWindow::onCorrelationFailed);

    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->show();
    m_stageLabel->setText(targetPaths.size() == 1
                              ? tr("Correlating")
                              : tr("Correlating %1 frames").arg(targetPaths.size()));

    m_workerThread->start();
    updateActionStates();
}

void MainWindow::stopCorrelation()
{
    if (!m_runner)
        return;
    // The engine cannot be interrupted mid-call, so this takes effect at the
    // next chunk boundary rather than instantly. Whatever was measured before
    // that point is kept and reported as partial, and on a sequence the frames
    // already finished are kept in full.
    log(tr("Stop requested - finishing the current block."));
    m_runner->cancel();
    m_actStop->setEnabled(false);
}

void MainWindow::onFrameProgress(int frame, int frameCount, int done, int total,
                                 const QString &stage)
{
    if (total <= 0 || frameCount <= 0)
        return;

    // Across the whole sequence, not restarted per frame: a bar that runs to
    // the end twelve times says nothing about how long is left.
    const double withinFrame = double(done) / double(total);
    m_progress->setValue(int(100.0 * (frame + withinFrame) / frameCount));

    // A stage of one step (aligning two sessions) is not a count of points,
    // and "0 of 1 points" read as a run that had found one point to measure.
    // Two cameras report how far along they are, not points.
    const QString where = total == 1 || qobject_cast<StereoRunner *>(m_runner) || qobject_cast<CarriedRunner *>(m_runner) ? stage
                                     : tr("%1 - %2 of %3 points").arg(stage).arg(done).arg(total);
    statusBar()->showMessage(
        frameCount == 1 ? where
                        : tr("Frame %1 of %2, %3").arg(frame + 1).arg(frameCount).arg(where));
}

void MainWindow::logFrameResult(int frame, QString name, const CorrelationResult &result)
{
    const double share =
        result.total() > 0 ? 100.0 * result.converged / result.total() : 0.0;
    if (result.twoCameras.sides > 1)
        name += tr(", side %1").arg(result.twoCameras.side + 1);

    log(result.cancelled
            ? tr("Frame %1 (%2) stopped after %3 s - %4 of %5 points solved (%6%)")
                  .arg(frame + 1)
                  .arg(name)
                  .arg(result.secondsElapsed, 0, 'f', 1)
                  .arg(result.converged)
                  .arg(result.total())
                  .arg(share, 0, 'f', 1)
            : tr("Frame %1 (%2) finished in %3 s - %4 of %5 points solved (%6%)")
                  .arg(frame + 1)
                  .arg(name)
                  .arg(result.secondsElapsed, 0, 'f', 1)
                  .arg(result.converged)
                  .arg(result.total())
                  .arg(share, 0, 'f', 1));

    if (result.restrictedToRoi) {
        log(tr("  those %1 points are the ones inside the region of interest, "
               "not the whole image")
                .arg(result.total()));
    }

    // Every failure reason the engine gave, each with its own count. A single
    // "N failed" would hide that "subset out of bounds" and "did not converge"
    // call for different responses.
    for (auto it = result.failuresByReason.constBegin();
         it != result.failuresByReason.constEnd(); ++it) {
        log(tr("  %1 point(s): %2").arg(it.value()).arg(it.key()));
    }

    // Whether subsets beside a cut were left out, and what that cost; or, with
    // masking off, how many points correlated over a cut (core/Masking.h).
    for (const QString &line : visitReport(result) + maskingReport(result) + changedPatternReport(result))
        log(QStringLiteral("  ") + line);

    for (const QString &line : twoCameraReport(result))
        log(QStringLiteral("  ") + line);

    // How a target from a separate session was aligned, on what, and what that
    // could not measure (core/SessionAlignment.h). Nothing for an ordinary run.
    for (const QString &line : alignmentReport(result.alignment))
        log(QStringLiteral("  ") + line);

    // What the second pass repaired. Stated whenever it ran, including when it
    // repaired nothing: a run with the pass off and a run with the pass on that
    // found nothing produce identical fields, and they mean different things.
    if (result.recoveryRequested) {
        if (result.recoveredPoints > 0) {
            log(tr("  %1 of those points were measured on the second pass, "
                   "from a displacement fitted to their reliable neighbours "
                   "and then solved again (%2 round(s)). Each carries its own "
                   "correlation and is marked as recovered.")
                    .arg(result.recoveredPoints)
                    .arg(result.recoveryRounds));
        } else {
            log(tr("  The second pass at poorly correlated points recovered "
                   "none of them."));
        }
        if (result.stillUnrecovered > 0) {
            log(tr("  %1 point(s) are still unmeasured or poorly correlated "
                   "after it.")
                    .arg(result.stillUnrecovered));
        }
    }

    // How far the field can be trusted, as its own line rather than folded into
    // the solved count: "1025 of 1092 solved" says how much was measured, not
    // how well.
    if (result.noiseFloorMeasured > 0) {
        double lowest = 0.0;
        double typical = 0.0;
        noiseFloorSpread(result, lowest, typical);
        log(tr("  Noise floor %1 to %2 px for 95 per cent of measured points, "
               "against an estimated %3 gray levels of noise in the reference "
               "image. A lower bound on error, not a total error bar.")
                .arg(lowest, 0, 'g', 3)
                .arg(typical, 0, 'g', 3)
                .arg(result.referenceNoise, 0, 'g', 3));
        // In pixels of one photograph, which with two cameras is not the
        // movement; their report gives the floor in mm.
        const QString context = result.twoCameras.used ? QString() : noiseFloorAgainstMovement(result);
        if (!context.isEmpty())
            log(tr("  %1").arg(context));
    }
    double typical = 0.0, highest = 0.0, times = 0.0;
    if (expectedErrorSpread(result, typical, highest, times)) {
        // with two cameras their own report gives the movement's, in mm
        if (!result.twoCameras.used)
            log(tr("  Expected error %1 px for the middle one of the measured points, under %2 px for 95 per cent.")
                .arg(typical, 0, 'g', 2).arg(highest, 0, 'g', 2));
        // Not with one camera carried around: seen from the side, a pattern always differs that much.
        if (times >= kNotNoiseAbove && !result.twoCameras.carried) {
            log(tr("  That is %1 times what image noise would give: the pattern itself changed since the reference, or it "
                   "moved in ways a subset cannot follow. Show \"%2\" to see where.")
                    .arg(times, 0, 'f', 0)
                    .arg(fieldChannelName(result.twoCameras.used ? FieldChannel::MovementExpectedError
                                                                 : FieldChannel::ExpectedError)));
        }
    }
    if (result.conditioningUnusable > 0) {
        log(tr("  %1 solved point(s) had a correlation cost too flat to probe, "
               "so their match conditioning could not be established. Treat "
               "those points with caution.")
                .arg(result.conditioningUnusable));
    }
    if (result.mostlyClipped > 0) {
        // Said among the solved, because that is where it misleads: these
        // converged, and read as measurements.
        log(tr("  %1 solved point(s) have more than half their subset at the "
               "darkest or brightest value the reference image holds, where the "
               "camera recorded nothing, so their answers rest on little or no "
               "pattern. Show \"%2\" to see where they are.")
                .arg(result.mostlyClipped)
                .arg(fieldChannelName(FieldChannel::ClippedShare)));
    }

    if (result.strainRequested) {
        log(tr("  Strain fitted at %1 of the %2 solved points (%3, %4 px "
               "subregion)")
                .arg(result.strainFitted)
                .arg(result.converged)
                .arg(strainMeasureName(result.strainMeasure))
                .arg(result.strainRadius, 0, 'g', 4));
        double middle = 0.0, most = 0.0;
        if (strainErrorSpread(result, middle, most)) {
            const QString lost = flatteningReport(result);
            log(tr("  Expected error of strain %1 for the middle one of them, under %2 for 95 per cent. Strain that "
                   "changes within the subregion is flattened by the fit, and that is not in it.")
                    .arg(middle, 0, 'g', 2).arg(most, 0, 'g', 2)
                + (lost.isEmpty() ? QString() : QLatin1Char(' ') + lost));
        }
        if (result.belowStrainFloor > 0) {
            log(tr("  %1 solved point(s) correlated below %2 and were left out "
                   "of every fit they fell inside")
                    .arg(result.belowStrainFloor)
                    .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2));
        }
        if (result.strainFitted == 0) {
            log(tr("  No point had enough well-correlated neighbours inside its "
                   "subregion. Widen the subregion, lower the minimum, or "
                   "improve the correlation."));
        }
    }
}

void MainWindow::onFrameFinished(int frame, const CorrelationResult &result)
{
    if (frame < 0 || frame >= m_plannedFrames.size())
        return;

    MeasuredFrame arrived;
    arrived.result = result;
    arrived.provenance = m_plannedFrames.at(frame);
    if (const int side = result.twoCameras.side; result.twoCameras.carried && side != m_side) {
        // Of a side that is not on screen: kept with it.
        arrived.provenance.reference = m_sides.at(side).reference;
        m_sides[side].frames.append(arrived);
        logFrameResult(frame, arrived.provenance.target.fileName, result);
        return;
    }
    if (arrived.provenance.settings.photographsPerVisit > 1)
        gatherVisit(frame, result);
    else
        keepFrame(arrived);
}

void MainWindow::gatherVisit(int frame, const CorrelationResult &result)
{
    const int per = m_plannedFrames.at(frame).settings.photographsPerVisit;
    const auto visitAt = [&](int which) { return visitOf(m_plannedFrames.at(which).imagePlace, per); };
    log(tr("%1: %2 of %3 points solved in %4 s").arg(m_plannedFrames.at(frame).target.fileName)
            .arg(result.converged).arg(result.total()).arg(result.secondsElapsed, 0, 'f', 1));
    if (result.cancelled)
        return;         // and what there is of its visit is no visit
    m_visit.append(result);
    m_visitPhotos.append(frame);
    if (frame + 1 < m_plannedFrames.size() && visitAt(frame + 1) == visitAt(frame))
        return;

    const QVector<CorrelationResult> photographs = std::exchange(m_visit, {});
    const QVector<int> places = std::exchange(m_visitPhotos, {});
    if (visitAt(frame) == 0) {
        m_referenceVisit = photographs;
        m_referenceVisitPhotos = places;
        return;
    }
    MeasuredFrame arrived;
    arrived.result = combineVisit(photographs, m_referenceVisit);
    FieldProvenance &from = arrived.provenance;
    from = m_plannedFrames.at(places.first());
    from.frame = int(m_frames.size()) + 1;
    from.imagePlace = visitAt(frame);
    const bool two = from.rightTarget.isValid();
    from.referencePhotographs = {from.reference};
    if (two)
        from.rightReferencePhotographs = {from.rightReference};
    for (const auto &[which, left, right] : {std::tuple(&std::as_const(m_referenceVisitPhotos), &from.referencePhotographs, &from.rightReferencePhotographs),
                                             std::tuple(&places, &from.photographs, &from.rightPhotographs)}) {
        for (int one : *which) {
            left->append(m_plannedFrames.at(one).target);
            if (two)
                right->append(m_plannedFrames.at(one).rightTarget);
        }
    }
    keepFrame(arrived);
}

void MainWindow::keepFrame(const MeasuredFrame &arrived)
{
    m_frames.append(arrived);
    logFrameResult(int(m_frames.size()) - 1, arrived.provenance.target.fileName, arrived.result);

    // Fed as each frame lands rather than at the end of the run: a twelve-frame
    // sequence is minutes long, and a curve nobody can watch building is a
    // curve withheld for no reason. This is the same rule the results list and
    // the field display already keep.
    updatePlot();

    // Listed as it arrives, so a long sequence fills in rather than staying
    // empty until the end.
    addFrameRow(int(m_frames.size()) - 1);

    // The newest frame goes on screen as it lands, so a sequence can be watched
    // rather than waited for.
    displayFrame(int(m_frames.size()) - 1);
}

void MainWindow::showFrameRows()
{
    const QSignalBlocker blocked(m_projectTree);    // a row that goes must not choose what is shown next
    qDeleteAll(m_resultsItem->takeChildren());
    for (int frame = 0; frame < m_frames.size(); frame++)
        addFrameRow(frame);
    m_resultsItem->setText(0, m_frames.isEmpty()       ? tr("Results - none")
                              : m_frames.size() == 1 ? tr("Results - 1 frame measured")
                                                     : tr("Results - %1 frames measured").arg(m_frames.size()));
}

// Each entry carries the frame it measured and enough of the answer to choose
// between them without opening each one.
void MainWindow::addFrameRow(int frame)
{
    const CorrelationResult &result = m_frames.at(frame).result;
    const QString target = m_frames.at(frame).provenance.target.fileName;
    double lowest = 0.0;
    double highest = 0.0;
    const bool measured =
        fieldValueRange(result, firstFieldChannel(result.twoCameras.used), lowest, highest);

    auto *item = new QTreeWidgetItem(m_resultsItem);
    item->setData(0, kRecordKindRole, RecordKind::Frame);
    item->setData(0, kRecordIndexRole, frame);
    const QString summary =
        measured ? tr("Frame %1: %2 - %3 of %4 points, %5 to %6 %7")
                       .arg(frame + 1)
                       .arg(target)
                       .arg(result.converged)
                       .arg(result.total())
                       .arg(lowest, 0, 'f', 2)
                       .arg(highest, 0, 'f', 2)
                       .arg(result.twoCameras.used ? tr("mm") : tr("px"))
                 : tr("Frame %1: %2 - nothing could be solved")
                       .arg(frame + 1)
                       .arg(target);
    item->setText(0, summary);
    item->setToolTip(0, summary);
    m_resultsItem->setExpanded(true);
}

KnownAnswer MainWindow::knownAnswerForDisplayedFrame() const
{
    // An answer in pixels of one picture says nothing about a movement in space.
    if (!m_hasResult || m_result.twoCameras.used || m_displayedFrame < 0 || m_displayedFrame >= m_frames.size())
        return {};
    return knownAnswerFor(m_frames[m_displayedFrame].provenance.target.filePath);
}

void MainWindow::showSurface()
{
    if (!m_surface)
        m_surface = new SurfaceWindow(this);
    m_surface->show();
    updateSurface();
    m_surface->raise();
    m_surface->activateWindow();
}

void MainWindow::updateFlip()
{
    if (!m_flipWindow || !m_flipWindow->isVisible())
        return;
    if (!m_hasResult || m_result.twoCameras.carried || m_displayedFrame < 0 || m_displayedFrame >= m_frames.size()) {
        m_flipWindow->clear();
        return;
    }
    const FieldProvenance &made = m_frames.at(m_displayedFrame).provenance;
    m_flipWindow->showPair(made.reference.filePath, made.target.filePath,
                           tr("Frame %1, %2").arg(m_displayedFrame + 1).arg(made.target.fileName),
                           m_result.alignment);
}

void MainWindow::showRelief()
{
    if (!m_relief)
        m_relief = new ReliefWindow(this);
    m_relief->show();
    updateRelief();
    m_relief->raise();
    m_relief->activateWindow();
}

void MainWindow::updateRelief()
{
    if (!m_relief || !m_relief->isVisible())
        return;
    if (!m_hasResult || m_displayedFrame < 0 || m_displayedFrame >= m_frames.size()) {
        m_relief->clear();
        return;
    }
    m_relief->showFrame(m_result, m_viewport->fieldChannel(),
                        tr("Frame %1, %2").arg(m_displayedFrame + 1).arg(m_frames.at(m_displayedFrame).provenance.target.fileName));
}

void MainWindow::updateSurface()
{
    updateFlip();
    updateRelief();
    if (!m_surface || !m_surface->isVisible())
        return;
    if (!m_hasResult || !m_result.twoCameras.used || m_displayedFrame < 0 || m_displayedFrame >= m_frames.size()) {
        m_surface->clear();
        return;
    }
    QVector<SurfaceWindow::Side> shown;
    for (const Side &side : allSides())
        if (m_displayedFrame < side.frames.size())
            shown.append({side.frames.at(m_displayedFrame).result, side.frames.at(m_displayedFrame).provenance.reference.filePath});
    m_surface->showFrame(shown, m_viewport->fieldChannel(),
                         tr("Frame %1, %2").arg(m_displayedFrame + 1).arg(m_frames.at(m_displayedFrame).provenance.target.fileName));
}

void MainWindow::compareWithKnownAnswer()
{
    const KnownAnswer answer = knownAnswerForDisplayedFrame();
    if (!answer.valid || !m_hasResult)
        return;

    if (!m_comparison)
        m_comparison = new ComparisonWindow(this);
    m_comparison->compare(m_result, answer, m_referenceRecord.filePath,
                          m_frames[m_displayedFrame].provenance.target.fileName);
    log(tr("Comparing frame %1 with the answer %2 states for it.")
            .arg(m_displayedFrame + 1)
            .arg(answer.frameFile));
}

void MainWindow::onSequenceFinished(int framesMeasured, bool cancelled)
{
    int planned = int(m_plannedFrames.size());
    if (planned > 0 && m_plannedFrames.first().settings.photographsPerVisit > 1) {
        const int per = m_plannedFrames.first().settings.photographsPerVisit;
        QSet<int> visits;
        for (const FieldProvenance &one : std::as_const(m_plannedFrames))
            visits.insert(visitOf(one.imagePlace, per));
        visits.remove(0);
        planned = int(visits.size());
        framesMeasured = int(m_frames.size());
    }

    m_resultsItem->setText(0,
        framesMeasured == 0
            ? tr("Results - none")
            : (cancelled
                   ? tr("Results - %1 of %2 frames measured before stopping")
                         .arg(framesMeasured)
                         .arg(planned)
                   : (framesMeasured == 1
                          ? tr("Results - 1 frame measured")
                          : tr("Results - %1 frames measured").arg(framesMeasured))));
    m_resultsItem->setToolTip(0, m_resultsItem->text(0));

    if (planned > 1) {
        log(cancelled ? tr("Sequence stopped after %1 of %2 frames.")
                            .arg(framesMeasured)
                            .arg(planned)
                      : tr("Sequence finished - %1 frames measured.")
                            .arg(framesMeasured));
    }

    if (m_hasResult && m_result.twoCameras.used)
        log(tr("Analysis > Show the Surface in 3D turns it, to look at it from any side."));

    // ⚑ Said in the log, where the run reports, rather than left for someone to
    // notice that a menu entry has become available. The examples state an
    // exact answer and nothing on screen ever mentioned it; a reader who does
    // not know it is there cannot go and look for it.
    const KnownAnswer answer = knownAnswerForDisplayedFrame();
    if (answer.valid) {
        log(tr("This example states its own exact answer for %1. Analysis > "
               "Compare with the Known Answer puts the measured field, that "
               "answer and the difference between them side by side.")
                .arg(answer.frameFile));
    }

    m_stageLabel->setText(framesMeasured > 0 ? tr("Field measured")
                                             : tr("No result"));
    statusBar()->showMessage(
        framesMeasured > 0
            ? (planned == 1 ? tr("%1 points solved").arg(m_result.converged)
                            : tr("%1 frames measured").arg(framesMeasured))
            : tr("No point could be solved"),
        6000);

    if (framesMeasured > 0 && !m_hasResult && !cancelled) {
        QMessageBox::warning(
            this, tr("No result"),
            tr("The engine solved none of the %1 points. The log lists the "
               "reason it gave for each.")
                .arg(m_result.total()));
    }

    tearDownWorker();
}

void MainWindow::tearDownWorker()
{
    m_progress->hide();
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
        m_workerThread->deleteLater();
        m_workerThread = nullptr;
    }
    if (m_runner) {
        m_runner->deleteLater();
        m_runner = nullptr;
    }
    updateActionStates();
}

void MainWindow::onCorrelationFailed(const QString &reason)
{
    log(tr("Correlation failed: %1").arg(reason));
    QMessageBox::warning(this, tr("Correlation failed"), reason);
    m_stageLabel->setText(tr("Correlation failed"));
    // The last progress line describes work that has stopped.
    statusBar()->clearMessage();
    tearDownWorker();
}

void MainWindow::exportField()
{
    // Suggested from the images the field came from, so a folder of exports
    // stays attributable without anyone having to name them carefully.
    const QString suggested =
        QFileInfo(m_referenceRecord.filePath).absolutePath() + QLatin1Char('/')
        + QFileInfo(m_referenceRecord.fileName).completeBaseName()
        + (m_frames.size() > 1 ? QStringLiteral("_field.pvd") : QStringLiteral("_field.vtu"));

    // A sequence is asked for by the name of its .pvd, the one file that stands
    // for the whole of it, so the dialog's own question about replacing a file
    // is asked about a series that is really there.
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export measured field"), suggested,
        m_frames.size() > 1 ? tr("ParaView series, one .vtu per frame (*.pvd)")
                            : tr("VTK unstructured grid (*.vtu)"));
    if (path.isEmpty())
        return;

    exportFieldTo(path);
}

void MainWindow::exportFieldCsv()
{
    const QString suggested =
        QFileInfo(m_referenceRecord.filePath).absolutePath() + QLatin1Char('/')
        + QFileInfo(m_referenceRecord.fileName).completeBaseName()
        + QStringLiteral("_field.csv");

    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export measured field as a table"), suggested,
        tr("Comma-separated values (*.csv)"));
    if (path.isEmpty())
        return;

    exportFieldCsvTo(path);
}

bool MainWindow::exportFieldTo(const QString &path)
{
    return exportFrames(path, FieldFormat::Vtu);
}

bool MainWindow::exportFieldCsvTo(const QString &path)
{
    return exportFrames(path, FieldFormat::Csv);
}

bool MainWindow::exportFrames(const QString &path, FieldFormat format)
{
    if (m_frames.isEmpty()) {
        QMessageBox::warning(this, tr("Nothing to export"),
                             tr("Run a correlation first: there is no measured "
                                "field to write."));
        return false;
    }
    const QVector<Side> sides = allSides();
    // ⚑ By what was measured, not by the sides that are listed: they stay when the camera is no longer carried around.
    if (sides.size() < 2 || !m_frames.first().result.twoCameras.carried)
        return exportSide(path, format, sides.at(m_side), {});
    // Each side whole, in files of its own. What is opened under the name that was chosen is all of them as one.
    const QFileInfo chosen(path);
    QVector<Side> measured;
    for (int k = 0; k < sides.size(); k++) {
        if (sides.at(k).frames.isEmpty()) {
            log(tr("Side %1 was left out of the export: it has not been measured with its region as it is now.").arg(k + 1));
            continue;
        }
        const QString own = QStringLiteral("%1/%2_side%3.%4").arg(chosen.absolutePath(), chosen.completeBaseName()).arg(k + 1).arg(chosen.suffix());
        if (!exportSide(own, format, sides.at(k), {}))
            return false;
        measured.append(sides.at(k));
    }
    return format == FieldFormat::Csv || exportSide(path, format, measured.first(), measured);
}

bool MainWindow::exportSide(const QString &path, FieldFormat format, const Side &side, const QVector<Side> &together)
{
    const QVector<MeasuredFrame> &frames = side.frames;
    const QFileInfo chosen(path);
    const QString folder = chosen.absolutePath();
    const QString stem = chosen.completeBaseName();
    const QString extension = format == FieldFormat::Vtu
                                  ? QStringLiteral(".vtu")
                                  : QStringLiteral(".csv");

    // The time of each frame, from what the panel says now: it is a fact about
    // the images, and one given after the run is as good as one given before.
    FrameTimes times;
    FrameForces forces;
    measuredTimesAndForces(times, forces);

    // The scale and landmarks marked now, unless the reference has been changed
    // since the run: they would then describe another picture.
    const bool marked = hasScale() || !side.landmarks.isEmpty();
    const bool marksApply = marked && frames.first().provenance.reference.sha256 == side.reference.sha256;
    if (marked && !marksApply) {
        log(tr("The scale and landmarks were left out of the export: they are marked on %1, "
               "and this field was measured on %2.")
                .arg(side.reference.fileName,
                     frames.first().provenance.reference.fileName));
    }

    const auto sidesAt = [&together](int frame) {
        QVector<CorrelationResult> results;
        for (const Side &one : together)
            if (frame < one.frames.size())
                results.append(one.frames.at(frame).result);
        return results;
    };
    if (!together.isEmpty())
        log(tr("All sides together, in the first side's axes:"));

    QStringList written;
    for (int frame = 0; frame < frames.size(); frame++) {
        FieldProvenance provenance = frames.at(frame).provenance;
        provenance.time = times.frames.at(frame);
        provenance.timeSource = times.source;
        provenance.timeStatement = times.statement;
        provenance.force = forces.frames.at(frame);
        provenance.referenceForce = forces.reference;
        provenance.forceSourceKey = forces.sourceKey;
        provenance.forceJoinKey = forces.joinKey;
        provenance.forceRecord = forces.record;
        provenance.forceStatement = forces.statement;
        if (marksApply) {
            if (!frames.at(frame).result.twoCameras.used) {
                provenance.scale = side.roi.knownLength;
                provenance.markerScale = currentMarkerScale();
            }
            provenance.landmarks = side.landmarks;
        }

        // ⚑ One file per frame, NUMBERED AND PADDED. A single file holding the
        // last frame would silently discard everything the sequence was run
        // for, and ParaView groups a numbered series into a time series by the
        // names alone -- unpadded, frame 10 would sort before frame 2 and the
        // animation would play out of order, which is the same trap the frame
        // ordering itself had to solve. Numbered from 1, so a file and the run
        // log call the same frame by the same number.
        const QString framePath =
            frames.size() == 1
                ? folder + QLatin1Char('/') + stem + extension
                : folder + QLatin1Char('/') + stem
                      + QStringLiteral("_%1").arg(frame + 1, 4, 10, QLatin1Char('0'))
                      + extension;

        const QString refusal =
            !together.isEmpty() ? writeSidesVtu(framePath, sidesAt(frame), provenance)
            : format == FieldFormat::Vtu
                ? writeFieldVtu(framePath, frames.at(frame).result, provenance)
                : writeFieldCsv(framePath, frames.at(frame).result, provenance);
        if (!refusal.isEmpty()) {
            // Stopped at the first failure rather than pressing on: whatever
            // stopped this frame stops the rest, and the files already written
            // are named so the user knows exactly how far it got.
            log(tr("Export failed on frame %1 of %2: %3")
                    .arg(frame + 1)
                    .arg(frames.size())
                    .arg(refusal));
            if (!written.isEmpty()) {
                log(tr("  %1 file(s) were written before that: %2")
                        .arg(written.size())
                        .arg(written.join(QStringLiteral(", "))));
            }
            QMessageBox::warning(this, tr("Export failed"), refusal);
            return false;
        }
        written << QFileInfo(framePath).fileName();
    }

    // The file that opens them as one animation. Last, so it never names a
    // frame that was not written.
    QString series;
    if (format == FieldFormat::Vtu && written.size() > 1 && (m_sides.size() == 1 || !together.isEmpty())) {
        const bool inSeconds = times.usableAsAxis();
        const QString axis =
            inSeconds ? tr("Its time axis is in seconds. %1").arg(times.statement)
            : times.source == FrameTimeSource::None
                ? tr("Its time axis is the frame number: no frame times were given.")
                : tr("Its time axis is the frame number, not seconds. %1").arg(times.problem);
        QVector<SeriesFile> files;
        for (int frame = 0; frame < written.size(); frame++) {
            files.append(SeriesFile{written.at(frame), inSeconds
                                                           ? times.frames.at(frame).seconds
                                                           : double(frame + 1)});
        }
        const QString name = stem + QStringLiteral(".pvd");
        const QString refusal = writeSeriesPvd(folder + QLatin1Char('/') + name, files, axis);
        if (!refusal.isEmpty()) {
            log(tr("Export failed on the series file: %1 The %2 frames were written.")
                    .arg(refusal).arg(written.size()));
            QMessageBox::warning(this, tr("Export failed"), refusal);
            return false;
        }
        series = tr("  %1 opens them in ParaView as one animation. %2").arg(name, axis);
    }

    // Asked for and not had by every frame: the file says it by leaving the
    // force out, which is easily missed until it is needed.
    if (forces.source != FrameForceSource::None && !forces.problem.isEmpty())
        log(tr("Exporting without a force on every frame. %1").arg(forces.problem));

    // Named in full, and in the log rather than only in a status message that
    // disappears: files written to a path chosen in a dialog that has since
    // closed are files the user cannot find again.
    if (written.size() == 1) {
        const CorrelationResult &result = frames.first().result;
        log(!together.isEmpty() ? tr("Exported them to %1").arg(folder + QLatin1Char('/') + written.first())
            : tr("Exported the measured field to %1 - %2 points, %3 of them "
               "solved%4")
                .arg(folder + QLatin1Char('/') + written.first())
                .arg(result.total())
                .arg(result.converged)
                .arg(result.hasStrain()
                         ? tr(", with strain at %1").arg(result.strainFitted)
                         : QString()));
    } else {
        log(tr("Exported %1 frames to %2, as %3 through %4")
                .arg(written.size())
                .arg(folder, written.first(), written.last()));
        if (!series.isEmpty())
            log(series);
    }

    statusBar()->showMessage(written.size() == 1
                                 ? tr("Field exported to %1").arg(written.first())
                                 : tr("%1 frames exported").arg(written.size()),
                             6000);
    return true;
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
