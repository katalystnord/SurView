#include "gui/RadiographWindow.h"

#include "gui/NoteLabel.h"
#include "gui/PanelScrollArea.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
enum Column { Name, Time, Force, Strain, Columns };
constexpr int kLeft = 64, kRight = 24, kTop = 30, kBottom = 12;
}

StretchView::StretchView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(280, 260);
    setAccessibleName(tr("Stretch along the specimen"));
}

void StretchView::show(const RadiographReading &reading, int slices, double least, double most)
{
    m_reading = reading;
    m_pieces = stretchAlong(reading);
    m_slices = slices;
    m_least = std::min(0.0, least);
    m_most = std::max(0.0, most);
    if (m_most - m_least < 1e-5)
        m_most = m_least + 1e-5;
    update();
}

void StretchView::clear()
{
    m_pieces.clear();
    update();
}

double StretchView::rowOf(double slice) const { return kTop + (height() - kTop - kBottom) * slice / std::max(1, m_slices); }
double StretchView::columnOf(double strain) const { return kLeft + (width() - kLeft - kRight) * (strain - m_least) / (m_most - m_least); }

void StretchView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    p.setPen(palette().color(QPalette::Text));
    if (m_pieces.isEmpty()) {
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Once measured, how much each piece of the specimen stretched is shown here."));
        return;
    }
    // the piece the strain is told for
    p.fillRect(QRectF(QPointF(kLeft, rowOf(m_reading.from)), QPointF(width() - kRight, rowOf(m_reading.to))), palette().alternateBase());
    p.drawText(QRectF(0, 4, width(), kTop - 6), Qt::AlignCenter, tr("Strain of each piece, %; slices of the scan on the left"));
    QColor bar = palette().color(QPalette::Highlight);
    const double zero = columnOf(0);
    for (const StretchPiece &piece : m_pieces) {
        const QRectF where = QRectF(QPointF(zero, rowOf(piece.from) + 1), QPointF(columnOf(piece.strain), rowOf(piece.to) - 1)).normalized();
        p.fillRect(where, bar);
        const QString text = QString::number(100 * piece.strain, 'f', 2);
        const double wide = p.fontMetrics().horizontalAdvance(text) + 8;
        // in the bar where it fits, and beside it where not
        const bool in = where.width() > wide;
        p.setPen(palette().color(in ? QPalette::HighlightedText : QPalette::Text));
        const double left = in ? where.right() - wide : where.right();
        p.drawText(QRectF(left, where.top(), wide, where.height()), Qt::AlignCenter, text);
        p.setPen(palette().color(QPalette::Text));
        p.drawText(QRectF(0, where.top() - 9, kLeft - 6, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(piece.from, 'f', 0));
    }
    p.drawText(QRectF(0, rowOf(m_pieces.last().to) - 9, kLeft - 6, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(m_pieces.last().to, 'f', 0));
    p.drawLine(QPointF(zero, kTop), QPointF(zero, height() - kBottom));
}

RadiographWindow::RadiographWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
    setWindowTitle(tr("Strain from Two Radiographs"));
    resize(1120, 800);
    auto *whole = new QVBoxLayout(this);
    auto *split = new QSplitter;
    whole->addWidget(split);
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    auto *intro = new NoteLabel;
    intro->setText(tr("For long tests in a CT scanner. Scan the specimen once. At every later visit take two radiographs, about 90 degrees apart, "
                      "always in the same two directions and with the source, detector and lens where they were."));
    column->addWidget(intro);

    const auto button = [this](const QString &text, auto slot) {
        auto *b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };
    const QString shots = tr("Zeiss radiographs (*.txrm *.xrm);;All files (*)");

    auto *first = new QGroupBox(tr("1. The scan"));
    auto *firstColumn = new QVBoxLayout(first);
    m_openScan = button(tr("Open Scan…"), [this] {
        openScan(QFileDialog::getOpenFileNames(this, tr("Open Scan"), QString(),
                                               tr("Volumes (*.tif *.tiff *.emd *.nrrd *.nhdr *.nii *.gz *.dcm *.bin);;All files (*)")));
    });
    firstColumn->addWidget(m_openScan, 0, Qt::AlignLeft);
    m_scanNote = new NoteLabel;
    firstColumn->addWidget(m_scanNote);
    m_openOwn = button(tr("Its Own Radiographs…"), [this, shots] {
        openOwn(QFileDialog::getOpenFileName(this, tr("The Radiographs the Scan Was Made From"), QString(), shots));
    });
    firstColumn->addWidget(m_openOwn, 0, Qt::AlignLeft);
    m_ownNote = new NoteLabel;
    firstColumn->addWidget(m_ownNote);
    column->addWidget(first);

    auto *later = new QGroupBox(tr("2. The visits"));
    auto *laterColumn = new QVBoxLayout(later);
    auto *row = new QHBoxLayout;
    m_add = button(tr("Add Visits…"), [this, shots] { addVisits(QFileDialog::getOpenFileNames(this, tr("Add Visits"), QString(), shots)); });
    m_add->setToolTip(tr("A file with both radiographs of a visit in it, as many as you like; or the two files of one visit"));
    row->addWidget(m_add);
    m_remove = button(tr("Remove Visit"), &RadiographWindow::removeVisit);
    row->addWidget(m_remove);
    row->addStretch(1);
    auto *unitLabel = new QLabel(tr("Time in"));
    row->addWidget(unitLabel);
    m_timeUnit = new QComboBox;
    m_timeUnit->addItem(tr("seconds"), 1.0);
    m_timeUnit->addItem(tr("minutes"), 60.0);
    m_timeUnit->addItem(tr("hours"), 3600.0);
    m_timeUnit->addItem(tr("days"), 86400.0);
    m_timeUnit->setCurrentIndex(3);
    m_timeUnit->setFocusPolicy(Qt::StrongFocus);
    unitLabel->setBuddy(m_timeUnit);
    connect(m_timeUnit, &QComboBox::currentIndexChanged, this, &RadiographWindow::fill);
    row->addWidget(m_timeUnit);
    laterColumn->addLayout(row);
    m_list = new QTableWidget(0, Columns);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_list->horizontalHeader()->setSectionResizeMode(Name, QHeaderView::Stretch);
    m_list->setMinimumHeight(170);
    connect(m_list, &QTableWidget::currentCellChanged, this, [this](int at) {
        if (m_filling)
            return;
        m_chosen = at;
        showChosen();
    });
    connect(m_list, &QTableWidget::cellChanged, this, &RadiographWindow::cellChanged);
    laterColumn->addWidget(m_list, 1);
    m_visitNote = new NoteLabel;
    laterColumn->addWidget(m_visitNote);
    column->addWidget(later, 1);

    auto *run = new QGroupBox(tr("3. Measure"));
    auto *runColumn = new QVBoxLayout(run);
    m_choices = new QWidget;
    auto *form = new QFormLayout(m_choices);
    form->setContentsMargins(0, 0, 0, 0);
    const auto changed = [this] {
        if (m_filling)
            return;
        dropResult();
        fill();
    };
    m_voxel = new QDoubleSpinBox;
    m_voxel->setRange(0, 10000);
    m_voxel->setDecimals(4);
    m_voxel->setSuffix(tr(" µm"));
    m_voxel->setSpecialValueText(tr("As the radiographs"));
    m_voxel->setToolTip(tr("How large a voxel of the scan is. Scanners make them as large as a radiograph's pixel is at the specimen, unless told otherwise"));
    connect(m_voxel, &QDoubleSpinBox::valueChanged, this, changed);
    form->addRow(tr("Voxel size"), m_voxel);
    m_nodes = new QSpinBox;
    m_nodes->setRange(4, 40);
    m_nodes->setValue(RadiographSettings().heights);
    m_nodes->setToolTip(tr("Movement is found at this many heights. More show an uneven stretch better and are noisier; 9 suits creep"));
    connect(m_nodes, &QSpinBox::valueChanged, this, changed);
    form->addRow(tr("Heights"), m_nodes);
    for (auto [box, label] : {std::pair{&m_from, tr("Strain from slice")}, {&m_to, tr("to slice")}}) {
        *box = new QSpinBox;
        (*box)->setRange(0, 1000000);
        (*box)->setSpecialValueText(tr("Automatic"));
        (*box)->setToolTip(tr("The piece of the specimen strain is told for, in slices of the scan. Automatic: all but the ends"));
        connect(*box, &QSpinBox::valueChanged, this, changed);
        form->addRow(label, *box);
    }
    for (QAbstractSpinBox *box : m_choices->findChildren<QAbstractSpinBox *>())
        box->setFocusPolicy(Qt::StrongFocus);
    runColumn->addWidget(m_choices);
    m_plan = new NoteLabel;
    runColumn->addWidget(m_plan);
    auto *buttons = new QHBoxLayout;
    m_measure = button(tr("Measure"), &RadiographWindow::measure);
    buttons->addWidget(m_measure);
    m_stopButton = button(tr("Stop"), [this] { m_stop = true; });
    buttons->addWidget(m_stopButton);
    buttons->addStretch(1);
    m_save = button(tr("Save Table (.csv)…"), [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Table"), QStringLiteral("radiograph_strain.csv"), tr("Tables (*.csv)"));
        if (!path.isEmpty())
            save(path);
    });
    buttons->addWidget(m_save);
    runColumn->addLayout(buttons);
    m_stage = new QLabel;
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    runColumn->addWidget(m_stage);
    runColumn->addWidget(m_progress);
    m_stage->hide();
    m_progress->hide();
    column->addWidget(run);
    auto *scroll = new PanelScrollArea;
    scroll->setWidget(panel);
    split->addWidget(scroll);

    auto *right = new QWidget;
    auto *rightColumn = new QVBoxLayout(right);
    m_shownName = new QLabel;
    rightColumn->addWidget(m_shownName);
    m_view = new StretchView;
    rightColumn->addWidget(m_view, 3);
    m_heights = new QTableWidget(0, 5);
    m_heights->setHorizontalHeaderLabels({tr("Slice"), tr("Moved along, mm"), tr("x, mm"), tr("y, mm"), tr("Wider, %")});
    m_heights->verticalHeader()->hide();
    m_heights->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_heights->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    rightColumn->addWidget(m_heights, 2);
    m_report = new NoteLabel;
    // In an area of its own: a year of visits makes a report taller than the screen, and the window with it.
    auto *reportArea = new PanelScrollArea;
    auto *reportPanel = new QWidget;
    auto *reportColumn = new QVBoxLayout(reportPanel);
    reportColumn->addWidget(m_report);
    reportColumn->addStretch(1);
    reportArea->setWidget(reportPanel);
    reportArea->setMinimumHeight(170);
    rightColumn->addWidget(reportArea, 2);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({500, 620});
    fill();
}

RadiographWindow::~RadiographWindow()
{
    // The worker uses this window's members until it ends.
    m_stop = true;
    if (m_worker)
        m_worker->wait();
}

double RadiographWindow::timeUnit() const { return m_timeUnit->currentData().toDouble(); }

RadiographSeriesSettings RadiographWindow::settings() const
{
    RadiographSeriesSettings s;
    s.one.heights = m_nodes->value();
    s.one.from = m_from->value();
    s.one.to = m_to->value();
    s.voxelUm = m_voxel->value();
    return s;
}

void RadiographWindow::work(const QString &stage, std::function<void()> inBackground, std::function<void()> then)
{
    m_stop = false;
    m_worker = QThread::create(std::move(inBackground));
    m_worker->setParent(this);
    connect(m_worker, &QThread::finished, this, [this, then] {
        m_worker->deleteLater();
        m_worker = nullptr;
        m_stage->hide();
        m_progress->hide();
        then();
        fill();
        emit finished();
    });
    m_stage->setText(stage);
    m_progress->setRange(0, 0);
    m_stage->show();
    m_progress->show();
    fill();
    m_worker->start();
}

void RadiographWindow::readScan(const QStringList &files, const QString &knownHash)
{
    struct Read { Volume volume; QString why; };
    auto read = std::make_shared<Read>();
    work(tr("Reading %1…").arg(QFileInfo(files.first()).fileName()), [read, files] { read->volume = Volume::read(files, &read->why); },
         [this, read, knownHash] {
             if (read->volume.isValid() && !knownHash.isEmpty() && read->volume.record().sha256 != knownHash)
                 read->why = tr("The scan %1 is not the file it was when the project was saved. Open it again to measure what it is now.").arg(m_record.name);
             if (!read->why.isEmpty() || !read->volume.isValid()) {
                 m_scanTrouble = read->why;
                 emit said(read->why);
                 return;
             }
             dropResult();
             m_scanTrouble.clear();
             m_scan = read->volume;
             m_record = m_scan.record();
             if (knownHash.isEmpty())
                 emit said(tr("Opened %1 as the scan: %2, SHA-256 %3.").arg(m_record.name, m_record.describe(), m_record.sha256));
         });
}

void RadiographWindow::openScan(const QStringList &files)
{
    if (!isBusy() && !files.isEmpty())
        readScan(files, {});
}

void RadiographWindow::openOwn(const QString &file)
{
    if (isBusy() || file.isEmpty())
        return;
    dropResult();
    m_own = radiographOwn(file);
    emit said(m_own.problem.isEmpty() ? tr("The scan's own radiographs: %1, %2 of them.").arg(file).arg(m_own.count)
                                      : tr("%1: %2").arg(file, m_own.problem));
    fill();
}

void RadiographWindow::addVisits(const QStringList &files)
{
    if (isBusy() || files.isEmpty())
        return;
    QString why;
    QVector<RadiographPair> added = radiographVisits(files, &why);
    std::stable_sort(added.begin(), added.end(), [](const RadiographPair &a, const RadiographPair &b) { return a.places[0].taken < b.places[0].taken; });
    if (!added.isEmpty())
        dropResult();
    for (RadiographPair &visit : added) {
        // ⚑ by one clock, the scanner's: from the scan's first radiograph
        if (m_own.began.isValid() && visit.places[0].taken.isValid())
            visit.seconds = double(m_own.began.msecsTo(visit.places[0].taken)) / 1000;
        m_visits << visit;
        emit said(tr("Added visit %1: %2, at %3 and %4 degrees.").arg(m_visits.size()).arg(visit.name()).arg(visit.places[0].angle, 0, 'f', 1)
                      .arg(visit.places[1].angle, 0, 'f', 1));
    }
    if (!added.isEmpty())
        m_chosen = int(m_visits.size()) - 1;
    if (!why.isEmpty())
        emit said(why);
    fill();
    m_visitNote->setText(why);
    emit curvesChanged();
}

void RadiographWindow::removeVisit()
{
    if (isBusy() || m_chosen < 0 || m_chosen >= m_visits.size())
        return;
    dropResult();
    m_visits.removeAt(m_chosen);
    m_chosen = std::min(m_chosen, int(m_visits.size()) - 1);
    fill();
    emit curvesChanged();
}

void RadiographWindow::dropResult()
{
    if (m_result.visits.isEmpty() && m_result.trouble.isEmpty())
        return;
    m_result = {};
    emit curvesChanged();
}

QVector<Series> RadiographWindow::curves() const
{
    return m_result.visits.isEmpty() ? QVector<Series>() : QVector<Series>{radiographCurve(m_result)};
}

void RadiographWindow::measure()
{
    if (isBusy())
        return;
    dropResult();
    auto result = std::make_shared<RadiographSeriesResult>();
    work(tr("Measuring…"), [this, result, scan = m_scan, own = m_own.path, visits = m_visits, asked = settings()] {
        *result = measureRadiographSeries(scan, own, visits, asked, QThread::idealThreadCount(), [this](double share, const QString &stage) {
            QMetaObject::invokeMethod(this, [this, share, stage] {
                m_progress->setRange(0, 1000);
                m_progress->setValue(int(1000 * share));
                m_stage->setText(stage);
            });
        }, &m_stop);
    }, [this, result] {
        m_result = *result;
        emit said(radiographReport(m_result));
        emit curvesChanged();
    });
}

void RadiographWindow::save(const QString &path)
{
    // times and forces may have been typed since
    RadiographSeriesResult now = m_result;
    now.pairs = m_visits;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(radiographTable(now).toUtf8()) < 0 || !file.commit()) {
        emit said(tr("%1 could not be written: %2").arg(path, file.errorString()));
        return;
    }
    emit said(tr("Saved the strain at each visit, and every height, as %1.").arg(path));
}

void RadiographWindow::cellChanged(int row, int column)
{
    if (m_filling || row >= m_visits.size() || (column != Time && column != Force))
        return;
    const QString text = m_list->item(row, column)->text().trimmed();
    double value = 0;
    if (!text.isEmpty() && !readNumber(text, value)) {
        emit said(tr("%1 is not a number, so nothing was changed.").arg(text));
    } else {
        const std::optional<double> given = text.isEmpty() ? std::nullopt : std::optional(column == Time ? value * timeUnit() : value);
        (column == Time ? m_visits[row].seconds : m_visits[row].newtons) = given;
        emit curvesChanged();
    }
    fill();
}

void RadiographWindow::fill()
{
    m_filling = true;
    m_list->setHorizontalHeaderLabels({tr("Visit"), tr("Time, %1").arg(m_timeUnit->currentText()), tr("Force, N"), tr("Strain, %")});
    m_list->setRowCount(int(m_visits.size()));
    for (int row = 0; row < m_visits.size(); row++) {
        const RadiographPair &visit = m_visits.at(row);
        const bool measured = row < m_result.visits.size();
        const QString texts[Columns] = {visit.name(), visit.seconds ? QLocale().toString(*visit.seconds / timeUnit(), 'g', 7) : QString(),
                                        visit.newtons ? QLocale().toString(*visit.newtons, 'g', 9) : QString(),
                                        !measured ? QString() : !m_result.visits.at(row).trouble.isEmpty() ? tr("none")
                                                  : QLocale().toString(100 * m_result.visits.at(row).strain, 'f', 3)};
        for (int c = 0; c < Columns; c++) {
            // ⚑ Rewritten, never replaced: a cell may be in the middle of its own edit.
            if (!m_list->item(row, c))
                m_list->setItem(row, c, new QTableWidgetItem);
            QTableWidgetItem *item = m_list->item(row, c);
            item->setText(texts[c]);
            item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | (c == Time || c == Force ? Qt::ItemIsEditable : Qt::NoItemFlags));
        }
        m_list->item(row, Name)->setToolTip(tr("%1, picture %2 at %3 degrees\n%4, picture %5 at %6 degrees")
                                                .arg(visit.places[0].path).arg(visit.places[0].picture + 1).arg(visit.places[0].angle, 0, 'f', 1)
                                                .arg(visit.places[1].path).arg(visit.places[1].picture + 1).arg(visit.places[1].angle, 0, 'f', 1));
    }
    if (m_chosen >= 0 && m_chosen < m_visits.size() && m_list->currentRow() != m_chosen)
        m_list->setCurrentCell(m_chosen, Name);
    m_filling = false;
    describe();
    showChosen();
}

void RadiographWindow::describe()
{
    m_scanNote->setText(!m_scanTrouble.isEmpty() ? m_scanTrouble
                        : m_record.isValid() ? tr("%1: %2").arg(m_record.name, m_record.describe())
                                             : tr("The volume worked out from the radiographs of the first visit, standing along its slices."));
    m_ownNote->setText(m_own.path.isEmpty() ? tr("The .txrm file the scan was made from. It tells where the scanner's axis stood, and what a reading is worth.")
                       : !m_own.problem.isEmpty() ? tr("%1: %2").arg(QFileInfo(m_own.path).fileName(), m_own.problem)
                                                  : tr("%1: %2 radiographs from %3 to %4 degrees, pixels of %5 µm at the specimen.")
                                                        .arg(QFileInfo(m_own.path).fileName()).arg(m_own.count).arg(m_own.from, 0, 'f', 0)
                                                        .arg(m_own.to, 0, 'f', 0).arg(m_own.pixelUm, 0, 'g', 5));
    m_visitNote->setText(m_visits.isEmpty() ? tr("A file with both radiographs in it is a visit; so are two files with one each.")
                         : m_own.began.isValid() ? tr("Times count from the scan's first radiograph by the scanner's clock. They can be typed over, and forces typed in.")
                                                 : tr("Times and forces can be typed in the list."));

    const bool all = m_scan.isValid() && !m_own.path.isEmpty() && m_own.problem.isEmpty() && !m_visits.isEmpty();
    const bool piece = m_from->value() == 0 && m_to->value() == 0 ? true
                       : m_to->value() > m_from->value() && (!m_scan.isValid() || m_to->value() < m_record.z);
    m_plan->setText(!m_scan.isValid() ? tr("Open the scan first.")
                    : !all && (m_own.path.isEmpty() || !m_own.problem.isEmpty()) ? tr("The scan's own radiographs are needed.")
                    : !all ? tr("Add at least one visit.")
                    : !piece ? tr("The piece has to begin before it ends, within the scan's %1 slices.").arg(m_record.z)
                             : tr("Visits: %1. The scan's own radiographs are measured too, up to four times for each pair of directions.").arg(m_visits.size()));
    const bool idle = !isBusy();
    for (QWidget *w : {static_cast<QWidget *>(m_openScan), static_cast<QWidget *>(m_openOwn), static_cast<QWidget *>(m_add), m_choices})
        w->setEnabled(idle);
    m_list->setEnabled(idle);
    m_remove->setEnabled(idle && m_chosen >= 0 && m_chosen < m_visits.size());
    m_measure->setEnabled(idle && all && piece);
    m_stopButton->setEnabled(!idle);
    m_save->setEnabled(idle && !m_result.visits.isEmpty());
    m_report->setText(radiographReport(m_result).isEmpty() || (m_result.visits.isEmpty() && m_result.trouble.isEmpty()) ? QString() : radiographReport(m_result));
}

void RadiographWindow::showChosen()
{
    const bool measured = m_chosen >= 0 && m_chosen < m_result.visits.size() && m_result.visits.at(m_chosen).trouble.isEmpty();
    m_remove->setEnabled(!isBusy() && m_chosen >= 0 && m_chosen < m_visits.size());
    m_shownName->setText(m_chosen < 0 || m_chosen >= m_visits.size() ? tr("No visit chosen")
                                                                     : tr("Visit %1: %2").arg(m_chosen + 1).arg(m_visits.at(m_chosen).name()));
    if (!measured) {
        m_view->clear();
        m_heights->setRowCount(0);
        return;
    }
    // ⚑ one scale for all visits, or a small stretch looks like a large one
    double least = 0, most = 0;
    for (const RadiographReading &visit : m_result.visits)
        for (const StretchPiece &piece : stretchAlong(visit)) {
            least = std::min(least, piece.strain);
            most = std::max(most, piece.strain);
        }
    const RadiographReading &reading = m_result.visits.at(m_chosen);
    m_view->show(reading, m_record.z, least, most);
    m_heights->setRowCount(int(reading.heights.size()));
    const double mm = m_result.voxelUm / 1000;
    for (int row = 0; row < m_heights->rowCount(); row++) {
        const HeightReading &h = reading.heights[size_t(row)];
        const QString texts[5] = {QLocale().toString(h.height, 'f', 0), QLocale().toString(h.along * mm, 'f', 5), QLocale().toString(h.x * mm, 'f', 5),
                                  QLocale().toString(h.y * mm, 'f', 5), QLocale().toString(50 * (h.widerX + h.widerY), 'f', 2)};
        for (int c = 0; c < 5; c++)
            m_heights->setItem(row, c, new QTableWidgetItem(texts[c]));
    }
}

RadiographSession RadiographWindow::session() const { return {m_record, m_own.path, m_visits, settings()}; }

void RadiographWindow::setSession(const RadiographSession &session)
{
    if (m_worker) {
        // what it was doing belongs to the session that goes
        m_stop = true;
        disconnect(m_worker, nullptr, this, nullptr);
        m_worker->wait();
        m_worker->deleteLater();
        m_worker = nullptr;
        m_stage->hide();
        m_progress->hide();
    }
    dropResult();
    m_scan = {};
    m_scanTrouble.clear();
    m_record = session.scan;
    m_own = session.own.isEmpty() ? RadiographOwn() : radiographOwn(session.own);
    m_visits = session.visits;
    m_chosen = int(m_visits.size()) - 1;
    m_filling = true;
    m_voxel->setValue(session.settings.voxelUm);
    m_nodes->setValue(session.settings.one.heights);
    m_from->setValue(int(std::lround(session.settings.one.from)));
    m_to->setValue(int(std::lround(session.settings.one.to)));
    m_filling = false;
    fill();
    emit curvesChanged();
    if (m_record.isValid())
        readScan(m_record.files, m_record.sha256);
}
