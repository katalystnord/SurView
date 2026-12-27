#include "ImageViewport.h"

#include "core/CoordinateFrame.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ImageDecode.h"
#include "core/ViewFit.h"
#include "gui/FieldColours.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QPainter>
#include <QVBoxLayout>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkImageActor.h>
#include <vtkImageData.h>
#include <vtkImageMapToColors.h>
#include <vtkImageProperty.h>
#include <vtkLookupTable.h>
#include <vtkMath.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkCoordinate.h>
#include <vtkScalarBarActor.h>
#include <vtkCellData.h>
#include <vtkTextProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vtkInteractorStyleImage.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>

ImageViewport::ImageViewport(QWidget *parent)
    : QVTKOpenGLNativeWidget(parent)
{
    m_renderer->SetBackground(0.11, 0.11, 0.13);

    // The viewport's world coordinates ARE image coordinates: x to the right,
    // y DOWN, origin at the centre of the top-left pixel. That is the frame the
    // file's rows use, the frame the engine's own Point2D uses, and therefore
    // the frame a measured field, a region of interest and a mouse click can
    // all be expressed in without anybody converting between two conventions.
    //
    // VTK's own default is y up, so the image plane is viewed from behind it
    // (-z, looking towards +z) with the up vector pointing along -y. Turning
    // the camera around rather than only inverting the up vector matters:
    // inverting up alone rotates the view 180 degrees, mirroring x as well.
    // Anything drawn over the photograph therefore sits at NEGATIVE z, between
    // the camera and the image.
    vtkCamera *camera = m_renderer->GetActiveCamera();
    camera->ParallelProjectionOn();
    camera->SetPosition(0.0, 0.0, -1.0);
    camera->SetFocalPoint(0.0, 0.0, 0.0);
    camera->SetViewUp(0.0, -1.0, 0.0);

    m_renderWindow->AddRenderer(m_renderer);
    setRenderWindow(m_renderWindow);
    applyImageInteractorStyle();

    // Tracked permanently, not only while a mode wants it. Two things depend on
    // it -- the region's rubber band and the point readout -- and a readout that
    // followed the pointer only after a click would be a gesture nobody
    // discovers. It was previously switched on when region drawing began and
    // off when it ended.
    setMouseTracking(true);

    // On-screen guidance until the first image is loaded. QVTKOpenGLNativeWidget
    // composites regular Qt child widgets over its GL surface, so a plain QLabel
    // works as an overlay here.
    // ⚑ The WHOLE path, not only its first step. An empty workspace said "No
    // image loaded" and named one menu item, which is enough to begin and
    // nothing else: the shape of the work was discoverable only by doing it.
    // All four steps cost nothing to show, and the first is a button rather
    // than a description, so it can be taken from where it is explained.
    m_hint = new QLabel(this);
    m_hint->setTextFormat(Qt::RichText);
    m_hint->setAlignment(Qt::AlignCenter);
    // A table rather than centred lines: centred, the four numerals stagger
    // down the card and the eye cannot follow them as a sequence.
    m_hint->setText(tr(
        "<div align='center' style='color:#e6e9ee; font-size:17px; font-weight:600;'>"
        "Measure displacement and strain</div>"
        "<table cellspacing='0' cellpadding='4' style='margin-top:12px;'>"
        "<tr><td style='color:#4aa3e0; font-weight:bold;'>1</td>"
        "<td style='color:#9aa0a6; font-size:13px;'>Import the reference image, before loading</td></tr>"
        "<tr><td style='color:#4aa3e0; font-weight:bold;'>2</td>"
        "<td style='color:#9aa0a6; font-size:13px;'>Add the target images, one per load step</td></tr>"
        "<tr><td style='color:#4aa3e0; font-weight:bold;'>3</td>"
        "<td style='color:#9aa0a6; font-size:13px;'>Draw or auto-detect the region to measure</td></tr>"
        "<tr><td style='color:#4aa3e0; font-weight:bold;'>4</td>"
        "<td style='color:#9aa0a6; font-size:13px;'>Run the correlation</td></tr>"
        "</table>"));
    m_hint->setStyleSheet(QStringLiteral("background: transparent;"));

    m_hintAction = new QPushButton(tr("Import reference image…"), this);
    m_hintAction->setCursor(Qt::PointingHandCursor);
    m_hintAction->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1a6fb5; color: white; border: none;"
        " padding: 9px 20px; border-radius: 7px; font-weight: 600; }"
        "QPushButton:hover { background: #2585d4; }"));
    connect(m_hintAction, &QPushButton::clicked, this,
            [this] { emit importReferenceRequested(); });

    m_hintExample = new QPushButton(tr("or open an example…"), this);
    m_hintExample->setCursor(Qt::PointingHandCursor);
    m_hintExample->setFlat(true);
    m_hintExample->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; color: #7fb8e6; border: none;"
        " padding: 4px 10px; font-weight: 600; }"
        "QPushButton:hover { color: #a9d2f2; text-decoration: underline; }"));
    connect(m_hintExample, &QPushButton::clicked, this,
            [this] { emit openExampleRequested(); });

    // Key events (Enter to close a boundary, Esc to abandon it) only reach a
    // widget that can take focus by clicking. They are accelerators throughout:
    // every one of them also has a button on the bar built below.
    setFocusPolicy(Qt::StrongFocus);

    m_roiMapper->SetInputData(m_roiGeometry);
    m_roiActor->SetMapper(m_roiMapper);
    m_roiActor->GetProperty()->SetLineWidth(2.0);
    m_roiActor->GetProperty()->SetPointSize(8.0);
    // Unlit, so the colour on screen is the colour asked for and the boundary
    // stays equally legible over a dark and a bright part of the speckle.
    m_roiActor->GetProperty()->SetLighting(false);

    buildRoiBar();
    buildFrameLegend();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addStretch(1);
    layout->addWidget(m_hint, 0, Qt::AlignCenter);
    layout->addSpacing(20);
    layout->addWidget(m_hintAction, 0, Qt::AlignCenter);
    layout->addSpacing(6);
    layout->addWidget(m_hintExample, 0, Qt::AlignCenter);
    layout->addStretch(1);
}

// ---------------------------------------------------------------------------
// Region of interest
// ---------------------------------------------------------------------------

// The bar that appears while a boundary is being placed. It exists because the
// mode has to be visible and completable from what is on screen: a drawing mode
// that can only be finished by a keystroke is a mode nobody who has not been
// told about it can leave.
// --- the coordinate-frame legend --------------------------------------------
//
// A picture of the axes, permanently in the corner, rather than a paragraph
// somebody has to go and find. ⚑ The direction it draws is the direction the
// application actually uses: y DOWN, origin at the top-left pixel. Every other
// graph a reader has met counts y upward, so this exists precisely because the
// instinct it corrects is a strong one.
//
// Bottom-right, because the other three corners are taken: the field bar sits
// top-left, and the region and gauge bars own the bottom edge across the full
// width. Small enough that it never competes with the specimen.

void ImageViewport::buildFrameLegend()
{
    m_frameLegend = new QFrame(this);
    m_frameLegend->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_frameLegend->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(24, 26, 32, 210); border: 1px solid #4a4f5a;"
        " border-radius: 6px; }"
        "QLabel { color: #e8eaed; background: transparent; border: none; }"));

    auto *column = new QVBoxLayout(m_frameLegend);
    column->setContentsMargins(10, 8, 12, 8);
    column->setSpacing(4);

    // The axes as a drawn figure: an origin dot at the top left with x running
    // right and y running down, which is the whole statement in one picture.
    constexpr int kSize = 46;
    QPixmap axes(kSize, kSize);
    axes.fill(Qt::transparent);
    {
        QPainter paint(&axes);
        paint.setRenderHint(QPainter::Antialiasing);
        const QColor ink(232, 234, 237);
        paint.setPen(QPen(ink, 1.4));

        const QPointF origin(10.0, 10.0);
        const QPointF xEnd(kSize - 8.0, 10.0);
        const QPointF yEnd(10.0, kSize - 8.0);
        paint.drawLine(origin, xEnd);
        paint.drawLine(origin, yEnd);

        // Arrow heads, drawn the way each axis actually points.
        paint.setBrush(ink);
        paint.setPen(Qt::NoPen);
        const QPointF xHead[3] = {xEnd, xEnd + QPointF(-5, -3), xEnd + QPointF(-5, 3)};
        paint.drawPolygon(xHead, 3);
        const QPointF yHead[3] = {yEnd, yEnd + QPointF(-3, -5), yEnd + QPointF(3, -5)};
        paint.drawPolygon(yHead, 3);

        // The origin itself, so "where 0,0 sits" is shown and not only said.
        paint.setBrush(Qt::NoBrush);
        paint.setPen(QPen(ink, 1.4));
        paint.drawEllipse(origin, 2.2, 2.2);

        QFont small = paint.font();
        small.setPointSizeF(7.5);
        small.setBold(true);
        paint.setFont(small);
        paint.drawText(QRectF(xEnd.x() - 16, 12, 16, 12),
                       Qt::AlignRight | Qt::AlignTop, axisLabel(Axis::X));
        // Clear of the y arrow head, which occupies the same few pixels the
        // label would otherwise be drawn straight on top of.
        paint.drawText(QRectF(15, yEnd.y() - 14, 14, 12),
                       Qt::AlignLeft | Qt::AlignVCenter, axisLabel(Axis::Y));
    }

    auto *figure = new QLabel(m_frameLegend);
    figure->setPixmap(axes);
    figure->setAlignment(Qt::AlignHCenter);
    column->addWidget(figure);

    // ⚑ And the sentence, because the drawing alone cannot say where the origin
    // is in the IMAGE (a reader could take the dot for the picture's centre),
    // and cannot say these are pixels rather than millimetres.
    auto *caption = new QLabel(coordinateFrameCaption(), m_frameLegend);
    m_frameCaption = caption;
    caption->setWordWrap(true);
    // ⚑ FIXED, not maximum. A wrapped QLabel reports one line as its minimum
    // width as well as its minimum height, so a layout sized by the small
    // pixmap above it squeezes the sentence into a five-line column that reads
    // as broken rather than merely narrow. A fixed width sets the wrap point.
    caption->setFixedWidth(178);
    QFont captionFont = caption->font();
    captionFont.setPointSizeF(captionFont.pointSizeF() - 1.0);
    caption->setFont(captionFont);
    column->addWidget(caption);

    m_frameLegend->hide();
}

void ImageViewport::positionFrameLegend()
{
    if (!m_frameLegend || m_frameLegend->isHidden())
        return;

    constexpr int kMargin = 10;
    // ⚑ Narrower in a viewport too narrow for it, where at its usual width it
    // reached past the left edge and lost the first letter of every line. The
    // caption wraps to more lines instead; the figure above it is 46 px.
    constexpr int kCaptionWidth = 178;
    constexpr int kLegendChrome = 22;
    m_frameCaption->setFixedWidth(
        std::clamp(width() - 2 * kMargin - kLegendChrome, 60, kCaptionWidth));
    m_frameLegend->resize(m_frameLegend->sizeHint());

    // Clear of the region and gauge bars, which own the bottom edge whenever
    // either mode is running.
    int bottom = height() - kMargin;
    for (QFrame *bar : {m_roiBar, m_gaugeBar}) {
        if (bar && !bar->isHidden())
            bottom = std::min(bottom, bar->y() - kMargin);
    }

    m_frameLegend->move(width() - m_frameLegend->width() - kMargin,
                        bottom - m_frameLegend->height());
    m_frameLegend->raise();
    positionScaleBar();
}

void ImageViewport::positionScaleBar()
{
    int freeTop = 0;
    if (m_fieldBar && !m_fieldBar->isHidden())
        freeTop = m_fieldBar->geometry().bottom() + 1;
    int freeBottom = height();
    for (QFrame *bar : {m_roiBar, m_gaugeBar}) {
        if (bar && !bar->isHidden())
            freeBottom = std::min(freeBottom, bar->y());
    }
    ScreenBox legend;
    if (m_frameLegend && !m_frameLegend->isHidden()) {
        legend.valid = true;
        legend.left = m_frameLegend->x();
        legend.top = m_frameLegend->y();
        legend.width = m_frameLegend->width();
        legend.height = m_frameLegend->height();
    }
    m_scaleBox = placeScaleBar(width(), height(), freeTop, freeBottom, legend);
    // ⚑ Nowhere to put it, in a viewport narrower than the scale itself: left
    // where it last stood it would sit over the field. Hidden instead, which
    // loses nothing a reader needs, because the field bar states the same range
    // in words; it comes back as soon as the view is wide enough.
    m_scalarBar->SetVisibility(m_scaleBox.valid ? 1 : 0);
    if (!m_scaleBox.valid || width() <= 0 || height() <= 0)
        return;

    // The actor is placed in normalised viewport coordinates, y UP from the
    // bottom, which is the one place here that counts y the other way.
    const double w = width();
    const double h = height();
    m_scalarBar->SetPosition(m_scaleBox.left / w, (h - m_scaleBox.bottom()) / h);
    m_scalarBar->SetWidth(m_scaleBox.width / w);
    m_scalarBar->SetHeight(m_scaleBox.height / h);
}

QRect ImageViewport::scaleBarOnScreen() const
{
    if (!m_hasField || !m_scalarBar->GetVisibility())
        return {};
    // Display coordinates are device pixels with y up; the widget's are
    // logical pixels with y down.
    auto *self = const_cast<ImageViewport *>(this);
    int *low = m_scalarBar->GetPositionCoordinate()->GetComputedDisplayValue(
        self->m_renderer);
    const int x0 = low[0], y0 = low[1];
    int *high = m_scalarBar->GetPosition2Coordinate()->GetComputedDisplayValue(
        self->m_renderer);
    const int x1 = high[0], y1 = high[1];
    const double ratio = devicePixelRatioF();
    const int deviceHeight = int(std::lround(height() * ratio));
    return QRect(QPoint(int(std::lround(x0 / ratio)),
                        int(std::lround((deviceHeight - y1) / ratio))),
                 QPoint(int(std::lround(x1 / ratio)) - 1,
                        int(std::lround((deviceHeight - y0) / ratio)) - 1));
}

void ImageViewport::buildRoiBar()
{
    m_roiBar = new QFrame(this);
    m_roiBar->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(24, 26, 32, 235); border: 1px solid #4a4f5a;"
        " border-radius: 6px; }"
        "QLabel { color: #e8eaed; background: transparent; border: none; }"
        "QPushButton { color: #e8eaed; background: #2f333c; border: 1px solid"
        " #565c68; border-radius: 4px; padding: 4px 12px; }"
        "QPushButton:disabled { color: #7b8089; border-color: #3a3e46; }"
        "QPushButton:hover:enabled { background: #3a3f4a; }"));

    // ⚑ TWO ROWS, not one, and found by looking at the screen. Beside the three
    // buttons the text had only what they left it -- about 170 px in a narrow
    // viewport -- so it wrapped to a dozen lines and the bar grew until it
    // covered a third of the picture, including the specimen it was telling the
    // user to click on. An overlay must not eat what it is overlaying, which is
    // the same lesson the field bar learned separately, one bar along.
    auto *stack = new QVBoxLayout(m_roiBar);
    stack->setContentsMargins(12, 8, 12, 8);
    stack->setSpacing(6);

    m_roiBarText = new QLabel(m_roiBar);
    m_roiBarText->setWordWrap(true);
    stack->addWidget(m_roiBarText);

    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);
    stack->addLayout(row);
    row->addStretch(1);

    m_roiUndo = new QPushButton(tr("Undo corner"), m_roiBar);
    connect(m_roiUndo, &QPushButton::clicked, this,
            &ImageViewport::undoLastRoiVertex);
    row->addWidget(m_roiUndo);

    m_roiFinish = new QPushButton(tr("Close shape"), m_roiBar);
    connect(m_roiFinish, &QPushButton::clicked, this,
            &ImageViewport::finishRoiDrawing);
    row->addWidget(m_roiFinish);

    auto *cancel = new QPushButton(tr("Cancel"), m_roiBar);
    connect(cancel, &QPushButton::clicked, this,
            &ImageViewport::cancelRoiDrawing);
    row->addWidget(cancel);

    m_roiBar->hide();
}

// The bar is placed by hand rather than put in the viewport's layout. In a
// layout it contributes to this widget's own size hint, so the first time it
// appeared the central widget demanded more room, the docks gave it up, and the
// photograph jumped sideways underneath the corners being placed on it. An
// overlay must not resize what it is overlaying.
//
// It sits along the BOTTOM edge, and as wide and short as it can be. Anything
// it covers is image the user cannot click on, and at the top -- over a centred
// specimen, in a tall narrow viewport -- it covered exactly the corners being
// placed. Low and wide keeps it clear of the subject and clear of the pointer.
void ImageViewport::positionRoiBar()
{
    if (!m_roiBar)
        return;

    constexpr int kMargin = 10;
    const int barWidth = std::max(120, width() - 2 * kMargin);

    // Full width, so the text has the whole line to wrap into and the bar stays
    // as low as that wrapping allows.
    int barHeight = m_roiBar->heightForWidth(barWidth);
    if (barHeight <= 0)
        barHeight = m_roiBar->sizeHint().height();

    m_roiBar->setGeometry(kMargin,
                          std::max(kMargin, height() - barHeight - kMargin),
                          barWidth, barHeight);
}

void ImageViewport::beginShapeDrawing(RegionShape::Kind kind, RegionShape::Role role)
{
    if (!m_hasImage || m_roiDrawing)
        return;
    // A cut with nothing to cut from removes nothing from nothing.
    if (role == RegionShape::Cut && !m_roiShown.isValid())
        return;

    m_roiDrawing = true;
    m_drawKind = kind;
    m_drawRole = role;
    m_roiPlaced.clear();
    m_roiCursorValid = false;

    setCursor(Qt::CrossCursor);
    setFocus(Qt::OtherFocusReason);

    m_roiBar->show();
    m_roiBar->raise();
    updateRoiBar();
    refreshRoiGeometry();
    emit roiDrawingChanged(true);
}

void ImageViewport::cancelRoiDrawing()
{
    if (!m_roiDrawing)
        return;

    m_roiDrawing = false;
    m_drawRole = RegionShape::Add;
    m_roiPlaced.clear();
    m_roiCursorValid = false;

    unsetCursor();
    m_roiBar->hide();

    // Whatever region was already in force comes back on screen: abandoning a
    // shape does not discard the ones that were there.
    refreshRoiGeometry();
    emit roiDrawingChanged(false);
}

void ImageViewport::finishRoiDrawing()
{
    // Guarded here as well as on the button: Enter reaches this directly. A box
    // finishes itself on its second corner; a polygon needs three.
    RegionShape shape;
    shape.kind = m_drawKind;
    shape.role = m_drawRole;
    shape.points = m_roiPlaced;
    if (!m_roiDrawing || !shape.isValid())
        return;

    m_roiDrawing = false;
    m_drawRole = RegionShape::Add;
    m_roiPlaced.clear();
    m_roiCursorValid = false;

    unsetCursor();
    m_roiBar->hide();

    // The window owns the region, so the shape goes to it and comes back as
    // part of a whole region through showRoi(). The viewport does not assemble
    // one itself, or two places would know how a region is built.
    emit roiDrawingChanged(false);
    emit shapeDrawn(shape);
}

void ImageViewport::undoLastRoiVertex()
{
    if (!m_roiDrawing || m_roiPlaced.isEmpty())
        return;
    m_roiPlaced.removeLast();
    refreshRoiGeometry();
    updateRoiBar();
}

void ImageViewport::updateRoiBar()
{
    if (!m_roiDrawing)
        return;

    const int placed = m_roiPlaced.size();
    const bool box = m_drawKind != RegionShape::Polygon;
    const bool enough = !box && placed >= 3;

    QString where;
    if (m_roiCursorValid) {
        where = tr("  ·  pointer at %1, %2 px")
                    .arg(m_roiCursor.x())
                    .arg(m_roiCursor.y());
    }

    const QString shapeName = m_drawKind == RegionShape::Rectangle ? tr("a rectangle")
                              : m_drawKind == RegionShape::Ellipse ? tr("an ellipse")
                                                                   : tr("a polygon");
    const QString doing =
        m_drawRole == RegionShape::Cut      ? tr("<b>Cutting %1 from the region</b>").arg(shapeName)
        : m_drawRole == RegionShape::Ground ? tr("<b>Marking %1 of stationary ground</b>").arg(shapeName)
                                            : tr("<b>Adding %1 to the region</b>").arg(shapeName);

    // Says what to do, how far along it is, and what is still missing -- the
    // count alone would not explain why "Close shape" is refusing.
    if (box) {
        m_roiBarText->setText(
            tr("%1 - click one corner of its box, then the opposite corner."
               "<br><span style='color:#a9b0bb;'>%2%3 · Esc cancels</span>")
                .arg(doing,
                     placed == 0 ? tr("first corner next") : tr("now the opposite corner"),
                     where));
    } else {
        m_roiBarText->setText(
            tr("%1 - click the image to place corners.<br><span style='color:#a9b0bb;'>"
               "%2 placed%3 · %4 · double-click, right-click or Enter closes it · "
               "Esc cancels</span>")
                .arg(doing,
                     placed == 1 ? tr("1 corner") : tr("%1 corners").arg(placed),
                     where,
                     enough ? tr("ready to close") : tr("at least 3 needed")));
    }

    // The text changes width as the count and the pointer position change, so
    // the bar is re-placed with it rather than only when the widget resizes.
    positionRoiBar();

    m_roiUndo->setEnabled(placed > 0);
    m_roiUndo->setText(box ? tr("Undo corner") : tr("Undo last corner"));
    // A box closes itself on its second corner, so it has nothing to close.
    m_roiFinish->setVisible(!box);
    m_roiFinish->setEnabled(enough);
    m_roiFinish->setToolTip(enough ? tr("Close the polygon and keep it")
                                   : tr("A polygon needs at least 3 corners"));
}

void ImageViewport::showRoi(const RegionOfInterest &roi)
{
    // Ground alone is still something to draw and adjust (core/Roi.h).
    m_roiShown = roi.hasShapes() || roi.knownLength.isValid() ? roi : RegionOfInterest();
    refreshRoiGeometry();
    // The region moves the grid, so it moves where a subset can be previewed.
    refreshSettingsPreview();
}

void ImageViewport::clearRoi()
{
    m_roiShown = RegionOfInterest();
    refreshRoiGeometry();
    refreshSettingsPreview();
}

void ImageViewport::refreshRoiGeometry()
{
    // Every shape in force is drawn whether or not another is being drawn, so
    // what is already added and cut stays visible while the next shape goes on.
    const bool drawing = m_roiDrawing;

    // In progress, the shape that WOULD be committed: placed corners plus the
    // pointer. Seeing the shape before committing to it is the whole point of a
    // rubber band.
    RegionShape pending;
    pending.kind = m_drawKind;
    pending.points = m_roiPlaced;
    const bool box = m_drawKind != RegionShape::Polygon;
    if (drawing && box && m_roiPlaced.size() == 1 && m_roiCursorValid)
        pending.points.append(m_roiCursor);

    if (m_roiShown.shapes.isEmpty() && !m_roiShown.knownLength.isValid()
        && pending.points.isEmpty()) {
        if (m_roiActorAdded) {
            m_renderer->RemoveActor(m_roiActor);
            m_roiActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    // Nearest the camera of everything drawn, so the boundary stays visible
    // over both the photograph and a field overlay covering it.
    constexpr double kRoiDepth = -0.2;

    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkCellArray> markers;
    // ⚑ Colour per cell. VTK numbers a polydata's cells vertices first, then
    // lines, so the two lists are kept apart and joined in that order.
    QVector<std::array<unsigned char, 3>> markerColours;
    QVector<std::array<unsigned char, 3>> lineColours;

    // Added green, cut coral: a cut is part of the region but takes away, and a
    // reader looking at two overlapping outlines has to be able to tell which.
    // Ground sky blue, since it is neither. Amber is anything not yet
    // committed, as it is for a gauge being placed.
    const std::array<unsigned char, 3> added{72, 242, 158};
    const std::array<unsigned char, 3> cut{255, 128, 102};
    const std::array<unsigned char, 3> stationary{110, 182, 255};
    const std::array<unsigned char, 3> inProgress{255, 199, 64};

    auto handle = [&](const QPoint &at, const std::array<unsigned char, 3> &colour) {
        const vtkIdType id = points->InsertNextPoint(at.x(), at.y(), kRoiDepth);
        markers->InsertNextCell(1, &id);
        markerColours.append(colour);
    };
    auto outline = [&](const QVector<QPointF> &ring, bool closed,
                       const std::array<unsigned char, 3> &colour) {
        if (ring.size() < 2)
            return;
        const vtkIdType first = points->GetNumberOfPoints();
        for (const QPointF &at : ring)
            points->InsertNextPoint(at.x(), at.y(), kRoiDepth);
        const vtkIdType last = points->GetNumberOfPoints() - 1;
        for (vtkIdType i = first; i < last; i++) {
            const vtkIdType ends[2] = {i, i + 1};
            lines->InsertNextCell(2, ends);
            lineColours.append(colour);
        }
        if (closed && ring.size() >= 3) {
            const vtkIdType ends[2] = {last, first};
            lines->InsertNextCell(2, ends);
            lineColours.append(colour);
        }
    };
    auto outlineOf = [&](const RegionShape &shape, const std::array<unsigned char, 3> &colour) {
        QVector<QPointF> ring;
        if (shape.kind == RegionShape::Polygon) {
            for (const QPoint &corner : shape.points)
                ring.append(QPointF(corner));
            outline(ring, true, colour);
            return;
        }
        if (shape.points.size() != 2)
            return;
        // Asked of the shape, not re-derived: QRect::normalized() shifts an
        // inverted box by a pixel each side (see core/Roi.cpp).
        const QRect boxed = shape.bounds();
        if (shape.kind == RegionShape::Rectangle) {
            for (const QPoint &corner : shape.handles())
                ring.append(QPointF(corner));
        } else {
            // Traced, through the same centre and semi-axes the engine uses.
            const double cx = 0.5 * (boxed.left() + boxed.right());
            const double cy = 0.5 * (boxed.top() + boxed.bottom());
            const double sx = 0.5 * (boxed.right() - boxed.left());
            const double sy = 0.5 * (boxed.bottom() - boxed.top());
            constexpr int kSegments = 72;
            for (int k = 0; k < kSegments; k++) {
                const double t = 2.0 * M_PI * k / kSegments;
                ring.append(QPointF(cx + sx * std::cos(t), cy + sy * std::sin(t)));
            }
        }
        outline(ring, true, colour);
    };

    for (const RegionShape &shape : m_roiShown.shapes) {
        if (!shape.isValid())
            continue;
        const auto &colour = shape.isGround() ? stationary : shape.isCut() ? cut : added;
        outlineOf(shape, colour);
        // Larger than the line is wide, so the corners read as handles rather
        // than as decoration. They can be dragged, and something that can be
        // dragged has to look like it.
        for (const QPoint &corner : shape.handles())
            handle(corner, colour);
    }

    // The known length as a dimension line: the length, and a tick across each
    // end, in the ground's blue, since it is marked on what did not change.
    // Ticks rather than handles, because its ends cannot be dragged.
    if (m_roiShown.knownLength.isValid()) {
        const KnownLength &known = m_roiShown.knownLength;
        const QPointF a(known.a), b(known.b);
        outline({a, b}, false, stationary);
        const QPointF along = (b - a) / known.length();
        const QPointF across(-along.y() * 6.0, along.x() * 6.0);
        outline({a - across, a + across}, false, stationary);
        outline({b - across, b + across}, false, stationary);
    }

    if (drawing) {
        for (const QPoint &corner : m_roiPlaced)
            handle(corner, inProgress);
        if (box) {
            if (pending.isValid())
                outlineOf(pending, inProgress);
        } else if (!m_roiPlaced.isEmpty()) {
            // ⚑ Only with a corner placed. The rubber band runs from the LAST
            // placed corner; with none placed it would ask for a point that does
            // not exist, and VTK walks such a cell into "double free or
            // corruption" on the next render. Found once already, when holes
            // first kept other rings on screen during drawing.
            QVector<QPointF> band;
            for (const QPoint &corner : m_roiPlaced)
                band.append(QPointF(corner));
            if (m_roiCursorValid) {
                band.append(QPointF(m_roiCursor));
                if (m_roiPlaced.size() >= 2)
                    band.append(QPointF(m_roiPlaced.first()));
            }
            outline(band, false, inProgress);
        }
    }

    vtkNew<vtkUnsignedCharArray> colours;
    colours->SetNumberOfComponents(3);
    colours->SetName("colours");
    for (const auto &colour : markerColours)
        colours->InsertNextTypedTuple(colour.data());
    for (const auto &colour : lineColours)
        colours->InsertNextTypedTuple(colour.data());

    m_roiGeometry->Initialize();
    m_roiGeometry->SetPoints(points);
    m_roiGeometry->SetLines(lines);
    m_roiGeometry->SetVerts(markers);
    m_roiGeometry->GetCellData()->SetScalars(colours);
    m_roiGeometry->Modified();

    m_roiMapper->SetInputData(m_roiGeometry);
    m_roiMapper->SetScalarModeToUseCellData();
    m_roiMapper->SetColorModeToDirectScalars();
    m_roiMapper->ScalarVisibilityOn();
    m_roiActor->SetMapper(m_roiMapper);
    m_roiActor->GetProperty()->SetLineWidth(2.0);
    m_roiActor->GetProperty()->SetPointSize(drawing ? 8.0 : 11.0);
    m_roiActor->GetProperty()->SetLighting(false);

    if (!m_roiActorAdded) {
        m_renderer->AddActor(m_roiActor);
        m_roiActorAdded = true;
    }
    m_renderWindow->Render();
}

// --- virtual extensometers --------------------------------------------------
//
// The same shape as region drawing, deliberately: a mode the user can see they
// are in, announced by a bar carrying its own way out. Two clicks and it is
// placed, which is the whole gesture -- a gauge is two points and nothing else.

void ImageViewport::buildGaugeBar()
{
    m_gaugeBar = new QFrame(this);
    m_gaugeBar->setStyleSheet(m_roiBar->styleSheet());

    // ⚑ The text above, the buttons on a row of their own below it, as the
    // region bar has them. Side by side, a viewport a few hundred pixels wide
    // squeezed the text into a column one word wide and clipped the buttons'
    // own labels ("Indo anchc"). Found by screenshot, 2026-10-16.
    auto *stack = new QVBoxLayout(m_gaugeBar);
    stack->setContentsMargins(12, 8, 12, 8);
    stack->setSpacing(6);

    m_gaugeBarText = new QLabel(m_gaugeBar);
    m_gaugeBarText->setWordWrap(true);
    stack->addWidget(m_gaugeBarText);

    auto *row = new QHBoxLayout;
    row->setSpacing(10);
    stack->addLayout(row);
    row->addStretch(1);

    m_gaugeUndo = new QPushButton(tr("Undo anchor"), m_gaugeBar);
    connect(m_gaugeUndo, &QPushButton::clicked, this, [this] {
        if (m_gaugeAnchors.isEmpty())
            return;
        m_gaugeAnchors.removeLast();
        refreshGaugeGeometry();
        updateGaugeBar();
    });
    row->addWidget(m_gaugeUndo);

    auto *cancel = new QPushButton(tr("Cancel"), m_gaugeBar);
    connect(cancel, &QPushButton::clicked, this,
            &ImageViewport::cancelExtensometerPlacement);
    row->addWidget(cancel);

    m_gaugeBar->hide();
}

void ImageViewport::positionGaugeBar()
{
    if (!m_gaugeBar || m_gaugeBar->isHidden())
        return;

    constexpr int kMargin = 10;
    const int barWidth = std::max(200, width() - 2 * kMargin);
    int barHeight = m_gaugeBar->heightForWidth(barWidth);
    if (barHeight <= 0)
        barHeight = m_gaugeBar->sizeHint().height();

    m_gaugeBar->setGeometry(kMargin, height() - barHeight - kMargin,
                            barWidth, barHeight);
}

void ImageViewport::updateGaugeBar()
{
    if (!m_gaugeBar)
        return;

    m_gaugeUndo->setEnabled(!m_gaugeAnchors.isEmpty());
    if (m_placingLandmark) {
        m_gaugeBarText->setText(
            tr("Landmark: click a place you can also find on the part, such as a hole's "
               "center or a corner. Its name, and its exact position, can be changed in "
               "the Analysis panel afterward."));
    } else if (m_placingKnown && !m_knownAcrossSessions) {
        m_gaugeBarText->setText(
            m_gaugeAnchors.isEmpty()
                ? tr("Known length: click one END of something whose real length you know, "
                     "on the specimen's own surface.")
                : tr("Now click the OTHER end, then type the real length in the Analysis "
                     "panel. The longer it is, the finer the scale."));
    } else if (m_placingKnown) {
        m_gaugeBarText->setText(
            m_gaugeAnchors.isEmpty()
                ? tr("Known length: click one END of a length that did not change "
                     "between the sessions, such as a scale bar or two fiducials. The "
                     "camera's scale is taken from it.")
                : tr("Now click the OTHER end. Put both on a distinct mark or pattern "
                     "seen in both sessions: each end is found on the target by "
                     "correlation."));
    } else if (m_placingProbe) {
        m_gaugeBarText->setText(
            m_gaugeAnchors.isEmpty()
                ? tr("Line probe: click the START of the line on the specimen. "
                     "The map on screen is plotted along it, in the Plot panel, "
                     "for the frame on screen.")
                : tr("Now click the END of the line. Where the field has a gap "
                     "under it, the profile has a gap too."));
    } else {
        m_gaugeBarText->setText(
            m_gaugeAnchors.isEmpty()
                ? tr("Virtual extensometer: click the FIRST point on the specimen. "
                     "It measures how the distance between two points changes over "
                     "the sequence, which is how a loading curve is read.")
                : tr("Now click the SECOND point. Put both on well-correlated "
                     "speckle: a gauge reads nothing on a frame where the field has "
                     "a gap under either anchor."));
    }
    positionGaugeBar();
}

void ImageViewport::beginProbePlacement()
{
    if (!m_hasImage || m_gaugePlacing)
        return;
    // The same two-click gesture as a gauge, told apart only by what the
    // second click hands over and what the bar asks for.
    m_placingProbe = true;
    beginExtensometerPlacement();
}

void ImageViewport::beginKnownLengthPlacement(bool acrossSessions)
{
    if (!m_hasImage || m_gaugePlacing)
        return;
    m_placingKnown = true;
    m_knownAcrossSessions = acrossSessions;
    beginExtensometerPlacement();
}

void ImageViewport::beginLandmarkPlacement()
{
    if (!m_hasImage || m_gaugePlacing)
        return;
    m_placingLandmark = true;
    beginExtensometerPlacement();
}

void ImageViewport::showLandmarks(const QVector<Landmark> &landmarks)
{
    for (const auto &name : m_landmarkNames)
        m_renderer->RemoveActor(name);
    m_landmarkNames.clear();
    m_renderer->RemoveActor(m_landmarkActor);

    // Violet, which nothing else drawn over the picture uses. A cross open in
    // the middle, so the place itself is not covered by its own mark.
    constexpr double kDepth = -0.3;
    constexpr double kColor[3] = {0.80, 0.66, 1.0};
    constexpr double kInner = 2.0;
    constexpr double kOuter = 8.0;
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    for (const Landmark &mark : landmarks) {
        for (const QPointF &arm : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)}) {
            const vtkIdType ends[2] = {
                points->InsertNextPoint(mark.x + kInner * arm.x(), mark.y + kInner * arm.y(),
                                        kDepth),
                points->InsertNextPoint(mark.x + kOuter * arm.x(), mark.y + kOuter * arm.y(),
                                        kDepth)};
            lines->InsertNextCell(2, ends);
        }
        auto name = vtkSmartPointer<vtkBillboardTextActor3D>::New();
        name->SetInput(mark.name.toUtf8().constData());
        name->SetPosition(mark.x, mark.y, kDepth);
        name->SetDisplayOffset(8, 8);
        name->GetTextProperty()->SetFontSize(14);
        name->GetTextProperty()->SetColor(kColor[0], kColor[1], kColor[2]);
        // On speckle no text color reads by itself.
        name->GetTextProperty()->SetBackgroundColor(0.08, 0.08, 0.12);
        name->GetTextProperty()->SetBackgroundOpacity(0.75);
        m_renderer->AddActor(name);
        m_landmarkNames.push_back(name);
    }
    if (!landmarks.isEmpty()) {
        m_landmarkGeometry->Initialize();
        m_landmarkGeometry->SetPoints(points);
        m_landmarkGeometry->SetLines(lines);
        m_landmarkMapper->SetInputData(m_landmarkGeometry);
        m_landmarkActor->SetMapper(m_landmarkMapper);
        m_landmarkActor->GetProperty()->SetColor(kColor[0], kColor[1], kColor[2]);
        m_landmarkActor->GetProperty()->SetLineWidth(2.0);
        m_landmarkActor->GetProperty()->SetLighting(false);
        m_renderer->AddActor(m_landmarkActor);
    }
    m_renderWindow->Render();
}

void ImageViewport::beginExtensometerPlacement()
{
    if (!m_hasImage || m_gaugePlacing)
        return;
    if (m_roiDrawing)
        cancelRoiDrawing();

    m_gaugePlacing = true;
    m_gaugeAnchors.clear();
    m_gaugeCursorValid = false;
    if (!m_gaugeBar)
        buildGaugeBar();
    updateGaugeBar();
    m_gaugeBar->show();
    m_gaugeBar->raise();
    positionGaugeBar();
    setCursor(Qt::CrossCursor);
    refreshGaugeGeometry();
    emit extensometerPlacingChanged(true);
}

void ImageViewport::cancelExtensometerPlacement()
{
    if (!m_gaugePlacing)
        return;
    m_gaugePlacing = false;
    m_placingProbe = false;
    m_placingKnown = false;
    m_placingLandmark = false;
    m_gaugeAnchors.clear();
    m_gaugeCursorValid = false;
    if (m_gaugeBar)
        m_gaugeBar->hide();
    unsetCursor();
    refreshGaugeGeometry();
    emit extensometerPlacingChanged(false);
}

void ImageViewport::showExtensometers(const QVector<Extensometer> &gauges)
{
    m_gaugesShown = gauges;
    refreshGaugeGeometry();
}

void ImageViewport::refreshGaugeGeometry()
{
    // Nearer the camera than the region, so a gauge drawn across a boundary
    // stays readable.
    constexpr double kGaugeDepth = -0.25;

    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkCellArray> markers;

    auto anchor = [&](double x, double y) {
        const vtkIdType id = points->InsertNextPoint(x, y, kGaugeDepth);
        markers->InsertNextCell(1, &id);
        return id;
    };
    auto segment = [&lines](vtkIdType from, vtkIdType to) {
        const vtkIdType ends[2] = {from, to};
        lines->InsertNextCell(2, ends);
    };

    for (const Extensometer &gauge : m_gaugesShown) {
        const vtkIdType a = anchor(gauge.ax, gauge.ay);
        const vtkIdType b = anchor(gauge.bx, gauge.by);
        segment(a, b);
    }

    if (m_gaugePlacing) {
        vtkIdType previous = -1;
        for (const QPoint &placed : m_gaugeAnchors)
            previous = anchor(placed.x(), placed.y());
        // The gauge that WOULD be placed, drawn to the pointer. Seeing the span
        // before committing to it is the whole point of a rubber band, and a
        // gauge's length is the one thing that matters about where it sits.
        if (previous >= 0 && m_gaugeCursorValid) {
            const vtkIdType cursor =
                points->InsertNextPoint(m_gaugeCursor.x(), m_gaugeCursor.y(),
                                        kGaugeDepth);
            segment(previous, cursor);
        }
    }

    if (points->GetNumberOfPoints() == 0) {
        if (m_gaugeActorAdded) {
            m_renderer->RemoveActor(m_gaugeActor);
            m_gaugeActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    m_gaugeGeometry->SetPoints(points);
    m_gaugeGeometry->SetLines(lines);
    m_gaugeGeometry->SetVerts(markers);
    m_gaugeGeometry->Modified();

    m_gaugeMapper->SetInputData(m_gaugeGeometry);
    m_gaugeActor->SetMapper(m_gaugeMapper);
    m_gaugeActor->GetProperty()->SetLineWidth(2.0);
    m_gaugeActor->GetProperty()->SetPointSize(10.0);
    // Amber while placing, as the region uses, and a distinct cyan once placed:
    // a gauge is not a region, and the two are drawn over the same picture.
    if (m_gaugePlacing)
        m_gaugeActor->GetProperty()->SetColor(1.0, 0.78, 0.25);
    else
        m_gaugeActor->GetProperty()->SetColor(0.36, 0.85, 0.95);

    if (!m_gaugeActorAdded) {
        m_renderer->AddActor(m_gaugeActor);
        m_gaugeActorAdded = true;
    }
    m_renderWindow->Render();
}

double ImageViewport::gridStepOnScreen() const
{
    // Asked of the real projection, never worked out from the camera here: the
    // walkthrough suite learned once already that a second copy of the framing
    // arithmetic is wrong by a margin nobody can see.
    QPointF origin;
    QPointF stepAway;
    if (!widgetPositionForImagePixel(QPointF(0.0, 0.0), origin)
        || !widgetPositionForImagePixel(QPointF(m_previewGridStep, 0.0), stepAway)) {
        return 0.0;
    }
    return std::abs(stepAway.x() - origin.x());
}

void ImageViewport::setSettingsPreview(bool showSubset, bool showSubregion,
                                       int subsetRadius, int gridStep,
                                       bool strainEnabled, double strainRadius)
{
    m_previewSubset = showSubset;
    m_previewSubregion = showSubregion;
    m_previewSubsetRadius = subsetRadius;
    m_previewGridStep = gridStep;
    m_previewStrainEnabled = strainEnabled;
    m_previewStrainRadius = strainRadius;
    refreshSettingsPreview();
}

void ImageViewport::refreshSettingsPreview()
{
    // In front of the field, which sits at -0.1: the preview is about the
    // settings of the NEXT run, so it must stay readable over the last one.
    constexpr double kPreviewDepth = -0.3;

    m_preview = SubsetOverlay();
    m_previewNeighboursDrawn = false;

    const bool wanted = (m_previewSubset || m_previewSubregion) && m_hasImage;
    if (wanted) {
        // Before the pointer has been over the picture the box sits in the
        // middle of it, so switching the preview on shows something rather than
        // nothing at all.
        const QPointF centre =
            m_previewCentreChosen
                ? m_previewCentre
                : QPointF(m_record.width / 2.0, m_record.height / 2.0);
        m_preview = subsetOverlayAt(centre.x(), centre.y(), m_record.width,
                                    m_record.height, m_previewSubsetRadius,
                                    m_previewGridStep, m_roiShown,
                                    m_previewSubregion && m_previewStrainEnabled,
                                    m_previewStrainRadius);
    }

    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;

    // ⚑ Two colours in one drawing, carried as cell data. The shapes being
    // previewed -- the square and the circle -- are the answer; the crosses are
    // the points inside one of them, and at a fine grid step there are dozens.
    // In one colour the crosses drown the shapes they belong to.
    vtkNew<vtkUnsignedCharArray> shades;
    shades->SetNumberOfComponents(3);
    const unsigned char kShape[3] = {255, 107, 219};
    const unsigned char kNeighbour[3] = {178, 66, 152};

    auto segment = [&lines, &shades](vtkIdType from, vtkIdType to,
                                     const unsigned char *shade) {
        const vtkIdType ends[2] = {from, to};
        lines->InsertNextCell(2, ends);
        shades->InsertNextTypedTuple(shade);
    };

    if (m_preview.valid && m_previewSubset) {
        // ⚑ The square the engine will correlate: 2r + 1 px across, its own
        // centre pixel included, so its edges sit half a pixel outside the
        // outermost pixels it covers.
        const double half = m_preview.subsetRadius + 0.5;
        const double left = m_preview.centreX - half;
        const double right = m_preview.centreX + half;
        const double top = m_preview.centreY - half;
        const double bottom = m_preview.centreY + half;

        const vtkIdType corners[4] = {
            points->InsertNextPoint(left, top, kPreviewDepth),
            points->InsertNextPoint(right, top, kPreviewDepth),
            points->InsertNextPoint(right, bottom, kPreviewDepth),
            points->InsertNextPoint(left, bottom, kPreviewDepth),
        };
        for (int corner = 0; corner < 4; corner++)
            segment(corners[corner], corners[(corner + 1) % 4], kShape);
    }

    if (m_preview.valid && m_preview.hasSubregion) {
        constexpr int kSegments = 72;
        vtkIdType first = -1;
        vtkIdType previous = -1;
        for (int step = 0; step < kSegments; step++) {
            const double angle = 2.0 * M_PI * step / kSegments;
            const vtkIdType id = points->InsertNextPoint(
                m_preview.centreX + m_preview.subregionRadius * std::cos(angle),
                m_preview.centreY + m_preview.subregionRadius * std::sin(angle),
                kPreviewDepth);
            if (previous >= 0)
                segment(previous, id, kShape);
            else
                first = id;
            previous = id;
        }
        if (first >= 0 && previous >= 0)
            segment(previous, first, kShape);

        // The points the fit would actually take its neighbours from. The
        // Analysis panel states how many there are; these are which.
        //
        // ⚑ CROSSES SIZED IN IMAGE PIXELS, not dots sized in screen pixels, and
        // drawn only while the grid is open enough on screen to tell them apart.
        //
        // Both halves were found by looking at the screen. As screen-sized dots
        // the 69 points of a 25 px subregion at a 5 px step merged into one
        // solid magenta disc, hiding the speckle underneath and the circle
        // around it. Sized in image pixels they can no longer touch, but at a
        // view fitted to the window that whole neighbourhood is 43 px wide, and
        // 69 marks in 43 px is unreadable however they are drawn. So they
        // appear as the view is zoomed in, and until then the circle and the
        // count on the panel say what the picture cannot.
        const double arm = std::max(0.5, std::min(m_previewGridStep * 0.3, 3.0));
        m_previewNeighboursDrawn = !m_preview.neighbours.isEmpty()
                                   && gridStepOnScreen() >= kLegibleSpacing;
        for (const QPointF &neighbour :
             m_previewNeighboursDrawn ? m_preview.neighbours : QVector<QPointF>()) {
            const vtkIdType left = points->InsertNextPoint(
                neighbour.x() - arm, neighbour.y(), kPreviewDepth);
            const vtkIdType right = points->InsertNextPoint(
                neighbour.x() + arm, neighbour.y(), kPreviewDepth);
            const vtkIdType top = points->InsertNextPoint(
                neighbour.x(), neighbour.y() - arm, kPreviewDepth);
            const vtkIdType bottom = points->InsertNextPoint(
                neighbour.x(), neighbour.y() + arm, kPreviewDepth);
            segment(left, right, kNeighbour);
            segment(top, bottom, kNeighbour);
        }
    }

    if (points->GetNumberOfPoints() == 0) {
        if (m_previewActorAdded) {
            m_renderer->RemoveActor(m_previewActor);
            m_previewActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    m_previewGeometry->SetPoints(points);
    m_previewGeometry->SetLines(lines);
    m_previewGeometry->GetCellData()->SetScalars(shades);
    m_previewGeometry->Modified();

    m_previewMapper->SetInputData(m_previewGeometry);
    m_previewMapper->SetScalarModeToUseCellData();
    m_previewMapper->ScalarVisibilityOn();
    m_previewActor->SetMapper(m_previewMapper);
    m_previewActor->GetProperty()->SetLineWidth(1.6);
    m_previewActor->GetProperty()->SetLighting(false);

    if (!m_previewActorAdded) {
        m_renderer->AddActor(m_previewActor);
        m_previewActorAdded = true;
    }
    m_renderWindow->Render();
}

double ImageViewport::grabReachInPixels(const QPointF &position) const
{
    constexpr double kScreenReach = 11.0;

    QPoint here;
    QPoint away;
    if (!widgetToImagePixel(position, here)
        || !widgetToImagePixel(position + QPointF(kScreenReach, 0.0), away)) {
        return kScreenReach;
    }
    const double reach = std::abs(double(away.x() - here.x()));
    // Never zero: at a deep zoom, eleven screen pixels can map to less than one
    // image pixel, and a reach of zero would make the handles ungrabbable.
    return std::max(reach, 1.5);
}

bool ImageViewport::widgetPositionForImagePixel(const QPointF &pixel,
                                                QPointF &position) const
{
    if (!m_hasImage)
        return false;

    // World coordinates ARE image coordinates here, so the pixel goes straight
    // in; only the display convention differs (VTK counts rows from the bottom
    // and in device pixels, Qt from the top and in logical ones).
    m_renderer->SetWorldPoint(pixel.x(), pixel.y(), 0.0, 1.0);
    m_renderer->WorldToDisplay();

    double display[3] = {0.0, 0.0, 0.0};
    m_renderer->GetDisplayPoint(display);

    const double ratio = devicePixelRatioF();
    position.setX(display[0] / ratio);
    position.setY(double(height()) - display[1] / ratio);
    return true;
}

bool ImageViewport::widgetToImagePixel(const QPointF &position, QPoint &pixel,
                                       bool *insideImage) const
{
    if (insideImage)
        *insideImage = false;
    if (!m_hasImage || m_record.width <= 0 || m_record.height <= 0)
        return false;

    // Qt counts widget rows from the top and in logical units; VTK counts
    // display rows from the bottom and in device pixels.
    const double ratio = devicePixelRatioF();
    const double displayX = position.x() * ratio;
    const double displayY = (double(height()) - position.y()) * ratio;

    m_renderer->SetDisplayPoint(displayX, displayY, 0.0);
    m_renderer->DisplayToWorld();

    double world[4] = {0.0, 0.0, 0.0, 0.0};
    m_renderer->GetWorldPoint(world);
    if (world[3] == 0.0)
        return false;

    // World coordinates ARE image coordinates here (see the constructor), so
    // this is a rounding, not a conversion. The projection is parallel, so the
    // depth chosen above does not affect the x and y that come back.
    const double x = world[0] / world[3];
    const double y = world[1] / world[3];

    // Held to the image rather than refused: dragging a corner slightly past
    // the edge means the edge, and silently dropping the click would read as
    // the application having missed it.
    if (insideImage) {
        *insideImage = x >= 0.0 && x <= double(m_record.width - 1)
                       && y >= 0.0 && y <= double(m_record.height - 1);
    }

    pixel.setX(std::clamp(int(std::lround(x)), 0, m_record.width - 1));
    pixel.setY(std::clamp(int(std::lround(y)), 0, m_record.height - 1));
    return true;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void ImageViewport::mousePressEvent(QMouseEvent *event)
{
    if (m_gaugePlacing) {
        QPoint pixel;
        if (event->button() == Qt::LeftButton
            && widgetToImagePixel(event->position(), pixel)) {
            if (m_placingLandmark) {
                // One place, one click, and the mode is over.
                cancelExtensometerPlacement();
                emit landmarkPlaced(pixel);
                event->accept();
                return;
            }
            m_gaugeAnchors.append(pixel);
            m_gaugeCursor = pixel;
            m_gaugeCursorValid = true;

            if (m_gaugeAnchors.size() == 2) {
                const QPoint a = m_gaugeAnchors.at(0);
                const QPoint b = m_gaugeAnchors.at(1);
                // Two clicks in the same place would make a gauge of no length,
                // which divides by zero computing strain. Refused here, where
                // the bar can say so, rather than silently accepted and dropped
                // later where nothing explains the missing curve.
                if (a == b) {
                    m_gaugeAnchors.removeLast();
                    m_gaugeBarText->setText(
                        m_placingProbe || m_placingKnown
                            ? tr("Both ends landed on the same pixel, so the line "
                                 "would have no length. Click the end further away.")
                            : tr("Both anchors landed on the same pixel, so the gauge "
                                 "would have no length. Click a second point further "
                                 "away."));
                    refreshGaugeGeometry();
                    event->accept();
                    return;
                }
                const bool probe = m_placingProbe;
                const bool known = m_placingKnown;
                m_gaugePlacing = false;
                m_placingProbe = false;
                m_placingKnown = false;
                m_gaugeAnchors.clear();
                m_gaugeCursorValid = false;
                m_gaugeBar->hide();
                unsetCursor();
                // The placement drawn away: nothing else redraws it for a known
                // length, and its first end was left on the picture in amber.
                refreshGaugeGeometry();
                if (known)
                    emit knownLengthPlaced(a, b);
                else if (probe)
                    emit probePlaced(a.x(), a.y(), b.x(), b.y());
                else
                    emit extensometerPlaced(a.x(), a.y(), b.x(), b.y());
                emit extensometerPlacingChanged(false);
                event->accept();
                return;
            }

            refreshGaugeGeometry();
            updateGaugeBar();
            event->accept();
            return;
        }
        event->accept();
        return;
    }
    if (m_roiDrawing) {
        QPoint pixel;
        if (event->button() == Qt::LeftButton
            && widgetToImagePixel(event->position(), pixel)) {
            m_roiPlaced.append(pixel);
            m_roiCursor = pixel;
            m_roiCursorValid = true;
            // A box is two corners, so the second click IS the finish.
            if (m_drawKind != RegionShape::Polygon && m_roiPlaced.size() == 2) {
                RegionShape box;
                box.kind = m_drawKind;
                box.points = m_roiPlaced;
                if (box.isValid()) {
                    finishRoiDrawing();
                } else {
                    // On the same row or column as the first: a box of no
                    // width or no height encloses nothing. Refused here, where
                    // the bar can say so.
                    m_roiPlaced.removeLast();
                    refreshRoiGeometry();
                    updateRoiBar();
                    emit editRefused(tr("The opposite corner has to be both across "
                                        "and down from the first, or the box has "
                                        "no width or no height."));
                }
                event->accept();
                return;
            }
            refreshRoiGeometry();
            updateRoiBar();
            event->accept();
            return;
        }
        if (event->button() == Qt::RightButton) {
            // Closes a polygon; a box has nothing to close until both corners
            // are down, when it has closed itself.
            if (m_drawKind == RegionShape::Polygon)
                finishRoiDrawing();
            event->accept();
            return;
        }
        // Any other button is swallowed rather than passed on: the interactor's
        // own window/level and pan gestures would fight the mode.
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_roiShown.hasShapes()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            const CornerRef corner =
                cornerNear(m_roiShown, pixel, grabReachInPixels(event->position()));
            if (corner.isValid()) {
                m_draggingCorner = corner;
                m_shapesBeforeCornerDrag = m_roiShown.shapes;
                m_cornerPressPixel = pixel;
                setCursor(Qt::ClosedHandCursor);
                event->accept();
                return;
            }
        }
    }

    // ⚑ A corner taken out, on the corner itself. The refusal at three corners
    // is SAID rather than done silently: a gesture that appears to do nothing
    // reads as a broken control, where a sentence explains a rule the reader
    // can then work with. Three is the same floor the drawing mode states while
    // a boundary is being placed.
    // A press inside the boundary might be the start of a move, or might be a
    // click meaning "pin the reading here". Which one it was is not known yet,
    // so it is remembered and decided on the first movement.
    if (event->button() == Qt::LeftButton && m_roiShown.hasShapes()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)
            && regionContains(m_roiShown, pixel.x(), pixel.y())) {
            m_maybeMovingRegion = true;
            m_movingRegion = false;
            m_regionMoveFrom = pixel;
            m_regionMovePressedAt = event->position();
            // Not accepted: if the hand never moves this stays a click, and the
            // code below still pins the reading.
        }
    }

    if (event->button() == Qt::RightButton && m_roiShown.hasShapes()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            const CornerRef corner =
                cornerNear(m_roiShown, pixel, grabReachInPixels(event->position()));
            if (corner.isValid()) {
                const RegionShape &shape = m_roiShown.shapes.at(corner.shape);
                if (shape.kind != RegionShape::Polygon) {
                    emit editRefused(tr("A rectangle or an ellipse keeps its four "
                                        "corners: drag one to resize it, or remove "
                                        "the whole shape from the project list."));
                } else if (shape.points.size() <= 3) {
                    emit editRefused(tr("A polygon needs at least three corners, "
                                        "so that one cannot be taken out."));
                } else {
                    m_roiShown = withCornerRemoved(m_roiShown, corner);
                    refreshRoiGeometry();
                    emit roiDrawn(m_roiShown);
                }
                event->accept();
                return;
            }
        }
    }

    if (event->button() == Qt::LeftButton) {
        QPoint pixel;
        bool inside = false;
        if (widgetToImagePixel(event->position(), pixel, &inside) && inside)
            emit fieldPointPicked(QPointF(pixel));
    }

    // Passed on rather than accepted: the interactor's own pan and zoom still
    // belong to the left button, and claiming the click here would take them
    // away to add a readout.
    QVTKOpenGLNativeWidget::mousePressEvent(event);
}

void ImageViewport::mouseMoveEvent(QMouseEvent *event)
{
    if (m_gaugePlacing) {
        QPoint pixel;
        m_gaugeCursorValid = widgetToImagePixel(event->position(), pixel);
        if (m_gaugeCursorValid) {
            m_gaugeCursor = pixel;
            refreshGaugeGeometry();
        }
        // Falls through, so the readout still follows the pointer while a gauge
        // is being placed.
    }

    if (m_draggingCorner.isValid()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            m_roiShown = withCornerMoved(m_roiShown, m_draggingCorner, pixel);
            refreshRoiGeometry();
        }
        event->accept();
        return;
    }

    if (m_maybeMovingRegion) {
        // Far enough that nobody meant a click. Below this the press is still
        // undecided and the reading will be pinned on release, as it always was.
        constexpr double kMoveThresholdPx = 4.0;
        const QPointF travelled = event->position() - m_regionMovePressedAt;
        if (!m_movingRegion
            && std::hypot(travelled.x(), travelled.y()) >= kMoveThresholdPx) {
            m_movingRegion = true;
            setCursor(Qt::ClosedHandCursor);
        }
        if (m_movingRegion) {
            QPoint pixel;
            if (widgetToImagePixel(event->position(), pixel)) {
                m_roiShown = withRegionMoved(m_roiShown, pixel - m_regionMoveFrom);
                m_regionMoveFrom = pixel;
                refreshRoiGeometry();
            }
            event->accept();
            return;
        }
    }

    // The cursor is the affordance: a handle that can be picked up says so
    // before it is pressed, which is the only warning a reader gets that these
    // corners are not just decoration.
    if (!m_roiDrawing && m_roiShown.hasShapes()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            const double reach = grabReachInPixels(event->position());
            if (cornerNear(m_roiShown, pixel, reach).isValid()) {
                setCursor(Qt::OpenHandCursor);
            } else if (edgeNear(m_roiShown, pixel, reach).isValid()) {
                // A different cursor for a different gesture: the corners are
                // picked up, the edges are added to, and a reader who has been
                // told both needs to see which one is under the pointer.
                setCursor(Qt::CrossCursor);
            } else if (regionContains(m_roiShown, pixel.x(), pixel.y())) {
                // Inside, where a drag moves the whole boundary - and where a
                // CLICK still pins a reading, which is why the threshold above
                // exists and why this cursor is the four-way arrow rather than
                // a hand: it says the region can be moved without claiming that
                // is the only thing a press here does.
                setCursor(Qt::SizeAllCursor);
            } else {
                unsetCursor();
            }
        } else {
            unsetCursor();
        }
    }

    // The preview follows the pointer, and stays where it last was when the
    // pointer leaves the picture: a box that vanished with the cursor could
    // never be put over a patch of speckle and then looked at.
    if (m_previewSubset || m_previewSubregion) {
        QPoint pixel;
        bool inside = false;
        if (widgetToImagePixel(event->position(), pixel, &inside) && inside) {
            m_previewCentre = QPointF(pixel);
            m_previewCentreChosen = true;
            refreshSettingsPreview();
        }
    }

    if (!m_roiDrawing) {
        // Reported whether or not it lands on the picture: "off the field" is
        // an answer a readout has to be able to give, and going silent instead
        // would leave the last point on screen as though it were still under
        // the pointer.
        QPoint pixel;
        bool inside = false;
        if (widgetToImagePixel(event->position(), pixel, &inside))
            emit fieldPointHovered(QPointF(pixel), inside);
        else
            emit fieldPointHovered(QPointF(), false);
    }

    if (m_roiDrawing) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            m_roiCursor = pixel;
            m_roiCursorValid = true;
            refreshRoiGeometry();
            updateRoiBar();
        }
        event->accept();
        return;
    }
    QVTKOpenGLNativeWidget::mouseMoveEvent(event);
}

void ImageViewport::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_draggingCorner.isValid() && event->button() == Qt::LeftButton) {
        m_draggingCorner = CornerRef();
        unsetCursor();
        // ⚑ A drag that moved nothing was a click, and is answered as one: it
        // pins the reading where it was pressed. Announced as a change it would
        // log an adjustment that never happened and discard a measured field as
        // "measured over a different region". A click beside a cut falls within
        // reach of its corners, and beside a cut is exactly where a reader looks.
        if (m_roiShown.shapes == m_shapesBeforeCornerDrag) {
            emit fieldPointPicked(QPointF(m_cornerPressPixel));
            event->accept();
            return;
        }
        // Announced like any other boundary change, so the project, the log and
        // any measured field that no longer matches all react the same way they
        // do to a region drawn from scratch.
        emit roiDrawn(m_roiShown);
        event->accept();
        return;
    }

    if (event->button() == Qt::LeftButton && m_maybeMovingRegion) {
        const bool moved = m_movingRegion;
        m_maybeMovingRegion = false;
        m_movingRegion = false;
        if (moved) {
            unsetCursor();
            emit roiDrawn(m_roiShown);
            event->accept();
            return;
        }
        // The hand never moved, so this was a click after all: it falls through
        // to the readout below, which is what it did before the region could be
        // moved at all.
    }

    QVTKOpenGLNativeWidget::mouseReleaseEvent(event);
    // A drag may have panned the view, which changes what is in it.
    if (m_cautionToggle && m_cautionToggle->isChecked())
        refreshCautions();
}

void ImageViewport::mouseDoubleClickEvent(QMouseEvent *event)
{
    // Qt delivers the first click of a double click as an ordinary press, so
    // the corner under the pointer has already been placed by the time this
    // arrives; closing here neither adds nor removes one.
    if (m_roiDrawing && event->button() == Qt::LeftButton) {
        finishRoiDrawing();
        event->accept();
        return;
    }

    // ⚑ A corner added to the edge under the pointer, on a region already
    // committed. One corner too few used to cost the whole boundary: following
    // a curve a little better meant placing every corner again from the first.
    //
    // The EDGE is asked for rather than the nearest corner, because a click
    // halfway along a side is far from both of its ends - and the new corner
    // goes into the ring in that edge's place, so the boundary cannot cross
    // itself.
    if (!m_roiDrawing && event->button() == Qt::LeftButton && m_roiShown.hasShapes()) {
        QPoint pixel;
        if (widgetToImagePixel(event->position(), pixel)) {
            const CornerRef edge =
                edgeNear(m_roiShown, pixel, grabReachInPixels(event->position()));
            if (edge.isValid()) {
                m_roiShown = withCornerInserted(m_roiShown, edge, pixel);
                refreshRoiGeometry();
                emit roiDrawn(m_roiShown);
                event->accept();
                return;
            }
        }
    }

    QVTKOpenGLNativeWidget::mouseDoubleClickEvent(event);
}

void ImageViewport::keyPressEvent(QKeyEvent *event)
{
    if (m_roiDrawing) {
        switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            finishRoiDrawing();
            event->accept();
            return;
        case Qt::Key_Escape:
            cancelRoiDrawing();
            event->accept();
            return;
        case Qt::Key_Backspace:
            undoLastRoiVertex();
            event->accept();
            return;
        default:
            break;
        }
    }
    QVTKOpenGLNativeWidget::keyPressEvent(event);
}

void ImageViewport::wheelEvent(QWheelEvent *event)
{
    QVTKOpenGLNativeWidget::wheelEvent(event);
    // Zooming changes how far apart the grid is ON SCREEN, which is what
    // decides whether its points can be drawn as points. Without this the marks
    // appear only when the pointer next moves, which reads as the drawing being
    // slow to catch up rather than as a rule.
    if (m_previewSubregion)
        refreshSettingsPreview();
    // And how many arrows fit, for the same reason.
    refreshArrows();
    refreshCautions();
}

void ImageViewport::resizeEvent(QResizeEvent *event)
{
    QVTKOpenGLNativeWidget::resizeEvent(event);
    positionRoiBar();
    positionGaugeBar();
    positionFieldBar();
    positionFrameLegend();
    refitIfStillFitted();
    // A resize refits the view, so it too changes the spacing on screen.
    if (m_previewSubregion)
        refreshSettingsPreview();
}

void ImageViewport::showEvent(QShowEvent *event)
{
    QVTKOpenGLNativeWidget::showEvent(event);
    // The interactor is created lazily; make sure our 2D style is attached once
    // the widget (and therefore its interactor) actually exists.
    applyImageInteractorStyle();
    // ⚑ Positioned here as well as on resize. Placed only at the moment it is
    // shown, the legend is laid out against whatever size this widget happens
    // to have then, which during start-up is not the size it ends up with -
    // and if no resize follows, that stale position is the one it keeps.
    positionFrameLegend();
}

void ImageViewport::applyImageInteractorStyle()
{
    if (auto *interactor = m_renderWindow->GetInteractor())
        interactor->SetInteractorStyle(m_style);
}

bool ImageViewport::loadImage(const QString &path)
{
    // Record what arrived, before anything is done with it. The pixels are
    // handed to the actor exactly as decoded -- the only thing that varies is
    // how they are mapped to screen intensities, and that mapping is recorded
    // too rather than left implicit.
    ImageRecord record;
    vtkSmartPointer<vtkImageData> image = decodeImage(path, record);
    if (!image)
        return false;

    m_imageActor->SetInputData(image);
    m_imagePixels = image;
    applyDisplayMapping(record);

    if (!m_hasImage) {
        m_renderer->AddActor(m_imageActor);
        m_hasImage = true;
    }
    // Fitted into the band the bars leave free, not to the whole widget.
    fitImageToWindow();

    m_record = record;
    // A new picture is a new grid, and the pointer has not been over this one.
    m_previewCentreChosen = false;
    refreshSettingsPreview();
    m_hint->hide();
    m_hintAction->hide();
    if (m_hintExample)
        m_hintExample->hide();

    // Shown only now there is a picture to orient. A coordinate convention with
    // nothing on screen to apply it to is trivia rather than guidance.
    if (m_frameLegend) {
        m_frameLegend->show();
        positionFrameLegend();
    }
    return true;
}

void ImageViewport::showField(const CorrelationResult &result)
{
    m_fieldResult = result;

    // A run that fitted no strain must not leave the display on a strain
    // channel, which would be an empty overlay with no explanation of itself.
    const bool twoCameras = m_fieldResult.twoCameras.used;
    if (!fieldChannelApplies(m_fieldChannel, twoCameras)
        || (fieldChannelNeedsStrain(m_fieldChannel) && !m_fieldResult.hasStrain()))
        m_fieldChannel = firstFieldChannel(twoCameras);
    // The bar is built with the first field, and fills itself then.
    if (m_fieldChoice)
        offerFieldChannels(twoCameras);

    drawField();
    updateFieldBar();
}

void ImageViewport::offerFieldChannels(bool twoCameras)
{
    const QVector<FieldChannelInfo> channels = offeredFieldChannels(twoCameras);
    if (m_fieldChoice->count() == channels.size()
        && m_fieldChoice->itemData(0).toInt() == int(channels.first().channel))
        return;
    const QSignalBlocker blocked(m_fieldChoice);
    m_fieldChoice->clear();
    for (const FieldChannelInfo &channel : channels)
        m_fieldChoice->addItem(channel.name, QVariant::fromValue(int(channel.channel)));
    m_fieldChoice->view()->setMinimumWidth(m_fieldChoice->view()->sizeHintForColumn(0) + 24);
}

void ImageViewport::drawField()
{
    const CorrelationResult &result = m_fieldResult;

    if (result.gridColumns <= 0 || result.gridRows <= 0) {
        clearField();
        return;
    }

    double lowest = 0.0;
    double highest = 0.0;
    if (!fieldColourRange(result, m_fieldChannel, lowest, highest)) {
        clearField();
        return;
    }
    if (highest <= lowest) {
        // A uniform field still needs a valid scale. Widened about the value
        // itself rather than upwards from it, so a uniform -0.002 does not
        // acquire a range that excludes it.
        const double nudge = std::max(1e-6, std::abs(highest) * 1e-3);
        lowest -= nudge;
        highest += nudge;
    }

    // The points of interest are a regular grid, so the field is an image in
    // its own right -- one sample per point, positioned by the grid's own origin
    // and spacing. That puts every value exactly over the pixels it was
    // measured from, with no resampling of either the field or the photograph.
    vtkNew<vtkImageData> field;
    field->SetDimensions(result.gridColumns, result.gridRows, 1);
    field->SetOrigin(result.originX, result.originY, 0.0);
    field->SetSpacing(result.step, result.step, 1.0);
    field->AllocateScalars(VTK_FLOAT, 1);

    // Laid out by core/FieldLayout.h, which is where that arithmetic is tested.
    const QVector<float> laid = layoutField(result, m_fieldChannel);
    auto *values = static_cast<float *>(field->GetScalarPointer());
    std::copy(laid.begin(), laid.end(), values);

    buildFieldColours(fieldChannelIsCentredOnZero(m_fieldChannel), lowest, highest);

    vtkNew<vtkImageMapToColors> colours;
    colours->SetInputData(field);
    colours->SetLookupTable(m_fieldColours);
    colours->SetOutputFormatToRGBA();
    colours->Update();

    m_fieldActor->SetInputData(colours->GetOutput());
    m_fieldActor->SetOpacity(0.72);
    // In front of the photograph, which in this camera's frame means towards
    // -z, so the two do not fight for the same depth.
    m_fieldActor->SetPosition(0.0, 0.0, -0.1);

    m_scalarBar->SetLookupTable(m_fieldColours);
    // The unit, because "0.004" and "0.004 px" are different measurements. Not
    // the map's name, which the selector above gives: in a column this narrow
    // VTK shrank it until nobody could read it, and drew it over the top label.
    m_scalarBar->SetTitle(fieldChannelIsDimensionless(m_fieldChannel)
                              ? ""
                              : qPrintable(fieldChannelUnit(m_fieldChannel)));
    m_scalarBar->SetUnconstrainedFontSize(true);
    m_scalarBar->GetLabelTextProperty()->SetFontSize(14);
    m_scalarBar->GetTitleTextProperty()->SetFontSize(14);
    m_scalarBar->SetVerticalTitleSeparation(6);
    if (fieldChannelIsFlag(m_fieldChannel)) {
        // ⚑ Two labels and no decimals, because the channel takes two values
        // and no others. Five evenly spaced ticks over a flag read 0, 0.25,
        // 0.5, 0.75, 1 and three of those cannot occur -- a scale offering
        // readings the data can never produce, which is the same fault as
        // centring a displacement scale on zero.
        m_scalarBar->SetNumberOfLabels(2);
        m_scalarBar->SetLabelFormat("%.0f");
    } else {
        m_scalarBar->SetNumberOfLabels(5);
        // Enough figures that the five labels differ from one another, and %g
        // so that a strain scale reads as 8.3e-08 rather than as 0.000000083.
        // Worked out and tested in core/FieldLayout.h.
        const QByteArray labelFormat =
            "%." + QByteArray::number(fieldScaleSignificantDigits(lowest, highest))
            + "g";
        m_scalarBar->SetLabelFormat(labelFormat.constData());
    }
    positionScaleBar();

    if (!m_hasField) {
        m_renderer->AddActor(m_fieldActor);
        m_renderer->AddViewProp(m_scalarBar);
        m_hasField = true;
    }
    m_renderWindow->Render();
}

void ImageViewport::buildFieldColours(bool diverging, double lowest, double highest)
{
    // The ramp itself lives in gui/FieldColours.h, so every panel that draws a
    // field -- this viewport and the comparison screen's three -- draws it in
    // the same colours.
    buildFieldColourTable(m_fieldColours, diverging,
                          fieldChannelIsFlag(m_fieldChannel), lowest, highest);
}

void ImageViewport::buildFieldBar()
{
    m_fieldBar = new QFrame(this);
    m_fieldBar->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(24, 26, 32, 235); border: 1px solid #4a4f5a;"
        " border-radius: 6px; }"
        "QLabel { color: #e8eaed; background: transparent; border: none; }"
        "QComboBox { color: #e8eaed; background: #2f333c; border: 1px solid"
        " #565c68; border-radius: 4px; padding: 3px 8px; }"
        "QComboBox QAbstractItemView { color: #e8eaed; background: #2f333c;"
        " selection-background-color: #3a4250; }"));

    // ⚑ TWO ROWS, not one. Beside the selector the note had whatever width the
    // combo box left it -- about 130 px in a viewport 455 px wide -- so it
    // wrapped to eight lines and the bar grew until it covered the specimen
    // being measured. The same lesson the region bar already records one method
    // down: an overlay must not eat the picture it is overlaying. On its own
    // row the note has the full width and wraps to two lines.
    auto *stack = new QVBoxLayout(m_fieldBar);
    stack->setContentsMargins(12, 8, 12, 8);
    stack->setSpacing(6);

    auto *row = new QHBoxLayout;
    m_fieldBarRow = row;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    stack->addLayout(row);

    // A second row the switches move to when the first cannot hold them, in a
    // viewport too narrow for a selector and two switches side by side.
    m_fieldBarSwitches = new QHBoxLayout;
    m_fieldBarSwitches->setContentsMargins(0, 0, 0, 0);
    m_fieldBarSwitches->setSpacing(12);
    stack->addLayout(m_fieldBarSwitches);

    row->addWidget(new QLabel(tr("Showing"), m_fieldBar));

    m_fieldChoice = new QComboBox(m_fieldBar);
    // Built from offeredFieldChannels(), the same list the layout and the
    // tests walk, so the selector cannot offer a channel nothing can draw.
    offerFieldChannels(m_fieldResult.twoCameras.used);
    connect(m_fieldChoice, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const auto chosen = FieldChannel(m_fieldChoice->itemData(index).toInt());
        if (chosen == m_fieldChannel)
            return;
        m_fieldChannel = chosen;
        drawField();
        updateFieldBar();
        emit fieldChannelChanged(m_fieldChannel);
    });
    // ⚑ It gives way in a narrow viewport rather than pushing the row past
    // the bar's edge, where the row was clipped to "Showir", "D" and "Arrc".
    // Its text is elided then, so the full name is on the tooltip, and the
    // list it opens is never elided.
    // Its natural width is the longest name, which it keeps whenever there is
    // room; an explicit minimum below that is what lets it shrink, since a
    // combo box otherwise reports its full width as its minimum.
    m_fieldChoice->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_fieldChoice->setMinimumWidth(5 * m_fieldChoice->fontMetrics().averageCharWidth() + 36);
    m_fieldChoice->view()->setMinimumWidth(m_fieldChoice->view()->sizeHintForColumn(0) + 24);
    m_fieldChoice->setToolTip(m_fieldChoice->currentText());
    connect(m_fieldChoice, &QComboBox::currentTextChanged, m_fieldChoice,
            &QComboBox::setToolTip);
    row->addWidget(m_fieldChoice);

    // Direction is legible from none of the scalar maps, so the movement can
    // be drawn over whichever of them is showing.
    m_arrowToggle = new QCheckBox(tr("Arrows"), m_fieldBar);
    m_arrowToggle->setToolTip(tr("Draw which way each measured point moved"));
    m_arrowToggle->setStyleSheet(QStringLiteral("QCheckBox { color: #e8eaed; }"));
    connect(m_arrowToggle, &QCheckBox::toggled, this, [this] {
        refreshArrows();
        positionFieldBar();
        // The note grows the bar, and the field must still clear it.
        refitIfStillFitted();
    });
    row->addWidget(m_arrowToggle);

    // Every caution this application states about a measured point, marked on
    // whichever map is showing, because the map is where a reader decides what
    // to lean on. See core/Cautions.h.
    m_cautionToggle = new QCheckBox(tr("Cautions"), m_fieldBar);
    m_cautionToggle->setToolTip(tr("Mark the measured points that carry a caution, "
                                   "on whichever map is shown, and count them"));
    m_cautionToggle->setStyleSheet(QStringLiteral("QCheckBox { color: #e8eaed; }"));
    connect(m_cautionToggle, &QCheckBox::toggled, this, [this] {
        refreshCautions();
        positionFieldBar();
        refitIfStillFitted();
    });
    row->addWidget(m_cautionToggle);

    // Says why the strain entries are unselectable, when they are. A disabled
    // control with no stated reason is a dead end -- the reader cannot tell
    // whether it is broken, not yet reached, or not applicable.
    row->addStretch(1);

    // ⚑ The notes SCROLL once they outgrow a share of the viewport. The bar
    // had no limit, and in a narrow viewport its sentences wrapped until it
    // covered the field it explains and left the fit nowhere to put the
    // picture: one more sentence, saying that the whole image was measured,
    // took it from nine lines to past the bottom. Shortening the sentence would
    // only move the edge; capping the bar removes it.
    m_fieldNotesScroll = new QScrollArea(m_fieldBar);
    m_fieldNotesScroll->setWidgetResizable(true);
    m_fieldNotesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_fieldNotesScroll->setFrameShape(QFrame::NoFrame);
    m_fieldNotesScroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; border: none; }"
        "QScrollArea > QWidget > QWidget { background: transparent; }"
        // Visible against the dark bar: the scroll bar is the only thing
        // saying there is more to read.
        "QScrollBar:vertical { background: #2f333c; width: 10px; margin: 0;"
        " border-radius: 5px; }"
        "QScrollBar::handle:vertical { background: #9aa0ab; min-height: 24px;"
        " border-radius: 5px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical"
        " { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical"
        " { background: none; }"));
    m_fieldNotes = new QWidget;
    auto *notes = new QVBoxLayout(m_fieldNotes);
    notes->setContentsMargins(0, 0, 0, 0);
    notes->setSpacing(6);
    m_fieldNotesScroll->setWidget(m_fieldNotes);
    stack->addWidget(m_fieldNotesScroll);

    m_fieldNote = new QLabel(m_fieldNotes);
    m_fieldNote->setWordWrap(true);
    notes->addWidget(m_fieldNote);

    // What the arrows are, on its own line while they are drawn: their scale
    // and their thinning change with the zoom, and both are part of reading them.
    m_arrowNote = new QLabel(m_fieldNotes);
    m_arrowNote->setWordWrap(true);
    m_arrowNote->hide();
    notes->addWidget(m_arrowNote);

    // The count, on its own line while the marks are drawn, with the mark that
    // stands for each cause: the legend and the number in one sentence.
    m_cautionNote = new QLabel(m_fieldNotes);
    m_cautionNote->setWordWrap(true);
    m_cautionNote->hide();
    notes->addWidget(m_cautionNote);

    m_fieldBar->hide();
}

void ImageViewport::updateFieldBar()
{
    if (!m_fieldBar)
        buildFieldBar();

    const bool strainAvailable = m_fieldResult.hasStrain();
    // A recovery map over a run that never ran the pass would be a field of
    // solid "first solve" -- true, and indistinguishable from a bug. Offered
    // and disabled, with the reason said, exactly as the strain entries are.
    const bool recoveryAvailable = m_fieldResult.recoveryRequested;

    QSignalBlocker blocked(m_fieldChoice);
    for (int i = 0; i < m_fieldChoice->count(); i++) {
        const auto channel = FieldChannel(m_fieldChoice->itemData(i).toInt());
        const bool usable =
            fieldChannelNeedsStrain(channel)
                ? strainAvailable
                : (channel == FieldChannel::RecoveredOnSecondPass
                       ? recoveryAvailable
                       : true);
        auto *model = qobject_cast<QStandardItemModel *>(m_fieldChoice->model());
        if (model && model->item(i))
            model->item(i)->setEnabled(usable);
        if (channel == m_fieldChannel)
            m_fieldChoice->setCurrentIndex(i);
    }

    // The range the channel on display actually covers. Stated because the
    // colours alone cannot distinguish a field that varies from one that is
    // uniform to within float noise: both fill the same rainbow. With the
    // numbers beside it, a scale spanning 3.000000 to 3.000002 px explains
    // itself.
    QString range;
    double lowest = 0.0;
    double highest = 0.0;
    if (fieldChannelIsFlag(m_fieldChannel)) {
        // A flag has no range worth stating -- "runs from 0 to 1" says nothing
        // a reader did not already know from the legend. What they want is how
        // many, so that the map's scattering of colour has a number beside it.
        int flagged = 0;
        int measured = 0;
        for (const CorrelationPoint &point : m_fieldResult.points) {
            if (!point.converged)
                continue;
            measured++;
            if (point.recovered)
                flagged++;
        }
        range = flagged > 0
                    ? tr("%1 of the %2 measured points were repaired by the "
                         "second pass. ")
                          .arg(flagged)
                          .arg(measured)
                    : tr("No point needed the second pass. ");
    } else if (fieldValueRange(m_fieldResult, m_fieldChannel, lowest, highest)) {
        const int digits = fieldScaleSignificantDigits(lowest, highest);
        // Bare in prose, and only when there is a unit to name: "runs from
        // 0.004 to 0.006 dimensionless" is not a sentence anyone writes, and
        // "is 3 (px)" reads as a footnote marker rather than a unit.
        const QString unit =
            fieldChannelIsDimensionless(m_fieldChannel)
                ? QString()
                : QLatin1Char(' ') + fieldChannelUnit(m_fieldChannel);
        range = lowest == highest
                    // Said as one value rather than as a range from a number
                    // to itself, which reads as a rounding artefact.
                    ? tr("%1 is %2%3 at every measured point. ")
                          .arg(fieldChannelName(m_fieldChannel))
                          .arg(lowest, 0, 'g', digits)
                          .arg(unit)
                    : tr("%1 runs from %2 to %3%4. ")
                          .arg(fieldChannelName(m_fieldChannel))
                          .arg(lowest, 0, 'g', digits)
                          .arg(highest, 0, 'g', digits)
                          .arg(unit);
    }

    // What the channel on display is NOT, from core/FieldLayout.h, ahead of
    // everything else: it is the sentence that stops the number beside it being
    // read as more than it is, and it belongs where the number is.
    QString note = fieldChannelNote(m_fieldChannel) + QLatin1Char(' ') + range;

    // Said with the field rather than only in the run report: a reader looking
    // at colours over the background has to learn here that nothing confined
    // the measurement to the specimen. FIRST, ahead of even the channel's own
    // note, because it qualifies every channel at once, and because the notes
    // scroll once they outgrow the bar and what scrolls away is the end.
    if (!m_fieldResult.restrictedToRoi)
        note = wholeImageMeasuredNote() + QLatin1Char(' ') + note;

    if (const QString ground = groundMarksNote(m_fieldResult.alignment); !ground.isEmpty())
        note += ground + QLatin1Char(' ');

    if (fieldChannelIsReliability(m_fieldChannel)) {
        if (m_fieldChannel == FieldChannel::NoiseFloor) {
            // A noise floor read on its own is unreadable. This puts it against
            // the movement it qualifies, from the run's own numbers.
            const QString context = noiseFloorAgainstMovement(m_fieldResult);
            if (!context.isEmpty())
                note += context + QLatin1Char(' ');
        }
        if (m_fieldChannel == FieldChannel::ClippedShare) {
            // The count where it misleads: among the solved, which read as
            // measurements. Stated even when it is zero, because on this map
            // "none" is the answer a reader came to check.
            note += tr("%1 of the %2 solved points are more than half clipped. ")
                        .arg(m_fieldResult.mostlyClipped)
                        .arg(m_fieldResult.converged);
        }
        if (m_fieldChannel == FieldChannel::MatchConditioning
            && m_fieldResult.conditioningUnusable > 0) {
            note += tr("The cost was too flat to probe at %1 solved point(s), "
                       "which is a caution rather than a gap: those points are "
                       "blank here.")
                        .arg(m_fieldResult.conditioningUnusable);
        }
    } else if (strainAvailable) {
        note += tr("Strain fitted at %1 of %2 points, over a %3 px subregion.")
                    .arg(m_fieldResult.strainFitted)
                    .arg(m_fieldResult.total())
                    .arg(m_fieldResult.strainRadius, 0, 'g', 4);
    } else if (m_fieldResult.strainRequested) {
        note += tr("Strain was fitted at no point in this run, so the strain "
                   "channels are unavailable.");
    } else {
        note += tr("Strain was not fitted for this run. Turn it on in the "
                   "Analysis panel and run again.");
    }

    // Why the recovery map is unselectable, when it is. A disabled entry with
    // no stated reason is a dead end: the reader cannot tell whether it is
    // broken, not yet reached, or not applicable.
    if (!recoveryAvailable) {
        note += QLatin1Char(' ')
                + tr("The second pass at poorly correlated points did not run, "
                     "so there is no repair map. Turn it on in the Analysis "
                     "panel and run again.");
    }

    m_fieldNote->setText(note);
    refreshArrows();
    refreshCautions();
    refreshGroundMarks();

    m_fieldBar->show();
    m_fieldBar->raise();
    positionFieldBar();
    // ⚑ The bar arrives over a picture fitted without it, and would cover the
    // top of the very field it explains.
    refitIfStillFitted();
}

void ImageViewport::positionFieldBar()
{
    if (!m_fieldBar || m_fieldBar->isHidden())
        return;

    constexpr int kMargin = 10;
    // Top of the viewport: the region-drawing bar owns the bottom, and the two
    // are on screen together whenever a region is redrawn over a field.
    const int barWidth = std::max(120, width() - 2 * kMargin);

    const QMargins margins = m_fieldBar->layout()->contentsMargins();
    const int spacing = m_fieldBar->layout()->spacing();

    // The switches beside the selector while they fit, on a row of their own
    // when they do not. Decided on the widgets' own widths, not a breakpoint.
    const int inner = barWidth - margins.left() - margins.right();
    const bool wrapped = m_fieldBarSwitches->count() > 0;
    int together = m_fieldBarRow->minimumSize().width();
    if (wrapped) {
        together += 2 * m_fieldBarRow->spacing() + m_arrowToggle->minimumSizeHint().width()
                    + m_cautionToggle->minimumSizeHint().width();
    }
    const bool wrap = together > inner;
    if (wrap != wrapped) {
        for (QWidget *toggle : {static_cast<QWidget *>(m_arrowToggle),
                                static_cast<QWidget *>(m_cautionToggle)}) {
            if (wrap) {
                m_fieldBarRow->removeWidget(toggle);
                m_fieldBarSwitches->addWidget(toggle);
            } else {
                m_fieldBarSwitches->removeWidget(toggle);
                // Back before the first row's trailing stretch.
                m_fieldBarRow->insertWidget(m_fieldBarRow->count() - 1, toggle);
            }
        }
        if (wrap) {
            m_fieldBarSwitches->addStretch(1);
        } else {
            while (QLayoutItem *item = m_fieldBarSwitches->takeAt(0))
                delete item;
        }
    }

    // Sized by hand, because a scroll area reports no height for its width:
    // the selector row, the switches' row when it is in use, then the notes at
    // the width they will wrap to.
    int rowHeight = m_fieldBarRow->sizeHint().height();
    if (wrap)
        rowHeight += spacing + m_fieldBarSwitches->sizeHint().height();
    const int notesWidth = barWidth - margins.left() - margins.right();
    int notesHeight = m_fieldNotes->layout()->hasHeightForWidth()
                          ? m_fieldNotes->layout()->heightForWidth(notesWidth)
                          : m_fieldNotes->sizeHint().height();
    const int chrome = margins.top() + rowHeight + spacing + margins.bottom();

    // At most this share of the viewport; past it the notes scroll, and the
    // scroll bar is what says there is more.
    constexpr double kLargestShare = 0.4;
    const int allowed = std::max(chrome + 2 * fontMetrics().lineSpacing(),
                                 int(height() * kLargestShare));
    if (notesHeight > allowed - chrome) {
        // Cut at a whole line, so the last line shown is never half a line.
        const int line = m_fieldNote->fontMetrics().lineSpacing();
        notesHeight = std::max(line, (allowed - chrome) / line * line);
    }
    m_fieldNotesScroll->setFixedHeight(std::max(0, notesHeight));

    m_fieldBar->setGeometry(kMargin, kMargin, barWidth, chrome + notesHeight);
    positionScaleBar();
}

void ImageViewport::clearField()
{
    const bool barShown = m_fieldBar && !m_fieldBar->isHidden();
    const bool hadField = m_hasField;
    if (barShown)
        m_fieldBar->hide();
    if (m_hasField) {
        m_renderer->RemoveActor(m_fieldActor);
        m_renderer->RemoveViewProp(m_scalarBar);
        m_hasField = false;
        // Arrows describe the field; with no field they go too.
        refreshArrows();
        refreshCautions();
        refreshGroundMarks();
    }
    // After the field is gone, so the fit no longer keeps clear of its bar or
    // its colour scale.
    if (barShown || hadField)
        refitIfStillFitted();
}

void ImageViewport::showMessage(const QString &text)
{
    // A boundary is a statement about pixels. With no pixels on screen it has
    // nothing to sit on, so it goes with them rather than floating over the
    // message. The project still holds it; only the drawing stops.
    cancelRoiDrawing();
    m_roiShown = RegionOfInterest();
    refreshRoiGeometry();

    if (m_hasImage) {
        m_renderer->RemoveActor(m_imageActor);
        m_imagePixels = nullptr;
        m_hasImage = false;
        m_renderWindow->Render();
    }
    m_record = ImageRecord();
    m_hint->setText(text);
    m_hint->show();
    if (m_hintAction)
        m_hintAction->hide();
    if (m_hintExample)
        m_hintExample->hide();
}

QVector<double> ImageViewport::sampleImageAt(int x, int y) const
{
    QVector<double> components;
    if (!m_hasImage || !m_imagePixels)
        return components;

    int extent[6] = {0, 0, 0, 0, 0, 0};
    m_imagePixels->GetExtent(extent);
    if (x < extent[0] || x > extent[1] || y < extent[2] || y > extent[3])
        return components;   // off the picture: absent, never zero

    const int channels = m_imagePixels->GetNumberOfScalarComponents();
    components.reserve(channels);
    for (int channel = 0; channel < channels; channel++) {
        components.append(
            m_imagePixels->GetScalarComponentAsDouble(x, y, extent[4], channel));
    }
    return components;
}

void ImageViewport::applyDisplayMapping(ImageRecord &record)
{
    // Single-channel scientific images routinely occupy a small part of their
    // type's range (a 16-bit speckle image sitting in 0-5000 would render very
    // nearly black), so the full data range is mapped to black..white. Colour
    // images already sit in their type range, so they are left alone rather
    // than having their appearance stretched.
    double lo = record.dataMin;
    double hi = record.dataMax;
    if (record.components > 1 && record.hasTypeRange()) {
        lo = record.typeMin();
        hi = record.typeMax();
    }
    if (hi <= lo)
        hi = lo + 1.0;  // a constant image still needs a valid window

    m_imageActor->GetProperty()->SetColorWindow(hi - lo);
    m_imageActor->GetProperty()->SetColorLevel(0.5 * (lo + hi));

    record.displayed  = true;
    record.displayMin = lo;
    record.displayMax = hi;
}

void ImageViewport::fitImageToWindow()
{
    if (!m_hasImage)
        return;

    // What the bars cover, measured off their own geometry rather than
    // assumed, with a small gap so the picture does not butt against them.
    constexpr int kGap = 6;
    int top = 0;
    if (m_fieldBar && !m_fieldBar->isHidden())
        top = m_fieldBar->geometry().bottom() + 1 + kGap;
    int bottom = 0;
    for (QFrame *bar : {m_roiBar, m_gaugeBar}) {
        if (bar && !bar->isHidden())
            bottom = std::max(bottom, height() - bar->geometry().top() + kGap);
    }

    // The actor's bounds run between pixel CENTRES; the picture reaches half a
    // pixel further on every side.
    double bounds[6];
    m_imageActor->GetBounds(bounds);
    const double x0 = bounds[0] - 0.5, x1 = bounds[1] + 0.5;
    const double y0 = bounds[2] - 0.5, y1 = bounds[3] + 0.5;
    // The colour scale stands along the right-hand side while a field is
    // shown, and the picture is fitted to its left.
    int right = 0;
    if (m_hasField && m_scaleBox.valid)
        right = width() - m_scaleBox.left + kGap;

    constexpr double kPadding = 0.04;
    ViewFit fit = fitImageInView(x0, x1, y0, y1, width(), height(), top, bottom,
                                 kPadding, right);

    // ⚑ The coordinate-frame legend sits in a bottom corner, and over a tall
    // specimen that corner is the specimen. It covers only a corner, so
    // counting it as a full-width band would shrink the picture for nothing:
    // keep the fit if the image misses it, and otherwise take whichever of
    // "above it" and "beside it" leaves the picture larger.
    if (m_frameLegend && !m_frameLegend->isHidden()) {
        const QRect legend = m_frameLegend->geometry().adjusted(-kGap, -kGap, 0, 0);
        const ScreenRect placed = imageOnScreen(fit, x0, x1, y0, y1, width(), height());
        if (!fit.valid
            || placed.intersects(legend.left(), legend.top(), legend.right() + 1,
                                 legend.bottom() + 1)) {
            const ViewFit above = fitImageInView(
                x0, x1, y0, y1, width(), height(), top,
                std::max(bottom, height() - legend.top()), kPadding, right);
            const ViewFit beside = fitImageInView(
                x0, x1, y0, y1, width(), height(), top, bottom, kPadding,
                std::max(right, width() - legend.left()));
            if (above.valid && (!beside.valid || above.parallelScale <= beside.parallelScale))
                fit = above;
            else if (beside.valid)
                fit = beside;
        }
    }

    // ResetCamera first for a sensible distance and clipping range; the fit
    // then decides only what it is about: where the camera looks and how much
    // it takes in.
    m_renderer->ResetCamera();
    vtkCamera *camera = m_renderer->GetActiveCamera();
    if (fit.valid) {
        const double distance = camera->GetDistance();
        camera->SetFocalPoint(fit.centreX, fit.centreY, 0.0);
        camera->SetPosition(fit.centreX, fit.centreY, -distance);
        camera->SetParallelScale(fit.parallelScale);
        m_renderer->ResetCameraClippingRange();
    }
    double focal[3];
    camera->GetFocalPoint(focal);
    m_fittedScale = camera->GetParallelScale();
    m_fittedFocal[0] = focal[0];
    m_fittedFocal[1] = focal[1];
    m_haveFit = true;
    m_renderWindow->Render();

    // The fit changes the spacing on screen, which decides what the preview draws.
    if (m_previewSubregion)
        refreshSettingsPreview();
    refreshArrows();
    refreshCautions();
}

void ImageViewport::refitIfStillFitted()
{
    if (!m_haveFit || !m_hasImage)
        return;
    vtkCamera *camera = m_renderer->GetActiveCamera();
    double focal[3];
    camera->GetFocalPoint(focal);
    const double tolerance = 1e-9 * std::max(1.0, m_fittedScale);
    if (std::abs(camera->GetParallelScale() - m_fittedScale) > tolerance
        || std::abs(focal[0] - m_fittedFocal[0]) > tolerance
        || std::abs(focal[1] - m_fittedFocal[1]) > tolerance) {
        return;
    }
    fitImageToWindow();
}

void ImageViewport::refreshArrows()
{
    m_arrowsShown = ArrowLayout();
    const bool wanted = m_hasField && m_arrowToggle && m_arrowToggle->isChecked();

    // How far apart one grid step of the FIELD is on screen, asked of the real
    // projection rather than worked out from the camera.
    double spacing = 0.0;
    QPointF origin, stepAway;
    if (wanted && m_fieldResult.step > 0
        && widgetPositionForImagePixel(QPointF(0.0, 0.0), origin)
        && widgetPositionForImagePixel(QPointF(m_fieldResult.step, 0.0), stepAway)) {
        spacing = std::abs(stepAway.x() - origin.x());
    }
    constexpr double kArrowSpacing = 18.0;   // screen px between neighbouring arrows
    if (wanted && spacing > 0.0)
        m_arrowsShown = layoutDisplacementArrows(m_fieldResult, spacing, kArrowSpacing);

    if (m_arrowNote) {
        m_arrowNote->setVisible(wanted);
        if (wanted)
            m_arrowNote->setText(arrowNote(m_arrowsShown));
    }

    if (m_arrowsShown.arrows.isEmpty()) {
        if (m_arrowActorAdded) {
            m_renderer->RemoveActor(m_arrowHalo);
            m_renderer->RemoveActor(m_arrowActor);
            m_arrowActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    // Between the field (-0.1) and the settings preview (-0.3).
    constexpr double kDepth = -0.2;
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    auto segment = [&](double x0, double y0, double x1, double y1) {
        const vtkIdType ends[2] = {points->InsertNextPoint(x0, y0, kDepth),
                                   points->InsertNextPoint(x1, y1, kDepth)};
        lines->InsertNextCell(2, ends);
    };
    for (const DisplacementArrow &a : m_arrowsShown.arrows) {
        const double tipX = a.x + a.dx;
        const double tipY = a.y + a.dy;
        segment(a.x, a.y, tipX, tipY);
        // The head scales with the arrow, so a short arrow is not all head.
        const double length = std::hypot(a.dx, a.dy);
        const double head = 0.3 * length;
        const double ux = a.dx / length, uy = a.dy / length;
        constexpr double kSpread = 0.45;   // radians either side of the shaft
        for (const double side : {kSpread, -kSpread}) {
            const double c = std::cos(side), s = std::sin(side);
            const double bx = -(ux * c - uy * s), by = -(ux * s + uy * c);
            segment(tipX, tipY, tipX + head * bx, tipY + head * by);
        }
    }
    m_arrowGeometry->SetPoints(points);
    m_arrowGeometry->SetLines(lines);
    m_arrowGeometry->Modified();
    m_arrowMapper->SetInputData(m_arrowGeometry);
    m_arrowMapper->ScalarVisibilityOff();

    // ⚑ Dark on a light halo, so the arrows read over every colour of the ramp:
    // a single colour vanishes into whichever part of the field matches it.
    m_arrowHalo->SetMapper(m_arrowMapper);
    m_arrowHalo->GetProperty()->SetColor(1.0, 1.0, 1.0);
    m_arrowHalo->GetProperty()->SetLineWidth(3.4);
    m_arrowHalo->GetProperty()->SetLighting(false);
    m_arrowHalo->SetPosition(0.0, 0.0, 0.01);   // just behind the dark stroke
    m_arrowActor->SetMapper(m_arrowMapper);
    m_arrowActor->GetProperty()->SetColor(0.08, 0.09, 0.11);
    m_arrowActor->GetProperty()->SetLineWidth(1.5);
    m_arrowActor->GetProperty()->SetLighting(false);
    if (!m_arrowActorAdded) {
        m_renderer->AddActor(m_arrowHalo);
        m_renderer->AddActor(m_arrowActor);
        m_arrowActorAdded = true;
    }
    m_renderWindow->Render();
}

QRectF ImageViewport::visibleImageRect() const
{
    // The image pixels under the widget's corners, held to the image. When
    // both corners land on the image's own corners the whole picture is on
    // screen, and the answer is null: "the whole field" rather than a view.
    QPoint topLeft, bottomRight;
    if (!widgetToImagePixel(QPointF(0.0, 0.0), topLeft)
        || !widgetToImagePixel(QPointF(width(), height()), bottomRight)) {
        return QRectF();
    }
    if (topLeft == QPoint(0, 0)
        && bottomRight == QPoint(m_record.width - 1, m_record.height - 1)) {
        return QRectF();
    }
    return QRectF(QPointF(topLeft), QPointF(bottomRight));
}

void ImageViewport::refreshCautions()
{
    m_cautionMarks.clear();
    const bool wanted = m_hasField && m_cautionToggle && m_cautionToggle->isChecked();

    if (m_cautionNote) {
        m_cautionNote->setVisible(wanted);
        if (wanted)
            m_cautionNote->setText(
                cautionSummary(countCautions(m_fieldResult, visibleImageRect())));
    }

    // Marked everywhere, not only in view: they cost nothing off screen, and a
    // pan should not reveal a region that has not been drawn yet.
    if (wanted) {
        for (const CorrelationPoint &point : m_fieldResult.points) {
            for (Caution caution : cautionsAt(point))
                m_cautionMarks.append({point.x, point.y, caution});
        }
    }

    if (m_cautionMarks.isEmpty()) {
        if (m_cautionActorAdded) {
            m_renderer->RemoveActor(m_cautionHalo);
            m_renderer->RemoveActor(m_cautionActor);
            m_cautionActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    // In front of the field and the arrows, behind the settings preview.
    constexpr double kDepth = -0.25;
    // Sized to the grid, so neighbouring marks touch and a patch of cautioned
    // points reads as a region rather than as scattered specks.
    const double r = 0.42 * std::max(1, m_fieldResult.step);
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    auto segment = [&](double x0, double y0, double x1, double y1) {
        const vtkIdType ends[2] = {points->InsertNextPoint(x0, y0, kDepth),
                                   points->InsertNextPoint(x1, y1, kDepth)};
        lines->InsertNextCell(2, ends);
    };
    auto polygon = [&](double x, double y, double radius, int corners, double turn) {
        for (int k = 0; k < corners; k++) {
            const double a0 = turn + 2.0 * M_PI * k / corners;
            const double a1 = turn + 2.0 * M_PI * (k + 1) / corners;
            segment(x + radius * std::cos(a0), y + radius * std::sin(a0),
                    x + radius * std::cos(a1), y + radius * std::sin(a1));
        }
    };
    for (const CautionMarkShown &mark : m_cautionMarks) {
        // Four shapes that stay distinct drawn over one another, and match the
        // marks the bar names. y is DOWN, so "up" on screen is negative y.
        switch (mark.caution) {
        case Caution::MostlyClipped:
            segment(mark.x - r, mark.y - r, mark.x + r, mark.y + r);
            segment(mark.x - r, mark.y + r, mark.x + r, mark.y - r);
            break;
        case Caution::BelowNoiseFloor:
            polygon(mark.x, mark.y, 0.8 * r, 16, 0.0);
            break;
        case Caution::PoorCorrelation:
            polygon(mark.x, mark.y, 0.9 * r, 3, -M_PI / 2.0);
            break;
        case Caution::ConditioningUnusable:
            polygon(mark.x, mark.y, 0.95 * r, 4, M_PI / 4.0);
            break;
        }
    }
    m_cautionGeometry->SetPoints(points);
    m_cautionGeometry->SetLines(lines);
    m_cautionGeometry->Modified();
    m_cautionMapper->SetInputData(m_cautionGeometry);
    m_cautionMapper->ScalarVisibilityOff();

    // Dark on a light halo, like the arrows, so they read over every colour.
    m_cautionHalo->SetMapper(m_cautionMapper);
    m_cautionHalo->GetProperty()->SetColor(1.0, 1.0, 1.0);
    m_cautionHalo->GetProperty()->SetLineWidth(3.6);
    m_cautionHalo->GetProperty()->SetLighting(false);
    m_cautionHalo->SetPosition(0.0, 0.0, 0.01);
    m_cautionActor->SetMapper(m_cautionMapper);
    m_cautionActor->GetProperty()->SetColor(0.08, 0.09, 0.11);
    m_cautionActor->GetProperty()->SetLineWidth(1.7);
    m_cautionActor->GetProperty()->SetLighting(false);
    if (!m_cautionActorAdded) {
        m_renderer->AddActor(m_cautionHalo);
        m_renderer->AddActor(m_cautionActor);
        m_cautionActorAdded = true;
    }
    m_renderWindow->Render();
}

void ImageViewport::refreshGroundMarks()
{
    for (vtkProp *actor : {static_cast<vtkProp *>(m_groundHalo), static_cast<vtkProp *>(m_groundMarkActor),
                           static_cast<vtkProp *>(m_groundFarthest)})
        m_renderer->RemoveActor(actor);
    // With the field they were found beside, and gone with it.
    const QVector<GroundMark> marks =
        m_hasField ? groundMarks(m_fieldResult.alignment) : QVector<GroundMark>();
    m_groundMarksShown = int(marks.size());
    if (marks.isEmpty())
        return;

    constexpr double kDepth = -0.25;
    // As the cautions are: neighbors at full size touch, and read as a patch.
    const double full = 0.45 * std::max(4, m_fieldResult.step);
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    for (const GroundMark &mark : marks) {
        const double r = std::max(0.08, mark.size) * full;
        for (double slope : {-1.0, 1.0}) {
            const vtkIdType ends[2] = {
                points->InsertNextPoint(mark.at.x() - r, mark.at.y() - slope * r, kDepth),
                points->InsertNextPoint(mark.at.x() + r, mark.at.y() + slope * r, kDepth)};
            lines->InsertNextCell(2, ends);
        }
    }
    vtkNew<vtkPolyData> crosses;
    crosses->SetPoints(points);
    crosses->SetLines(lines);
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(crosses);

    const struct { vtkActor *actor; double color[3]; double width; double depth; } drawn[] = {
        {m_groundHalo, {0.08, 0.08, 0.10}, 4.0, 0.01}, {m_groundMarkActor, {1.0, 0.55, 0.10}, 2.0, 0.0}};
    for (const auto &one : drawn) {
        one.actor->SetMapper(mapper);
        one.actor->GetProperty()->SetColor(one.color[0], one.color[1], one.color[2]);
        one.actor->GetProperty()->SetLineWidth(one.width);
        one.actor->GetProperty()->SetLighting(false);
        one.actor->SetPosition(0.0, 0.0, one.depth);
        m_renderer->AddActor(one.actor);
    }

    // The farthest in figures, in letters of one size at any zoom, so it is
    // found where the crosses themselves are too small to see.
    const QVector<MovedGround> &moved = m_fieldResult.alignment.groundMoved;
    const MovedGround &farthest = *std::max_element(
        moved.begin(), moved.end(),
        [](const MovedGround &a, const MovedGround &b) { return a.offset < b.offset; });
    m_groundFarthest->SetInput(qPrintable(tr("%1 px off").arg(farthest.offset, 0, 'f', 2)));
    m_groundFarthest->SetPosition(farthest.at.x(), farthest.at.y(), kDepth);
    m_groundFarthest->SetDisplayOffset(8, 8);
    vtkTextProperty *text = m_groundFarthest->GetTextProperty();
    text->SetFontSize(13);
    text->SetColor(1.0, 0.72, 0.40);
    text->SetBackgroundColor(0.08, 0.08, 0.12);
    text->SetBackgroundOpacity(0.75);
    m_renderer->AddActor(m_groundFarthest);
    m_renderWindow->Render();
}

void ImageViewport::showProbe(const LineProbe &probe, int step)
{
    m_probeShown = probe;
    m_probeSamples = probeSamplePositions(probe, step);

    if (!probe.isValid()) {
        if (m_probeActorAdded) {
            m_renderer->RemoveActor(m_probeActor);
            m_probeActorAdded = false;
        }
        m_renderWindow->Render();
        return;
    }

    // With the gauges, nearer the camera than the region.
    constexpr double kDepth = -0.25;
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    auto segment = [&](double x0, double y0, double x1, double y1) {
        const vtkIdType ends[2] = {points->InsertNextPoint(x0, y0, kDepth),
                                   points->InsertNextPoint(x1, y1, kDepth)};
        lines->InsertNextCell(2, ends);
    };
    segment(probe.ax, probe.ay, probe.bx, probe.by);

    // A tick across the line at every sample, so the sampling a profile is made
    // of is on the picture rather than only in the plot's note. Sized to the
    // grid, the spacing it follows.
    const double length = probe.length();
    const double nx = -(probe.by - probe.ay) / length;
    const double ny = (probe.bx - probe.ax) / length;
    const double half = 0.3 * std::max(1, step);
    for (const QPointF &at : m_probeSamples)
        segment(at.x() - half * nx, at.y() - half * ny, at.x() + half * nx, at.y() + half * ny);
    // And a longer one at the start, so which way the profile runs is visible.
    segment(probe.ax - 2.0 * half * nx, probe.ay - 2.0 * half * ny,
            probe.ax + 2.0 * half * nx, probe.ay + 2.0 * half * ny);

    m_probeGeometry->SetPoints(points);
    m_probeGeometry->SetLines(lines);
    m_probeGeometry->Modified();
    m_probeMapper->SetInputData(m_probeGeometry);
    m_probeMapper->ScalarVisibilityOff();
    m_probeActor->SetMapper(m_probeMapper);
    // Magenta: not the region's green, the gauges' cyan or the amber of
    // anything still being placed.
    m_probeActor->GetProperty()->SetColor(1.0, 0.42, 0.86);
    m_probeActor->GetProperty()->SetLineWidth(2.0);
    m_probeActor->GetProperty()->SetLighting(false);
    if (!m_probeActorAdded) {
        m_renderer->AddActor(m_probeActor);
        m_probeActorAdded = true;
    }
    m_renderWindow->Render();
}
