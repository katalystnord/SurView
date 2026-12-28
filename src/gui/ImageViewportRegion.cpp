#include "ImageViewport.h"

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ImageDecode.h"
#include "core/ViewFit.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkTextProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>

// The region on the picture: drawing its shapes, their outlines and the ground.

// The bar that appears while a boundary is being placed. It exists because the
// mode has to be visible and completable from what is on screen: a drawing mode
// that can only be finished by a keystroke is a mode nobody who has not been
// told about it can leave.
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

    // One mode at a time: with a gauge half placed, the clicks went to the gauge under the region's bar.
    cancelExtensometerPlacement();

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

// Orange on black, along the places where the photographs show a step.
void ImageViewport::refreshCrackLines()
{
    m_renderer->RemoveActor(m_crackHalo);
    m_renderer->RemoveActor(m_crackActor);
    const QVector<CrackLine> cracks = m_hasField ? m_fieldResult.cracks : QVector<CrackLine>();
    m_crackLinesShown = int(cracks.size());
    if (cracks.isEmpty())
        return;
    constexpr double kDepth = -0.25;
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    for (const CrackLine &crack : cracks) {
        lines->InsertNextCell(int(crack.places.size()));
        for (const CrackPlace &place : crack.places)
            lines->InsertCellPoint(points->InsertNextPoint(place.at.x(), place.at.y(), kDepth));
    }
    vtkNew<vtkPolyData> drawn;
    drawn->SetPoints(points);
    drawn->SetLines(lines);
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(drawn);
    const struct { vtkActor *actor; double color[3]; double width; double depth; } both[] = {
        {m_crackHalo, {0.08, 0.08, 0.10}, 5.0, 0.01}, {m_crackActor, {1.0, 0.55, 0.10}, 2.5, 0.0}};
    for (const auto &one : both) {
        one.actor->SetMapper(mapper);
        one.actor->GetProperty()->SetColor(one.color[0], one.color[1], one.color[2]);
        one.actor->GetProperty()->SetLineWidth(one.width);
        one.actor->GetProperty()->SetLighting(false);
        one.actor->SetPosition(0.0, 0.0, one.depth);
        m_renderer->AddActor(one.actor);
    }
    m_renderWindow->Render();
}
