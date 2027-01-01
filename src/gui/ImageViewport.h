#pragma once

#include "gui/ColorMap.h"
#include "gui/FieldColours.h"
#include "gui/Figure.h"
#include "core/Cautions.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/DisplacementArrows.h"
#include "core/ImageRecord.h"
#include "core/Landmark.h"
#include "core/Roi.h"
#include "core/Series.h"
#include "core/SubsetOverlay.h"
#include "core/ViewFit.h"

#include <QHash>
#include <QImage>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QVector>
#include <QVTKOpenGLNativeWidget.h>
#include <vtkNew.h>
#include <vtkSmartPointer.h>

// Full definitions are required for the vtkNew<> members below: moc instantiates
// this class's destructor, and vtkNew's destructor needs the complete type.
#include <vector>

#include <vtkActor.h>
#include <vtkBillboardTextActor3D.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkImageActor.h>
#include <vtkInteractorStyleImage.h>
#include <vtkLookupTable.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>

#include <functional>

class QCheckBox;
class QComboBox;
class QToolButton;
class QAction;
class QFrame;
class QLabel;
class QHBoxLayout;
class QPushButton;
class QScrollArea;

// Central viewport of the workspace: renders a speckle image, the region of
// interest drawn on it, and displacement/strain field overlays, inside the Qt
// shell via VTK. Until an image is loaded it shows an on-screen hint so the
// next step is discoverable rather than a blank canvas.
//
// Coordinate frame: the renderer's world coordinates are image pixel
// coordinates -- x right, y DOWN, origin at the top-left pixel -- set up in the
// constructor. Every position this class accepts or reports is in that frame.
class ImageViewport : public QVTKOpenGLNativeWidget
{
    Q_OBJECT

public:
    explicit ImageViewport(QWidget *parent = nullptr);

    // Load and display an image. Returns false if the file could not be read.
    bool loadImage(const QString &path);

    // Show a message instead of an image, and stop displaying whatever was
    // there. Used when the selected image cannot be shown: leaving the previous
    // one on screen would attribute those pixels to the current selection.
    void showMessage(const QString &text);

    // Overlay a measured field on the reference image, with the colour scale
    // that makes it readable as numbers rather than as a picture. Which of the
    // result's channels is drawn is chosen on screen, from the bar this puts up
    // alongside it; a result that carries no strain falls back to displacement
    // rather than offering an empty map.
    void showField(const CorrelationResult &result);
    void clearField();
    bool hasField() const { return m_hasField; }

    // Where the colour scale is drawn, in widget pixels, read back from the
    // scale bar actor itself rather than from the arithmetic that placed it.
    // Null with no field on screen.
    QRect scaleBarOnScreen() const;

    FieldChannel fieldChannel() const { return m_fieldChannel; }

    // The scale the map on screen is drawn on: this frame's own values, the values of every
    // frame, or a range that was set. Set, it holds for that quantity until it is let go.
    bool scaleRange(double &lowest, double &highest) const;
    void setScaleRange(double lowest, double highest);
    MapScale mapScale() const;
    void rescale(bool overAllFrames);
    // The values of a channel over every frame measured, which the window knows.
    using AllFramesRange = std::function<bool(FieldChannel, double &, double &)>;
    void setAllFramesRange(AllFramesRange range);

    // The map and the photograph under it, to be drawn for an article (gui/Figure.h). Empty without a map.
    FigureContent figure() const;

    // The picture as it is drawn, without the controls that lie over it.
    QImage picture();

    bool hasImage() const { return m_hasImage; }

    // --- Region of interest ------------------------------------------------
    // Enter the mode where clicking the image draws one shape of the region:
    // a rectangle or an ellipse by two opposite corners of its box, a polygon
    // corner by corner. `role` says whether it adds, cuts or marks ground
    // (core/Roi.h). The mode announces itself with an on-screen bar carrying
    // its own controls, so it can be entered, completed and left without
    // knowing a shortcut. A cut needs a region to cut from, and is refused
    // without one; ground needs none.
    void beginShapeDrawing(RegionShape::Kind kind, RegionShape::Role role);
    void cancelRoiDrawing();
    bool isDrawingRoi() const { return m_roiDrawing; }
    bool isDrawingCut() const { return m_roiDrawing && m_drawRole == RegionShape::Cut; }
    bool isDrawingGround() const { return m_roiDrawing && m_drawRole == RegionShape::Ground; }

    // Display a region that already exists -- the one just drawn, or one the
    // detector proposed. Passing an invalid region clears the display.
    void showRoi(const RegionOfInterest &roi);
    void clearRoi();

    // --- Virtual extensometers ---------------------------------------------
    // Two clicks on the specimen place a gauge. The same shape as region
    // drawing, and for the same reason: a mode the user can see they are in,
    // announced by a bar carrying its own way out, so nothing here needs a
    // shortcut to be discovered.
    void beginExtensometerPlacement();
    void cancelExtensometerPlacement();
    bool isPlacingExtensometer() const { return m_gaugePlacing; }
    int gaugesShown() const { return int(m_gaugesShown.size()); }
    // Seen but not to be moved, while a run measures inside it.
    void setRegionLocked(bool locked) { m_regionLocked = locked; }

    // A line probe is placed with the same two clicks. While placing, the bar
    // asks for the line's ends rather than a gauge's anchors.
    void beginProbePlacement();
    // And a known length (core/Roi.h): two points whose distance did not
    // change between two sessions. The bar asks for its ends.
    // What the bar asks for follows what the length is for: one that did not
    // change `acrossSessions`, or one whose real length is known.
    // `cameras`: it will tell how far apart two cameras stand.
    void beginKnownLengthPlacement(bool acrossSessions, bool cameras = false);
    bool isPlacingKnownLength() const { return m_gaugePlacing && m_placingKnown; }
    // One click: a named place (core/Landmark.h).
    void beginLandmarkPlacement();
    bool isPlacingLandmark() const { return m_gaugePlacing && m_placingLandmark; }
    // Draw the landmarks, each with its name beside it.
    void showLandmarks(const QVector<Landmark> &landmarks);
    // Draw the probe, with a tick at each place it is sampled for a grid of
    // `step`. An invalid probe draws nothing.
    void showProbe(const LineProbe &probe, int step);
    int probeSamplesShown() const { return m_probeSamples.size(); }

    // Draw the gauges that exist, so a placed extensometer stays visible on
    // the picture it measures rather than only in the plot's legend.
    void showExtensometers(const QVector<Extensometer> &gauges);

    // --- the settings, drawn at the size they will be measured at ----------
    // The subset square and the strain subregion over the reference image,
    // behind their own switches. See core/SubsetOverlay.h for what is drawn and
    // why it is snapped to the run's own grid.
    //
    // ⚑ It follows the pointer, and STAYS where the pointer last was when that
    // leaves the picture -- so the box can be put over a patch of speckle and
    // then read, rather than only ever being under a moving cursor. Before the
    // pointer has been over the image at all it sits at the middle of it, so
    // switching it on shows something rather than nothing.
    void setSettingsPreview(bool showSubset, bool showSubregion, int subsetRadius,
                            int gridStep, bool strainEnabled, double strainRadius);

    // What is currently drawn. Exposed so a walkthrough test can assert on the
    // geometry the screen is actually showing rather than on the settings it
    // was asked for; nothing in the application reads it.
    const SubsetOverlay &settingsPreview() const { return m_preview; }

    // Whether the individual points of the subregion are on screen. They are
    // drawn only while the grid is open enough to tell them apart -- see
    // refreshSettingsPreview() -- so this is what the picture is showing,
    // as against what settingsPreview() says the fit would use.
    bool settingsPreviewShowsNeighbours() const { return m_previewNeighboursDrawn; }

    // Where an image pixel currently sits in this widget's own coordinates.
    // The inverse of the mapping a click takes, exposed because anything that
    // has to point AT the picture from outside the renderer needs it -- and
    // because a walkthrough test aiming at a feature has to aim through the
    // real projection, not through a second copy of the arithmetic.
    // False when there is no image to point at.
    bool widgetPositionForImagePixel(const QPointF &pixel,
                                     QPointF &position) const;

    // What the file holds at one pixel, one value per channel, empty when the
    // position is not over the picture or nothing is displayed.
    //
    // ⚑ The DECODED values, which are what correlation uses -- not the
    // stretched intensities on screen. The viewport is the only thing holding
    // the pixels, so the sampling lives here; what the numbers mean is
    // core/PixelReadout.h's business.
    QVector<double> sampleImageAt(int x, int y) const;

    // Provenance and pixel facts for the currently displayed image.
    const ImageRecord &record() const { return m_record; }

    // Bring the whole image back into view, inside the part of the viewport
    // its bars leave free. See core/ViewFit.h for why the bars matter.
    void fitImageToWindow();

    // The arrows currently drawn over the field, empty when they are off.
    // Exposed so a walkthrough can check what is on screen, not what was meant.
    const ArrowLayout &arrowsShown() const { return m_arrowsShown; }

    // The caution marks drawn, one per point and cause, in image pixels.
    // Empty while the Cautions switch is off.
    struct CautionMarkShown
    {
        double x = 0.0;
        double y = 0.0;
        Caution caution = Caution::MostlyClipped;
    };
    const QVector<CautionMarkShown> &cautionMarksShown() const { return m_cautionMarks; }

    // How many patches of ground are marked as left out of the alignment.
    int groundMarksShown() const { return m_groundMarksShown; }
    // And how many lines the movement jumps across.
    int crackLinesShown() const { return m_crackLinesShown; }

signals:
    // The empty workspace's own first step was pressed. The viewport does not
    // import anything itself; it only offers the step where the step is
    // explained, which is the whole point of offering it there.
    void importReferenceRequested();

    // ⚑ ...and the other way in, from the same card. A reader with no speckle
    // images of their own cannot take step 1 at all, and nothing on the empty
    // workspace said that a set of examples ships with the application. The
    // File menu carries them, which is where a person looks to OPEN something;
    // this is where a person is when they discover they have nothing to open.
    void openExampleRequested();

    // Where the pointer is over the picture, in image pixels, and whether it is
    // over the picture at all. Emitted continuously, which is why this widget
    // tracks the mouse: a readout that only followed a drag would be a gesture
    // nobody discovers.
    void fieldPointHovered(const QPointF &imagePixel, bool insideImage);

    // A point of the picture was clicked, outside any mode that claims clicks
    // for itself. What that means is the window's business, not the viewport's.
    void fieldPointPicked(const QPointF &imagePixel);

    // The displayed channel changed, so anything reporting on the field can say
    // which one it is reporting on.
    void fieldChannelChanged(FieldChannel channel);

    // Set the Range was chosen: the window asks for its two ends.
    void scaleRangeAsked();

    // The region was edited on the image -- a handle dragged, a corner added or
    // taken out, the whole region moved. In image pixel coordinates; the
    // viewport draws it, but the project owns it.
    void roiDrawn(const RegionOfInterest &roi);

    // A shape was completed. The viewport does not own the region, so it hands
    // the shape over and the window adds it, last, to the region in force.
    void shapeDrawn(const RegionShape &shape);

    // A region edit the viewport declined, with the reason in the words the
    // reader should see.
    //
    // ⚑ A SIGNAL RATHER THAN showMessage(). That method is the viewport's
    // EMPTY-STATE text: it tears down the image and the boundary with it,
    // because a message means there are no pixels to show. Used for a refusal
    // it wipes the specimen off the screen - which is what it did, until
    // driving the application showed it. A refusal is a sentence about a
    // gesture, not the end of the picture.
    void editRefused(const QString &reason);

    // Entering or leaving drawing mode, so the rest of the window can keep its
    // own controls consistent with a mode the user can see they are in.
    void roiDrawingChanged(bool drawing);

    // Both anchors of a gauge have been placed, in image pixels. The viewport
    // draws it; the project owns it and gives it a name.
    void extensometerPlaced(double ax, double ay, double bx, double by);
    void extensometerPlacingChanged(bool placing);
    void knownLengthPlaced(const QPoint &a, const QPoint &b);
    void landmarkPlaced(const QPoint &at);
    // Both ends of a line probe have been placed, in image pixels.
    void probePlaced(double ax, double ay, double bx, double by);

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void applyImageInteractorStyle();

    // --- field display -----------------------------------------------------
    void buildFieldBar();
    void positionFieldBar();
    // Refit only while the camera is where the last fit left it: a bar
    // appearing or the window resizing should keep the image clear of the
    // bars, but must never throw away a zoom the reader chose.
    void refitIfStillFitted();
    // Redraws the displacement arrows for the current field and zoom.
    void refreshArrows();
    // The caution marks and their count; see core/Cautions.h.
    void refreshCautions();
    void refreshGroundMarks();
    void refreshCrackLines();
    // The part of the image on screen, in image pixels, or null when all of it is.
    QRectF visibleImageRect() const;
    void updateFieldBar();
    void drawField();

    // Fills the lookup table for the channel on display. A channel whose zero
    // is a physical state gets a diverging scale about it; the rest get a
    // sequential one.

    // Chooses the intensity window sent to screen and writes it into the
    // record, so the mapping is reported rather than silently applied.
    void applyDisplayMapping(ImageRecord &record);

    // --- ROI drawing internals ---------------------------------------------
    void buildFrameLegend();
    void positionFrameLegend();
    // The colour scale among the other overlays; see placeScaleBar().
    void positionScaleBar();
    void buildRoiBar();
    void buildGaugeBar();
    void positionGaugeBar();
    void updateGaugeBar();
    void refreshGaugeGeometry();
    void positionRoiBar();
    void finishRoiDrawing();
    void undoLastRoiVertex();
    void updateRoiBar();

    // Rebuilds the subset and subregion drawing from the settings and wherever
    // the pointer last was.
    void refreshSettingsPreview();

    // How far apart two neighbouring grid points are in widget pixels, through
    // the renderer's own projection. Zero when there is nothing to measure.
    double gridStepOnScreen() const;

    // The spacing, in widget pixels, below which a lattice of marks stops being
    // a lattice and becomes a smear. Chosen by looking at the screen.
    static constexpr double kLegibleSpacing = 5.0;

    // Rebuilds the drawn geometry from whichever boundary is current -- the one
    // being placed, or the committed one.
    void refreshRoiGeometry();

    // Widget position to image pixel. False when there is no image to hit.
    // Positions beyond the image are held to its edge rather than refused, so
    // a boundary can be taken right up to the border. `insideImage`, when
    // asked for, reports whether the position was over the picture BEFORE that
    // clamping -- which a readout needs and a boundary corner does not: held to
    // the edge, a pointer beyond the picture would otherwise report on whatever
    // point happens to sit at the border.
    bool widgetToImagePixel(const QPointF &position, QPoint &pixel,
                            bool *insideImage = nullptr) const;

    vtkNew<vtkGenericOpenGLRenderWindow> m_renderWindow;
    vtkNew<vtkRenderer> m_renderer;
    vtkNew<vtkImageActor> m_imageActor;
    bool m_haveFit = false;
    double m_fittedScale = 0.0;
    double m_fittedFocal[2] = {0.0, 0.0};
    vtkNew<vtkImageActor> m_fieldActor;
    vtkNew<vtkLookupTable> m_fieldColours;
    vtkNew<vtkScalarBarActor> m_scalarBar;
    ScreenBox m_scaleBox;
    vtkNew<vtkInteractorStyleImage> m_style;

    vtkNew<vtkPolyData> m_roiGeometry;
    vtkNew<vtkPolyDataMapper> m_roiMapper;
    vtkNew<vtkActor> m_roiActor;

    vtkNew<vtkPolyData> m_previewGeometry;
    vtkNew<vtkPolyDataMapper> m_previewMapper;
    vtkNew<vtkActor> m_previewActor;
    bool m_previewActorAdded = false;

    vtkNew<vtkPolyData> m_arrowGeometry;
    vtkNew<vtkPolyDataMapper> m_arrowMapper;
    vtkNew<vtkActor> m_arrowActor;
    vtkNew<vtkActor> m_arrowHalo;
    bool m_arrowActorAdded = false;
    ArrowLayout m_arrowsShown;
    QVector<CautionMarkShown> m_cautionMarks;
    vtkNew<vtkPolyData> m_cautionGeometry;
    vtkNew<vtkPolyDataMapper> m_cautionMapper;
    vtkNew<vtkActor> m_cautionActor;
    vtkNew<vtkActor> m_cautionHalo;
    int m_groundMarksShown = 0;
    int m_crackLinesShown = 0;
    vtkNew<vtkActor> m_crackHalo;
    vtkNew<vtkActor> m_crackActor;
    vtkNew<vtkActor> m_groundHalo;
    vtkNew<vtkActor> m_groundMarkActor;
    vtkNew<vtkBillboardTextActor3D> m_groundFarthest;
    bool m_cautionActorAdded = false;

    // What the preview is asked to draw, and where it last drew it.
    bool m_previewSubset = false;
    bool m_previewSubregion = false;
    int m_previewSubsetRadius = 0;
    int m_previewGridStep = 0;
    bool m_previewStrainEnabled = false;
    double m_previewStrainRadius = 0.0;
    QPointF m_previewCentre;
    bool m_previewCentreChosen = false;
    SubsetOverlay m_preview;
    bool m_previewNeighboursDrawn = false;

    vtkNew<vtkPolyData> m_gaugeGeometry;
    vtkNew<vtkPolyDataMapper> m_gaugeMapper;
    vtkNew<vtkActor> m_gaugeActor;

    QLabel *m_hint = nullptr;
    QPushButton *m_hintAction = nullptr;
    QPushButton *m_hintExample = nullptr;
    bool m_hasImage = false;

    // Kept so a pixel can be read back. The actor holds a reference of its own,
    // but reaching into an actor for data is how a renderer's internals end up
    // being an API.
    vtkSmartPointer<vtkImageData> m_imagePixels;
    mutable QImage m_imageAsShown;      // the same for figure(), made when first asked for
    bool m_hasField = false;
    ImageRecord m_record;

    QFrame *m_fieldBar = nullptr;
    QComboBox *m_fieldChoice = nullptr;
    void buildScaleButtons(QHBoxLayout *row);
    void updateScaleButtons();
    void scaleChanged();
    const ColorMap &shownColorMap() const;
    // What the colors for values beyond a set range stand for.
    QString beyondTheScaleNote() const;
    QToolButton *m_colorButton = nullptr;
    QToolButton *m_rangeButton = nullptr;
    QAction *m_overFrame = nullptr;
    QAction *m_overFrames = nullptr;
    QAction *m_overSet = nullptr;
    QHash<int, QPair<double, double>> m_setRanges;
    bool m_overAllFrames = false;
    AllFramesRange m_allFramesRange;
    // One camera and two measure different things, so each has its own list.
    void offerFieldChannels(bool twoCameras);
    QLabel *m_fieldNote = nullptr;
    // The notes, scrolled inside the bar once they outgrow its share of the
    // viewport.
    QScrollArea *m_fieldNotesScroll = nullptr;
    QWidget *m_fieldNotes = nullptr;
    QHBoxLayout *m_fieldBarRow = nullptr;
    QHBoxLayout *m_fieldBarSwitches = nullptr;
    QCheckBox *m_arrowToggle = nullptr;
    QLabel *m_arrowNote = nullptr;
    QCheckBox *m_cautionToggle = nullptr;
    QLabel *m_cautionNote = nullptr;

    // The result on display, kept so the channel can be changed without
    // re-running anything. The viewport owns a copy rather than a pointer: the
    // project may drop its result at any time, and a stale pointer here would
    // be drawn over the image.
    CorrelationResult m_fieldResult;
    FieldChannel m_fieldChannel = FieldChannel::DisplacementMagnitude;

    // The coordinate-frame legend: a small permanent overlay saying which way
    // the axes run. Shown whenever there is a picture to orient, because a
    // convention with nothing on screen to apply it to is just trivia.
    QFrame *m_frameLegend = nullptr;
    QLabel *m_frameCaption = nullptr;

    QFrame *m_roiBar = nullptr;
    QFrame *m_gaugeBar = nullptr;
    QLabel *m_gaugeBarText = nullptr;
    QPushButton *m_gaugeUndo = nullptr;
    QLabel *m_roiBarText = nullptr;
    QPushButton *m_roiUndo = nullptr;
    QPushButton *m_roiFinish = nullptr;

    // Which corner of the committed region is being dragged, or -1. A region
    // could only be redrawn from scratch before this: one corner slightly wrong
    // meant placing all of them again.
    CornerRef m_draggingCorner;
    // Where a corner drag began, and the region then: a drag that ends with the
    // region unchanged was a click, and is answered as one.
    QVector<RegionShape> m_shapesBeforeCornerDrag;
    QPoint m_cornerPressPixel;

    // ⚑ Moving the WHOLE region shares its gesture with pinning a point
    // reading, and the two are told apart by whether the hand actually moved.
    // A press inside the boundary is remembered here; it only becomes a move
    // once the pointer has travelled far enough that no one could have meant a
    // click. Without that threshold every attempt to pin a reading inside the
    // region would nudge the boundary by a pixel or two, which is the sort of
    // damage nobody notices until a run reports a different field.
    bool m_maybeMovingRegion = false;
    bool m_movingRegion = false;
    QPoint m_regionMoveFrom;
    QPointF m_regionMovePressedAt;

    // How far from a corner, in IMAGE pixels, still counts as grabbing it. Kept
    // as a screen distance and converted, so a handle is the same size under
    // the pointer however far the view is zoomed in or out.
    double grabReachInPixels(const QPointF &position) const;

    bool m_roiDrawing = false;
    RegionShape::Role m_drawRole = RegionShape::Add;
    RegionShape::Kind m_drawKind = RegionShape::Polygon;
    bool m_roiActorAdded = false;
    QVector<QPoint> m_roiPlaced;   // corners placed so far, while drawing
    QPoint m_roiCursor;            // where the rubber band currently reaches
    bool m_roiCursorValid = false;
    RegionOfInterest m_roiShown;   // the committed boundary on display

    bool m_gaugePlacing = false;
    bool m_gaugeActorAdded = false;
    QVector<QPoint> m_gaugeAnchors;   // anchors placed so far, while placing
    QPoint m_gaugeCursor;
    bool m_gaugeCursorValid = false;
    QVector<Extensometer> m_gaugesShown;
    bool m_regionLocked = false;
    bool regionAdjustable() const { return m_roiShown.hasShapes() && !m_regionLocked; }
    bool m_placingProbe = false;     // the two clicks are a probe, not a gauge
    bool m_placingKnown = false;     // the two clicks are a known length
    bool m_knownAcrossSessions = false;
    bool m_knownForCameras = false;
    bool m_placingLandmark = false;  // the one click is a landmark
    vtkNew<vtkPolyData> m_landmarkGeometry;
    vtkNew<vtkPolyDataMapper> m_landmarkMapper;
    vtkNew<vtkActor> m_landmarkActor;
    std::vector<vtkSmartPointer<vtkBillboardTextActor3D>> m_landmarkNames;
    LineProbe m_probeShown;
    QVector<QPointF> m_probeSamples;
    vtkNew<vtkPolyData> m_probeGeometry;
    vtkNew<vtkPolyDataMapper> m_probeMapper;
    vtkNew<vtkActor> m_probeActor;
    bool m_probeActorAdded = false;
};
