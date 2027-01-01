#include "ImageViewport.h"

#include "gui/Look.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ViewFit.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <vtkCellArray.h>
#include <vtkPoints.h>
#include <vtkProperty.h>
#include <vtkTextProperty.h>

#include <algorithm>
#include <cmath>

// What is placed on the picture beside the region: gauges, lines, a known length, landmarks.

// --- virtual extensometers --------------------------------------------------
//
// The same shape as region drawing, deliberately: a mode the user can see they
// are in, announced by a bar carrying its own way out. Two clicks and it is
// placed, which is the whole gesture -- a gauge is two points and nothing else.

void ImageViewport::buildGaugeBar()
{
    m_gaugeBar = new QFrame(this);
    m_gaugeBar->setObjectName(QStringLiteral("bar"));
    m_gaugeBar->setStyleSheet(barStyle());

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

    const int barWidth = std::max(200, width());
    int barHeight = m_gaugeBar->heightForWidth(barWidth);
    if (barHeight <= 0)
        barHeight = m_gaugeBar->sizeHint().height();

    m_gaugeBar->setGeometry(0, height() - barHeight, barWidth, barHeight);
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
    } else if (m_placingKnown && m_knownForCameras) {
        m_gaugeBarText->setText(
            m_gaugeAnchors.isEmpty()
                ? tr("Known length: click one END of a length that did not change and that both cameras see in every pair, such as a "
                     "scale bar or a part of the grip. How far apart the cameras stand is taken from it.")
                : tr("Now click the OTHER end. Put both on a distinct mark or pattern: each end is found again by correlation. The "
                     "longer it is, the surer."));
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

void ImageViewport::beginKnownLengthPlacement(bool acrossSessions, bool cameras)
{
    if (!m_hasImage || m_gaugePlacing)
        return;
    m_placingKnown = true;
    m_knownAcrossSessions = acrossSessions;
    m_knownForCameras = cameras;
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
    setFocus(Qt::OtherFocusReason);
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
