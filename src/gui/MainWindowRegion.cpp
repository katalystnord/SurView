#include "MainWindow.h"

#include "MainWindowRows.h"
#include "CollapsibleSection.h"
#include "NoteLabel.h"
#include "ImageViewport.h"
#include "core/StereoRunner.h"
#include "core/Correlation.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QGuiApplication>
#include <QHeaderView>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QThread>
#include <QTreeWidget>

// What is marked on the reference: the region, ground, a known length, landmarks and markers. The window itself is in MainWindow.cpp.

void MainWindow::cutAlongCracks()
{
    if (!m_hasResult || m_result.cracks.isEmpty())
        return;
    const QVector<CrackLine> cracks = m_result.cracks;
    const QSize picture = m_result.picture;
    // Measured whole, there is no region yet to cut from.
    if (!m_roi.isValid())
        onShapeDrawn({RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(picture.width() - 1, picture.height() - 1)}});
    const auto inRegion = regionInsideTest(m_roi);
    const auto inside = [&](int x, int y) { return QRect(QPoint(0, 0), picture).contains(x, y) && inRegion(x, y); };
    for (const CrackLine &crack : cracks)
        onShapeDrawn(cutAlong(crack, inside));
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
            .arg(knownLengthTellsApart()
                     ? tr("It tells how far apart the two cameras stand, and is taken not to have changed.")
                 : acrossSessions()
                     ? tr("Where no ground is marked, a target from a separate session takes "
                          "its camera scale from it.")
                     : tr("Type its real length under Scale and landmarks in the Analysis "
                          "panel to give the exported field a scale.")));
    if (!acrossSessions() && !knownLengthTellsApart())
        m_scaleSection->setCollapsed(false);
}

bool MainWindow::knownLengthTellsApart() const
{
    return twoCameras() && m_camerasTurned->isChecked() && !m_roi.hasGround();
}

bool MainWindow::knownLengthIsMeasuredWith() const
{
    // Only between separate sessions, or cameras that may have turned, does the run read it. As a scale it
    // describes a field and changes nothing in it, so a field measured without
    // it stays.
    return acrossSessions() || knownLengthTellsApart()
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

double MainWindow::currentMmPerPixel()
{
    const MarkerScale markers = currentMarkerScale();
    return markers.isValid() ? mmPerPixel(markers) : mmPerPixel(m_roi.knownLength);
}

void MainWindow::updateGoal()
{
    const QString note = measurementGoalNote(m_goal, m_subsetRadius->value(), inSpace() ? 0.0 : currentMmPerPixel());
    m_goalNote->setText(note);
    m_goalNote->setVisible(!note.isEmpty());
}

bool MainWindow::openGoalFrom(const QString &path)
{
    if (const QString problem = readMeasurementGoal(path, m_goal); !problem.isEmpty()) {
        QMessageBox::warning(this, tr("Open measurement goal"), problem);
        log(problem);
        return false;
    }
    m_subsetRadius->setValue(m_goal.subsetRadius);
    updateGoal();
    log(tr("%1 The subset radius is now %2 px.").arg(m_goalNote->text()).arg(m_subsetRadius->value()));
    return true;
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
    updateGoal();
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
                line->setIcon(0, toolIcon(QStringLiteral("caution")));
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
                line->setIcon(0, toolIcon(QStringLiteral("caution")));
            }
        }
        if (overlap.insideRegion > 0) {
            auto *line = new QTreeWidgetItem(m_roiItem);
            line->setText(0, tr("Ground inside region: %1 px").arg(overlap.insideRegion));
            line->setToolTip(0, groundOverlapNote());
            line->setIcon(0, toolIcon(QStringLiteral("caution")));
        }
    }
    // The known length, not numbered: it is not a shape and has no place in
    // the order. Whether it is used comes first on the line, as for ground,
    // and why not on a line of its own.
    if (m_roi.knownLength.isValid()) {
        const bool apart = knownLengthTellsApart();
        const bool aligned = (acrossSessions() && !m_roi.hasGround()) || apart;
        const bool used = aligned || mmPerPixel(m_roi.knownLength) > 0.0;
        auto *line = new QTreeWidgetItem(m_roiItem);
        line->setText(0, used ? m_roi.knownLength.describe()
                              : tr("not used: %1").arg(m_roi.knownLength.describe()));
        line->setToolTip(0, tr("With a real length given, it gives the exported field a "
                               "scale. Between separate sessions, where no ground is "
                               "marked, a target takes its camera scale from it, and two "
                               "cameras that may have turned how far apart they stand. %1 "
                               "takes it off.").arg(removeKnownLengthLabel()));
        const int inside = knownLengthEndsInsideRegion(m_roi);
        if (aligned && inside > 0) {
            auto *warn = new QTreeWidgetItem(m_roiItem);
            warn->setText(0, inside == 1 ? tr("Known length: an end is in the region")
                                         : tr("Known length: both ends are in the region"));
            warn->setToolTip(0, apart ? lengthInsideTurnedNote() : knownLengthInsideNote());
            warn->setIcon(0, toolIcon(QStringLiteral("caution")));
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
    notes << tr("Selects the point centers that get measured. Each subset still "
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
           "%2×%3 px at (%4, %5). Point centers are taken inside it; each "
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
