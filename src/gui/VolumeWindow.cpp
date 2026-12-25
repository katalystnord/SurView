#include "gui/VolumeWindow.h"

#include "core/VolumeExport.h"
#include "gui/FieldColours.h"
#include "gui/NoteLabel.h"
#include "gui/PanelScrollArea.h"
#include "gui/SliceView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QThread>
#include <QVBoxLayout>

#include <vtkLookupTable.h>

#include <algorithm>
#include <cmath>

namespace {

const char *const kAxis[3] = {"x", "y", "z"};

QString gigabytes(qint64 bytes)
{
    return bytes < 1'000'000'000 ? QObject::tr("%1 MB").arg(std::max(1.0, bytes / 1e6), 0, 'f', 0)
                                 : QObject::tr("%1 GB").arg(bytes / 1e9, 0, 'f', 1);
}

} // namespace

VolumeWindow::VolumeWindow(QWidget *parent)
    : QWidget(parent, Qt::Window), m_table(vtkSmartPointer<vtkLookupTable>::New())
{
    setWindowTitle(tr("Measure Inside a Specimen"));
    resize(1280, 860);
    const VolumeSettings start;

    auto *split = new QSplitter(this);
    auto *whole = new QVBoxLayout(this);
    whole->addWidget(split);

    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);

    auto *volumes = new QGroupBox(tr("1. Two scans of the same specimen"));
    auto *volumeColumn = new QVBoxLayout(volumes);
    const auto opener = [&](const QString &text, bool reference, NoteLabel *&note) {
        auto *button = new QPushButton(text);
        button->setToolTip(tr("One TIFF file with a page for each slice, or all the slices of the scan as a file each"));
        connect(button, &QPushButton::clicked, this, [this, reference] { ask(reference); });
        volumeColumn->addWidget(button, 0, Qt::AlignLeft);
        note = new NoteLabel;
        volumeColumn->addWidget(note);
        return button;
    };
    m_openReference = opener(tr("Open Reference Volume…"), true, m_referenceNote);
    m_openTarget = opener(tr("Open Second Volume…"), false, m_targetNote);
    column->addWidget(volumes);

    auto *setup = new QGroupBox(tr("2. What to measure"));
    auto *setupColumn = new QVBoxLayout(setup);
    m_choices = new QWidget;
    auto *form = new QFormLayout(m_choices);
    form->setContentsMargins(0, 0, 0, 0);
    const auto spin = [&](int from, int to, int value) {
        auto *box = new QSpinBox;
        box->setRange(from, to);
        box->setValue(value);
        box->setKeyboardTracking(false);
        box->setFocusPolicy(Qt::StrongFocus);
        connect(box, &QSpinBox::valueChanged, this, [this] {
            if (!m_filling)
                describe();
        });
        return box;
    };
    m_radius = spin(2, 100, start.subsetRadius);
    m_radius->setSuffix(tr(" voxels"));
    m_radius->setToolTip(tr("Half the side of the cube followed at each point. It has to hold structure to follow."));
    form->addRow(tr("Subset radius"), m_radius);
    m_step = spin(1, 200, start.step);
    m_step->setSuffix(tr(" voxels"));
    form->addRow(tr("Grid step"), m_step);
    m_least = new QDoubleSpinBox;
    m_least->setRange(0.0, 0.99);
    m_least->setSingleStep(0.05);
    m_least->setValue(start.leastCorrelation);
    m_least->setFocusPolicy(Qt::StrongFocus);
    m_least->setToolTip(tr("A cube of air or noise is found again somewhere, badly. Below this it counts as not measured."));
    form->addRow(tr("Least correlation"), m_least);
    m_again = new QCheckBox(tr("Try failed points again from their neighbors"));
    m_again->setChecked(start.secondPass);
    form->addRow(m_again);
    m_strain = new QCheckBox(tr("Fit strain"));
    m_strain->setChecked(start.strain);
    form->addRow(m_strain);
    m_strainRadius = spin(2, 500, int(start.strainRadius));
    m_strainRadius->setSuffix(tr(" voxels"));
    form->addRow(tr("Strain radius"), m_strainRadius);
    m_strainForm = new QComboBox;
    m_strainForm->addItem(tr("Green-Lagrange: a turn is no strain"), int(StrainMeasure::GreenLagrange));
    m_strainForm->addItem(tr("Linear: small strains, and no turn"), int(StrainMeasure::Cauchy));
    m_strainForm->setFocusPolicy(Qt::StrongFocus);
    form->addRow(tr("Strain form"), m_strainForm);
    connect(m_strain, &QCheckBox::toggled, this, [this](bool on) {
        m_strainRadius->setEnabled(on);
        m_strainForm->setEnabled(on);
        describe();
    });
    for (size_t d = 0; d < 3; d++) {
        auto *row = new QHBoxLayout;
        m_from[d] = spin(0, 0, 0);
        m_to[d] = spin(0, 0, 0);
        row->addWidget(m_from[d], 1);
        row->addWidget(new QLabel(tr("to")));
        row->addWidget(m_to[d], 1);
        form->addRow(tr("Box, %1 from").arg(QLatin1String(kAxis[d])), row);
    }
    auto *boxes = new QHBoxLayout;
    m_drawBox = new QPushButton(tr("Draw the Box"));
    m_drawBox->setCheckable(true);
    m_drawBox->setToolTip(tr("Drag over a slice. It sets the two directions of that slice; drag over another for the third."));
    connect(m_drawBox, &QPushButton::toggled, this, [this](bool on) {
        for (SliceView *view : m_views)
            view->setDrawingBox(on);
        describe();
    });
    m_whole = new QPushButton(tr("Whole Volume"));
    connect(m_whole, &QPushButton::clicked, this, [this] { setBox({}); });
    boxes->addWidget(m_drawBox);
    boxes->addWidget(m_whole);
    boxes->addStretch(1);
    form->addRow(boxes);
    setupColumn->addWidget(m_choices);
    m_plan = new NoteLabel;
    setupColumn->addWidget(m_plan);
    column->addWidget(setup);

    auto *run = new QGroupBox(tr("3. Measure"));
    auto *runColumn = new QVBoxLayout(run);
    auto *buttons = new QHBoxLayout;
    m_measure = new QPushButton(tr("Measure"));
    connect(m_measure, &QPushButton::clicked, this, &VolumeWindow::measure);
    m_stopButton = new QPushButton(tr("Stop"));
    connect(m_stopButton, &QPushButton::clicked, this, [this] { m_stop = true; });
    m_save = new QPushButton(tr("Save Result (.vtu)…"));
    m_save->setToolTip(tr("For ParaView, and other programs that read VTK files"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        const QString ending = QStringLiteral(".vtu");
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Result"), QStringLiteral("volume") + ending,
                                                          tr("VTK unstructured grids (*.vtu)"));
        if (!path.isEmpty())
            save(path.endsWith(ending, Qt::CaseInsensitive) ? path : path + ending);
    });
    buttons->addWidget(m_measure);
    buttons->addWidget(m_stopButton);
    buttons->addStretch(1);
    buttons->addWidget(m_save);
    runColumn->addLayout(buttons);
    auto *voxelRow = new QFormLayout;
    m_voxel = new QDoubleSpinBox;
    m_voxel->setRange(0.0, 100.0);
    m_voxel->setDecimals(6);
    m_voxel->setSuffix(tr(" mm"));
    m_voxel->setSpecialValueText(tr("not given"));
    m_voxel->setFocusPolicy(Qt::StrongFocus);
    m_voxel->setToolTip(tr("One side of a voxel, from the scanner's own record. It is written in the saved file and "
                           "changes nothing that is measured."));
    connect(m_voxel, &QDoubleSpinBox::valueChanged, this, &VolumeWindow::readOut);
    voxelRow->addRow(tr("Voxel side"), m_voxel);
    runColumn->addLayout(voxelRow);
    m_stage = new QLabel;
    m_progress = new QProgressBar;
    runColumn->addWidget(m_stage);
    runColumn->addWidget(m_progress);
    m_stage->hide();
    m_progress->hide();
    m_report = new NoteLabel;
    runColumn->addWidget(m_report);
    column->addWidget(run);
    column->addStretch(1);

    auto *scroll = new PanelScrollArea;
    scroll->setWidget(panel);
    split->addWidget(scroll);

    auto *pictures = new QWidget;
    auto *pictureColumn = new QVBoxLayout(pictures);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Show")));
    m_shown = new QComboBox;
    m_shown->addItems({tr("Reference volume"), tr("Second volume")});
    connect(m_shown, &QComboBox::currentIndexChanged, this, &VolumeWindow::showVolumes);
    top->addWidget(m_shown);
    top->addWidget(new QLabel(tr("with")));
    m_channel = new QComboBox;
    connect(m_channel, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_filling)
            showMap();
    });
    top->addWidget(m_channel, 1);
    m_leaveOut = new QCheckBox(tr("Leave out the average movement"));
    m_leaveOut->setToolTip(tr("How far the whole specimen was carried says where it was put, not what happened inside it."));
    connect(m_leaveOut, &QCheckBox::toggled, this, &VolumeWindow::showMap);
    top->addWidget(m_leaveOut);
    pictureColumn->addLayout(top);
    m_channelNote = new NoteLabel;
    pictureColumn->addWidget(m_channelNote);

    auto *slices = new QGridLayout;
    // x-y as the scanner made it, the other two beside and below it so that an
    // axis they share runs the same way in both
    m_views = {new SliceView(0, 1), new SliceView(2, 1), new SliceView(0, 2)};
    for (size_t i = 0; i < 3; i++) {
        auto *cell = new QVBoxLayout;
        SliceView *view = m_views[i];
        const size_t t = size_t(view->through());
        cell->addWidget(view, 1);
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel(QLatin1String(kAxis[t])));
        m_sliders[t] = new QSlider(Qt::Horizontal);
        connect(m_sliders[t], &QSlider::valueChanged, this, [this, t](int value) {
            if (m_filling)
                return;
            std::array<int, 3> place = m_place;
            place[t] = value;
            goTo(place);
        });
        row->addWidget(m_sliders[t], 1);
        cell->addLayout(row);
        slices->addLayout(cell, int(i) / 2, int(i) % 2);
        connect(view, &SliceView::picked, this, &VolumeWindow::goTo);
        connect(view, &SliceView::boxDrawn, this, [this](int right, int from, int to, int down, int fromDown, int toDown) {
            VolumeBox box = settings().box;
            box.from[size_t(right)] = from;
            box.to[size_t(right)] = to;
            box.from[size_t(down)] = fromDown;
            box.to[size_t(down)] = toDown;
            setBox(box);
        });
    }
    auto *corner = new QHBoxLayout;
    m_scale = new ColorScale;
    corner->addWidget(m_scale);
    m_readout = new NoteLabel;
    m_readout->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    corner->addWidget(m_readout, 1);
    slices->addLayout(corner, 1, 1);
    for (int i : {0, 1}) {
        slices->setRowStretch(i, 1);
        slices->setColumnStretch(i, 1);
    }
    pictureColumn->addLayout(slices, 1);
    split->addWidget(pictures);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);

    describe();
    showMap();
    updateButtons();
}

VolumeWindow::~VolumeWindow()
{
    // The worker uses this window's members until it ends.
    m_stop = true;
    if (m_worker)
        m_worker->wait();
}

VolumeSettings VolumeWindow::settings() const
{
    VolumeSettings s;
    s.subsetRadius = m_radius->value();
    s.step = m_step->value();
    s.leastCorrelation = m_least->value();
    s.secondPass = m_again->isChecked();
    s.strain = m_strain->isChecked();
    s.strainRadius = m_strainRadius->value();
    s.strainMeasure = StrainMeasure(m_strainForm->currentData().toInt());
    for (size_t d = 0; d < 3; d++) {
        s.box.from[d] = std::min(m_from[d]->value(), m_to[d]->value());
        s.box.to[d] = std::max(m_from[d]->value(), m_to[d]->value());
    }
    return s;
}

void VolumeWindow::ask(bool reference)
{
    const QStringList files = QFileDialog::getOpenFileNames(
        this, reference ? tr("Open Reference Volume") : tr("Open Second Volume"), {},
        tr("Volumes and slices (*.tif *.tiff *.png *.bmp *.emd *.bin)"));
    if (!files.isEmpty())
        open(files, reference);
}

void VolumeWindow::openReference(const QStringList &files) { open(files, true); }
void VolumeWindow::openTarget(const QStringList &files) { open(files, false); }

void VolumeWindow::open(const QStringList &files, bool reference)
{
    if (isBusy())
        return;
    // both filled in the background and read when it is over
    auto volume = std::make_shared<Volume>();
    auto why = std::make_shared<QString>();
    m_stage->setText(tr("Reading %1…").arg(QFileInfo(files.first()).fileName()));
    work([volume, why, files] { *volume = Volume::read(files, why.get()); }, [this, volume, why, reference] {
        if (!volume->isValid()) {
            // what was open stays open, and the reason goes where a reader is looking
            (reference ? m_referenceNote : m_targetNote)->setText(*why);
            emit said(*why);
            return;
        }
        dropResult();
        const double carried = m_reference.record().voxelMm;
        (reference ? m_reference : m_target) = *volume;
        const VolumeRecord &r = volume->record();
        emit said(tr("Opened %1 as the %2 volume: %3, %4, SHA-256 %5.")
                      .arg(r.name, reference ? tr("reference") : tr("second"), r.describe(), r.valueType, r.sha256));
        if (reference) {
            // What the file says. ⚑ A side read from the file before is not this one's, and
            // a wrong scale cannot be seen in a result; one typed by hand stays.
            if (r.voxelMm > 0 || (carried > 0 && std::abs(m_voxel->value() - carried) < 1e-6))
                m_voxel->setValue(r.voxelMm);
            setBox({});
            m_place = {r.x / 2, r.y / 2, r.z / 2};
        }
        const QSignalBlocker quiet(m_shown);
        m_shown->setCurrentIndex(reference ? 0 : 1);
        showVolumes();
        describe();
    });
}

void VolumeWindow::work(std::function<void()> inBackground, std::function<void()> then)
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
        updateButtons();
        emit finished();
    });
    m_progress->setRange(0, 0);
    m_stage->show();
    m_progress->show();
    updateButtons();
    m_worker->start();
}

void VolumeWindow::measure()
{
    if (isBusy() || !m_reference.isValid() || !m_target.isValid())
        return;
    dropResult();
    auto result = std::make_shared<VolumeResult>();
    m_stage->setText(tr("Measuring"));
    work([this, result, a = m_reference, b = m_target, s = settings()] {
        *result = measureVolume(a, b, s, [this](qint64 done, qint64 total, const QString &stage) {
            QMetaObject::invokeMethod(this, [this, done, total, stage] {
                m_stage->setText(total > 0 ? tr("%1: %2 of %3 points").arg(stage, QLocale().toString(done), QLocale().toString(total))
                                           : stage);
                // the step from one stage to the next has no length known beforehand
                m_progress->setRange(0, total > 0 ? 1000 : 0);
                m_progress->setValue(total > 0 ? int(1000 * done / total) : 0);
            });
        }, &m_stop);
    }, [this, result] {
        m_result = *result;
        m_average = averageMovement(m_result);
        const QString report = volumeReport(m_result);
        m_report->setText(report);
        emit said(report);
        {
            const QSignalBlocker quiet(m_shown);
            m_shown->setCurrentIndex(0);
        }
        m_filling = true;
        const QString before = m_channel->currentText();
        m_channel->clear();
        for (const VolumeChannelInfo &info : volumeChannels(m_result))
            m_channel->addItem(info.name, int(info.channel));
        m_channel->setCurrentIndex(std::max(0, m_channel->findText(before)));
        m_filling = false;
        showVolumes();
    });
}

void VolumeWindow::save(const QString &path)
{
    if (m_result.solved == 0)
        return;
    const QString why = writeVolumeResult(path, m_result, {QCoreApplication::applicationVersion(),
                                                           QStringLiteral(SURVIEW_OPENCORR_PIN), m_voxel->value()});
    const QString said_ = why.isEmpty() ? tr("Saved %1.").arg(QFileInfo(path).fileName()) : why;
    m_report->setText(volumeReport(m_result) + QLatin1Char(' ') + said_);
    emit said(said_);
}

void VolumeWindow::setBox(const VolumeBox &box)
{
    const VolumeRecord &r = m_reference.record();
    const std::array<int, 3> size{r.x, r.y, r.z};
    m_filling = true;
    for (size_t d = 0; d < 3; d++) {
        for (QSpinBox *edge : {m_from[d], m_to[d]})
            edge->setRange(0, std::max(0, size[d] - 1));
        m_from[d]->setValue(box.isValid() ? box.from[d] : 0);
        m_to[d]->setValue(box.isValid() ? box.to[d] : size[d] - 1);
    }
    m_filling = false;
    describe();
}

void VolumeWindow::dropResult()
{
    m_result = {};
    m_average = {};
    m_report->setText({});
    m_filling = true;
    m_channel->clear();
    m_filling = false;
    showMap();
}

void VolumeWindow::describe()
{
    const auto about = [](const Volume &volume, const QString &missing) {
        const VolumeRecord &r = volume.record();
        if (!volume.isValid())
            return missing;
        return tr("%1: %2. %3 values from %4 to %5.")
            .arg(r.name, r.describe(), r.valueType).arg(r.least, 0, 'g', 6).arg(r.most, 0, 'g', 6);
    };
    m_referenceNote->setText(about(m_reference, tr("The scan to compare with, usually of the unloaded specimen. One TIFF "
                                                    "file holding every slice, or all the slice files at once; they are "
                                                    "put in the order of the numbers in their names.")));
    m_targetNote->setText(about(m_target, tr("The scan after it was loaded, made with the same scanner settings.")));

    const VolumeSettings s = settings();
    const VolumeRecord &r = m_reference.record();
    QStringList plan;
    bool possible = m_reference.isValid();
    if (possible) {
        const VolumeGrid grid = volumeGrid(r.x, r.y, r.z, s);
        possible = grid.isValid();
        if (possible) {
            plan << tr("%1 points, %2 x %3 x %4, each followed as a cube of %5 voxels a side, the white square in the slices.")
                        .arg(QLocale().toString(grid.points())).arg(grid.count[0]).arg(grid.count[1]).arg(grid.count[2])
                        .arg(2 * s.subsetRadius + 1);
            if (m_target.isValid())
                plan << tr("It takes about %1 of memory.").arg(gigabytes(volumeMemory(r, m_target.record())));
            if (s.strain && s.strainRadius <= 1.5 * s.step)
                plan << tr("The strain radius reaches too few neighbors to fit strain; make it two grid steps or more.");
        } else {
            plan << grid.refusal;
        }
        if (m_drawBox->isChecked())
            plan << tr("Drag over a slice to draw the box.");
    } else {
        plan << tr("Open a reference volume first.");
    }
    m_plan->setText(plan.join(QLatin1Char(' ')));
    for (SliceView *view : m_views) {
        const bool there = m_reference.isValid() && m_shown->currentIndex() == 0;
        view->setBox(there ? s.box : VolumeBox{});
        view->setCube(there ? s.subsetRadius : 0);
    }
    m_measure->setProperty("possible", possible);
    updateButtons();
}

void VolumeWindow::updateButtons()
{
    const bool busy = isBusy();
    m_openReference->setEnabled(!busy);
    m_openTarget->setEnabled(!busy);
    m_choices->setEnabled(!busy && m_reference.isValid());
    m_measure->setEnabled(!busy && m_target.isValid() && m_measure->property("possible").toBool());
    m_stopButton->setEnabled(busy);
    m_save->setEnabled(!busy && m_result.solved > 0);
}

void VolumeWindow::showVolumes()
{
    const Volume &shown = m_shown->currentIndex() == 0 ? m_reference : m_target;
    for (SliceView *view : m_views)
        view->setVolume(shown);
    const VolumeRecord &r = shown.record();
    m_filling = true;
    const std::array<int, 3> size{r.x, r.y, r.z};
    for (size_t d = 0; d < 3; d++)
        m_sliders[d]->setRange(0, std::max(0, size[d] - 1));
    m_filling = false;
    describe();
    showMap();
    goTo(m_place);
}

void VolumeWindow::goTo(std::array<int, 3> place)
{
    m_filling = true;
    for (size_t d = 0; d < 3; d++) {
        m_sliders[d]->setValue(place[d]);
        place[d] = m_sliders[d]->value();
    }
    m_filling = false;
    m_place = place;
    for (SliceView *view : m_views)
        view->setPlace(place);
    readOut();
}

VolumeChannelInfo VolumeWindow::channel() const
{
    for (const VolumeChannelInfo &info : volumeChannels(m_result))
        if (int(info.channel) == m_channel->currentData().toInt())
            return info;
    return volumeChannels(m_result).first();
}

void VolumeWindow::showMap()
{
    const bool measured = m_result.solved > 0;
    // ⚑ The points stand in the reference. Over the second volume they would lie
    // beside what they belong to, by the movement itself.
    const bool onReference = m_shown->currentIndex() == 0;
    m_channel->setEnabled(measured && onReference);
    const VolumeChannelInfo info = channel();
    const bool movement = info.channel <= VolumeChannel::W;
    m_leaveOut->setEnabled(measured && onReference && movement);
    if (!measured || !onReference) {
        for (SliceView *view : m_views)
            view->setMap(nullptr, info.channel, {}, {});
        m_scale->clear();
        m_channelNote->setText(measured ? tr("The map belongs to the reference volume, where the points stand.")
                                        : tr("Click in a slice to move the other two there; the wheel goes through the slices."));
        readOut();
        return;
    }
    const std::array<double, 3> taken = m_leaveOut->isChecked() ? m_average : std::array<double, 3>{};
    double least = INFINITY, most = -INFINITY;
    for (const VolumePoint &point : std::as_const(m_result.points)) {
        const double value = volumeValue(point, info.channel, taken, m_result.reference.voxelShape);
        if (std::isfinite(value)) {
            least = std::min(least, value);
            most = std::max(most, value);
        }
    }
    if (info.flag) {
        least = 0;
        most = 1;
    } else if (!(least <= most)) {
        least = most = 0;
    } else if (info.diverging) {
        most = std::max(std::abs(least), std::abs(most));
        least = -most;
    }
    if (!(most > least))
        most = least + 1e-6;
    buildFieldColourTable(m_table, info.diverging, info.flag, least, most);
    const auto colors = [table = m_table](double value) {
        double c[3];
        table->GetColor(value, c);
        return qRgb(int(255 * c[0]), int(255 * c[1]), int(255 * c[2]));
    };
    for (SliceView *view : m_views)
        view->setMap(&m_result, info.channel, taken, colors);
    m_scale->show(least, most, info.unit, info.flag, colors);
    QString note = info.note;
    if (movement && m_leaveOut->isChecked())
        note += QLatin1Char(' ') + tr("The average movement, %1, %2 and %3 voxels, is left out.")
                                       .arg(m_average[0], 0, 'f', 2).arg(m_average[1], 0, 'f', 2).arg(m_average[2], 0, 'f', 2);
    m_channelNote->setText(note + QLatin1Char(' ') + tr("Where the scan shows through, nothing was measured."));
    readOut();
}

void VolumeWindow::readOut()
{
    const Volume &shown = m_shown->currentIndex() == 0 ? m_reference : m_target;
    if (!shown.isValid()) {
        m_readout->setText({});
        return;
    }
    QStringList lines;
    lines << tr("Voxel %1, %2, %3: gray value %4").arg(m_place[0]).arg(m_place[1]).arg(m_place[2])
                 .arg(shown.at(m_place[0], m_place[1], m_place[2]), 0, 'g', 6);
    if (m_result.solved > 0 && m_shown->currentIndex() == 0) {
        const VolumePoint *p = m_views[0]->pointAt(m_place);
        if (!p) {
            lines << tr("No point was placed here.");
        } else {
            lines << tr("Nearest point: %1, %2, %3").arg(p->x).arg(p->y).arg(p->z);
            if (p->contradicted) {
                lines << tr("Not measured: it was found far from where its neighbors went.");
            } else if (!p->solved) {
                lines << tr("Not measured: this cube was not found again well enough.");
            } else {
                lines << tr("Moved %1, %2, %3 voxels").arg(p->u, 0, 'f', 3).arg(p->v, 0, 'f', 3).arg(p->w, 0, 'f', 3);
                if (const double mm = m_voxel->value(); mm > 0) {
                    lines << tr("which is %1, %2, %3 mm").arg(p->u * mm, 0, 'g', 4).arg(p->v * mm * m_result.reference.voxelShape[1], 0, 'g', 4)
                                 .arg(p->w * mm * m_result.reference.voxelShape[2], 0, 'g', 4);
                }
                if (p->noise >= 0)
                    lines << tr("Noise floor %1 voxels").arg(p->noise, 0, 'g', 2);
                lines << tr("Correlation %1%2").arg(p->zncc, 0, 'f', 3).arg(p->recovered ? tr(", on a second try") : QString());
                if (p->strainFitted) {
                    lines << tr("Strain xx %1, yy %2, zz %3").arg(p->strain[0], 0, 'g', 3).arg(p->strain[1], 0, 'g', 3).arg(p->strain[2], 0, 'g', 3)
                          << tr("Shear xy %1, yz %2, zx %3").arg(p->strain[3], 0, 'g', 3).arg(p->strain[4], 0, 'g', 3).arg(p->strain[5], 0, 'g', 3);
                } else if (m_result.settings.strain) {
                    lines << tr("Too few points around it to fit strain.");
                }
            }
        }
    }
    m_readout->setText(lines.join(QLatin1Char('\n')));
}
