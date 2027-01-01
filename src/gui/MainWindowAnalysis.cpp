#include "MainWindow.h"

#include "CollapsibleSection.h"
#include "NoteLabel.h"
#include "ImageViewport.h"
#include "core/StereoRunner.h"
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/FieldExport.h"
#include "core/Examples.h"
#include "core/ImagePairing.h"
#include "core/PointReadout.h"
#include "core/Sequence.h"
#include "core/SpatialResolution.h"
#include "core/StrainError.h"
#include "core/StrainFit.h"

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>

// The Analysis panel: its controls, and what is said beside them. The window itself is in MainWindow.cpp.

namespace {

// A count says what it counts, inside the box where the number is read, and in
// the right number: a fixed " iterations" suffix reads "1 iterations".
void countIn(QSpinBox *box, const QString &one, const QString &many)
{
    const auto apply = [box, one, many](int value) {
        box->setSuffix(QLatin1Char(' ') + (value == 1 ? one : many));
    };
    apply(box->value());
    QObject::connect(box, &QSpinBox::valueChanged, box, apply);
}

} // namespace

QWidget *MainWindow::createAnalysisPanel()
{
    // Real OpenCorr correlation parameters, so the panel reads as the actual
    // control surface even before it drives the engine.
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);

    // First, because it decides what is measured at all.
    auto *cameras = new QWidget(panel);
    auto *camerasColumn = new QVBoxLayout(cameras);
    camerasColumn->setContentsMargins(0, 0, 0, 0);
    m_twoCameras = new QCheckBox(twoCamerasLabel());
    camerasColumn->addWidget(m_twoCameras);
    auto *cameraRow = new QHBoxLayout;
    camerasColumn->addLayout(cameraRow);
    for (const QString &text : {tr("Calibration…"), tr("Right reference…"), tr("Right targets…")}) {
        m_cameraButtons.append(new QPushButton(text));
        cameraRow->addWidget(m_cameraButtons.last());
        // The File menu's own three.
        connect(m_cameraButtons.last(), &QPushButton::clicked,
                m_cameraActions.at(m_cameraButtons.size() - 1), &QAction::trigger);
    }
    m_camerasTurned = new QCheckBox(camerasTurnedLabel());
    camerasColumn->addWidget(m_camerasTurned);
    m_camerasTurnedNote = new NoteLabel;
    camerasColumn->addWidget(m_camerasTurnedNote);
    connect(m_camerasTurned, &QCheckBox::toggled, this, [this] {
        updateCameras();
        showRoiInProject();     // whether a known length is used, and for what
    });
    m_carriedCamera = new QCheckBox(carriedCameraLabel());
    camerasColumn->addWidget(m_carriedCamera);
    auto *carriedRow = new QHBoxLayout;
    camerasColumn->addLayout(carriedRow);
    for (const QString &text : {tr("Board…"), tr("Add States…"), tr("Add This Side"), tr("Remove Side")}) {
        m_carriedButtons.append(new QPushButton(text));
        carriedRow->addWidget(m_carriedButtons.last());
        connect(m_carriedButtons.last(), &QPushButton::clicked, m_carriedActions.at(m_carriedButtons.size() - 1), &QAction::trigger);
    }
    m_carriedButtons.at(1)->setToolTip(tr("A folder with the photographs of one state, or a folder that holds one such folder for each"));
    m_boardLengths = new QWidget(cameras);
    auto *lengths = new QFormLayout(m_boardLengths);
    lengths->setContentsMargins(0, 0, 0, 0);
    m_boardNote = new NoteLabel;
    lengths->addRow(m_boardNote);
    const auto length = [&](const QString &label) {
        auto *box = new QDoubleSpinBox(m_boardLengths);
        box->setRange(1.0, 100000.0);
        box->setDecimals(3);
        box->setSuffix(tr(" mm"));
        box->setKeyboardTracking(false);
        lengths->addRow(label, box);
        return box;
    };
    m_boardLengthX = length(tr("Long check length, as measured"));
    m_boardLengthY = length(tr("Short check length, as measured"));
    camerasColumn->addWidget(m_boardLengths);
    m_camerasNote = new NoteLabel;
    camerasColumn->addWidget(m_camerasNote);
    m_camerasSection = new CollapsibleSection(tr("Cameras"), panel);
    m_camerasSection->setContent(cameras);
    m_camerasSection->setCollapsed(true);
    column->addWidget(m_camerasSection);
    connect(m_twoCameras, &QCheckBox::toggled, this, &MainWindow::onTwoCamerasToggled);
    connect(m_carriedCamera, &QCheckBox::toggled, this, &MainWindow::onCarriedCameraToggled);

    auto *correlation = new QWidget(panel);
    auto *form = new QFormLayout(correlation);
    form->setContentsMargins(0, 0, 0, 0);
    // ⚑ FOLDABLE, because the panel has grown to five groups and a reader
    // looking for one control scrolls past four sets of settings they have
    // already decided about. See gui/CollapsibleSection.h for the rule that
    // makes folding safe: a folded section is still in force, so its header
    // says what it is holding.
    m_correlationSection = new CollapsibleSection(tr("Correlation"), panel);
    m_correlationSection->setContent(correlation);
    column->addWidget(m_correlationSection);

    // Built from offeredSolverChoices() rather than listed here, so the panel
    // cannot offer a solver that nothing measures: the tests walk the same list.
    m_solver = new QComboBox;
    QVector<CorrelationSettings::Solver> seen;
    for (const SolverChoice &choice : offeredSolverChoices()) {
        if (seen.contains(choice.solver))
            continue;
        seen.append(choice.solver);
        m_solver->addItem(solverDisplayName(choice.solver), choice.solver);
    }
    connect(m_solver, &QComboBox::currentIndexChanged, this,
            &MainWindow::updateSolverConstraints);
    m_twoCameraSettingsNote = new NoteLabel;
    m_twoCameraSettingsNote->setText(twoCameraSettingsNote());
    m_twoCameraSettingsNote->hide();
    form->addRow(m_twoCameraSettingsNote);
    form->addRow(tr("Solver"), m_solver);

    m_shape = new QComboBox;
    m_shape->addItem(shapeOrderName(1), 1);
    m_shape->addItem(shapeOrderName(2), 2);
    form->addRow(tr("Shape function"), m_shape);

    m_subsetRadius = new QSpinBox;
    m_subsetRadius->setRange(3, 100);
    m_subsetRadius->setValue(16);
    m_subsetRadius->setSuffix(tr(" px"));
    form->addRow(tr("Subset radius"), m_subsetRadius);

    m_gridStep = new QSpinBox;
    m_gridStep->setRange(1, 100);
    m_gridStep->setValue(5);
    m_gridStep->setSuffix(tr(" px"));
    form->addRow(tr("Grid step"), m_gridStep);

    m_goalNote = new NoteLabel;
    m_goalNote->setObjectName(QStringLiteral("goalNote"));
    m_goalNote->setStyleSheet(QStringLiteral("color: #55585e; font-size: 11px;"));
    m_goalNote->hide();
    form->addRow(m_goalNote);

    // ⚑ Beside the radius, not in the results. Subset radius and region are the
    // two things that decide what a run can resolve, they are both chosen right
    // here, and until now neither said anything until the correlation had been
    // sat through.
    m_speckleAdvice = new NoteLabel;
    m_speckleAdvice->setStyleSheet(
        QStringLiteral("color: #55585e; font-size: 11px;"));
    form->addRow(m_speckleAdvice);

    // ⚑ The other half of the trade the noise floor reports. A larger subset
    // measures movement more finely and detail on the specimen more coarsely,
    // and the panel said only the first. See core/SpatialResolution.h.
    m_displacementResolution = new NoteLabel;
    m_displacementResolution->setStyleSheet(
        QStringLiteral("color: #55585e; font-size: 11px;"));
    form->addRow(m_displacementResolution);

    // ⚑ The settings drawn at the size they will be measured at. The panel
    // already says what a subset can resolve and how many points a subregion
    // holds; those are the rigorous answers. "Is the pattern inside this box
    // distinct" is a visual question, and only a box over the speckle answers
    // it. Both, not either.
    m_showSubset = new QCheckBox(tr("Show the subset on the image, at this size"));
    m_showSubset->setToolTip(
        tr("Draws the square the engine will correlate, 2 x radius + 1 px "
           "across, at the nearest point the run would measure. It follows the "
           "pointer over the image and stays where you leave it."));
    connect(m_showSubset, &QCheckBox::toggled, this,
            &MainWindow::updateSettingsPreview);
    form->addRow(m_showSubset);

    m_maxIterations = new QSpinBox;
    m_maxIterations->setRange(1, 100);
    m_maxIterations->setValue(10);
    countIn(m_maxIterations, tr("iteration"), tr("iterations"));
    form->addRow(tr("Max iterations"), m_maxIterations);

    m_convergence = new QDoubleSpinBox;
    m_convergence->setDecimals(4);
    m_convergence->setRange(0.0001, 1.0);
    m_convergence->setSingleStep(0.0001);
    m_convergence->setValue(0.001);
    m_convergence->setPrefix(tr("‖Δp‖ ≤ "));
    form->addRow(tr("Convergence"), m_convergence);

    // Stated, not offered. The engine builds a quintic B-spline interpolator
    // inside every solver and exposes no way to choose another, so a dropdown
    // here would imply a choice that does not exist.
    auto *interpolation = new QLabel(tr("Quintic B-spline"));
    interpolation->setToolTip(
        tr("The engine's solvers interpolate the target subset with a quintic "
           "B-spline and offer no alternative."));
    form->addRow(tr("Interpolation"), interpolation);

    // ⚑ On by default, and so stated beside the switch rather than left to be
    // found: it changes the field beside every cut. The note says what it does
    // for the region and solver as they stand, including why it would do
    // nothing, and that the region's outer edge follows a different rule.
    m_maskAtCuts = new QCheckBox(maskAtCutsLabel());
    m_maskAtCuts->setChecked(CorrelationSettings().maskAtCuts);
    m_maskAtCuts->setToolTip(
        tr("A subset beside a cut is correlated only on the ground clear of the "
           "cut. What shows through a hole does not move with the specimen, and "
           "correlated it pulls the point toward no movement."));
    form->addRow(m_maskAtCuts);

    m_minValidShare = new QSpinBox;
    m_minValidShare->setRange(1, 100);
    m_minValidShare->setValue(qRound(CorrelationSettings().minValidShare * 100.0));
    m_minValidShare->setSuffix(tr(" %"));
    m_minValidShare->setToolTip(
        tr("A point with less of its subset clear of the cuts than this is refused "
           "rather than measured. The error grows steadily as the share falls; "
           "every point's own share is in its readout and the exported files."));
    form->addRow(minValidShareLabel(), m_minValidShare);

    m_maskingNote = new NoteLabel;
    m_maskingNote->setStyleSheet(QStringLiteral("color: #55585e; font-size: 11px;"));
    form->addRow(m_maskingNote);

    m_leaveOutChanged = new QCheckBox(leaveOutChangedLabel());
    m_leaveOutChanged->setChecked(CorrelationSettings().leaveOutChanged);
    form->addRow(m_leaveOutChanged);
    m_leaveOutChangedNote = new NoteLabel;
    m_leaveOutChangedNote->setStyleSheet(QStringLiteral("color: #55585e; font-size: 11px;"));
    m_leaveOutChangedNote->setText(leaveOutChangedNote(m_leaveOutChanged->isChecked()));
    form->addRow(m_leaveOutChangedNote);
    connect(m_leaveOutChanged, &QCheckBox::toggled, this,
            [this](bool on) { m_leaveOutChangedNote->setText(leaveOutChangedNote(on)); });

    m_followLight = new QCheckBox(followLightLabel());
    m_followLight->setChecked(CorrelationSettings().followLight);
    form->addRow(m_followLight);
    m_followLightNote = new NoteLabel;
    m_followLightNote->setStyleSheet(QStringLiteral("color: #55585e; font-size: 11px;"));
    m_followLightNote->setText(followLightNote(m_followLight->isChecked()));
    form->addRow(m_followLightNote);
    connect(m_followLight, &QCheckBox::toggled, this, [this](bool on) { m_followLightNote->setText(followLightNote(on)); });

    connect(m_maskAtCuts, &QCheckBox::toggled, this, &MainWindow::updateMaskingNote);
    connect(m_maskAtCuts, &QCheckBox::toggled, this, &MainWindow::updateSectionSummaries);
    connect(m_minValidShare, &QSpinBox::valueChanged, this, &MainWindow::updateMaskingNote);
    connect(m_solver, &QComboBox::currentIndexChanged, this, &MainWindow::updateMaskingNote);

    // --- strain --------------------------------------------------------------
    // Its own group, because it is a second measurement rather than another
    // correlation parameter: it runs after the solve, over the solve's own
    // output, and it has a neighbourhood and a failure mode of its own.
    m_strainGroup = new QGroupBox(panel);
    auto *strainColumn = new QVBoxLayout(m_strainGroup);

    m_strainEnabled = new QCheckBox(tr("Fit strain from the displacement field"));
    m_strainEnabled->setChecked(true);
    m_strainEnabled->setToolTip(
        tr("Strain is the gradient of displacement, so it is fitted from the "
           "points around each point rather than measured at it."));
    strainColumn->addWidget(m_strainEnabled);

    auto *strainForm = new QFormLayout;
    strainForm->setContentsMargins(0, 6, 0, 0);

    m_strainRadius = new QDoubleSpinBox;
    m_strainRadius->setDecimals(1);
    m_strainRadius->setRange(1.0, 500.0);
    m_strainRadius->setValue(25.0);
    m_strainRadius->setSuffix(tr(" px"));
    strainForm->addRow(tr("Subregion radius"), m_strainRadius);

    m_strainMinPoints = new QSpinBox;
    m_strainMinPoints->setRange(3, 500);   // three points define a plane
    m_strainMinPoints->setValue(5);
    countIn(m_strainMinPoints, tr("point"), tr("points"));
    strainForm->addRow(tr("Fewest points in the fit"), m_strainMinPoints);

    // Built from offeredStrainMeasures(), the list the tests walk.
    m_strainMeasure = new QComboBox;
    for (const StrainMeasureChoice &choice : offeredStrainMeasures()) {
        m_strainMeasure->addItem(choice.name, int(choice.measure));
        m_strainMeasure->setItemData(m_strainMeasure->count() - 1, choice.note,
                                     Qt::ToolTipRole);
    }
    strainForm->addRow(tr("Strain measure"), m_strainMeasure);

    strainColumn->addLayout(strainForm);

    // Stated rather than adjustable. It decides which measurements the strain
    // field is built from, so leaving it unsaid would make a sparse strain map
    // over a dense displacement map look like a fault.
    auto *floorNote = new QLabel(
        tr("Points correlating below %1 are left out of the fit.")
            .arg(double(kStrainFitCorrelationFloor), 0, 'g', 2));
    floorNote->setWordWrap(true);
    // Set apart by weight, not by colour. palette(mid) was tried first and is
    // near-white on this palette's near-white panel -- the note was on screen
    // and unreadable, which is worse than absent, because nothing indicates
    // there is anything to read. Italic carries "aside" in every palette.
    QFont floorFont = floorNote->font();
    floorFont.setItalic(true);
    floorNote->setFont(floorFont);
    strainColumn->addWidget(floorNote);

    m_showSubregion = new QCheckBox(
        tr("Show the subregion and the points it fits"));
    m_showSubregion->setToolTip(
        tr("Draws the circle the strain fit spans, at the nearest point the run "
           "would measure. The points inside it are marked as well once the view "
           "is zoomed in far enough to tell them apart; the count below is exact "
           "either way."));
    connect(m_showSubregion, &QCheckBox::toggled, this,
            &MainWindow::updateSettingsPreview);
    strainColumn->addWidget(m_showSubregion);

    // How many points that is, in words, beside the dots that are which ones.
    // The warning below only speaks when the subregion is too small; this says
    // the number whether or not anything is wrong with it.
    m_subregionCount = new NoteLabel;
    m_subregionCount->setStyleSheet(
        QStringLiteral("color: #55585e; font-size: 11px;"));
    strainColumn->addWidget(m_subregionCount);

    // The virtual strain gauge, beside the count of the points it spans.
    m_strainResolution = new NoteLabel;
    m_strainResolution->setStyleSheet(
        QStringLiteral("color: #55585e; font-size: 11px;"));
    strainColumn->addWidget(m_strainResolution);

    // The live warning. See updateStrainAdvice().
    m_strainAdvice = new NoteLabel;
    m_strainAdvice->setStyleSheet(
        QStringLiteral("color: #b9770e; border: 1px solid #b9770e;"
                       " border-radius: 4px; padding: 6px;"));
    m_strainAdvice->hide();
    strainColumn->addWidget(m_strainAdvice);

    m_strainSection = new CollapsibleSection(tr("Strain"), panel);
    m_strainSection->setContent(m_strainGroup);
    column->addWidget(m_strainSection);

    // --- the reference a sequence measures against --------------------------
    auto *referenceGroup = new QGroupBox(panel);
    auto *referenceColumn = new QVBoxLayout(referenceGroup);

    auto *visits = new QFormLayout;
    m_perVisit = new QSpinBox;
    m_perVisit->setRange(1, 1000);
    m_perVisit->setValue(CorrelationSettings().photographsPerVisit);
    countIn(m_perVisit, tr("photograph"), tr("photographs"));
    visits->addRow(photographsPerVisitLabel(), m_perVisit);
    referenceColumn->addLayout(visits);
    m_perVisitNote = new NoteLabel;
    m_perVisitNote->setText(photographsPerVisitNote(1, 0));
    referenceColumn->addWidget(m_perVisitNote);
    connect(m_perVisit, &QSpinBox::valueChanged, this, [this] {
        updateFrameTimes();
        updateSectionSummaries();
    });

    // Whether the target came from the same session as the reference. Before the rest,
    // because it decides whether that applies at all; and
    // the place a size mismatch sends a reader.
    m_separateSessions = new QCheckBox(separateSessionsLabel());
    m_separateSessions->setChecked(CorrelationSettings().separateSessions);
    referenceColumn->addWidget(m_separateSessions);
    m_separateSessionsNote = new NoteLabel;
    referenceColumn->addWidget(m_separateSessionsNote);
    // A camera that also tilted: beneath the switch it qualifies, live whenever
    // that switch is on. ⚑ Not greyed for want of ground: a project's settings
    // are applied before its region, so a rule that unticked it without ground
    // would untick it on every open. The note says when ground is missing, and
    // a run refuses without it, so nothing hidden is ever in force.
    // Indented under the switch it qualifies, in a column of its own: margins
    // on a checkbox itself move nothing (found by screenshot).
    auto *perspectiveColumn = new QVBoxLayout;
    perspectiveColumn->setContentsMargins(22, 4, 0, 0);
    m_tiltAutomatic = new QCheckBox(tiltAutomaticLabel());
    m_tiltAutomatic->setChecked(CorrelationSettings().tiltAutomatic);
    perspectiveColumn->addWidget(m_tiltAutomatic);
    m_perspective = new QCheckBox(perspectiveLabel());
    m_perspective->setChecked(CorrelationSettings().perspective);
    perspectiveColumn->addWidget(m_perspective);
    m_perspectiveNote = new NoteLabel;
    perspectiveColumn->addWidget(m_perspectiveNote);
    referenceColumn->addLayout(perspectiveColumn);
    referenceColumn->addSpacing(8);

    auto *referenceNote = new QLabel(
        tr("Every frame is measured against the original reference, so the "
           "displacements are directly comparable. Correlation degrades as the "
           "specimen moves away from where it started."));
    referenceNote->setWordWrap(true);
    referenceColumn->addWidget(referenceNote);

    m_reanchorEnabled =
        new QCheckBox(tr("Re-anchor the reference when tracking degrades"));
    m_reanchorEnabled->setChecked(false);
    referenceColumn->addWidget(m_reanchorEnabled);
    m_reanchorUnavailable = new NoteLabel;
    m_reanchorUnavailable->setText(separateSessionsReanchorNote());
    referenceColumn->addWidget(m_reanchorUnavailable);

    auto *reanchorForm = new QFormLayout;
    reanchorForm->setContentsMargins(0, 6, 0, 0);

    m_reanchorThreshold = new QDoubleSpinBox;
    m_reanchorThreshold->setDecimals(2);
    m_reanchorThreshold->setRange(0.10, 0.99);
    m_reanchorThreshold->setSingleStep(0.05);
    m_reanchorThreshold->setValue(0.90);
    m_reanchorThreshold->setPrefix(tr("zncc ≥ "));
    reanchorForm->addRow(tr("Correlation a point must keep"), m_reanchorThreshold);

    m_reanchorShare = new QSpinBox;
    m_reanchorShare->setRange(1, 100);
    m_reanchorShare->setValue(90);
    m_reanchorShare->setSuffix(tr(" %"));
    reanchorForm->addRow(tr("Share of points that must keep it"), m_reanchorShare);

    referenceColumn->addLayout(reanchorForm);

    // The cost, next to the switch. Re-anchoring is the right answer for a
    // specimen that deforms far and the wrong one for a specimen that does not,
    // and the part nobody expects is that it abandons points.
    auto *reanchorCost = new QLabel(
        tr("Once too few points still correlate, later frames are measured "
           "against the current frame instead, and each point's displacement "
           "is carried forward so results stay relative to the original "
           "reference. Any point that could not be measured on that frame is "
           "lost for the rest of the run."));
    reanchorCost->setWordWrap(true);
    QFont costFont = reanchorCost->font();
    costFont.setItalic(true);
    reanchorCost->setFont(costFont);
    referenceColumn->addWidget(reanchorCost);

    m_referenceSection = new CollapsibleSection(tr("Reference"), panel);
    m_referenceSection->setContent(referenceGroup);
    // Folded to start with: it is a refinement with a stated default, and its
    // header says what that default is. The two sections above are the ones a
    // reader has come to the panel to set.
    m_referenceSection->setCollapsed(true);
    column->addWidget(m_referenceSection);

    // --- the second pass at points that failed ------------------------------
    // On by default, and on screen anyway. It changes how a run is conducted,
    // so a user who never opens this group still has to be able to find out
    // why their field is fuller than the solver alone would have made it -- and
    // the run report says how many points it repaired.
    auto *recoveryGroup = new QGroupBox(panel);
    auto *recoveryColumn = new QVBoxLayout(recoveryGroup);

    auto *recoveryNote = new QLabel(
        tr("Most points a solve loses were given a poor starting guess rather "
           "than being unmeasurable. A second pass fits the displacement of the "
           "reliable points around each poor one and solves it again from "
           "there, in rounds, so repair spreads inward from ground that "
           "correlated well."));
    recoveryNote->setWordWrap(true);
    recoveryColumn->addWidget(recoveryNote);

    m_recoveryEnabled =
        new QCheckBox(tr("Try again at points that correlated poorly"));
    m_recoveryEnabled->setChecked(true);
    recoveryColumn->addWidget(m_recoveryEnabled);

    auto *recoveryForm = new QFormLayout;
    recoveryForm->setContentsMargins(0, 6, 0, 0);

    m_recoveryRetryBelow = new QDoubleSpinBox;
    m_recoveryRetryBelow->setDecimals(2);
    m_recoveryRetryBelow->setRange(0.05, 0.99);
    m_recoveryRetryBelow->setSingleStep(0.05);
    m_recoveryRetryBelow->setValue(RecoveryPolicy{}.retryBelowZncc);
    m_recoveryRetryBelow->setPrefix(tr("zncc < "));
    recoveryForm->addRow(tr("Try again below this correlation"),
                         m_recoveryRetryBelow);

    m_recoveryReliable = new QDoubleSpinBox;
    m_recoveryReliable->setDecimals(2);
    m_recoveryReliable->setRange(0.05, 0.99);
    m_recoveryReliable->setSingleStep(0.05);
    m_recoveryReliable->setValue(RecoveryPolicy{}.reliableZncc);
    m_recoveryReliable->setPrefix(tr("zncc ≥ "));
    recoveryForm->addRow(tr("Fit from points at or above"), m_recoveryReliable);

    m_recoveryRounds = new QSpinBox;
    m_recoveryRounds->setRange(1, 100);
    m_recoveryRounds->setValue(RecoveryPolicy{}.maxRounds);
    countIn(m_recoveryRounds, tr("round"), tr("rounds"));
    recoveryForm->addRow(tr("Most rounds to try"), m_recoveryRounds);

    recoveryColumn->addLayout(recoveryForm);

    // Where the neighbourhood comes from, live, so a derived number is never a
    // magic one. Restated whenever the grid step changes.
    m_recoveryNeighbourhood = new QLabel;
    m_recoveryNeighbourhood->setWordWrap(true);
    recoveryColumn->addWidget(m_recoveryNeighbourhood);

    auto *recoveryCost = new QLabel(
        tr("A repaired point is solved again in full, so it carries its own "
           "correlation and is marked as recovered wherever it is reported. An "
           "answer is kept only if it is better than the one it replaces, so "
           "the pass can add points but never spoil them. It costs time in "
           "proportion to how many points need repair."));
    recoveryCost->setWordWrap(true);
    recoveryCost->setFont(costFont);
    recoveryColumn->addWidget(recoveryCost);

    m_recoverySection = new CollapsibleSection(tr("Points that failed"), panel);
    m_recoverySection->setContent(recoveryGroup);
    // ⚑ NOT folded, unlike the Reference section above it, and the difference
    // is the whole rule. Re-anchoring is OFF by default and cannot do anything
    // without being unfolded first, so folding hides a choice nobody has made.
    // The second pass is ON by default and changes the field: a reader who
    // never unfolds it would get a fuller field than the solver alone produced
    // and never learn that it happened, which is exactly the hidden behaviour
    // this application forbids itself. Its own walkthrough case caught this
    // when the section was folded with the rest.
    column->addWidget(m_recoverySection);

    // Last, these two, because they change nothing measured.
    auto *scaleGroup = new QWidget(panel);
    auto *scaleColumn = new QVBoxLayout(scaleGroup);
    scaleColumn->setContentsMargins(0, 0, 0, 0);
    // Buttons on the menu's own actions, so the two can never disagree about
    // what is possible.
    const auto buttonsFor = [&](std::initializer_list<QAction *> actions) {
        auto *row = new QHBoxLayout;
        for (QAction *action : actions) {
            auto *button = new QToolButton;
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            row->addWidget(button);
        }
        row->addStretch(1);
        scaleColumn->addLayout(row);
    };
    buttonsFor({m_actMarkKnownLength, m_actRemoveKnownLength});
    auto *scaleForm = new QFormLayout;
    m_realLength = new QDoubleSpinBox;
    m_realLength->setDecimals(6);
    m_realLength->setRange(0.0, 1000000.0);
    m_realLength->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_realLength->setSuffix(tr(" mm"));
    m_realLength->setSpecialValueText(tr("not given"));
    scaleForm->addRow(tr("Real length"), m_realLength);
    // Or this one: whichever is typed last is the scale, and takes the other off.
    m_markerSide = new QDoubleSpinBox;
    m_markerSide->setDecimals(4);
    m_markerSide->setRange(0.0, 10000.0);
    m_markerSide->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_markerSide->setSuffix(tr(" mm"));
    m_markerSide->setSpecialValueText(tr("not given"));
    // Not at every key: 1 on the way to 12.5 would take the known length off.
    m_markerSide->setKeyboardTracking(false);
    m_markerSide->setToolTip(tr("The side of the black square of the code markers on the "
                                "specimen, without the white border"));
    scaleForm->addRow(tr("Or code marker side"), m_markerSide);
    scaleColumn->addLayout(scaleForm);
    m_scaleNote = new NoteLabel;
    scaleColumn->addWidget(m_scaleNote);
    buttonsFor({m_actMarkLandmark, m_actRemoveLandmark});
    m_landmarkTable = new QTableWidget(0, 3);
    m_landmarkTable->setHorizontalHeaderLabels({tr("Landmark"), tr("x, px"), tr("y, px")});
    m_landmarkTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_landmarkTable->verticalHeader()->hide();
    m_landmarkTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_landmarkTable->setSelectionMode(QAbstractItemView::SingleSelection);
    scaleColumn->addWidget(m_landmarkTable);
    m_landmarkNote = new NoteLabel;
    scaleColumn->addWidget(m_landmarkNote);

    m_scaleSection = new CollapsibleSection(tr("Scale and landmarks"), panel);
    m_scaleSection->setContent(scaleGroup);
    // Folded: neither exists until it is marked.
    m_scaleSection->setCollapsed(true);
    column->addWidget(m_scaleSection);
    connect(m_realLength, &QDoubleSpinBox::valueChanged, this, [this](double millimeters) {
        m_roi.knownLength.millimeters = millimeters;
        if (millimeters > 0.0 && m_markerSideMm > 0.0) {
            m_markerSideMm = 0.0;
            log(tr("The scale is from the known length now, not from the code markers."));
        }
        showRoiInProject();
        updateScale();
    });
    connect(m_markerSide, &QDoubleSpinBox::valueChanged, this, &MainWindow::onMarkerSideTyped);
    connect(m_landmarkTable, &QTableWidget::cellChanged, this, &MainWindow::onLandmarkEdited);
    connect(m_landmarkTable, &QTableWidget::itemSelectionChanged, this,
            &MainWindow::updateActionStates);
    showLandmarks();

    auto *timeGroup = new QWidget(panel);
    m_frameTimeForm = new QFormLayout(timeGroup);
    m_frameTimeForm->setContentsMargins(0, 0, 0, 0);
    m_frameTimeSource = new QComboBox;
    for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources())
        m_frameTimeSource->addItem(choice.name, int(choice.source));
    m_frameTimeForm->addRow(tr("Time of each frame"), m_frameTimeSource);
    m_frameTimePattern = new QLineEdit;
    m_frameTimePattern->setToolTip(
        tr("Matched against the whole file name without its extension. * is anything; "
           "{h}, {min}, {s}, {ms} and {us} are read and added up; {hh}, {mm} and {ss} "
           "are two digits each, as in *_{hh}{mm}{ss}"));
    m_frameTimeForm->addRow(tr("Pattern in the name"), m_frameTimePattern);
    const auto spacing = [](const QString &suffix) {
        auto *box = new QDoubleSpinBox;
        box->setDecimals(6);
        box->setRange(0.000001, 10000000.0);
        box->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
        box->setSuffix(suffix);
        return box;
    };
    m_frameRate = spacing(tr(" frames/s"));
    m_frameTimeForm->addRow(tr("Frame rate"), m_frameRate);
    m_frameInterval = spacing(tr(" s"));
    m_frameTimeForm->addRow(tr("Time between frames"), m_frameInterval);
    m_fromLoading = new QCheckBox(tr("Count from when the load was applied"));
    m_frameTimeForm->addRow(m_fromLoading);
    m_loadedAt = new QDateTimeEdit;
    // No zone and no daylight saving of its own: what is typed is what the
    // camera's clock read, and every hour of the year has to be reachable.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    m_loadedAt->setTimeZone(QTimeZone::utc());
#else
    m_loadedAt->setTimeSpec(Qt::UTC);
#endif
    m_loadedAt->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_loadedAt->setToolTip(tr("As the camera's clock would have shown it. If that clock is "
                              "wrong, give the wrong time it showed"));
    m_frameTimeForm->addRow(tr("Load applied at"), m_loadedAt);
    m_frameTimeNote = new NoteLabel;
    m_frameTimeForm->addRow(m_frameTimeNote);

    m_frameTimeSection = new CollapsibleSection(tr("Frame times"), panel);
    m_frameTimeSection->setContent(timeGroup);
    // Folded: it does nothing until a source is chosen inside it.
    m_frameTimeSection->setCollapsed(true);
    column->addWidget(m_frameTimeSection);

    auto *forceGroup = new QWidget(panel);
    m_forceForm = new QFormLayout(forceGroup);
    m_forceForm->setContentsMargins(0, 0, 0, 0);
    m_forceSource = new QComboBox;
    for (const FrameForceSourceChoice &choice : offeredFrameForceSources())
        m_forceSource->addItem(choice.name, int(choice.source));
    m_forceForm->addRow(tr("Force on each frame"), m_forceSource);
    m_forceRecordButton = new QPushButton;
    m_forceForm->addRow(tr("Test record"), m_forceRecordButton);
    m_forceClock = new QDoubleSpinBox;
    m_forceClock->setDecimals(6);
    // wide enough for a clock that counts from 1970
    m_forceClock->setRange(-4e9, 4e9);
    m_forceClock->setSuffix(tr(" s"));
    m_forceClock->setToolTip(tr("The testing machine and the camera each count from their own "
                                "start. This is what the record's clock read at the moment "
                                "the frame times call 0"));
    m_forceForm->addRow(tr("Record's clock at frame time 0"), m_forceClock);
    m_hungMass = new QDoubleSpinBox;
    m_hungMass->setDecimals(4);
    m_hungMass->setRange(0.0, 1000000.0);
    m_hungMass->setSuffix(tr(" kg"));
    m_hungMass->setToolTip(tr("Everything that hangs from the specimen, hook and grip "
                              "included. Through a lever, the mass times the lever's ratio"));
    m_forceForm->addRow(tr("Hung mass"), m_hungMass);
    m_massOnReference = new QCheckBox(tr("Already hanging in the reference image"));
    m_forceForm->addRow(m_massOnReference);
    m_forceNote = new NoteLabel;
    m_forceForm->addRow(m_forceNote);
    m_forceTable = new QTableWidget(0, 2);
    m_forceTable->setHorizontalHeaderLabels({tr("Frame"), tr("Force, N")});
    m_forceTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_forceTable->verticalHeader()->hide();
    m_forceForm->addRow(m_forceTable);
    m_forcePaste = new QPushButton(tr("Paste Forces from Spreadsheet"));
    m_forcePaste->setToolTip(tr("Fills the list downward from the selected frame, from one "
                                "copied column in newtons"));
    m_forceForm->addRow(m_forcePaste);

    m_forceSection = new CollapsibleSection(tr("Frame forces"), panel);
    m_forceSection->setContent(forceGroup);
    m_forceSection->setCollapsed(true);
    column->addWidget(m_forceSection);
    connect(m_forceSource, &QComboBox::currentIndexChanged, this, &MainWindow::updateFrameTimes);
    connect(m_forceClock, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_hungMass, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_massOnReference, &QCheckBox::toggled, this, &MainWindow::updateFrameTimes);
    connect(m_forceRecordButton, &QPushButton::clicked, this, &MainWindow::chooseTestRecord);
    connect(m_forcePaste, &QPushButton::clicked, this, &MainWindow::pasteFrameForces);
    connect(m_forceTable, &QTableWidget::cellChanged, this, &MainWindow::onFrameForceEdited);
    column->addStretch(1);

    applyFrameTimeSettings(FrameTimeSettings());
    connect(m_frameTimeSource, &QComboBox::currentIndexChanged, this,
            &MainWindow::updateFrameTimes);
    connect(m_frameTimePattern, &QLineEdit::textChanged, this,
            &MainWindow::updateFrameTimes);
    connect(m_frameRate, &QDoubleSpinBox::valueChanged, this, &MainWindow::updateFrameTimes);
    connect(m_loadedAt, &QDateTimeEdit::dateTimeChanged, this, &MainWindow::updateFrameTimes);
    connect(m_fromLoading, &QCheckBox::toggled, this, &MainWindow::updateFrameTimes);
    connect(m_frameInterval, &QDoubleSpinBox::valueChanged, this,
            &MainWindow::updateFrameTimes);

    connect(m_recoveryEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateRecoveryControls);
    connect(m_gridStep, &QSpinBox::valueChanged, this,
            &MainWindow::updateRecoveryControls);
    updateRecoveryControls();

    connect(m_reanchorEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateReferenceUpdateControls);
    connect(m_separateSessions, &QCheckBox::toggled, this,
            &MainWindow::onSeparateSessionsToggled);
    connect(m_tiltAutomatic, &QCheckBox::toggled, this,
            &MainWindow::updateReferenceUpdateControls);
    connect(m_perspective, &QCheckBox::toggled, this, [this] {
        updateReferenceUpdateControls();
        updateSectionSummaries();
    });
    updateReferenceUpdateControls();

    connect(m_strainEnabled, &QCheckBox::toggled, this,
            &MainWindow::updateStrainAdvice);
    connect(m_strainRadius, &QDoubleSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);
    connect(m_strainMinPoints, &QSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);
    connect(m_gridStep, &QSpinBox::valueChanged, this,
            &MainWindow::updateStrainAdvice);

    // The estimate depends on the radius and on the region, so it follows both.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this,
            &MainWindow::updateSpeckleQuality);
    connect(m_subsetRadius, &QSpinBox::valueChanged, this, &MainWindow::updateGoal);
    // And so does the square drawn at that radius.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this,
            &MainWindow::updateSettingsPreview);
    // And the tree's count of the subsets the ground can hold for an alignment,
    // which depends on both, so a stale count is never shown beside new settings.
    connect(m_subsetRadius, &QSpinBox::valueChanged, this, &MainWindow::showRoiInProject);
    connect(m_gridStep, &QSpinBox::valueChanged, this, &MainWindow::showRoiInProject);

    updateSolverConstraints();
    updateStrainAdvice();
    // ⚑ And the speckle estimate's own standing invitation. Without this the
    // line is empty until something else refreshes the panel, so a first-run
    // window shows a blank gap where a line of guidance belongs -- and a blank
    // gap reads as a layout fault rather than as a control waiting for input.
    // Found in a screenshot of the empty workspace, which is the one state the
    // walkthrough suite never looked at.
    updateSpeckleQuality();
    updateMaskingNote();
    updateSectionSummaries();
    return panel;
}

ReferenceUpdatePolicy MainWindow::currentReferencePolicy() const
{
    ReferenceUpdatePolicy policy;
    policy.enabled = m_reanchorEnabled->isChecked();
    policy.znccThreshold = m_reanchorThreshold->value();
    policy.percentile = m_reanchorShare->value() / 100.0;
    return policy;
}

void MainWindow::updateReferenceUpdateControls()
{
    // Across sessions the reference never re-anchors, and the panel says why
    // beside the switch it greys rather than leaving it to be discovered.
    const bool two = inSpace();
    m_separateSessions->setEnabled(!two);
    const bool across = acrossSessions();
    m_reanchorEnabled->setEnabled(!across && !two);
    m_reanchorUnavailable->setVisible(across);
    m_separateSessionsNote->setText(
        separateSessionsPanelNote(across, m_roi.hasGround(), m_roi.knownLength.isValid()));
    m_perspective->setEnabled(across);
    m_tiltAutomatic->setEnabled(across && !m_perspective->isChecked());
    const QString perspective = 
        perspectiveNote(across, m_roi.hasGround(), m_perspective->isChecked(),
                        m_tiltAutomatic->isChecked());
    m_perspectiveNote->setText(perspective);
    m_perspectiveNote->setVisible(!perspective.isEmpty());

    const bool on = m_reanchorEnabled->isChecked() && !across && !two;
    m_reanchorThreshold->setEnabled(on);
    m_reanchorShare->setEnabled(on);
}

void MainWindow::onSeparateSessionsToggled(bool on)
{
    // Turned off rather than left checked under a greyed box: a choice in force
    // that cannot be changed where it is shown is the hidden state this panel
    // forbids itself. Said in the log, since it is a setting that changed.
    if (on && m_reanchorEnabled->isChecked()) {
        m_reanchorEnabled->setChecked(false);
        log(tr("Re-anchoring turned off: %1").arg(separateSessionsReanchorNote()));
    }
    updateReferenceUpdateControls();
    // The ground's own lines say whether it is in use.
    showRoiInProject();
    updateSectionSummaries();
    refreshTargetPairing();
    updateActionStates();
}

void MainWindow::updateSpeckleQuality()
{
    if (!m_speckleAdvice)
        return;

    if (m_referenceRecord.filePath.isEmpty()) {
        m_speckleAdvice->setText(tr("Import a reference image to see what its "
                                    "speckle can resolve."));
        return;
    }

    // Prepared only when the image or the radius has changed; every other call
    // is asking an image already read about a different boundary.
    const int radius = m_subsetRadius->value();
    if (!m_speckleField.isValid() || m_speckleFieldRadius != radius) {
        m_speckleField = prepareSpeckleField(m_referenceRecord.filePath, radius);
        m_speckleFieldRadius = radius;
    }

    const SpeckleQuality quality = speckleQualityIn(m_speckleField, m_roi);

    if (!quality.measured) {
        m_speckleAdvice->setText(quality.note);
        return;
    }

    // A resolution rather than a score, so it can be put against the movement
    // being measured. A score would need a threshold, and any threshold here
    // would have to be invented.
    m_speckleAdvice->setText(
        tr("This speckle should resolve about %1 px with a %2 px subset%3. %4")
            .arg(quality.resolutionPx, 0, 'g', 2)
            .arg(m_subsetRadius->value())
            .arg(m_roi.isValid() ? tr(", inside the region")
                                 : tr(", over the whole image"))
            .arg(quality.note));
}

void MainWindow::updateStrainAdvice()
{
    // The sub-controls follow the checkbox, so the group always reads as one
    // decision rather than four independent ones.
    const bool on = m_strainEnabled->isChecked();
    m_strainRadius->setEnabled(on);
    m_strainMinPoints->setEnabled(on);
    m_strainMeasure->setEnabled(on);

    // Worked out by core/StrainFit.h, before the run, because the engine will
    // not refuse these settings -- it will quietly fit over a different
    // neighbourhood and return a field that looks exactly as complete as a
    // good one.
    const QString advice = currentSettings().strainWarning();
    m_strainAdvice->setText(advice);
    m_strainAdvice->setVisible(!advice.isEmpty());

    // The drawing is of these same numbers, so it follows them.
    updateSettingsPreview();
    updateSectionSummaries();
}

void MainWindow::updateSettingsPreview()
{
    if (!m_viewport || !m_showSubset || !m_showSubregion)
        return;

    const CorrelationSettings settings = currentSettings();
    m_viewport->setSettingsPreview(m_showSubset->isChecked() && !m_rightShown,
                                   m_showSubregion->isChecked() && !m_rightShown,
                                   settings.subsetRadius, settings.gridStep,
                                   settings.strainEnabled, settings.strainRadius);

    // ⚑ The count and the dots are the same fact stated twice, so they are
    // produced from the same place: this is the number core/StrainFit.h counts,
    // and core/SubsetOverlay.cpp walks the same lattice to decide which points
    // to draw. The wording says "with grid all around it" because a point at an
    // edge or beside a hole genuinely has fewer, and the picture shows that
    // while this number cannot.
    const int held = gridPointsInSubregion(settings.strainRadius, settings.gridStep);
    m_subregionCount->setText(
        tr("A %1 px subregion holds %2 points at a %3 px grid step, for a point "
           "with grid all around it. Zoom in to see which ones.")
            .arg(settings.strainRadius, 0, 'g', 4)
            .arg(held)
            .arg(settings.gridStep));
    m_subregionCount->setVisible(settings.strainEnabled);

    m_displacementResolution->setText(displacementResolutionNote(settings.subsetRadius));
    m_strainResolution->setText(strainResolutionNote(
        settings.strainRadius, settings.gridStep, settings.subsetRadius,
        settings.strainMinPoints));
    m_strainResolution->setVisible(settings.strainEnabled);
}

void MainWindow::updateMaskingNote()
{
    if (!m_maskingNote || !m_maskAtCuts || !m_minValidShare)
        return;
    m_maskingNote->setText(maskingPanelNote(currentSettings(), m_roi));
    // The floor means nothing with masking off, and says so by being greyed.
    m_minValidShare->setEnabled(m_maskAtCuts->isChecked());
}

void MainWindow::updateSectionSummaries()
{
    if (!m_correlationSection)
        return;

    const bool two = inSpace();
    const CorrelationSettings settings = carriedCamera() ? carriedCameraSettings(currentSettings())
                                         : two       ? twoCameraSettings(currentSettings()) : currentSettings();

    // Folded, the section still governs the run, and leaving cuts out changes
    // the field beside every one, so the summary says which way it is set.
    m_correlationSection->setSummary(
        tr("%1, %2 order, %3 px subset, %4 px step, %5")
            .arg(solverDisplayName(settings.solver))
            .arg(settings.shapeOrder == 1 ? tr("first") : tr("second"))
            .arg(settings.subsetRadius)
            .arg(settings.gridStep)
            .arg(settings.maskAtCuts ? tr("cuts left out") : tr("cuts kept in")));

    m_strainSection->setSummary(
        settings.strainEnabled
            ? tr("%1, %2 px subregion")
                  .arg(strainMeasureName(settings.strainMeasure))
                  .arg(settings.strainRadius, 0, 'g', 4)
            : tr("not fitted"));

    const ReferenceUpdatePolicy policy = currentReferencePolicy();
    const QString visits = settings.photographsPerVisit > 1 && !carriedCamera()
                               ? tr("%1 photographs a visit; ").arg(settings.photographsPerVisit) : QString();
    m_referenceSection->setSummary(visits + (
        two ? tr("always the reference image")
        : settings.separateSessions
            ? (m_roi.hasGround() ? (settings.perspective
                                        ? tr("separate sessions, tilted, aligned on the ground marked")
                                        : tr("separate sessions, aligned on the ground marked"))
               : m_roi.knownLength.isValid()
                   ? tr("separate sessions, scale from the known length")
                   : tr("separate sessions, each target aligned to the reference"))
            : policy.enabled
                  ? tr("re-anchors below %1% still tracking").arg(int(policy.percentile * 100.0))
                  : tr("always the original reference")));

    m_recoverySection->setSummary(
        two ? tr("always, from the neighbors")
        : settings.recovery.enabled
            ? tr("second pass below %1, up to %2 rounds")
                  .arg(settings.recovery.retryBelowZncc, 0, 'g', 2)
                  .arg(settings.recovery.maxRounds)
            : tr("no second pass"));
}

void MainWindow::updateSolverConstraints()
{
    if (!m_solver || !m_shape)
        return;

    const auto solver = CorrelationSettings::Solver(m_solver->currentData().toInt());

    CorrelationSettings probe;
    probe.solver = solver;
    probe.shapeOrder = 2;
    const bool secondOrderAvailable = probe.isAvailable();

    // Disabled in place rather than removed: the option still exists in the
    // engine for other solvers, and a control that vanishes teaches nothing
    // about why.
    if (auto *model = qobject_cast<QStandardItemModel *>(m_shape->model())) {
        if (QStandardItem *item = model->item(1)) {
            item->setEnabled(secondOrderAvailable);
            item->setToolTip(secondOrderAvailable ? QString()
                                                  : probe.unavailableReason());
        }
    }
    if (!secondOrderAvailable && m_shape->currentIndex() == 1)
        m_shape->setCurrentIndex(0);
}

void MainWindow::updateRecoveryControls()
{
    m_recoveryEnabled->setEnabled(!inSpace());
    const bool on = m_recoveryEnabled->isChecked() && !inSpace();
    m_recoveryRetryBelow->setEnabled(on);
    m_recoveryReliable->setEnabled(on);
    m_recoveryRounds->setEnabled(on);
    m_recoveryNeighbourhood->setEnabled(on);
    m_recoveryNeighbourhood->setText(
        recoveryNeighbourhoodDerivation(m_gridStep->value()));
}

CorrelationSettings MainWindow::currentSettings() const
{
    CorrelationSettings settings;
    settings.solver = CorrelationSettings::Solver(m_solver->currentData().toInt());
    settings.shapeOrder = m_shape->currentData().toInt();
    settings.subsetRadius = m_subsetRadius->value();
    settings.gridStep = m_gridStep->value();
    settings.maxIterations = m_maxIterations->value();
    settings.convergence = m_convergence->value();
    settings.maskAtCuts = m_maskAtCuts->isChecked();
    settings.minValidShare = m_minValidShare->value() / 100.0;
    settings.leaveOutChanged = m_leaveOutChanged->isChecked();
    settings.followLight = m_followLight->isChecked();
    settings.photographsPerVisit = m_perVisit->value();
    settings.camerasTurned = m_camerasTurned->isChecked();
    settings.separateSessions = m_separateSessions && m_separateSessions->isChecked();
    settings.perspective = m_perspective && m_perspective->isChecked();
    settings.tiltAutomatic = !m_tiltAutomatic || m_tiltAutomatic->isChecked();

    settings.strainEnabled = m_strainEnabled->isChecked();
    settings.strainRadius = m_strainRadius->value();
    settings.strainMinPoints = m_strainMinPoints->value();
    settings.strainMeasure = StrainMeasure(m_strainMeasure->currentData().toInt());

    settings.recovery.enabled = m_recoveryEnabled->isChecked();
    settings.recovery.retryBelowZncc = m_recoveryRetryBelow->value();
    settings.recovery.reliableZncc = m_recoveryReliable->value();
    settings.recovery.maxRounds = m_recoveryRounds->value();
    return settings;
}
