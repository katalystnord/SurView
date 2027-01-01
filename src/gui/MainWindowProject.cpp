#include "MainWindow.h"

#include "VolumeWindow.h"
#include "RadiographWindow.h"
#include "MarksWindow.h"
#include "ImageViewport.h"
#include "PlotPanel.h"
#include "PointPanel.h"
#include "RecordPanel.h"
#include "SettingsWindow.h"
#include "core/Defaults.h"
#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>

// The project: new, opened, saved, and the settings a new one starts from. The window itself is in MainWindow.cpp.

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
    project.goal = m_goal;
    project.probe = first.probe;
    if (m_marks) {
        project.marks = m_marks->marks();
        project.markGauges = m_marks->gauges();
    }
    if (m_volumes)
        project.volumes = m_volumes->session();
    if (m_radiographs)
        project.radiographs = m_radiographs->session();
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
    m_followLight->setChecked(settings.followLight);
    m_perVisit->setValue(settings.photographsPerVisit);
    m_camerasTurned->setChecked(settings.camerasTurned);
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
    m_goal = MeasurementGoal();
    updateGoal();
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
    if (m_radiographs && insideToo)
        m_radiographs->setSession({});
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
        log(loaded.failure, Tone::Problem);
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
    m_goal = loaded.project.goal;
    updateGoal();
    if (!loaded.project.marks.isEmpty())
        marksWindow()->setMarks(loaded.project.marks, loaded.project.markGauges);
    if (!loaded.project.volumes.isEmpty())
        volumeWindow()->setSession(loaded.project.volumes);
    if (!loaded.project.radiographs.isEmpty())
        radiographWindow()->setSession(loaded.project.radiographs);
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
        log(tr("  A scan or radiograph is not where it was: %1. It stays in the list, and is measured when it is back.").arg(away));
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
        log(refusal, Tone::Problem);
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
