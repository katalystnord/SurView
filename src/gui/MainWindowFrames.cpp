#include "MainWindow.h"

#include "CollapsibleSection.h"
#include "NoteLabel.h"
#include "MarksWindow.h"
#include "ImageViewport.h"
#include "PlotPanel.h"
#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/Examples.h"
#include "core/PointReadout.h"
#include "core/Sequence.h"

#include <QDockWidget>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimeZone>

// What a frame is besides a field: its time, its force, and the curves drawn against them. The window itself is in MainWindow.cpp.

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
            log(tr("The frames' forces could not be read: %1").arg(problem), Tone::Problem);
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

void MainWindow::updateMarkMaps()
{
    if (!m_marks)
        return;
    // ⚑ One camera carried around has no marks to hold them against.
    QHash<QString, CorrelationResult> maps;
    for (const MeasuredFrame &frame : m_frames)
        if (!carriedCamera())
            maps.insert(frame.provenance.target.filePath, frame.result);
    m_marks->setMaps(maps);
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
    updateMarkMaps();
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
               "length and was discarded."), Tone::Warning);
        return;
    }

    m_gauges.append(gauge);
    m_viewport->showExtensometers(m_gauges);
    updatePlot();
    m_plotDock->raise();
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
               "and was discarded."), Tone::Warning);
        return;
    }

    m_probe = probe;
    m_plot->setProbe(m_probe);
    updateProfileContext();
    m_plot->showProfile();
    m_plotDock->raise();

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
