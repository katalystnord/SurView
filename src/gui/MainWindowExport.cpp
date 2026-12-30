#include "MainWindow.h"

#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/Examples.h"
#include "core/PointReadout.h"
#include "core/Sequence.h"
#include "core/StrainError.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStatusBar>

// Results written to files. The window itself is in MainWindow.cpp.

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
                    .arg(refusal), Tone::Problem);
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
                    .arg(refusal).arg(written.size()), Tone::Problem);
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
