#include "gui/MarksWindow.h"

#include "core/Correlation.h"

#include "core/PhotoLook.h"
#include "gui/FieldColours.h"
#include "gui/MarkView.h"
#include "gui/NoteLabel.h"
#include "gui/PanelScrollArea.h"
#include "gui/SliceView.h"

#include <vtkLookupTable.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QScrollBar>
#include <QTimer>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <future>

namespace {
enum Column { Name, Kind, Still, Moved, Columns };
}

bool MarkCameras::operator==(const MarkCameras &other) const
{
    const auto numbers = [](const StereoCalibration &c) {
        QVector<double> all;
        for (const CameraNumbers &n : {c.left, c.right})
            all << n.fx << n.fy << n.cx << n.cy << n.k1 << n.k2 << n.p1 << n.p2 << n.k3;
        for (int i = 0; i < 3; i++)
            all << c.turn[i] << c.shift[i];
        return all;
    };
    return on == other.on && problem == other.problem && reference.sha256 == other.reference.sha256
           && reference.filePath == other.reference.filePath && targets == other.targets
           && numbers(calibration) == numbers(other.calibration);
}

MarksWindow::MarksWindow(QWidget *parent) : QWidget(parent, Qt::Window), m_colors(vtkSmartPointer<vtkLookupTable>::New())
{
    setWindowTitle(tr("Follow Separate Marks"));
    resize(1180, 780);
    auto *whole = new QVBoxLayout(this);
    auto *split = new QSplitter;
    whole->addWidget(split);

    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    m_intro = new NoteLabel;
    column->addWidget(m_intro);

    auto *choose = new QGroupBox(tr("1. Marks on the reference photograph"));
    auto *chooseColumn = new QVBoxLayout(choose);
    auto *row = new QHBoxLayout;
    m_find = new QPushButton(tr("Find Dots and Code Markers"));
    connect(m_find, &QPushButton::clicked, this, &MarksWindow::find);
    row->addWidget(m_find);
    m_add = new QPushButton(tr("Add by Clicking"));
    m_add->setCheckable(true);
    m_add->setToolTip(tr("Click a dot, a code marker, or the middle of a patch of pattern on the photograph"));
    connect(m_add, &QPushButton::toggled, this, [this](bool on) {
        if (on) {
            m_shown->setCurrentIndex(0);    // marks are placed on the reference
            m_right->setChecked(false);
            tell(tr("Click a dot, a code marker or the middle of an island on the reference photograph. "
                    "The wheel enlarges it."));
        }
        updateButtons();
    });
    row->addWidget(m_add);
    row->addStretch(1);
    chooseColumn->addLayout(row);
    auto *patchRow = new QHBoxLayout;
    auto *patchLabel = new QLabel(tr("Patch radius"));
    m_patch = new QSpinBox;
    m_patch->setRange(5, 200);
    m_patch->setValue(20);
    m_patch->setSuffix(tr(" px"));
    m_patch->setFocusPolicy(Qt::StrongFocus);
    m_patch->setToolTip(tr("For islands of pattern: the square followed reaches this far from the click, and should stay inside the island"));
    patchLabel->setBuddy(m_patch);
    patchRow->addWidget(patchLabel);
    patchRow->addWidget(m_patch);
    patchRow->addStretch(1);
    chooseColumn->addLayout(patchRow);
    m_note = new NoteLabel;
    chooseColumn->addWidget(m_note);

    m_table = new QTableWidget(0, Columns);
    m_table->setHorizontalHeaderLabels({tr("Mark"), tr("What it is"), tr("Stands still"), tr("Moved, px")});
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(Moved, QHeaderView::Stretch);
    m_table->setMinimumHeight(170);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        if (!m_filling) {
            showPhotograph();
            updateButtons();
        }
    });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_filling)
            return;
        Mark &mark = m_marks[item->row()];
        if (item->column() == Still) {
            const bool still = item->checkState() == Qt::Checked;
            if (still == mark.still)
                return;
            mark.still = still;
            dropResult();
        } else if (item->column() == Name) {
            const QString name = item->text().simplified();
            const bool taken = std::any_of(m_marks.begin(), m_marks.end(), [&](const Mark &m) {
                return &m != &mark && m.name.compare(name, Qt::CaseInsensitive) == 0;
            });
            if (name.isEmpty() || taken)
                tell(name.isEmpty() ? tr("A mark needs a name.") : tr("There is another mark called %1.").arg(name));
            else
                mark.name = name;
        }
        // the rows are rewritten, not replaced: one of them is in the middle of a click
        fill();
        emit curvesChanged();
    });
    chooseColumn->addWidget(m_table, 1);
    m_stillNote = new NoteLabel;
    chooseColumn->addWidget(m_stillNote);
    auto *tools = new QHBoxLayout;
    m_remove = new QPushButton(tr("Remove"));
    connect(m_remove, &QPushButton::clicked, this, &MarksWindow::removeChosen);
    tools->addWidget(m_remove);
    m_length = new QPushButton(tr("Measure Between Two"));
    m_length->setToolTip(tr("Choose two marks in the list, holding Ctrl, for the length between them and its strain"));
    connect(m_length, &QPushButton::clicked, this, &MarksWindow::addLength);
    tools->addWidget(m_length);
    tools->addStretch(1);
    chooseColumn->addLayout(tools);
    m_lengths = new QListWidget;
    m_lengths->setMaximumHeight(90);
    connect(m_lengths, &QListWidget::itemSelectionChanged, this, [this] { updateButtons(); });
    chooseColumn->addWidget(m_lengths);
    m_dropLength = new QPushButton(tr("Remove Length"));
    connect(m_dropLength, &QPushButton::clicked, this, [this] {
        const int at = m_lengths->currentRow();
        if (at < 0 || at >= m_gauges.size())
            return;
        m_gauges.removeAt(at);
        fill();
        emit curvesChanged();
    });
    chooseColumn->addWidget(m_dropLength, 0, Qt::AlignLeft);
    column->addWidget(choose, 1);

    auto *run = new QGroupBox(tr("2. Follow them through the targets"));
    auto *runColumn = new QVBoxLayout(run);
    auto *buttons = new QHBoxLayout;
    m_follow = new QPushButton(tr("Follow"));
    connect(m_follow, &QPushButton::clicked, this, &MarksWindow::follow);
    buttons->addWidget(m_follow);
    m_stopButton = new QPushButton(tr("Stop"));
    connect(m_stopButton, &QPushButton::clicked, this, [this] { m_stop = true; });
    buttons->addWidget(m_stopButton);
    buttons->addStretch(1);
    m_save = new QPushButton(tr("Save Table (.csv)…"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Table"), QStringLiteral("marks.csv"), tr("Tables (*.csv)"));
        if (!path.isEmpty())
            save(path);
    });
    buttons->addWidget(m_save);
    m_saveStrain = new QPushButton(tr("Save Strain (.csv)…"));
    m_saveStrain->setToolTip(tr("The strain in every triangle between three neighboring marks, in every photograph"));
    connect(m_saveStrain, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Strain"), QStringLiteral("marks_strain.csv"), tr("Tables (*.csv)"));
        if (!path.isEmpty())
            saveStrain(path);
    });
    buttons->addWidget(m_saveStrain);
    runColumn->addLayout(buttons);
    m_stage = new QLabel;
    m_progress = new QProgressBar;
    m_stage->hide();
    m_progress->hide();
    runColumn->addWidget(m_stage);
    runColumn->addWidget(m_progress);
    m_report = new NoteLabel;
    runColumn->addWidget(m_report);
    column->addWidget(run);

    m_column = new PanelScrollArea;
    m_column->setWidget(panel);
    split->addWidget(m_column);
    connect(m_column->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] {
        if (m_bringing)
            QTimer::singleShot(0, this, &MarksWindow::scrollToReport);
    });

    auto *right = new QWidget;
    auto *rightColumn = new QVBoxLayout(right);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Photograph")));
    m_shown = new QComboBox;
    m_shown->setFocusPolicy(Qt::StrongFocus);
    connect(m_shown, &QComboBox::currentIndexChanged, this, [this](int at) {
        if (m_filling)
            return;
        if (at != 0)
            m_add->setChecked(false);
        fill();
    });
    top->addWidget(m_shown, 1);
    m_right = new QCheckBox(tr("Right camera"));
    m_right->setToolTip(tr("Shows the right camera's photograph, with each mark where it was found there"));
    connect(m_right, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            m_add->setChecked(false);
        showPhotograph();
    });
    top->addWidget(m_right);
    m_map = new QComboBox;
    m_map->setFocusPolicy(Qt::StrongFocus);
    m_map->addItem(tr("No strain shown"), -1);
    for (MarkStrainKind kind : {MarkStrainKind::AlongX, MarkStrainKind::AlongY, MarkStrainKind::Shear, MarkStrainKind::Largest})
        m_map->addItem(markStrainName(kind), int(kind));
    m_map->setToolTip(tr("Colors each triangle between three neighboring marks by the strain in it. One scale for all photographs"));
    connect(m_map, &QComboBox::currentIndexChanged, this, [this] { showStrain(); });
    top->addWidget(m_map);
    m_lessMap = new QCheckBox(tr("Less the full map's"));
    m_lessMap->setToolTip(tr("Shows how far the strain between the marks is from the full map's, read at the same marks"));
    connect(m_lessMap, &QCheckBox::toggled, this, [this] { showStrain(); });
    top->addWidget(m_lessMap);
    rightColumn->addLayout(top);
    m_view = new MarkView;
    connect(m_view, &MarkView::clicked, this, &MarksWindow::clicked);
    auto *picture = new QHBoxLayout;
    picture->addWidget(m_view, 1);
    m_scale = new ColorScale;
    m_scale->hide();
    picture->addWidget(m_scale);
    rightColumn->addLayout(picture, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({430, 750});     // three movements side by side in the list
    fill();
}

MarksWindow::~MarksWindow()
{
    // The worker uses this window's members until it ends.
    m_stop = true;
    if (m_worker)
        m_worker->wait();
}

void MarksWindow::setPhotographs(const ImageRecord &reference, const QStringList &targets)
{
    const bool another = reference.sha256 != m_reference.sha256 || reference.filePath != m_reference.filePath;
    if (!another && targets == m_targets)
        return;
    m_generation++;
    m_stop = true;      // whatever is being read is of the photographs before
    if (another) {
        const bool had = !m_marks.isEmpty();
        m_referencePhoto.reset();
        m_marks.clear();
        m_gauges.clear();
        if (had && !reference.filePath.isEmpty())
            emit said(tr("The marks to follow were taken off: they were places on the last reference photograph."));
    }
    m_reference = reference;
    m_targets = targets;
    m_note->clear();
    dropResult();
    m_filling = true;
    m_shown->clear();
    if (!m_reference.filePath.isEmpty())
        m_shown->addItem(tr("Reference: %1").arg(QFileInfo(m_reference.filePath).fileName()));
    for (int i = 0; i < m_targets.size() && !m_reference.filePath.isEmpty(); i++)
        m_shown->addItem(tr("Frame %1: %2").arg(i + 1).arg(QFileInfo(m_targets.at(i)).fileName()));
    m_filling = false;
    fill();
    emit curvesChanged();
}

void MarksWindow::setCameras(const MarkCameras &cameras)
{
    if (cameras == m_cameras)
        return;
    m_generation++;
    m_stop = true;
    m_cameras = cameras;
    if (!cameras.on)
        m_right->setChecked(false);
    dropResult();
    fill();
    emit curvesChanged();
}

void MarksWindow::setFrameTimes(const FrameTimes &times, const FrameForces &forces)
{
    m_times = times;
    m_forces = forces;
}

void MarksWindow::setMarks(const QVector<Mark> &marks, const QVector<MarkGauge> &gauges)
{
    m_generation++;
    m_stop = true;
    m_marks = marks;
    m_gauges.clear();
    for (const MarkGauge &gauge : gauges)
        if (gauge.a >= 0 && gauge.b >= 0 && gauge.a < marks.size() && gauge.b < marks.size() && gauge.a != gauge.b)
            m_gauges.append(gauge);
    dropResult();
    fill();
    emit curvesChanged();
}

void MarksWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    showPhotograph();
}

QVector<int> MarksWindow::chosen() const
{
    QVector<int> rows;
    for (const QModelIndex &index : m_table->selectionModel()->selectedRows())
        if (index.row() < m_marks.size())
            rows.append(index.row());
    std::sort(rows.begin(), rows.end());
    return rows;
}

void MarksWindow::tell(const QString &sentence)
{
    m_note->setText(sentence);
}

void MarksWindow::dropResult()
{
    m_frames.clear();
    m_pairs.reset();
    m_triangles = {};
    m_strains.clear();
    m_mapStrains = {};
    m_found.clear();
    m_report->clear();
}

void MarksWindow::work(const QString &stage, std::function<void()> inBackground, std::function<void()> then)
{
    m_stop = false;
    m_stage->setText(stage);
    m_worker = QThread::create(std::move(inBackground));
    m_worker->setParent(this);
    connect(m_worker, &QThread::finished, this, [this, then] {
        m_worker->deleteLater();
        m_worker = nullptr;
        m_stage->hide();
        m_progress->hide();
        then();
        updateButtons();
        emit finished();
    });
    m_progress->setRange(0, 0);
    m_stage->show();
    m_progress->show();
    updateButtons();
    m_worker->start();
}

void MarksWindow::withReference(std::function<void()> then)
{
    if (m_referencePhoto) {
        then();
        return;
    }
    auto photo = std::make_shared<std::optional<MarkPhoto>>();
    const QString path = m_reference.filePath;
    work(tr("Reading %1").arg(QFileInfo(path).fileName()), [photo, path] { photo->emplace(path); }, [this, photo, path, then, generation = m_generation] {
        if (generation != m_generation)
            return;     // another one has been opened meanwhile
        if (!(*photo)->isValid()) {
            tell(tr("%1 could not be read.").arg(QFileInfo(path).fileName()));
            return;
        }
        m_referencePhoto = *photo;
        if (m_stop) {
            tell(tr("Stopped."));
            return;
        }
        then();
    });
}

void MarksWindow::find()
{
    if (isBusy())
        return;
    withReference([this] {
        // Those there are stay, with their names and lengths.
        int added = 0;
        for (Mark mark : findMarks(*m_referencePhoto)) {
            const bool known = std::any_of(m_marks.begin(), m_marks.end(), [&](const Mark &m) {
                return std::hypot(m.at.x() - mark.at.x(), m.at.y() - mark.at.y()) < 0.5 * std::max(m.radius, mark.radius);
            });
            if (known)
                continue;
            if (mark.kind != Mark::Code)
                mark.name = nextMarkName(m_marks);
            m_marks.append(mark);
            added++;
        }
        if (added > 0)
            dropResult();
        tell(added == 0 ? tr("No other dot standing alone and no other code marker was found. Islands of pattern are added by clicking.")
                        : tr("Found %1. Remove what is not a mark: on a speckled surface a round speckle can look like one.").arg(added));
        m_shown->setCurrentIndex(0);
        fill();
        emit curvesChanged();
    });
}

void MarksWindow::clicked(QPointF pixel, int mark, bool more)
{
    if (!m_add->isChecked() || mark >= 0) {
        if (mark >= 0) {
            if (!more)
                m_table->clearSelection();
            for (int c = 0; c < Columns; c++)
                if (QTableWidgetItem *item = m_table->item(mark, c))
                    item->setSelected(!more || !item->isSelected());
            m_table->scrollToItem(m_table->item(mark, 0));
        }
        return;
    }
    if (isBusy())
        return;
    withReference([this, pixel] {
        QString why;
        Mark added = markAt(*m_referencePhoto, pixel, m_patch->value(), &why);
        if (added.name.isEmpty()) {
            tell(why);
            return;
        }
        if (added.kind != Mark::Code)
            added.name = nextMarkName(m_marks);
        m_marks.append(added);
        dropResult();
        tell(tr("Added %1, a %2, at (%3, %4).").arg(added.name, markKindName(added.kind)).arg(added.at.x(), 0, 'f', 1).arg(added.at.y(), 0, 'f', 1));
        fill();
        emit curvesChanged();
    });
}

void MarksWindow::removeChosen()
{
    const QVector<int> rows = chosen();
    if (rows.isEmpty() || isBusy())
        return;
    QVector<int> now(m_marks.size(), -1);
    QVector<Mark> kept;
    for (int i = 0; i < m_marks.size(); i++) {
        if (!rows.contains(i)) {
            now[i] = int(kept.size());
            kept.append(m_marks.at(i));
        }
    }
    QVector<MarkGauge> gauges;
    for (const MarkGauge &gauge : m_gauges)
        if (now[gauge.a] >= 0 && now[gauge.b] >= 0)
            gauges.append({now[gauge.a], now[gauge.b]});
    m_marks = kept;
    m_gauges = gauges;
    dropResult();
    m_table->clearSelection();
    fill();
    emit curvesChanged();
}

void MarksWindow::addLength()
{
    const QVector<int> rows = chosen();
    if (rows.size() != 2)
        return;
    for (const MarkGauge &gauge : m_gauges)
        if (gauge.a == rows[0] && gauge.b == rows[1])
            return;
    m_gauges.append({rows[0], rows[1]});
    fill();
    emit curvesChanged();
}

void MarksWindow::follow()
{
    if (isBusy() || m_marks.isEmpty() || m_targets.isEmpty())
        return;
    dropResult();
    fill();
    emit curvesChanged();
    withReference([this] {
        auto frames = std::make_shared<QVector<MarkFrame>>();
        auto pairs = std::make_shared<MarkPairs>();
        work(m_cameras.on ? tr("Matching the two cameras") : tr("Following"),
             [this, frames, pairs, reference = *m_referencePhoto, marks = m_marks, targets = m_targets, cameras = m_cameras] {
            std::optional<MarkPhoto> rightReference;
            if (cameras.on) {
                rightReference.emplace(cameras.reference.filePath);
                *pairs = pairMarks(reference, *rightReference, marks, cameras.calibration);
                if (!pairs->problem.isEmpty())
                    return;
            }
            // Reading a photograph takes most of the time and needs no other one;
            // following needs the frame before.
            const int together = std::clamp(QThread::idealThreadCount() / 4, 1, 4);
            for (int from = 0; from < targets.size() && !m_stop; from += together) {
                std::vector<std::future<MarkPhoto>> photos, rights;
                for (int i = from; i < std::min<int>(from + together, int(targets.size())); i++) {
                    photos.push_back(std::async(std::launch::async, [path = targets.at(i)] { return MarkPhoto(path); }));
                    if (cameras.on)
                        rights.push_back(std::async(std::launch::async, [path = cameras.targets.value(i)] { return MarkPhoto(path); }));
                }
                for (size_t k = 0; k < photos.size(); k++) {
                    const MarkPhoto read = photos[k].get();
                    std::optional<MarkPhoto> right;
                    if (cameras.on)
                        right = rights[k].get();
                    if (m_stop)
                        continue;
                    // The last frame any mark was found in, past one that failed.
                    const MarkFrame *before = nullptr;
                    for (int i = int(frames->size()) - 1; i >= 0 && !before; i--)
                        if (frames->at(i).found() > 0)
                            before = &frames->at(i);
                    MarkFrame frame = cameras.on ? followMarks(reference, *rightReference, marks, *pairs, cameras.calibration, read, *right, before)
                                                 : followMarks(reference, marks, read, before);
                    if (cameras.on && right->path().isEmpty()) {
                        frame.problem = tr("it has no photograph of the right camera");
                        for (MarkReading &reading : frame.readings)
                            reading.why = frame.problem;
                    }
                    frames->append(frame);
                }
                QMetaObject::invokeMethod(this, [this, done = frames->size(), all = targets.size()] {
                    m_stage->setText(tr("Frame %1 of %2").arg(done).arg(all));
                    m_progress->setRange(0, int(all));
                    m_progress->setValue(int(done));
                });
            }
        }, [this, frames, pairs, generation = m_generation] {
            if (generation != m_generation)
                return;     // other photographs or marks have come meanwhile
            if (m_cameras.on)
                m_pairs = *pairs;
            if (!pairs->problem.isEmpty()) {
                m_report->setText(pairs->problem);
                bringReport();
                fill();
                return;
            }
            if (frames->isEmpty()) {
                m_report->setText(tr("Stopped before the first photograph was done."));
                bringReport();
                return;
            }
            m_frames = *frames;
            QString report = m_pairs ? stereoMarksReport(m_marks, *m_pairs, m_frames) : marksReport(m_marks, m_frames);
            const MarkPairs *pairing = m_pairs ? &*m_pairs : nullptr;
            m_triangles = markTriangles(m_marks, pairing);
            for (const MarkFrame &frame : m_frames)
                m_strains.append(markStrains(m_marks, m_triangles, frame, pairing));
            if (const QString strain = markStrainReport(m_triangles, m_strains); !strain.isEmpty())
                report += QLatin1Char(' ') + strain;
            if (m_frames.size() < m_targets.size())
                report += QLatin1Char(' ') + tr("Stopped after %1 of %2 photographs.").arg(m_frames.size()).arg(m_targets.size());
            m_found = report;
            holdAgainstMaps();
            bringReport();
            const QString held = markAgainstMapReport(m_marks, m_triangles, m_strains, m_mapStrains);
            emit said(held.isEmpty() ? report : report + QLatin1Char(' ') + held);
            m_shown->setCurrentIndex(int(m_frames.size()));
            fill();
            emit curvesChanged();
        });
    });
}

QVector<Series> MarksWindow::curves() const
{
    QVector<Series> all;
    if (m_frames.isEmpty())
        return all;
    for (const MarkGauge &gauge : m_gauges)
        for (ExtensometerQuantity q : {ExtensometerQuantity::Strain, ExtensometerQuantity::Elongation, ExtensometerQuantity::Length})
            all.append(markGaugeSeries(m_marks, gauge, m_frames, q));
    for (int i = 0; i < m_marks.size(); i++) {
        all.append(markMovementSeries(m_marks, i, m_frames));
        if (m_pairs)
            all.append(markApproachSeries(m_marks, i, m_frames));
    }
    return all;
}

void MarksWindow::write(const QString &path, const QString &text, const QString &what)
{
    QSaveFile file(path);
    const QByteArray bytes = text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        m_report->setText(tr("%1 could not be written: %2").arg(path, file.errorString()));
        bringReport();
        return;
    }
    emit said(what);
}

void MarksWindow::save(const QString &path)
{
    write(path, m_pairs ? stereoMarksCsv(m_marks, *m_pairs, m_frames, m_times, m_forces) : marksCsv(m_marks, m_frames, m_times, m_forces),
          tr("Wrote %1 marks in %2 photographs to %3.").arg(m_marks.size()).arg(m_frames.size()).arg(path));
}

void MarksWindow::setMaps(const QHash<QString, CorrelationResult> &maps)
{
    m_maps = maps;
    if (m_found.isEmpty())
        return;
    holdAgainstMaps();
    showStrain();
    updateButtons();
}

// It lies at the foot of a column taller than most screens, so without this a run seems to have said nothing.
void MarksWindow::bringReport()
{
    // The column grows to hold it in more than one step.
    m_bringing = true;
    QTimer::singleShot(300, this, [this] { m_bringing = false; });
    scrollToReport();
}

void MarksWindow::scrollToReport()
{
    const int top = m_report->mapTo(m_column->widget(), QPoint(0, 0)).y();
    m_column->verticalScrollBar()->setValue(std::min(top - 8, top + m_report->height() + 12 - m_column->viewport()->height()));
}

void MarksWindow::holdAgainstMaps()
{
    m_mapStrains = {};
    for (const MarkFrame &frame : m_frames) {
        const auto map = m_maps.constFind(frame.path);
        const bool known = map != m_maps.constEnd() && !m_triangles.all.isEmpty();
        const MarkFrame on = known ? marksOnMap(m_marks, frame, *map) : MarkFrame();
        m_mapStrains.problems.append(on.problem);
        m_mapStrains.frames.append(known && on.problem.isEmpty() ? markStrains(m_marks, m_triangles, on, m_pairs ? &*m_pairs : nullptr)
                                                                : QVector<MarkStrain>());
    }
    QString report = m_found;
    if (const QString held = markAgainstMapReport(m_marks, m_triangles, m_strains, m_mapStrains); !held.isEmpty())
        report += QLatin1Char(' ') + held;
    m_report->setText(report + QLatin1Char(' ') + tr("The curves are in the main window's Plot panel."));
}

void MarksWindow::saveStrain(const QString &path)
{
    write(path, markStrainCsv(m_marks, m_triangles, m_frames, m_strains, m_times, m_forces, m_pairs ? &*m_pairs : nullptr,
                              m_mapStrains.any() ? &m_mapStrains.frames : nullptr),
          tr("Wrote the strain in %1 triangles in %2 photographs to %3.").arg(m_triangles.all.size()).arg(m_frames.size()).arg(path));
}

void MarksWindow::showStrain()
{
    const int shown = m_shown->currentIndex() - 1, kind = m_map->currentData().toInt();
    if (kind < 0 || shown < 0 || shown >= m_strains.size() || m_triangles.all.isEmpty()) {
        m_scale->hide();
        m_view->setTriangles({}, {}, {});
        return;
    }
    const bool less = m_lessMap->isChecked() && m_mapStrains.any();
    const QVector<QVector<MarkStrain>> strains = less ? strainDifferences(m_strains, m_mapStrains) : m_strains;
    const double most = std::max(1e-6, markStrainRange(strains, MarkStrainKind(kind)));
    buildFieldColourTable(m_colors, usualColorMap(true), true, false, -most, most);
    const auto colors = [table = m_colors](double value) {
        double c[3];
        table->GetColor(value, c);
        return qRgb(int(255 * c[0]), int(255 * c[1]), int(255 * c[2]));
    };
    QVector<double> values;
    for (const MarkStrain &strain : strains.at(shown))
        values.append(markStrainValue(strain, MarkStrainKind(kind)));
    m_view->setTriangles(m_triangles.all, values, colors);
    m_scale->show(-most, most, less ? tr("difference") : tr("strain"), false, colors);
    m_scale->QWidget::show();
}

void MarksWindow::fill()
{
    const bool wasFilling = m_filling;
    m_filling = true;
    const int shown = m_shown->currentIndex() - 1;
    const MarkFrame *frame = shown >= 0 && shown < m_frames.size() ? &m_frames.at(shown) : nullptr;
    m_table->setHorizontalHeaderItem(Moved, new QTableWidgetItem(m_cameras.on ? tr("Moved, mm: x, y, z") : tr("Moved, px")));
    m_table->setRowCount(int(m_marks.size()));
    int still = 0;
    for (int i = 0; i < m_marks.size(); i++) {
        const Mark &mark = m_marks.at(i);
        still += mark.still;
        const auto cell = [&](int c) {
            if (!m_table->item(i, c))
                m_table->setItem(i, c, new QTableWidgetItem);
            return m_table->item(i, c);
        };
        cell(Name)->setText(mark.name);
        cell(Kind)->setText(markKindName(mark.kind));
        cell(Kind)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        cell(Still)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        cell(Still)->setCheckState(mark.still ? Qt::Checked : Qt::Unchecked);
        cell(Moved)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        QString moved;
        if (frame) {
            const MarkReading &r = frame->readings.at(i);
            moved = r.found && frame->cameraMissed
                        ? tr("found, but the camera's movement could not be taken out")
                    : r.found && frame->twoCameras
                        ? tr("%1, %2, %3").arg(r.movement.x, 0, 'f', 3).arg(r.movement.y, 0, 'f', 3).arg(r.movement.z, 0, 'f', 3)
                    : r.found ? tr("%1, %2").arg(r.moved.x(), 0, 'f', 3).arg(r.moved.y(), 0, 'f', 3) : tr("not found: %1").arg(r.why);
        } else if (m_pairs && !m_pairs->why.at(i).isEmpty()) {
            moved = tr("not found: %1").arg(m_pairs->why.at(i));
        }
        cell(Moved)->setText(moved);
        cell(Moved)->setToolTip(moved);
    }
    m_lengths->clear();
    for (const MarkGauge &gauge : m_gauges) {
        const Mark &a = m_marks.at(gauge.a), &b = m_marks.at(gauge.b);
        const double was = std::hypot(a.at.x() - b.at.x(), a.at.y() - b.at.y());
        QString line = tr("%1 to %2: %3 px").arg(a.name, b.name).arg(was, 0, 'f', 2);
        if (m_pairs && m_pairs->why.at(gauge.a).isEmpty() && m_pairs->why.at(gauge.b).isEmpty()) {
            const SpacePoint &p = m_pairs->place.at(gauge.a), &q = m_pairs->place.at(gauge.b);
            line = tr("%1 to %2: %3 mm").arg(a.name, b.name).arg(std::hypot(p.x - q.x, p.y - q.y, p.z - q.z), 0, 'f', 3);
        }
        if (frame) {
            const Series strain = markGaugeSeries(m_marks, gauge, m_frames, ExtensometerQuantity::Strain);
            const SeriesPoint &point = strain.points.at(shown);
            line += point.measured ? tr(", strain here %1").arg(point.value, 0, 'f', 6) : tr(", not measured here");
        }
        m_lengths->addItem(line);
    }
    m_lengths->setVisible(!m_gauges.isEmpty());
    m_dropLength->setVisible(!m_gauges.isEmpty());
    m_stillNote->setText(m_marks.isEmpty() ? QString()
                         : m_cameras.on
                             ? tr("Tick Stands still for marks on the bench or the frame, three or more and not in one line, and how the "
                                  "two cameras moved together is taken out. If one moves against the other, they need calibrating again.")
                         : still >= 2
                             ? tr("%1 marks stand still: how they appear to move is the camera, and is taken out of all the others.").arg(still)
                             : tr("Tick Stands still for marks on the bench or the frame, two or more, and the camera's own "
                                  "movement is taken out. A camera set up anew for every photograph needs this."));
    m_filling = wasFilling;
    showPhotograph();
    updateButtons();
}

void MarksWindow::showPhotograph()
{
    if (!isVisible())
        return;
    const int shown = m_shown->currentIndex() - 1;
    const bool right = m_right->isChecked();
    const QString path = m_shown->currentIndex() < 0 ? QString()
                         : right ? (shown < 0 ? m_cameras.reference.filePath : m_cameras.targets.value(shown))
                                 : (shown < 0 ? m_reference.filePath : m_targets.value(shown));
    if (path != m_view->property("path").toString()) {
        m_view->setPicture(path.isEmpty() ? QImage() : photoToLookAt(path));
        m_view->setProperty("path", path);
    }
    // Before the marks have been followed there is no saying where they are here.
    static const MarkFrame nowhere;
    const MarkFrame *frame = shown < 0 ? nullptr : shown < m_frames.size() ? &m_frames.at(shown) : &nowhere;
    MarkFrame there;
    if (right) {
        // in the right photograph, wherever it was found in that one
        there.readings.resize(m_marks.size());
        for (int i = 0; i < m_marks.size(); i++) {
            const bool known = shown < 0 ? m_pairs && m_pairs->why.at(i).isEmpty() : frame->readings.value(i).inRight;
            there.readings[i].found = known;
            if (known)
                there.readings[i].at = shown < 0 ? m_pairs->right.at(i).at : frame->readings.at(i).right;
        }
        frame = &there;
    } else if (frame && frame->twoCameras) {
        there.readings = frame->readings;
        for (MarkReading &reading : there.readings)
            reading.found = reading.inLeft;
        frame = &there;
    }
    m_view->setMarks(m_marks, frame, m_gauges, chosen());
    showStrain();
}

void MarksWindow::updateButtons()
{
    const bool busy = isBusy(), reference = !m_reference.filePath.isEmpty();
    m_intro->setText(!reference ? tr("Open a reference photograph and targets in the main window; the marks are found on them.")
                     : m_targets.isEmpty()
                         ? tr("Open target photographs in the main window as well, to follow the marks through.")
                     : m_cameras.on && !m_cameras.problem.isEmpty()
                         ? tr("The project is measured with two cameras, and these cannot measure yet: %1").arg(m_cameras.problem)
                     : m_cameras.on
                         ? tr("For separate dots, code markers, and the islands of a cut sticker. The project has two cameras, so the "
                              "marks are measured in millimeters, x and y along them and z toward the cameras. Choose them on the left camera's reference.")
                         : tr("For separate dots, code markers, and the islands of a cut sticker, which may each move on their own. "
                              "The photographs are the project's."));
    m_find->setEnabled(reference && !busy);
    m_add->setEnabled(reference && !busy);
    m_table->setEnabled(!busy);
    const int rows = int(chosen().size());
    m_remove->setEnabled(rows > 0 && !busy);
    m_length->setEnabled(rows == 2 && !busy);
    m_dropLength->setEnabled(m_lengths->currentRow() >= 0 && !busy);
    m_follow->setEnabled(!m_marks.isEmpty() && !m_targets.isEmpty() && !busy && (!m_cameras.on || m_cameras.problem.isEmpty()));
    m_right->setVisible(m_cameras.on);
    m_stopButton->setEnabled(busy);
    m_save->setEnabled(!m_frames.isEmpty() && !busy);
    m_saveStrain->setEnabled(!m_triangles.all.isEmpty() && !busy);
    m_map->setEnabled(!m_triangles.all.isEmpty());
    m_lessMap->setEnabled(m_mapStrains.any());
}
