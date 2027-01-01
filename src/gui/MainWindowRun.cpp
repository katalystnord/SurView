#include "MainWindow.h"

#include "MainWindowRows.h"
#include "ComparisonWindow.h"
#include "FlipWindow.h"
#include "FigureWindow.h"
#include "ReliefWindow.h"
#include "SurfaceWindow.h"
#include "ImageViewport.h"
#include "PointPanel.h"
#include "core/StereoRunner.h"
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/FieldExport.h"
#include "core/FieldLayout.h"
#include "core/Examples.h"
#include "core/PointReadout.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/SpatialResolution.h"
#include "core/StrainError.h"
#include "core/StrainFit.h"

#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QSet>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QThread>
#include <QTreeWidget>

// A measurement: started, followed, reported and shown. The window itself is in MainWindow.cpp.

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
                            "reading them as the same measurement."), Tone::Warning);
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
                    .arg(m_targetRecords.at(it.key()).fileName, it.value()), Tone::Warning);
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
                .arg(m_targetRecords.at(it.key()).fileName, it.value()), Tone::Warning);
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
    updateMarkMaps();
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
    for (const QString &line : visitReport(result) + maskingReport(result) + changedPatternReport(result) + changedLightReport(result) + crackReport(result))
        log(QStringLiteral("  ") + line);

    for (const QString &line : measurementGoalReport(m_goal, result, m_plannedFrames.value(0).settings.subsetRadius, currentMmPerPixel()))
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
                   "from a displacement fitted to their reliable neighbors "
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
            log(tr("  No point had enough well-correlated neighbors inside its "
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
    stateFlattening(arrived.result, from.settings.subsetRadius, from.settings.shapeOrder);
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

void MainWindow::showFigure()
{
    if (!m_figure) {
        m_figure = new FigureWindow(this);
        connect(m_figure, &FigureWindow::returnedTo, this, &MainWindow::updateFigure);
        connect(m_figure, &FigureWindow::said, this, [this](const QString &what) { log(what, Tone::Done); });
    }
    m_figure->show();
    updateFigure();
    m_figure->raise();
    m_figure->activateWindow();
}

void MainWindow::updateFigure()
{
    if (!m_figure || !m_figure->isVisible())
        return;
    FigureContent content;
    QString name;
    if (m_hasResult && m_displayedFrame >= 0 && m_displayedFrame < m_frames.size()) {
        content = m_viewport->figure();
        content.mmPerPixel = inSpace() ? 0.0 : currentMmPerPixel();
        name = tr("frame %1").arg(m_displayedFrame + 1);
    }
    m_figure->show(content, name);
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
                        tr("Frame %1, %2").arg(m_displayedFrame + 1).arg(m_frames.at(m_displayedFrame).provenance.target.fileName), m_viewport->mapScale());
}

void MainWindow::updateSurface()
{
    updateFlip();
    updateFigure();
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
                         tr("Frame %1, %2").arg(m_displayedFrame + 1).arg(m_frames.at(m_displayedFrame).provenance.target.fileName), m_viewport->mapScale());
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
    log(tr("Correlation failed: %1").arg(reason), Tone::Problem);
    QMessageBox::warning(this, tr("Correlation failed"), reason);
    // The last progress line describes work that has stopped.
    statusBar()->clearMessage();
    tearDownWorker();
}
