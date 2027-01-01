#include "gui/VolumeWindow.h"

#include "core/VolumeBlocks.h"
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
#include <QHeaderView>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <vtkLookupTable.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

// DICOM files often have no ending at all, so "all files" has to be there to choose.
QString volumeFiles()
{
    return QObject::tr("Volumes and slices (*.tif *.tiff *.png *.bmp *.emd *.dcm *.ima *.nii *.nii.gz *.nrrd *.nhdr *.bin);;"
                       "All files, for DICOM without an ending (*)");
}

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

    auto *volumes = new QGroupBox(tr("1. Scans of the same specimen"));
    auto *volumeColumn = new QVBoxLayout(volumes);
    const auto opener = [&](const QString &text, bool reference, NoteLabel *&note) {
        auto *button = new QPushButton(text);
        button->setToolTip(reference ? tr("One file holding the whole volume, or all the slices of the scan as a file each")
                                     : tr("Files that hold a volume each are a scan each. Slices chosen together are one scan."));
        connect(button, &QPushButton::clicked, this, [this, reference] { ask(reference); });
        volumeColumn->addWidget(button, 0, Qt::AlignLeft);
        note = new NoteLabel;
        volumeColumn->addWidget(note);
        return button;
    };
    m_openReference = opener(tr("Open Reference Volume…"), true, m_referenceNote);
    m_addScans = opener(tr("Add Later Scans…"), false, m_targetNote);
    m_list = new QTableWidget(0, 4);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->verticalHeader()->hide();
    m_list->setHorizontalHeaderLabels({tr("Scan"), {}, tr("Force, N"), tr("Points found")});
    m_list->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2, 3})
        m_list->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_list->setMinimumHeight(150);
    connect(m_list, &QTableWidget::cellChanged, this, &VolumeWindow::cellChanged);
    connect(m_list, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (!m_filling && row >= 0)
            choose(row - 1);
    });
    volumeColumn->addWidget(m_list);
    auto *under = new QHBoxLayout;
    m_remove = new QPushButton(tr("Remove"));
    m_remove->setToolTip(tr("Takes the chosen scan out of the list. Its files stay."));
    connect(m_remove, &QPushButton::clicked, this, &VolumeWindow::removeScan);
    under->addWidget(m_remove);
    under->addStretch(1);
    auto *unitLabel = new QLabel(tr("Times in"));
    under->addWidget(unitLabel);
    m_timeUnit = new QComboBox;
    m_timeUnit->addItem(tr("seconds"), 1.0);
    m_timeUnit->addItem(tr("minutes"), 60.0);
    m_timeUnit->addItem(tr("hours"), 3600.0);
    m_timeUnit->addItem(tr("days"), 86400.0);
    m_timeUnit->setCurrentIndex(2);
    m_timeUnit->setFocusPolicy(Qt::StrongFocus);
    unitLabel->setBuddy(m_timeUnit);
    connect(m_timeUnit, &QComboBox::currentIndexChanged, this, &VolumeWindow::fillScans);
    under->addWidget(m_timeUnit);
    volumeColumn->addLayout(under);
    auto *typed = new NoteLabel;
    typed->setText(tr("Type when each scan was made and the force on the specimen, if you know them, "
                                             "even after a run. The Plot panel in the main window draws the "
                                             "curves against them."));
    volumeColumn->addWidget(typed);
    column->addWidget(volumes);

    auto *setup = new QGroupBox(tr("2. What to measure"));
    auto *setupColumn = new QVBoxLayout(setup);
    m_choices = new QWidget;
    auto *form = m_form = new QFormLayout(m_choices);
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
    m_leaveChanged = new QCheckBox(tr("Leave out material that changed"));
    m_leaveChanged->setChecked(start.leaveOutChanged);
    m_leaveChanged->setToolTip(tr("A pore that grew or a crack that opened pulls at every cube that holds it. Where a scan laid "
                                  "back over the first still differs far more than around it, the points are measured without."));
    connect(m_leaveChanged, &QCheckBox::toggled, this, &VolumeWindow::describe);
    form->addRow(m_leaveChanged);
    m_ownSide = new QCheckBox(tr("Measure each side of a crack by itself"));
    m_ownSide->setChecked(start.ownSide);
    m_ownSide->setToolTip(tr("A cube that reaches across a crack answers in between its two sides, and a strain fitted across it shows the "
                             "crack opening as strain. Where a crack is found, each point goes by its own side."));
    connect(m_ownSide, &QCheckBox::toggled, this, &VolumeWindow::describe);
    form->addRow(m_ownSide);
    m_through = new QCheckBox(tr("Follow lost points through the scans between"));
    m_through->setChecked(start.throughScans);
    m_through->setToolTip(tr("In a series, a point the first scan no longer finds is followed from a later one, and the "
                             "movements are added. Such points are marked."));
    form->addRow(m_through);
    connect(m_through, &QCheckBox::toggled, this, &VolumeWindow::describe);
    m_card = new QCheckBox(tr("Use the graphics card"));
    m_card->setToolTip(tr("Matches the cubes on the graphics card, which is several times faster. The answers are the same but for rounding. It is "
                          "never taken unless this is ticked, and is not saved with the project."));
    connect(m_card, &QCheckBox::toggled, this, &VolumeWindow::describe);
    form->addRow(m_card);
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
        qobject_cast<QLabel *>(form->labelForField(row))->setBuddy(m_from[d]);
    }
    auto *boxes = new QHBoxLayout;
    m_drawBox = new QPushButton(tr("Draw the Box"));
    m_drawBox->setCheckable(true);
    m_drawBox->setToolTip(tr("Drag over a slice. It sets the two directions of that slice; drag over another for the third."));
    connect(m_drawBox, &QPushButton::toggled, this, [this](bool on) {
        if (on)
            m_shown->setCurrentIndex(0);    // boxes are the reference's, and seen only on it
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
    auto *still = new QHBoxLayout;
    m_addGround = new QPushButton(tr("Box Is Still Ground"));
    m_addGround->setToolTip(tr("Something in the scan that did not deform and did not move against the scanner's table, such as "
                               "a platen or a glass ball. Draw the box on it first."));
    connect(m_addGround, &QPushButton::clicked, this, [this] {
        m_shown->setCurrentIndex(0);
        setGround(m_ground + QVector<VolumeBox>{settings().box});
        setBox({});
    });
    m_noGround = new QPushButton(tr("No Still Ground"));
    connect(m_noGround, &QPushButton::clicked, this, [this] { setGround({}); });
    still->addWidget(m_addGround);
    still->addWidget(m_noGround);
    still->addStretch(1);
    form->addRow(still);
    m_groundNote = new NoteLabel;
    m_rule = new QComboBox;
    m_rule->addItem(tr("Everything in the box"), int(VolumeMaterial::Rule::Everything));
    m_rule->addItem(tr("What has its gray values"), int(VolumeMaterial::Rule::GrayValues));
    m_rule->addItem(tr("What another volume marks"), int(VolumeMaterial::Rule::File));
    m_rule->setFocusPolicy(Qt::StrongFocus);
    form->addRow(tr("Specimen is"), m_rule);
    m_grayRow = new QWidget;
    auto *grays = new QHBoxLayout(m_grayRow);
    grays->setContentsMargins(0, 0, 0, 0);
    const auto gray = [&](const QString &tip) {
        auto *value = new QDoubleSpinBox;
        value->setRange(-1e30, 1e30);
        value->setKeyboardTracking(false);
        value->setFocusPolicy(Qt::StrongFocus);
        value->setMinimumWidth(70);
        value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        value->setToolTip(tip);
        connect(value, &QDoubleSpinBox::valueChanged, this, &VolumeWindow::materialChanged);
        return value;
    };
    m_grayFrom = gray(tr("Air is darker than this. Click in a slice to read a voxel's gray value."));
    m_grayTo = gray(tr("A metal holder is often brighter than this."));
    grays->addWidget(m_grayFrom, 1);
    grays->addWidget(new QLabel(tr("to")));
    grays->addWidget(m_grayTo, 1);
    form->addRow(tr("Gray values from"), m_grayRow);
    m_pores = spin(0, 200, start.material.pores);
    m_pores->setSuffix(tr(" voxels wide"));
    m_pores->setToolTip(tr("Pores and gaps up to this belong to the specimen. Make it wider than the pores of a foam."));
    connect(m_pores, &QSpinBox::valueChanged, this, &VolumeWindow::materialChanged);
    form->addRow(tr("With gaps up to"), m_pores);
    m_materialOpen = new QPushButton(tr("Open Marking Volume…"));
    m_materialOpen->setToolTip(tr("From another program, of the same size as the reference: 0 where there is no specimen."));
    connect(m_materialOpen, &QPushButton::clicked, this, &VolumeWindow::chooseMaterialFile);
    form->addRow(m_materialOpen);
    m_mark = new QComboBox;
    m_mark->addItem(tr("Any but 0"), 0);
    m_mark->setFocusPolicy(Qt::StrongFocus);
    m_mark->setToolTip(tr("Other programs number the parts of a scan, and a holder has a number as well."));
    connect(m_mark, &QComboBox::currentIndexChanged, this, &VolumeWindow::materialChanged);
    form->addRow(tr("Its mark is"), m_mark);
    connect(m_rule, &QComboBox::currentIndexChanged, this, &VolumeWindow::materialChanged);
    m_materialNote = new NoteLabel;
    setupColumn->addWidget(m_choices);
    setupColumn->addWidget(m_materialNote);
    setupColumn->addWidget(m_groundNote);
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
    m_save = new QPushButton(tr("Save Result…"));
    m_save->setToolTip(tr("For ParaView, and other programs that read VTK files"));
    connect(m_save, &QPushButton::clicked, this, [this] {
        const bool several = m_results.size() > 1;
        const QString ending = several ? QStringLiteral(".pvd") : QStringLiteral(".vtu");
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Result"), QStringLiteral("volume") + ending,
                                                          several ? tr("ParaView series, one .vtu per scan (*.pvd)")
                                                                  : tr("VTK unstructured grids (*.vtu)"));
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

    auto *places = new QGroupBox(tr("4. Landmarks, for another program"));
    auto *placeColumn = new QVBoxLayout(places);
    auto *placeButtons = new QHBoxLayout;
    m_addLandmark = new QPushButton(tr("Mark Landmark"));
    m_addLandmark->setToolTip(tr("Marks the place where the three slices meet"));
    connect(m_addLandmark, &QPushButton::clicked, this, [this] {
        const VolumeLandmark mark{nextLandmarkName(m_landmarks), {double(m_place[0]), double(m_place[1]), double(m_place[2])}};
        setLandmarks(m_landmarks + QVector<VolumeLandmark>{mark});
        m_landmarkList->selectRow(int(m_landmarks.size()) - 1);
        emit said(tr("Marked landmark %1 at x %2, y %3, z %4 of the reference volume.").arg(mark.name)
                      .arg(m_place[0]).arg(m_place[1]).arg(m_place[2]));
    });
    m_removeLandmark = new QPushButton(tr("Remove Landmark"));
    connect(m_removeLandmark, &QPushButton::clicked, this, [this] {
        const int row = m_landmarkList->currentRow();
        if (row < 0 || row >= m_landmarks.size())
            return;
        emit said(tr("Removed landmark %1.").arg(m_landmarks.at(row).name));
        QVector<VolumeLandmark> left = m_landmarks;
        left.removeAt(row);
        setLandmarks(left);
    });
    placeButtons->addWidget(m_addLandmark);
    placeButtons->addWidget(m_removeLandmark);
    placeButtons->addStretch(1);
    placeColumn->addLayout(placeButtons);
    m_landmarkList = new QTableWidget(0, 4);
    m_landmarkList->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_landmarkList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_landmarkList->verticalHeader()->hide();
    m_landmarkList->setHorizontalHeaderLabels({tr("Landmark"), tr("x, voxels"), tr("y, voxels"), tr("z, voxels")});
    m_landmarkList->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_landmarkList->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_landmarkList->setMinimumHeight(110);
    connect(m_landmarkList, &QTableWidget::cellChanged, this, &VolumeWindow::landmarkEdited);
    connect(m_landmarkList, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (m_filling || row < 0 || row >= m_landmarks.size())
            return;
        const auto at = m_landmarks.at(row).at;
        m_shown->setCurrentIndex(0);
        goTo({int(std::lround(at[0])), int(std::lround(at[1])), int(std::lround(at[2]))});
        updateButtons();
    });
    placeColumn->addWidget(m_landmarkList);
    m_landmarkNote = new NoteLabel;
    placeColumn->addWidget(m_landmarkNote);
    column->addWidget(places);
    column->addStretch(1);

    auto *scroll = new PanelScrollArea;
    scroll->setWidget(panel);
    split->addWidget(scroll);

    auto *pictures = new QWidget;
    auto *pictureColumn = new QVBoxLayout(pictures);
    auto *top = new QHBoxLayout;
    m_shown = new QComboBox;
    auto *show = new QLabel(tr("Show"));
    show->setBuddy(m_shown);
    top->addWidget(show);
    m_shown->addItems({tr("Reference volume"), tr("Scan chosen in the list")});
    connect(m_shown, &QComboBox::currentIndexChanged, this, [this] { choose(m_chosen); });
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

    // A slider moves many times a second, and the curves are drawn anew each time.
    m_soon = new QTimer(this);
    m_soon->setSingleShot(true);
    m_soon->setInterval(200);
    connect(m_soon, &QTimer::timeout, this, &VolumeWindow::curvesChanged);

    m_findSoon = new QTimer(this);
    m_findSoon->setSingleShot(true);
    m_findSoon->setInterval(300);
    connect(m_findSoon, &QTimer::timeout, this, &VolumeWindow::findTheMaterial);

    fillScans();
    materialChanged();
    showMap();
    updateButtons();
}

VolumeWindow::~VolumeWindow()
{
    // The worker uses this window's members until it ends.
    m_stop = true;
    if (m_worker)
        m_worker->wait();
    if (m_finder)
        m_finder->wait();
}

bool VolumeWindow::isFinding() const { return m_finder || m_findSoon->isActive(); }

VolumeMaterial VolumeWindow::material() const
{
    VolumeMaterial m;
    m.rule = VolumeMaterial::Rule(m_rule->currentData().toInt());
    m.least = std::min(m_grayFrom->value(), m_grayTo->value());
    m.most = std::max(m_grayFrom->value(), m_grayTo->value());
    m.pores = m_pores->value();
    m.file = m_materialFile;
    m.mark = m_mark->currentData().toInt();
    return m;
}

void VolumeWindow::setMaterial(const VolumeMaterial &material)
{
    const bool filling = std::exchange(m_filling, true);
    m_rule->setCurrentIndex(std::max(0, m_rule->findData(int(material.rule))));
    m_grayFrom->setRange(-1e30, 1e30);
    m_grayTo->setRange(-1e30, 1e30);
    m_grayFrom->setValue(material.least);
    m_grayTo->setValue(material.most);
    m_pores->setValue(material.pores);
    m_materialFile = material.file;
    fillMarks({}, material.mark);
    m_filling = filling;
    materialChanged();
}

void VolumeWindow::fillMarks(const std::vector<VolumeMark> &marks, int chosen)
{
    const bool filling = std::exchange(m_filling, true);
    m_mark->clear();
    m_mark->addItem(tr("Any but 0"), 0);
    const VolumeRecord &r = m_reference.record();
    const double all = double(r.x) * r.y * r.z;
    for (const VolumeMark &one : marks)
        m_mark->addItem(tr("%1 (%2 % of the volume)").arg(one.value).arg(100 * double(one.count) / all, 0, 'g', 3), one.value);
    if (m_mark->findData(chosen) < 0)
        m_mark->addItem(QString::number(chosen), chosen);
    m_mark->setCurrentIndex(m_mark->findData(chosen));
    m_filling = filling;
}

void VolumeWindow::chooseMaterialFile()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Open Marking Volume"), {},
                                                            volumeFiles());
    if (!files.isEmpty())
        setMaterialFile(files);
}

void VolumeWindow::setMaterialFile(const QStringList &files)
{
    VolumeMaterial m = material();
    m.rule = VolumeMaterial::Rule::File;
    m.file = {};
    m.file.files = files;
    m.file.name = QFileInfo(files.first()).fileName();
    m.mark = 0;
    setMaterial(m);
}

void VolumeWindow::materialChanged()
{
    if (m_filling)
        return;
    const auto rule = VolumeMaterial::Rule(m_rule->currentData().toInt());
    m_form->setRowVisible(m_grayRow, rule == VolumeMaterial::Rule::GrayValues);
    m_form->setRowVisible(m_pores, rule == VolumeMaterial::Rule::GrayValues);
    m_form->setRowVisible(m_materialOpen, rule == VolumeMaterial::Rule::File);
    // with one mark in the file there is nothing to choose
    m_form->setRowVisible(m_mark, rule == VolumeMaterial::Rule::File && (m_mark->count() > 2 || m_mark->currentIndex() > 0));
    // ⚑ The line in the slices goes with the choice it was drawn for: describe() takes it away.
    m_materialAsked++;
    m_material.reset();
    m_materialTrouble.clear();
    const bool ask = m_reference.isValid() && rule != VolumeMaterial::Rule::Everything
                     && !(rule == VolumeMaterial::Rule::File && m_materialFile.files.isEmpty());
    if (ask)
        m_findSoon->start();
    else
        m_findSoon->stop();
    m_materialNote->setText(rule == VolumeMaterial::Rule::Everything
                                ? tr("Air and a holder pull at the cubes that reach into them. Say what the specimen is, and they are "
                                     "left out.")
                            : ask ? tr("Finding the specimen…")
                            : m_reference.isValid() ? tr("Open the volume that marks the specimen.") : QString());
    describe();
}

void VolumeWindow::findTheMaterial()
{
    if (m_finder) {
        m_findSoon->start();        // one at a time; the last one asked for counts
        return;
    }
    struct Found
    {
        VolumeMaterial material;
        std::shared_ptr<MaterialMask> mask = std::make_shared<MaterialMask>();
        double usable = 1;
    };
    auto found = std::make_shared<Found>();
    found->material = material();
    m_finder = QThread::create([found, reference = m_reference] {
        VolumeMaterial &m = found->material;
        try {
            if (m.rule == VolumeMaterial::Rule::GrayValues && !(m.most > m.least)) {
                m.least = suggestedGrayLimit(reference);
                m.most = reference.record().most;
            }
            if (m.rule == VolumeMaterial::Rule::File && m.file.sha256.isEmpty()) {
                const Volume file = Volume::read(m.file.files, &found->mask->trouble);
                if (!file.isValid())
                    return;
                m.file = file.record();
            }
            *found->mask = findMaterial(reference, m);
            if (found->mask->isValid())
                found->usable = found->mask->usable();
        } catch (const std::bad_alloc &) {
            found->mask->trouble = tr("There is not enough memory to find the specimen in a volume of this size.");
        }
    });
    m_finder->setParent(this);
    connect(m_finder, &QThread::finished, this, [this, found, asked = m_materialAsked] {
        m_finder->deleteLater();
        m_finder = nullptr;
        if (asked == m_materialAsked) {
            const VolumeRecord &r = m_reference.record();
            m_filling = true;
            const int decimals = r.most - r.least >= 50 ? 1 : 5;
            for (QDoubleSpinBox *value : {m_grayFrom, m_grayTo}) {
                value->setDecimals(decimals);
                value->setSingleStep((r.most - r.least) / 200);
            }
            m_grayFrom->setValue(found->material.least);
            m_grayTo->setValue(found->material.most);
            m_filling = false;
            m_materialFile = found->material.file;
            m_materialTrouble = found->mask->trouble;
            const bool isFile = found->material.rule == VolumeMaterial::Rule::File;
            if (isFile) {
                fillMarks(found->mask->marks, found->material.mark);
                m_form->setRowVisible(m_mark, m_mark->count() > 2 || m_mark->currentIndex() > 0);
            }
            if (found->mask->isValid()) {
                m_material = found->mask;
                QString note = tr("%1 % of the volume, inside the line in the slices. Points are placed there only, and what "
                                  "is darkened is left out of their cubes.").arg(100 * m_material->share(), 0, 'g', 3);
                if (isFile && found->material.mark == 0 && m_material->marks.size() > 1)
                    note += QLatin1Char(' ') + tr("The file has %1 marks, and all of them count. If one is a holder, choose the "
                                                  "specimen's own.").arg(m_material->marks.size());
                // ⚑ A foam marked without its pores: hardly a voxel of it is clear of an edge.
                if (found->usable < 0.5) {
                    note += QLatin1Char(' ') + (isFile ? tr("Only %1 % of it lies clear of an edge and can be used. If it has pores, fill them in the "
                                                            "marking volume: they are part of what is followed.")
                                                       : tr("Only %1 % of it lies clear of an edge and can be used. If it has pores, let wider "
                                                            "gaps belong to it.")).arg(100 * found->usable, 0, 'g', 2);
                }
                m_materialNote->setText(note);
            } else {
                m_materialNote->setText(m_materialTrouble);
            }
            describe();
        }
        emit finished();
    });
    updateButtons();
    m_finder->start();
}

VolumeSettings VolumeWindow::settings() const
{
    VolumeSettings s;
    s.subsetRadius = m_radius->value();
    s.step = m_step->value();
    s.leastCorrelation = m_least->value();
    s.secondPass = m_again->isChecked();
    s.throughScans = m_through->isChecked();
    s.leaveOutChanged = m_leaveChanged->isChecked();
    s.ownSide = m_ownSide->isChecked();
    s.strain = m_strain->isChecked();
    s.strainRadius = m_strainRadius->value();
    s.strainMeasure = StrainMeasure(m_strainForm->currentData().toInt());
    for (size_t d = 0; d < 3; d++) {
        s.box.from[d] = std::min(m_from[d]->value(), m_to[d]->value());
        s.box.to[d] = std::max(m_from[d]->value(), m_to[d]->value());
    }
    s.material = material();
    s.ground = m_ground;
    s.card = m_card->isChecked();
    return s;
}

void VolumeWindow::ask(bool reference)
{
    const QStringList files = QFileDialog::getOpenFileNames(
        this, reference ? tr("Open Reference Volume") : tr("Add Later Scans"), {},
        volumeFiles());
    if (files.isEmpty())
        return;
    if (reference)
        openReference(files);
    else
        addScans(files);
}

void VolumeWindow::openReference(const QStringList &files)
{
    if (isBusy() || files.isEmpty())
        return;
    // both filled in the background and read when it is over
    auto volume = std::make_shared<Volume>();
    auto why = std::make_shared<QString>();
    m_stage->setText(tr("Reading %1…").arg(QFileInfo(files.first()).fileName()));
    work([volume, why, files] { *volume = Volume::read(files, why.get()); }, [this, volume, why, files] {
        if (!volume->isValid()) {
            // what was open stays open, and the reason goes where a reader is looking
            m_referenceNote->setText(*why);
            emit said(*why);
            return;
        }
        dropResult();
        const double carried = m_reference.record().voxelMm;
        m_reference = *volume;
        m_first = {volume->record(), {}, {}};
        const VolumeRecord &r = volume->record();
        emit said(tr("Opened %1 as the reference volume: %2, %3, SHA-256 %4.").arg(r.name, r.describe(), r.valueType, r.sha256));
        // What the file says. ⚑ A side read from the file before is not this one's, and
        // a wrong scale cannot be seen in a result; one typed by hand stays.
        if (r.voxelMm > 0 || (carried > 0 && std::abs(m_voxel->value() - carried) < 1e-6))
            m_voxel->setValue(r.voxelMm);
        setBox({});
        // gray values are one scan's own, and a marking volume fits one size
        if (material().isChosen())
            emit said(tr("Everything counts as the specimen again: what was chosen belonged to the volume before."));
        VolumeMaterial fresh;
        fresh.pores = m_pores->value();
        setMaterial(fresh);
        if (!m_ground.isEmpty())
            emit said(tr("The still ground is no longer marked: it belonged to the volume before."));
        setGround({});
        if (!m_landmarks.isEmpty())
            emit said(tr("The landmarks were taken off: they were marked in the volume before."));
        setLandmarks({});
        m_place = {r.x / 2, r.y / 2, r.z / 2};
        {
            const QSignalBlocker quiet(m_shown);
            m_shown->setCurrentIndex(0);
        }
        fillScans();
        showVolumes();
    });
}

void VolumeWindow::addScans(const QStringList &files)
{
    if (isBusy() || files.isEmpty())
        return;
    struct Added
    {
        QVector<VolumeScan> scans;
        Volume last;
        QString why;
    };
    auto added = std::make_shared<Added>();
    m_stage->setText(tr("Reading %1…").arg(QFileInfo(files.first()).fileName()));
    work([this, added, files] {
        // Each is read whole now, so that a file that is none is known before a long run.
        for (const QStringList &scan : Volume::intoScans(files, &added->why)) {
            if (m_stop)
                return;
            QMetaObject::invokeMethod(this, [this, name = QFileInfo(scan.first()).fileName()] {
                m_stage->setText(tr("Reading %1…").arg(name));
            });
            Volume volume = Volume::read(scan, &added->why);
            if (!volume.isValid())
                return;
            added->scans << VolumeScan{volume.record(), {}, {}};
            added->last = volume;
        }
    }, [this, added] {
        if (!added->why.isEmpty())
            emit said(added->why);
        if (added->scans.isEmpty()) {
            if (!added->why.isEmpty())
                m_targetNote->setText(added->why);
            return;
        }
        dropResult();
        m_scans += added->scans;
        m_target = added->last;
        m_loaded = m_chosen = int(m_scans.size()) - 1;
        for (const VolumeScan &scan : std::as_const(added->scans)) {
            const VolumeRecord &r = scan.record;
            emit said(tr("Added %1 as a later scan: %2, %3, SHA-256 %4.").arg(r.name, r.describe(), r.valueType, r.sha256));
        }
        {
            const QSignalBlocker quiet(m_shown);
            m_shown->setCurrentIndex(1);
        }
        fillScans();
        showVolumes();
        // after the volumes, whose own words stand in the same place
        if (!added->why.isEmpty())
            m_targetNote->setText(added->why);
    });
}

VolumeSession VolumeWindow::session() const
{
    VolumeSession kept{m_first, m_scans, settings(), m_voxel->value(), m_landmarks};
    const VolumeRecord &r = m_reference.record();
    if (kept.settings.box == VolumeBox{{0, 0, 0}, {r.x - 1, r.y - 1, r.z - 1}})
        kept.settings.box = {};
    return kept;
}

void VolumeWindow::setSession(const VolumeSession &session)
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
    m_reference = m_target = {};
    m_first = session.reference;
    m_scans = session.scans;
    m_loaded = -1;
    m_chosen = int(m_scans.size()) - 1;
    const VolumeSettings &s = session.settings;
    m_filling = true;
    m_radius->setValue(s.subsetRadius);
    m_step->setValue(s.step);
    m_least->setValue(s.leastCorrelation);
    m_again->setChecked(s.secondPass);
    m_through->setChecked(s.throughScans);
    m_leaveChanged->setChecked(s.leaveOutChanged);
    m_ownSide->setChecked(s.ownSide);
    m_strain->setChecked(s.strain);
    m_strainRadius->setValue(int(std::lround(s.strainRadius)));
    m_strainForm->setCurrentIndex(std::max(0, m_strainForm->findData(int(s.strainMeasure))));
    m_voxel->setValue(session.voxelMm);
    m_filling = false;
    {
        const QSignalBlocker quiet(m_shown);
        m_shown->setCurrentIndex(0);
    }
    setMaterial(s.material);
    setGround(s.ground);
    setLandmarks(session.landmarks);
    fillScans();
    setBox({});
    showVolumes();
    if (!m_first.record.isValid())
        return;
    auto volume = std::make_shared<Volume>();
    auto why = std::make_shared<QString>();
    m_stage->setText(tr("Reading %1…").arg(m_first.record.name));
    work([volume, why, known = m_first.record] { *volume = readAgain(known, why.get()); }, [this, volume, why, box = s.box] {
        if (!volume->isValid()) {
            showVolumes();
            m_referenceNote->setText(*why);
            emit said(*why);
            return;
        }
        m_reference = *volume;
        const VolumeRecord &r = volume->record();
        setBox(box);
        QVector<VolumeLandmark> good;
        for (const VolumeLandmark &mark : std::as_const(m_landmarks)) {
            if (const QString problem = landmarkProblem(good, -1, mark, {r.x, r.y, r.z}); problem.isEmpty())
                good << mark;
            else
                emit said(tr("A landmark in the project was left out: %1").arg(problem));
        }
        setLandmarks(good);
        materialChanged();
        m_place = {r.x / 2, r.y / 2, r.z / 2};
        showVolumes();
    });
}

void VolumeWindow::removeScan()
{
    if (isBusy() || m_chosen < 0)
        return;
    dropResult();
    emit said(tr("Took %1 out of the list of scans.").arg(m_scans.at(m_chosen).record.name));
    m_scans.removeAt(m_chosen);
    m_target = {};
    m_loaded = -1;
    m_chosen = std::min(m_chosen, int(m_scans.size()) - 1);
    const QSignalBlocker quiet(m_shown);
    m_shown->setCurrentIndex(0);
    fillScans();
    showVolumes();
}

Volume VolumeWindow::readAgain(const VolumeRecord &known, QString *why)
{
    Volume volume = Volume::read(known.files, why);
    if (volume.isValid() && volume.record().sha256 != known.sha256) {
        *why = tr("%1 is not the file it was when it was added. Remove it and add it again to measure what it is now.")
                   .arg(known.name);
        return {};
    }
    return volume;
}

void VolumeWindow::choose(int scan)
{
    if (isBusy()) {
        fillScans();        // back to the one that is shown
        return;
    }
    m_chosen = std::clamp(scan, -1, int(m_scans.size()) - 1);
    if (scan < 0) {
        const QSignalBlocker quiet(m_shown);
        m_shown->setCurrentIndex(0);
    }
    m_result = m_results.value(m_chosen);
    m_average = averageMovement(m_result);
    fillScans();
    if (m_shown->currentIndex() == 1 && m_chosen >= 0 && m_chosen != m_loaded) {
        auto volume = std::make_shared<Volume>();
        auto why = std::make_shared<QString>();
        m_stage->setText(tr("Reading %1…").arg(m_scans.at(m_chosen).record.name));
        work([volume, why, known = m_scans.at(m_chosen).record] {
            *volume = readAgain(known, why.get());
        }, [this, volume, why] {
            m_target = *volume;
            m_loaded = volume->isValid() ? m_chosen : -1;
            showVolumes();
            if (!volume->isValid()) {
                m_targetNote->setText(*why);
                emit said(*why);
            }
        });
        return;
    }
    showVolumes();
}

double VolumeWindow::timeUnit() const { return m_timeUnit->currentData().toDouble(); }

void VolumeWindow::fillScans()
{
    m_filling = true;
    m_list->horizontalHeaderItem(1)->setText(tr("Time, %1").arg(m_timeUnit->currentText()));
    m_list->setRowCount(m_first.record.isValid() || !m_scans.isEmpty() ? int(m_scans.size()) + 1 : 0);
    for (int row = 0; row < m_list->rowCount(); row++) {
        const VolumeScan &scan = row == 0 ? m_first : m_scans.at(row - 1);
        const VolumeRecord &record = scan.record;
        const VolumeResult result = m_results.value(row - 1);
        const QString found = row == 0 ? QString()
                              : row > m_results.size() ? QString()
                              : !result.failure.isEmpty() ? tr("none, see below")
                              : tr("%1 of %2").arg(QLocale().toString(result.solved), QLocale().toString(result.tried()));
        const QString texts[4] = {row > 0 ? record.name : record.isValid() ? tr("Reference: %1").arg(record.name) : tr("No reference yet"),
                                  scan.seconds ? QLocale().toString(*scan.seconds / timeUnit(), 'g', 9) : QString(),
                                  scan.newtons ? QLocale().toString(*scan.newtons, 'g', 9) : QString(), found};
        for (int c = 0; c < 4; c++) {
            // ⚑ Rewritten, never replaced: a cell may be in the middle of its own edit.
            if (!m_list->item(row, c))
                m_list->setItem(row, c, new QTableWidgetItem);
            QTableWidgetItem *item = m_list->item(row, c);
            item->setText(texts[c]);
            item->setToolTip(c == 0 ? texts[0] : QString());
            item->setFlags(c == 1 || c == 2 ? Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable
                                            : Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        }
    }
    if (m_list->rowCount() > 0 && m_list->currentRow() != m_chosen + 1)
        m_list->setCurrentCell(m_chosen + 1, 0);
    m_filling = false;
}

void VolumeWindow::cellChanged(int row, int column)
{
    if (m_filling || (column != 1 && column != 2))
        return;
    VolumeScan &scan = row == 0 ? m_first : m_scans[row - 1];
    const QString text = m_list->item(row, column)->text().trimmed();
    double value = 0;
    if (!text.isEmpty() && !readNumber(text, value)) {
        emit said(tr("%1 is not a number, so nothing was changed.").arg(text));
    } else {
        const std::optional<double> given = text.isEmpty() ? std::nullopt : std::optional(column == 1 ? value * timeUnit() : value);
        (column == 1 ? scan.seconds : scan.newtons) = given;
        emit curvesChanged();
    }
    fillScans();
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
    if (isBusy() || !m_reference.isValid() || m_scans.isEmpty())
        return;
    dropResult();
    auto results = std::make_shared<QVector<VolumeResult>>();
    m_stage->setText(tr("Measuring"));
    work([this, results, first = m_reference, open = m_target, loaded = m_loaded, scans = m_scans, s = settings()] {
        const VolumeLoad load = [&](int i, QString *why) { return i == loaded ? open : readAgain(scans.at(i).record, why); };
        *results = measureVolumeSeries(first, int(scans.size()), load, s, [this](qint64 done, qint64 total, const QString &stage) {
            QMetaObject::invokeMethod(this, [this, done, total, stage] {
                m_stage->setText(total > 0 ? tr("%1: %2 of %3 points").arg(stage, QLocale().toString(done), QLocale().toString(total))
                                           : stage);
                // the step from one stage to the next has no length known beforehand
                m_progress->setRange(0, total > 0 ? 1000 : 0);
                m_progress->setValue(total > 0 ? int(1000 * done / total) : 0);
            });
        }, &m_stop);
    }, [this, results] {
        m_results = *results;
        for (int i = 0; i < m_results.size(); i++) {
            const QString report = volumeReport(m_results.at(i));
            emit said(m_scans.size() == 1 ? report : tr("%1: %2").arg(m_scans.at(i).record.name, report));
        }
        if (m_chosen < 0 || m_chosen >= m_results.size())
            m_chosen = int(m_results.size()) - 1;
        {
            const QSignalBlocker quiet(m_shown);
            m_shown->setCurrentIndex(0);
        }
        choose(m_chosen);
        if (m_results.isEmpty()) {
            m_report->setText(tr("Stopped before anything was measured."));
            emit said(m_report->text());
        }
        emit curvesChanged();
    });
}

void VolumeWindow::fillChannels()
{
    m_filling = true;
    const QString before = m_channel->currentText();
    m_channel->clear();
    if (m_result.solved > 0)
        for (const VolumeChannelInfo &info : volumeChannels(m_result))
            m_channel->addItem(info.name, int(info.channel));
    m_channel->setCurrentIndex(std::max(0, m_channel->findText(before.isEmpty() ? m_lastChannel : before)));
    if (m_channel->count() > 0)
        m_lastChannel = m_channel->currentText();
    m_filling = false;
}

QString VolumeWindow::report() const
{
    if (m_results.isEmpty() || m_chosen < 0)
        return {};
    if (m_chosen >= m_results.size())
        return tr("This scan was not reached before the run was stopped.");
    QString text = volumeReport(m_result);
    if (m_results.size() > 1) {
        text = tr("%1: %2").arg(m_scans.at(m_chosen).record.name, text) + QLatin1Char(' ')
               + tr("The averages in the Plot panel are over the %1 points found in every scan.")
                     .arg(QLocale().toString(volumeCommonPoints(m_results)));
    }
    return text;
}

void VolumeWindow::save(const QString &path)
{
    if (!anythingFound())
        return;
    VolumeProvenance provenance;
    provenance.applicationVersion = QCoreApplication::applicationVersion();
    provenance.enginePin = QStringLiteral(SURVIEW_OPENCORR_PIN);
    provenance.voxelMm = m_voxel->value();
    provenance.landmarks = m_landmarks;
    QString said_ = tr("Saved %1.").arg(QFileInfo(path).fileName());
    const QString why = m_results.size() > 1 ? writeVolumeSeries(path, m_results, times(), forces(), provenance, &said_)
                                             : writeVolumeResult(path, m_results.first(), provenance);
    if (!why.isEmpty())
        said_ = why;
    m_report->setText(report() + QLatin1Char(' ') + said_);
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

void VolumeWindow::setGround(const QVector<VolumeBox> &ground)
{
    m_ground = ground;
    describe();
}

void VolumeWindow::setLandmarks(const QVector<VolumeLandmark> &landmarks)
{
    m_landmarks = landmarks;
    const bool filling = std::exchange(m_filling, true);
    QLocale numbers;
    numbers.setNumberOptions(QLocale::OmitGroupSeparator);
    m_landmarkList->setRowCount(int(m_landmarks.size()));
    for (int row = 0; row < m_landmarks.size(); row++) {
        const VolumeLandmark &mark = m_landmarks.at(row);
        for (int c = 0; c < 4; c++) {
            // rewritten, never replaced, as in the list of scans
            if (!m_landmarkList->item(row, c))
                m_landmarkList->setItem(row, c, new QTableWidgetItem);
            m_landmarkList->item(row, c)->setText(c == 0 ? mark.name : numbers.toString(mark.at[size_t(c - 1)], 'g', 9));
        }
    }
    m_filling = filling;
    describe();
}

void VolumeWindow::landmarkEdited(int row, int column)
{
    if (m_filling || row < 0 || row >= m_landmarks.size())
        return;
    QVector<VolumeLandmark> all = m_landmarks;
    VolumeLandmark &edited = all[row];
    const QString text = m_landmarkList->item(row, column)->text().simplified();
    const VolumeRecord &r = m_reference.record();
    QString problem;
    if (column == 0)
        edited.name = text;
    else if (!readNumber(text, edited.at[size_t(column - 1)]))
        problem = tr("%1 is not a number.").arg(text);
    if (problem.isEmpty())
        problem = landmarkProblem(m_landmarks, row, edited, {r.x, r.y, r.z});
    if (!problem.isEmpty())
        emit said(tr("Landmark %1 was not changed: %2").arg(m_landmarks.at(row).name, problem));
    // either way: shown as it was taken, or put back
    setLandmarks(problem.isEmpty() ? all : m_landmarks);
    if (!problem.isEmpty())
        m_landmarkNote->setText(problem);
}

void VolumeWindow::dropResult()
{
    m_results.clear();
    m_result = {};
    m_average = {};
    m_report->setText({});
    fillChannels();
    showMap();
    emit curvesChanged();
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
    if (m_scans.isEmpty()) {
        m_targetNote->setText(tr("The scans after it was loaded, made with the same scanner settings, in the order they were "
                                 "made. One is enough; of a series, each is compared with the reference."));
    } else {
        const VolumeRecord &last = m_scans.at(std::max(0, m_chosen)).record;
        m_targetNote->setText(tr("%1: %2. %3 values from %4 to %5.").arg(last.name, last.describe(), last.valueType)
                                  .arg(last.least, 0, 'g', 6).arg(last.most, 0, 'g', 6));
    }

    const VolumeSettings s = settings();
    const VolumeRecord &r = m_reference.record();
    QStringList plan;
    bool possible = m_reference.isValid();
    if (possible) {
        const VolumeGrid grid = volumeGrid(r.x, r.y, r.z, s);
        possible = grid.isValid();
        if (possible) {
            const int side = 2 * s.subsetRadius + 1;
            if (m_material) {
                qint64 in = 0;
                for (int k = 0; k < grid.count[2]; k++)
                    for (int j = 0; j < grid.count[1]; j++)
                        for (int i = 0; i < grid.count[0]; i++)
                            in += m_material->at(grid.first[0] + i * grid.step, grid.first[1] + j * grid.step, grid.first[2] + k * grid.step);
                possible = in > 0;
                plan << tr("%1 points in the specimen, each followed as a cube of %2 voxels a side, the white square in the slices.")
                            .arg(QLocale().toString(in)).arg(side);
            } else {
                plan << tr("%1 points, %2 x %3 x %4, each followed as a cube of %5 voxels a side, the white square in the slices.")
                            .arg(QLocale().toString(grid.points())).arg(grid.count[0]).arg(grid.count[1]).arg(grid.count[2]).arg(side);
                possible = !s.material.isChosen();
            }
            if (!m_scans.isEmpty()) {
                // what the slices show of the specimen is kept beside the run's own
                const qint64 shown = m_material ? 2 * qint64(m_material->inside.size()) : 0;
                plan << tr("It takes about %1 of memory.").arg(gigabytes(shown + (m_scans.size() > 1 ? volumeSeriesMemory(r, s)
                                                                                 : volumeMemory(r, m_scans.first().record, s))));
                if (volumeWhole(r, m_scans.first().record) > volumeBudget(s))
                    plan << tr("That is as much as is free, so it is measured block by block. The answer is the same but for rounding.");
            }
            if (s.card)
                plan << tr("The cubes are matched on the graphics card; where that cannot be done, on the processor, and the report says so.");
            if (s.strain && s.strainRadius <= 1.5 * s.step)
                plan << tr("The strain radius reaches too few neighbors to fit strain; make it two grid steps or more.");
        } else {
            plan << grid.refusal;
        }
        for (const VolumeBox &box : s.ground) {
            const QString refusal = groundRefusal(box, r, s);
            possible = possible && refusal.isEmpty();
            if (!refusal.isEmpty())
                plan << refusal;
        }
        if (m_drawBox->isChecked())
            plan << tr("Drag over a slice to draw the box.");
    } else {
        plan << tr("Open a reference volume first.");
    }
    m_plan->setText(plan.join(QLatin1Char(' ')));
    const bool all = s.box == VolumeBox{{0, 0, 0}, {r.x - 1, r.y - 1, r.z - 1}};
    m_addGround->setEnabled(possible && !all && groundRefusal(s.box, r, s).isEmpty());
    m_noGround->setEnabled(!m_ground.isEmpty());
    m_groundNote->setText(m_ground.isEmpty()
        ? tr("A scanner is never quite the same twice, and that reads as strain. Where something in the scan stood still, a "
             "platen or a glass ball, draw a box on it and press Box Is Still Ground; draw the box again for the specimen.")
        : tr("Still ground in %n place(s), drawn in blue. How it shifted, turned and grew from scan to scan is taken for the "
             "scanner's own doing, and taken out of every movement and strain.", nullptr, int(m_ground.size())));
    for (SliceView *view : m_views) {
        const bool there = m_reference.isValid() && m_shown->currentIndex() == 0;
        view->setBox(there ? s.box : VolumeBox{});
        view->setGround(there ? m_ground : QVector<VolumeBox>{});
        view->setLandmarks(there ? m_landmarks : QVector<VolumeLandmark>{});
        view->setCube(there ? s.subsetRadius : 0);
        view->setMaterial(there ? m_material : nullptr);
    }
    m_landmarkNote->setText(
        m_reference.isValid() && m_shown->currentIndex() != 0
            ? tr("Landmarks are marked in the reference volume. Show the reference volume to mark one.")
        : m_landmarks.isEmpty()
            ? tr("Places you can also find on the part, such as the end of a pin or a corner: click in the slices until all "
                 "three meet there. They are saved by name with the result, so another program can lay it in a model of the "
                 "part. They change nothing that is measured.")
        : m_landmarks.size() < 3
            ? tr("Three landmarks, not in one line, say how the part is turned; fewer do not. Double-click a name or a number to "
                 "change it, fractions too.")
            : tr("%1 landmarks, saved by name with the result. Double-click a name or a number to change it.").arg(m_landmarks.size()));
    m_measure->setProperty("possible", possible);
    updateButtons();
}

void VolumeWindow::updateButtons()
{
    const bool busy = isBusy();
    m_openReference->setEnabled(!busy);
    m_addScans->setEnabled(!busy);
    m_list->setEnabled(!busy);
    m_shown->setEnabled(!busy);
    m_remove->setEnabled(!busy && m_chosen >= 0);
    m_through->setVisible(m_scans.size() > 1);
    m_choices->setEnabled(!busy && m_reference.isValid());
    m_measure->setEnabled(!busy && !m_scans.isEmpty() && m_measure->property("possible").toBool());
    m_stopButton->setEnabled(busy);
    m_save->setEnabled(!busy && anythingFound());
    m_addLandmark->setEnabled(!busy && m_reference.isValid() && m_shown->currentIndex() == 0);
    m_landmarkList->setEnabled(!busy && m_reference.isValid());
    m_removeLandmark->setEnabled(!busy && m_landmarkList->currentRow() >= 0);
}

bool VolumeWindow::anythingFound() const
{
    return std::any_of(m_results.begin(), m_results.end(), [](const VolumeResult &r) { return r.solved > 0; });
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
    fillChannels();
    m_report->setText(report());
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
    if (!m_results.isEmpty())
        m_soon->start();            // those at the chosen place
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
    // ⚑ One scale for the whole series, or every scan would look as strained as the last.
    for (const VolumeResult &result : std::as_const(m_results)) {
        const std::array<double, 3> own = m_leaveOut->isChecked() ? averageMovement(result) : std::array<double, 3>{};
        for (const VolumePoint &point : result.points) {
            const double value = volumeValue(point, info.channel, own, result.reference.voxelShape);
            if (std::isfinite(value)) {
                least = std::min(least, value);
                most = std::max(most, value);
            }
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
    buildFieldColourTable(m_table, colorMapOf(info.name, info.measurement), info.diverging, info.flag, least, most);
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
            if (p->outside) {
                lines << tr("Not in the specimen, so nothing was measured.");
            } else if (p->contradicted) {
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
                if (p->error >= 0)
                    lines << tr("Expected error %1 voxels").arg(p->error, 0, 'g', 2);
                if (p->share < 0.995f)
                    lines << tr("%1 % of its cube is the specimen").arg(100 * p->share, 0, 'f', 0);
                if (p->steps > 0)
                    lines << tr("Followed through %1 scans in between").arg(p->steps);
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
