#include "ImageViewport.h"

#include "core/CoordinateFrame.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ImageDecode.h"
#include "core/ViewFit.h"
#include "gui/Look.h"

#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>

#include <vtkCamera.h>
#include <vtkImageData.h>
#include <vtkImageProperty.h>
#include <vtkProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cmath>

ImageViewport::ImageViewport(QWidget *parent)
    : QVTKOpenGLNativeWidget(parent)
{
    groundOf(m_renderer);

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
        "<tr><td style='color:#ff9a5c; font-weight:bold;'>1</td>"
        "<td style='color:#d3d5d9; font-size:13px;'>Import the reference image, before loading</td></tr>"
        "<tr><td style='color:#ff9a5c; font-weight:bold;'>2</td>"
        "<td style='color:#d3d5d9; font-size:13px;'>Add the target images, one per load step</td></tr>"
        "<tr><td style='color:#ff9a5c; font-weight:bold;'>3</td>"
        "<td style='color:#d3d5d9; font-size:13px;'>Draw or auto-detect the region to measure</td></tr>"
        "<tr><td style='color:#ff9a5c; font-weight:bold;'>4</td>"
        "<td style='color:#d3d5d9; font-size:13px;'>Run the correlation</td></tr>"
        "</table>"));
    m_hint->setStyleSheet(QStringLiteral("background: transparent;"));

    m_hintAction = new QPushButton(tr("Import reference image…"), this);
    m_hintAction->setCursor(Qt::PointingHandCursor);
    m_hintAction->setStyleSheet(primaryButtonStyle());
    connect(m_hintAction, &QPushButton::clicked, this,
            [this] { emit importReferenceRequested(); });

    m_hintExample = new QPushButton(tr("or open an example…"), this);
    m_hintExample->setCursor(Qt::PointingHandCursor);
    m_hintExample->setFlat(true);
    m_hintExample->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; color: #ffc3a0; border: none;"
        " padding: 4px 10px; font-weight: 600; }"
        "QPushButton:hover { color: #ffffff; text-decoration: underline; }"));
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
        "QFrame { background: rgba(46, 48, 51, 150); border: none; border-radius: 4px; }"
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
    m_imageAsShown = QImage();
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

QImage ImageViewport::picture()
{
    m_renderWindow->Render();
    const int *size = m_renderWindow->GetSize();
    QImage image(size[0], size[1], QImage::Format_RGB888);
    vtkNew<vtkUnsignedCharArray> pixels;
    m_renderWindow->GetPixelData(0, 0, size[0] - 1, size[1] - 1, 0, pixels.Get(), 0);
    // Its rows come from the bottom up.
    for (int y = 0; y < size[1]; y++)
        std::copy_n(pixels->GetPointer(vtkIdType(size[1] - 1 - y) * size[0] * 3), size[0] * 3, image.scanLine(y));
    return image;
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
        m_imageAsShown = QImage();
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
