#pragma once

#include "gui/Look.h"
#include "core/MeasurementGoal.h"
#include "core/CodeMarkers.h"
#include "core/Correlation.h"
#include "core/FieldExport.h"
#include "core/Project.h"
#include "core/Series.h"
#include "core/SpeckleQuality.h"
#include "core/ReferenceUpdate.h"
#include "core/SequenceRunner.h"
#include "core/CarriedCamera.h"
#include "core/TwoCameras.h"
#include "core/ImageRecord.h"
#include "core/ImagePairing.h"
#include "core/KnownAnswer.h"
#include "core/PixelReadout.h"
#include "core/Roi.h"

#include <QMainWindow>
#include <QVector>

class QAction;
class QDockWidget;
class QTimer;
class SettingsWindow;
class NoteLabel;
class QMenu;
class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QPlainTextEdit;
class QLineEdit;
class QProgressBar;
class QSpinBox;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;
class CalibrationWindow;
class VolumeWindow;
class RadiographWindow;
class MarksWindow;
class ComparisonWindow;
class SurfaceWindow;
class ReliefWindow;
class FigureWindow;
class FlipWindow;
class CollapsibleSection;
class QPushButton;
class QTableWidget;
class QFormLayout;
class ImageViewport;
class PlotPanel;
class PointPanel;
class RecordPanel;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Import images by path -- the same route the File menu takes, exposed so
    // they can also be named on the command line.
    void openReferenceImage(const QString &path);
    void addTargetImages(const QStringList &paths);

    // The right camera's photographs, and the calibration that relates the two
    // cameras. Each turns measuring with two cameras on.
    void openCameraCalibration(const QString &path);
    // One camera carried around: the board beside the specimen, and a folder of photographs for each
    // state (or one folder holding those).
    void openBoardFile(const QString &path);
    void addStates(const QString &folder);
    void openRightReferenceImage(const QString &path);
    void addRightTargetImages(const QStringList &paths);

    // The most recent measurement, and the region in force. Exposed so the
    // walkthrough tests can assert on what a run actually produced rather than
    // on what the screen appears to show; nothing in the application reads
    // these.
    // The frame currently on screen, and the sequence behind it. Exposed so the
    // walkthrough tests can assert on what a run actually produced rather than
    // on what the screen appears to show; nothing in the application reads
    // these.
    const CorrelationResult &displayedResult() const { return m_result; }
    const CorrelationResult &lastResult() const { return m_result; }
    int measuredFrames() const { return int(m_frames.size()); }
    // A photograph of the first state as one more side to measure, and the one worked on from now.
    bool addSide(const QString &photograph);
    const CorrelationResult &frameResult(int frame) const;

    const RegionOfInterest &roi() const { return m_roi; }

    // Write the measured field to `path`. The same route the File menu takes,
    // which asks for the path and then calls this -- exposed for the same
    // reason openReferenceImage() is: everything except choosing the file
    // should be drivable without a modal dialog in the way. Reports failure
    // to the user itself; the return value is for a caller that wants to know.
    bool exportFieldTo(const QString &path);

    // The same field as a plain table. Separate entry point rather than a
    // format argument on the one above, so a caller cannot pick the wrong
    // format by passing the wrong enumerator, and so each has a name that says
    // which file it writes.
    bool exportFieldCsvTo(const QString &path);

    // Save and open a session by path. The same route the File menu takes,
    // exposed for the reason exportFieldTo() is: everything except choosing the
    // file should be drivable without a modal dialog in the way.
    // Takes the forces from the test record at `path`; says why when it cannot.
    bool openForceRecord(const QString &path);
    bool saveProjectTo(const QString &path);
    // The picture as it is on screen, with its map and scale.
    void savePicture(const QString &path);
    bool openProjectFrom(const QString &path);
    bool openGoalFrom(const QString &path);

private slots:
    void importReferenceImage();
    void openExample();
    void newProject();
    void openSettings();
    void openProject();
    void saveProjectAs();
    void importTargetImages();
    void runCorrelation();
    void onTwoCamerasToggled(bool on);
    void onCarriedCameraToggled(bool on);
    void showSurface();
    // The frame and the map on screen, also in the surface's window.
    void updateSurface();
    void exportField();
    void exportFieldCsv();

    // Put the displayed frame beside the answer its example states, and the
    // difference between them. Offered only where the data states an answer;
    // see knownAnswerForDisplayedFrame().
    void compareWithKnownAnswer();
    void showAbout();

    // Selecting an image in the project tree shows its record, and displays it
    // in the viewport. Without this a target's record would exist but be
    // unreachable from the interface, which is the same as not having it.
    void showSelectedImage();

    // Reading one point of the measured field. Hover follows the pointer;
    // a click pins, so a reading can be looked at and written down rather than
    // erased by looking away.
    void onFieldPointHovered(const QPointF &imagePixel, bool insideImage);
    void onFieldPointPicked(const QPointF &imagePixel);

    // A boundary was completed in the viewport, or discarded from the project.
    void onRoiDrawn(const RegionOfInterest &roi);
    void detectRoi();
    void onShapeDrawn(const RegionShape &shape);
    void cutAlongCracks();
    void onKnownLengthPlaced(const QPoint &a, const QPoint &b);
    void removeKnownLength();
    void showReferenceToMark();
    void markCodeMarkers();
    void onLandmarkPlaced(const QPoint &at);
    void onLandmarkEdited(int row, int column);
    void removeSelectedLandmark();
    void removeSelectedShape();
    // The shape selected in the project list, as its index in the region, or
    // -1 when no shape is selected.
    int selectedShapeIndex() const;
    void clearRoi();

    void stopCorrelation();
    void onFrameProgress(int frame, int frameCount, int done, int total,
                         const QString &stage);
    void onFrameFinished(int frame, const CorrelationResult &result);
    void onSequenceFinished(int framesMeasured, bool cancelled);
    void onCorrelationFailed(const QString &reason);

    // Keeps the panel honest about what the engine actually offers: the
    // second-order shape function is disabled while Newton-Raphson is chosen,
    // because the engine implements that solver for first order only.
    void updateSolverConstraints();

    // Re-estimate what the speckle in the region can resolve, at the subset
    // radius currently chosen. Live, because both of the things it depends on
    // are being chosen right there and an answer that waited for the run would
    // arrive after the decision it is about.
    void updateSpeckleQuality();

    // Redraw the subset and subregion over the image at the sizes now in the
    // panel. Live, like the speckle estimate and the strain warning, and for
    // the same reason: these numbers are being chosen right here, and a picture
    // of them that waited for the run would arrive after the decision it is
    // about.
    void updateSettingsPreview();
    void refilterLog();

    // Restate what each folded section of the Analysis panel is holding. One
    // place, called from every control that changes any of it.
    void updateSectionSummaries();
    // The note under the masking controls follows the switch, the floor, the
    // solver and the region's cuts (core/Masking.h).
    void updateMaskingNote();

    // Keeps the strain warning on screen honest about the numbers currently in
    // the panel. Live, not on Run: the settings that make the fit impossible
    // are chosen here, and a warning that waited for the run would arrive after
    // the decision it is about.
    void updateStrainAdvice();

    // The re-anchor rule's own numbers mean nothing while it is off, so they
    // follow the switch that turns it on.
    void updateReferenceUpdateControls();
    void onSeparateSessionsToggled(bool on);
    // Each listed target's name, icon and tooltip, for whether it can be
    // measured against the reference as the switches now stand.
    void markTargetPairing(QTreeWidgetItem *item, const ImageRecord &record,
                           const PairCompatibility &pairing);
    void refreshTargetPairing();
    void updateRecoveryControls();

    // A gauge was placed on the image, or the plotted curve is to be written
    // out. Both are the window's business rather than the viewport's or the
    // plot's, for the same reason every other export is.
    void onExtensometerPlaced(double ax, double ay, double bx, double by);
    void onProbePlaced(double ax, double ay, double bx, double by);
    // The frame and the map on screen, handed to the plot so the profile is
    // always of the picture being looked at, and the probe redrawn for the
    // grid it is sampled on.
    void updateProfileContext();
    void exportPlotData();
    void clearExtensometers();

private:
    void createActions();
    void createMenus();

    // Fill the Open Example submenu from whatever is on disk. Built once, at
    // start-up, because the examples ship with the application and do not
    // change under it.
    void buildExampleMenu(QMenu *menu);
    void createToolBar();
    void createDockPanels();
    void createStatusBar();

    QWidget *createProjectPanel();
    QWidget *createRecordPanel();
    QWidget *createAnalysisPanel();
    QWidget *createLogPanel();

    struct LogLine
    {
        QString text;
        Tone tone = Tone::Normal;
    };
    void log(const QString &message, Tone tone = Tone::Normal);
    void showLogLine(const LogLine &line);

    // The one next step in the status bar, and what is done in the project list.
    void showWhereItStands();
    QLabel *m_nextStep = nullptr;
    QHash<QString, QIcon> m_rowIcons;

    void goToFrame(int frame);
    // The least and the most of a map over every frame measured.
    bool rangeOverFrames(FieldChannel channel, double &lowest, double &highest) const;
    void askScaleRange();
    QAction *m_actNew = nullptr, *m_actOpen = nullptr, *m_actSave = nullptr;
    QAction *m_actReference = nullptr, *m_actTargets = nullptr;
    QAction *m_actFit = nullptr, *m_actPicture = nullptr;
    QAction *m_actFirstFrame = nullptr, *m_actPreviousFrame = nullptr, *m_actPlayFrames = nullptr;
    QAction *m_actNextFrame = nullptr, *m_actLastFrame = nullptr;
    QTimer *m_playing = nullptr;
    QDockWidget *m_plotDock = nullptr;
    // A dock under a tab has its name on the tab and needs no title of its own.
    void nameDocksOnce();
    bool m_namingAsked = false;
    void notImplemented(const QString &feature);
    void updateActionStates();

    bool twoCameras() const;
    bool carriedCamera() const;
    bool inSpace() const;       // either of the two: mm, and settings of its own
    CarriedPlan carriedPlan() const;
    void showStates();
    void updateCarriedCamera();
    void setStates(QVector<CarriedState> states);

    // All round a specimen: a side is a photograph of the first state with a region of its own. ⚑ One is worked on at a
    // time, and everything that is one picture's (the reference, the region, the marks, the frames) is then its.
    struct Side;
    QVector<Side> allSides() const;             // with what is on screen now in its place
    void keepSide();
    void takeSide(int side);
    void showSide(int side);
    QString photographForASide() const;         // selected in the list and not a side yet; empty if none
    void addSelectedSide();
    void removeSide();
    int sideOf(const QString &photograph) const;    // -1 if it is not one's
    void showReferenceRow();
    void addFrameRow(int frame);
    void showFrameRows();
    // Whether targets are from another session; never so with two cameras,
    // whose switch for it is greyed.
    bool acrossSessions() const;
    // Whether ground that stood still has a use: between sessions, and for two cameras.
    bool groundHasAUse() const { return acrossSessions() || twoCameras(); }
    TwoCameraPlan twoCameraPlan() const;
    // The right camera's part of the project list, the panel's note and which
    // controls a run with two cameras does not use.
    void updateCameras();
    // ⚑ The region, the field and every mark are in the left picture's pixels.
    // On a photograph of the right camera they would point at other places.
    void showRightImage(const ImageRecord &record);
    void leaveRightImage();

    // Show `record` in the record panel, and its pixels in the viewport.
    void displayRecord(const ImageRecord &record);

    // Reads the Analysis panel. One place, so the run and the panel cannot
    // drift apart.
    void updatePlot();
    void updatePlotAxes();
    // Of the frames measured, from what the Analysis panel says now.
    void measuredTimesAndForces(FrameTimes &times, FrameForces &forces) const;
    ImageRecord firstReference() const;     // of what was measured
    ImageRecord panelReference() const;     // of what would be

    CorrelationSettings currentSettings() const;

    // Put a loaded project's settings back into the panel. The inverse of
    // currentSettings(), and deliberately beside it: a field added to one and
    // forgotten in the other is a session that opens looking right and measures
    // something else.
    // Empties the session: images, region, gauges, results. Leaves the settings.
    void clearSession(bool insideToo = true);

    // Puts the saved defaults (core/Defaults.h) on the Analysis panel, or
    // SurView's own, and says in the log when they differ or could not be read.
    void startFromDefaults();

    void applySettings(const CorrelationSettings &settings,
                       const ReferenceUpdatePolicy &policy);

    // Everything the current session is, ready to be written.
    Project currentProject() const;

    // Reads the reference-update controls. One place, as with currentSettings().
    ReferenceUpdatePolicy currentReferencePolicy() const;
    FrameTimeSettings currentFrameTimeSettings() const;
    void applyFrameTimeSettings(const FrameTimeSettings &settings);
    void updateFrameTimes();
    FrameForceSettings currentFrameForceSettings() const;
    void applyFrameForceSettings(const FrameForceSettings &settings);
    void updateFrameForces(const FrameTimes &times, const QVector<TimedFrame> &frames);
    void onFrameForceEdited(int row, int column);
    void pasteFrameForces();
    void chooseTestRecord();
    // Rebuilds the list and the drawing: whenever the landmarks themselves change.
    void showLandmarks();
    // The scale's field, both notes and the section's summary.
    void updateScale();
    // Whether the run reads the known length, or this result's did.
    bool knownLengthIsMeasuredWith() const;
    // Two cameras that may have turned, and no ground: it tells how far apart they stand.
    bool knownLengthTellsApart() const;
    // Whether what is marked now belongs to the reference `result` was measured on.

    // Restate the region in the project tree and the log. One place, so a
    // region set by hand and one proposed by the detector are reported in the
    // same words.
    void showRoiInProject();

    // Drop a measured field once the region it was measured over stops being
    // the region in force.
    void discardStaleResult(const QString &why = QString());

    // Which file format an export writes. The per-frame loop, the numbering,
    // the stop-at-first-failure rule and the reporting are identical for both;
    // only the extension and the writer differ, and duplicating the rest is how
    // the two would drift apart.
    enum class FieldFormat { Vtu, Csv };
    bool exportFrames(const QString &path, FieldFormat format);
    // One side's frames; or with `together`, all of theirs in one file for each frame.
    bool exportSide(const QString &path, FieldFormat format, const Side &side, const QVector<Side> &together);

    // Everything one measured frame has to say about itself, in the log.
    void logFrameResult(int frame, QString name, const CorrelationResult &result);
    // Millimeters to a pixel, by the markers or the length marked; 0 for none.
    double currentMmPerPixel();

    // Shut the worker thread down. One place, because it happens on three
    // different endings and a missed teardown leaks a thread per run.
    void tearDownWorker();

    // The answer the displayed frame's own target image states about itself, or
    // an invalid one where nothing beside the images states anything.
    //
    // ⚑ Read from the frame's PROVENANCE, which was captured when the run
    // started, rather than from whatever the project tree currently selects.
    // The two drift the moment a reader clicks another image, and comparing a
    // measured field against another frame's answer produces a plausible error
    // map of an experiment nobody ran.
    KnownAnswer knownAnswerForDisplayedFrame() const;

    // Show what is under the pointer -- the pixel the camera recorded, and the
    // measured point if a run has produced one -- or the standing invitation
    // when there is nothing to show. One place, so hovering, pinning and a new
    // frame arriving cannot describe the same state in different words.
    void showPoint(int index, const QPoint &pixel, bool pixelValid);

    // Put one measured frame on screen, and say in the project which one.
    void displayFrame(int frame);

    // Restate the target list in frame order and rebuild its tree entries. A
    // sequence is a time axis, so the order shown has to be the order measured.
    void rebuildTargetList(QVector<QTreeWidgetItem *> pending);

    ImageViewport *m_viewport = nullptr;
    RecordPanel *m_record = nullptr;
    PointPanel *m_point = nullptr;

    // The point held on screen, as an index into the displayed result, or -1
    // when the readout is following the pointer. Dropped whenever the field
    // under it changes: an index into a result that is no longer displayed
    // would read out a different point of a different frame while looking
    // exactly as authoritative.
    int m_pinnedPoint = -1;

    // Where the pointer is over the picture, and where a pinned reading was
    // taken. Held as a PIXEL rather than only as a field index, because the
    // camera half of the readout exists before any field does -- and because a
    // pinned reading has to keep reporting the pixel it was taken at, not
    // whichever one the pointer has since wandered to.
    QPoint m_hoveredPixel;
    bool m_hoveredPixelValid = false;
    QPoint m_pinnedPixel;
    bool m_pinned = false;
    QPlainTextEdit *m_log = nullptr;
    QLineEdit *m_logFilter = nullptr;
    QLabel *m_logCount = nullptr;
    QVector<LogLine> m_logLines;

    // The Open Example submenu, kept so the empty workspace's own "or open an
    // example" can raise the SAME list rather than a second copy of it: two
    // lists of the examples on disk would eventually disagree about what ships.
    QMenu *m_exampleMenu = nullptr;

    QTreeWidget *m_projectTree = nullptr;
    QTreeWidgetItem *m_referenceItem = nullptr;
    QTreeWidgetItem *m_targetsItem = nullptr;
    QTreeWidgetItem *m_roiItem = nullptr;
    QTreeWidgetItem *m_resultsItem = nullptr;

    // The records themselves, held here rather than in the viewport: an image
    // is recorded when it is imported, whether or not it is ever displayed.
    ImageRecord m_referenceRecord;

    // ⚑ The reference image's speckle, prepared once. What the estimate costs
    // is the gradient pass over the whole image, and that depends on the image
    // and the subset radius - not on the region. Recomputed per edit it froze
    // the window for about a second every time a corner moved; held here, a new
    // boundary costs a walk over its own bounding box. Rebuilt when the image
    // or the radius changes, which are the only two things it depends on.
    SpeckleField m_speckleField;
    int m_speckleFieldRadius = 0;
    QVector<ImageRecord> m_targetRecords;

    ImageRecord m_rightReference;
    QVector<ImageRecord> m_rightTargets;    // in frame order
    StereoCalibration m_cameras;
    QString m_camerasPath;
    QString m_camerasSha256;
    bool m_rightShown = false;
    QTreeWidgetItem *m_rightItem = nullptr;
    CollapsibleSection *m_camerasSection = nullptr;
    QCheckBox *m_twoCameras = nullptr;
    QCheckBox *m_camerasTurned = nullptr;
    NoteLabel *m_camerasTurnedNote = nullptr;
    QVector<QAction *> m_cameraActions;
    QVector<QAction *> m_inputActions;      // what a run in progress was begun with
    QVector<QPushButton *> m_cameraButtons;
    NoteLabel *m_camerasNote = nullptr;
    NoteLabel *m_twoCameraSettingsNote = nullptr;

    // One camera carried around (core/CarriedCamera.h).
    QVector<CarriedState> m_states;
    CalibrationBoard m_board;
    QString m_boardPath, m_boardSha256;
    QTreeWidgetItem *m_statesItem = nullptr;
    QTreeWidgetItem *m_sidesItem = nullptr;
    QCheckBox *m_carriedCamera = nullptr;
    QVector<QAction *> m_carriedActions;
    QVector<QPushButton *> m_carriedButtons;
    QWidget *m_boardLengths = nullptr;
    NoteLabel *m_boardNote = nullptr;
    QDoubleSpinBox *m_boardLengthX = nullptr, *m_boardLengthY = nullptr;

    // The region the next run will measure inside. Held here rather than in the
    // viewport: it is part of the project, and the viewport only draws it.
    RegionOfInterest m_roi;

    // Analysis panel -- held so the run can read them. Controls nothing reads
    // are controls that do nothing.
    QComboBox *m_solver = nullptr;
    QComboBox *m_shape = nullptr;
    QSpinBox *m_subsetRadius = nullptr;
    QSpinBox *m_gridStep = nullptr;
    QSpinBox *m_maxIterations = nullptr;
    QDoubleSpinBox *m_convergence = nullptr;
    QCheckBox *m_maskAtCuts = nullptr;
    QSpinBox *m_minValidShare = nullptr;
    NoteLabel *m_maskingNote = nullptr;
    QCheckBox *m_leaveOutChanged = nullptr;
    NoteLabel *m_leaveOutChangedNote = nullptr;
    QCheckBox *m_followLight = nullptr;
    NoteLabel *m_followLightNote = nullptr;

    QCheckBox *m_strainEnabled = nullptr;
    QDoubleSpinBox *m_strainRadius = nullptr;
    QSpinBox *m_strainMinPoints = nullptr;
    QComboBox *m_strainMeasure = nullptr;
    QLabel *m_strainAdvice = nullptr;
    QCheckBox *m_showSubset = nullptr;
    QCheckBox *m_showSubregion = nullptr;
    QLabel *m_subregionCount = nullptr;
    QLabel *m_strainResolution = nullptr;
    QLabel *m_displacementResolution = nullptr;
    QLabel *m_speckleAdvice = nullptr;
    // What the pattern was drawn to let a camera see (core/MeasurementGoal.h).
    MeasurementGoal m_goal;
    QLabel *m_goalNote = nullptr;
    void updateGoal();
    QGroupBox *m_strainGroup = nullptr;

    // The foldable sections of the Analysis panel, held so their summaries can
    // be kept honest: a folded section still governs the run, so what it holds
    // has to stay legible while its controls are out of sight.
    CollapsibleSection *m_correlationSection = nullptr;
    CollapsibleSection *m_strainSection = nullptr;
    CollapsibleSection *m_referenceSection = nullptr;
    CollapsibleSection *m_recoverySection = nullptr;

    CollapsibleSection *m_forceSection = nullptr;
    QFormLayout *m_forceForm = nullptr;
    QComboBox *m_forceSource = nullptr;
    QPushButton *m_forceRecordButton = nullptr;
    QDoubleSpinBox *m_forceClock = nullptr;
    QDoubleSpinBox *m_hungMass = nullptr;
    QCheckBox *m_massOnReference = nullptr;
    QPushButton *m_forcePaste = nullptr;
    NoteLabel *m_forceNote = nullptr;
    QTableWidget *m_forceTable = nullptr;
    TestRecord m_testRecord;
    QString m_testRecordPath;               // kept even when it could not be opened
    QHash<QString, double> m_typedForces;   // by image SHA-256
    // The table's rows, by SHA-256: the reference first, so row n is frame n.
    QStringList m_forceImages;

    CollapsibleSection *m_scaleSection = nullptr;
    QDoubleSpinBox *m_realLength = nullptr;
    NoteLabel *m_scaleNote = nullptr;
    QTableWidget *m_landmarkTable = nullptr;
    NoteLabel *m_landmarkNote = nullptr;
    // The reference's code markers, read when first asked for: a large
    // photograph takes a moment. For the file named by its SHA-256.
    const CodeMarkers &referenceMarkers();
    // The printed size typed, and the scale it gives with the reference and the
    // region as they are now. Reads no photograph while no size is given.
    double m_markerSideMm = 0.0;
    QDoubleSpinBox *m_markerSide = nullptr;
    MarkerScale currentMarkerScale();
    bool hasScale();
    void onMarkerSideTyped(double millimeters);
    CodeMarkers m_referenceMarkers;
    QString m_referenceMarkersOf;
    QVector<Landmark> m_landmarks;

    CollapsibleSection *m_frameTimeSection = nullptr;
    QFormLayout *m_frameTimeForm = nullptr;
    QComboBox *m_frameTimeSource = nullptr;
    QLineEdit *m_frameTimePattern = nullptr;
    QDoubleSpinBox *m_frameRate = nullptr;
    QDoubleSpinBox *m_frameInterval = nullptr;
    QCheckBox *m_fromLoading = nullptr;
    QDateTimeEdit *m_loadedAt = nullptr;
    NoteLabel *m_frameTimeNote = nullptr;

    QCheckBox *m_reanchorEnabled = nullptr;
    QDoubleSpinBox *m_reanchorThreshold = nullptr;
    QSpinBox *m_reanchorShare = nullptr;
    // A target from a separate session, and the re-anchoring it rules out.
    QCheckBox *m_separateSessions = nullptr;
    NoteLabel *m_separateSessionsNote = nullptr;
    QCheckBox *m_perspective = nullptr;
    QCheckBox *m_tiltAutomatic = nullptr;
    NoteLabel *m_perspectiveNote = nullptr;
    NoteLabel *m_reanchorUnavailable = nullptr;

    QCheckBox *m_recoveryEnabled = nullptr;
    QDoubleSpinBox *m_recoveryRetryBelow = nullptr;
    QDoubleSpinBox *m_recoveryReliable = nullptr;
    QSpinBox *m_recoveryRounds = nullptr;
    QLabel *m_recoveryNeighbourhood = nullptr;

    QProgressBar *m_progress = nullptr;

    QThread *m_workerThread = nullptr;
    SequenceRunner *m_runner = nullptr;

    // One measured frame, with the account of how it was produced captured at
    // the moment the run started. Kept together so an export cannot pair a
    // frame with another frame's provenance.
    struct MeasuredFrame
    {
        CorrelationResult result;
        FieldProvenance provenance;
    };
    // Frames that have actually been MEASURED. Not pre-sized to the planned
    // count: a size that means "planned" reads identically to one that means
    // "done", and anything asking how far a run has got would be told the
    // answer before it started.
    QVector<MeasuredFrame> m_frames;
    void keepFrame(const MeasuredFrame &arrived);
    // Several photographs of each visit: those of the one being measured, by their places among the
    // planned frames, and the reference visit's.
    void gatherVisit(int frame, const CorrelationResult &result);
    QVector<CorrelationResult> m_visit, m_referenceVisit;
    QVector<int> m_visitPhotos, m_referenceVisitPhotos;
    // The first image of each moment a run would measure, given the targets in its order.
    QVector<TimedFrame> momentsOf(const QVector<int> &order) const;
    QSpinBox *m_perVisit = nullptr;
    NoteLabel *m_perVisitNote = nullptr;

    struct Side
    {
        ImageRecord reference;
        RegionOfInterest roi;
        QVector<Extensometer> gauges;
        LineProbe probe;
        QVector<Landmark> landmarks;
        QVector<MeasuredFrame> frames;
    };
    // ⚑ The entry of the side on screen is out of date: ask allSides().
    QVector<Side> m_sides = QVector<Side>(1);
    int m_side = 0;

    // The gauges placed on the reference image. Owned here, not by the viewport
    // that draws them or the panel that plots them, because they are part of
    // the session.
    QVector<Extensometer> m_gauges;
    LineProbe m_probe;
    PlotPanel *m_plot = nullptr;

    // How each planned frame will be attributed, captured when the run starts
    // and paired with its result as that arrives.
    QVector<FieldProvenance> m_plannedFrames;

    int m_displayedFrame = -1;

    // Where this session was last saved or opened from, so Save can write back
    // without asking again.
    QString m_projectPath;

    // The frame on screen, held separately so everything that already reads it
    // keeps working whether the run measured one target or twelve.
    CorrelationResult m_result;
    bool m_hasResult = false;

    // How m_result was produced, captured when the run STARTS rather than read
    // back from the panel at export time. The panel keeps taking input after a
    // run finishes, so reading it later would write a file stating, with a
    // SHA-256 beside it, a configuration that never measured anything.


    // Actions whose enabled state depends on project progress.
    QAction *m_actRun = nullptr;
    QAction *m_actStop = nullptr;
    // Three drop-down buttons, each offering the three shapes, and the action
    // that takes a shape selected in the project list away again.
    QAction *m_actAddToRegion = nullptr;
    QAction *m_actCutFromRegion = nullptr;
    QAction *m_actCutCracks = nullptr;
    QAction *m_actMarkGround = nullptr;
    QAction *m_actMarkKnownLength = nullptr;
    QAction *m_actRemoveKnownLength = nullptr;
    QAction *m_actMarkLandmark = nullptr;
    QAction *m_actRemoveLandmark = nullptr;
    QVector<QAction *> m_actAddShape;
    QVector<QAction *> m_actCutShape;
    QVector<QAction *> m_actGroundShape;
    QAction *m_actRemoveShape = nullptr;
    QAction *m_actExtensometer = nullptr;
    QAction *m_actProbe = nullptr;
    QAction *m_actAutoRoi = nullptr;
    QAction *m_actClearRoi = nullptr;
    QAction *m_actExport = nullptr;
    QAction *m_actExportCsv = nullptr;
    QAction *m_actCompare = nullptr;

    // Built on first use and kept, so a reader who closes it and opens it again
    // gets the same window rather than a second one.
    CalibrationWindow *m_calibration = nullptr;
    VolumeWindow *m_volumes = nullptr;
    RadiographWindow *m_radiographs = nullptr;
    // Made when first asked for, by the menu or by a project that has marks.
    MarksWindow *marksWindow();
    VolumeWindow *volumeWindow();
    RadiographWindow *radiographWindow();
    void updateMarks();         // the project's photographs, for the marks window
    void updateMarkCurves();    // its curves, on the Plot panel
    void updateMarkMaps();      // what was measured, for the marks to be held against
    MarksWindow *m_marks = nullptr;
    ComparisonWindow *m_comparison = nullptr;
    SurfaceWindow *m_surface = nullptr;
    ReliefWindow *m_relief = nullptr;
    QAction *m_actRelief = nullptr;
    void showRelief();
    void updateRelief();
    FigureWindow *m_figure = nullptr;
    QAction *m_actFigure = nullptr;
    void showFigure();
    void updateFigure();
    // The reference and the target of the frame on screen, one over the other.
    void updateFlip();
    FlipWindow *m_flipWindow = nullptr;
    QAction *m_actFlip = nullptr;
    QAction *m_actSurface = nullptr;
    SettingsWindow *m_settingsWindow = nullptr;
};
