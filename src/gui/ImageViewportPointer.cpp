#include "ImageViewport.h"

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ViewFit.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>

#include <algorithm>
#include <cmath>

// Pointer and keys, and where on the picture they are.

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
    if (event->button() == Qt::LeftButton && regionAdjustable()) {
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
    if (event->button() == Qt::LeftButton && regionAdjustable()) {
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

    if (event->button() == Qt::RightButton && regionAdjustable()) {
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
    if (!m_roiDrawing && regionAdjustable()) {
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
    if (!m_roiDrawing && event->button() == Qt::LeftButton && regionAdjustable()) {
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
    if (m_gaugePlacing && event->key() == Qt::Key_Escape) {
        cancelExtensometerPlacement();
        event->accept();
        return;
    }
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
