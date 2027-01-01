#include "MainWindow.h"

#include "MainWindowRows.h"
#include "CollapsibleSection.h"
#include "NoteLabel.h"
#include "ImageViewport.h"
#include "PlotPanel.h"
#include "core/CalibrationFile.h"
#include "core/StereoRunner.h"
#include "core/Defaults.h"
#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/ImageDecode.h"
#include "core/Examples.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QThread>
#include <QTreeWidget>

// Two cameras, and one carried around: photographs, calibration, board, states and sides. The window itself is in MainWindow.cpp.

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
        log(tr("Failed to load the right reference image: %1").arg(QFileInfo(path).fileName()), Tone::Problem);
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
            log(tr("Right target image could not be read: %1").arg(QFileInfo(path).fileName()), Tone::Problem);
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
                .arg(QFileInfo(photograph).fileName()), Tone::Warning);
        return false;
    }
    if (decodeImage(photograph, side.reference) == nullptr) {
        log(tr("%1 could not be read.").arg(photograph), Tone::Problem);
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
                log(tr("%1 could not be read.").arg(m_states.at(i).photos.first().filePath), Tone::Problem);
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
        item->setIcon(0, why.isEmpty() ? QIcon() : toolIcon(QStringLiteral("caution")));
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
    // Hidden without two cameras, where it has nothing to act on.
    m_camerasTurned->setVisible(two);
    m_camerasTurned->setEnabled(!m_workerThread);
    m_camerasTurnedNote->setVisible(two);
    m_camerasTurnedNote->setText(camerasTurnedNote(m_camerasTurned->isChecked(), m_roi.hasGround(), m_roi.knownLength.isValid()));
    m_camerasNote->setText(twoCamerasNote(two, plan) + (two ? QString() : QStringLiteral("\n\n") + carriedCameraNote(false, {}, {}, {})));
    m_camerasSection->setSummary(!two                     ? tr("one camera")
                                 : plan.refusal.isEmpty() ? tr("two cameras, %1%2").arg(QFileInfo(m_camerasPath).fileName(),
                                                                                              m_camerasTurned->isChecked() && !m_roi.hasGround()
                                                                                                  ? tr(", may have turned") : QString())
                                                          : tr("two cameras, not ready"));
    updateCarriedCamera();
    m_twoCameraSettingsNote->setText(carriedCamera() ? carriedCameraSettingsNote() : twoCameraSettingsNote());
    m_twoCameraSettingsNote->setVisible(inSpace());
    m_solver->setEnabled(!inSpace());
    m_shape->setEnabled(!inSpace());
    m_leaveOutChanged->setEnabled(!carriedCamera());
    m_followLight->setEnabled(!carriedCamera());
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
        item->setIcon(0, why.isEmpty() ? QIcon() : toolIcon(QStringLiteral("caution")));
        item->setData(0, kRecordKindRole, RecordKind::RightTarget);
        item->setData(0, kRecordIndexRole, i);
    }
    if (two)
        m_rightItem->setExpanded(true);
}
