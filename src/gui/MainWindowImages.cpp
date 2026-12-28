#include "MainWindow.h"

#include "MainWindowRows.h"
#include "ImageViewport.h"
#include "RecordPanel.h"
#include "core/Correlation.h"
#include "core/ImageDecode.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QStatusBar>
#include <QStyle>
#include <QTreeWidget>

// The photographs and their rows in the project list. The window itself is in MainWindow.cpp.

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
