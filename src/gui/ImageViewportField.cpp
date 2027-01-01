#include "ImageViewport.h"

#include "core/TwoCameras.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ImageDecode.h"
#include "core/ViewFit.h"
#include "gui/FieldColours.h"
#include "gui/Look.h"

#include <QAbstractItemView>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QToolButton>
#include <QVBoxLayout>

#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkImageData.h>
#include <vtkImageMapToColors.h>
#include <vtkPoints.h>
#include <vtkProperty.h>
#include <vtkTextProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cmath>

// What was measured, over the picture: the colors, their bar, arrows and cautions; and the settings
// drawn at the size they will be measured.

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

void ImageViewport::showField(const CorrelationResult &result)
{
    m_fieldResult = result;

    // A run that fitted no strain must not leave the display on a strain
    // channel, which would be an empty overlay with no explanation of itself.
    const bool twoCameras = m_fieldResult.twoCameras.used;
    if (!fieldChannelApplies(m_fieldChannel, twoCameras)
        || (m_fieldChannel != FieldChannel::RecoveredOnSecondPass && !fieldChannelHasValues(m_fieldChannel, m_fieldResult)))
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
    if (!scaleRange(lowest, highest)) {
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

    const ColorMap &map = shownColorMap();
    buildFieldColourTable(m_fieldColours, map, fieldChannelIsCentredOnZero(m_fieldChannel),
                          fieldChannelIsFlag(m_fieldChannel), lowest, highest);
    double least = 0.0, most = 0.0;
    if (!fieldChannelIsFlag(m_fieldChannel) && fieldValueRange(result, m_fieldChannel, least, most))
        markBeyondTheScale(m_fieldColours, map, least, most);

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
    styleScale(m_scalarBar, 13);
    labelScale(m_scalarBar, lowest, highest, fieldChannelIsFlag(m_fieldChannel));
    positionScaleBar();

    if (!m_hasField) {
        m_renderer->AddActor(m_fieldActor);
        m_renderer->AddViewProp(m_scalarBar);
        m_hasField = true;
    }
    m_renderWindow->Render();
}

FigureContent ImageViewport::figure() const
{
    FigureContent content;
    if (!m_hasField || !m_hasImage || !m_imagePixels)
        return content;
    if (m_imageAsShown.isNull()) {
        int extent[6];
        m_imagePixels->GetExtent(extent);
        const int channels = m_imagePixels->GetNumberOfScalarComponents();
        m_imageAsShown = QImage(extent[1] + 1, extent[3] + 1, QImage::Format_RGB32);
        const double span = std::max(m_record.displayMax - m_record.displayMin, 1e-12);
        for (int y = 0; y <= extent[3]; y++) {
            auto *line = reinterpret_cast<QRgb *>(m_imageAsShown.scanLine(y));
            for (int x = 0; x <= extent[1]; x++) {
                const auto shade = [&](int channel) {
                    const double value = m_imagePixels->GetScalarComponentAsDouble(x, y, extent[4], channel);
                    return std::clamp(int(std::lround(255.0 * (value - m_record.displayMin) / span)), 0, 255);
                };
                line[x] = channels >= 3 ? qRgb(shade(0), shade(1), shade(2)) : qRgb(shade(0), shade(0), shade(0));
            }
        }
    }
    content.photograph = m_imageAsShown;
    content.columns = m_fieldResult.gridColumns;
    content.rows = m_fieldResult.gridRows;
    content.values = layoutField(m_fieldResult, m_fieldChannel);
    content.originX = m_fieldResult.originX;
    content.originY = m_fieldResult.originY;
    content.step = m_fieldResult.step;

    const auto color = [](const double *rgb) { return qRgb(int(std::lround(rgb[0] * 255)), int(std::lround(rgb[1] * 255)), int(std::lround(rgb[2] * 255))); };
    for (vtkIdType i = 0; i < m_fieldColours->GetNumberOfTableValues(); i++)
        content.colors << color(m_fieldColours->GetTableValue(i));
    content.lowest = m_fieldColours->GetRange()[0];
    content.highest = m_fieldColours->GetRange()[1];
    content.twoStates = fieldChannelIsFlag(m_fieldChannel);
    if (!content.twoStates && m_fieldColours->GetUseAboveRangeColor())
        content.above = color(m_fieldColours->GetAboveRangeColor());
    if (!content.twoStates && m_fieldColours->GetUseBelowRangeColor())
        content.below = color(m_fieldColours->GetBelowRangeColor());
    content.quantity = fieldChannelName(m_fieldChannel);
    content.unit = fieldChannelIsDimensionless(m_fieldChannel) ? QString() : fieldChannelUnit(m_fieldChannel);
    // Its edges lie between pixels; the middle of the first one is at 0 here and at a half there.
    if (const QRectF shown = visibleImageRect(); !shown.isNull())
        content.zoomed = shown.translated(0.5, 0.5);
    return content;
}

const ColorMap &ImageViewport::shownColorMap() const
{
    return colorMapOf(fieldChannelName(m_fieldChannel), fieldChannelIsMeasurement(m_fieldChannel));
}

void ImageViewport::setAllFramesRange(AllFramesRange range)
{
    m_allFramesRange = std::move(range);
}

bool ImageViewport::scaleRange(double &lowest, double &highest) const
{
    if (!fieldColourRange(m_fieldResult, m_fieldChannel, lowest, highest))
        return false;
    // Two states, or the whole of a share: nothing to choose.
    if (fieldChannelIsFlag(m_fieldChannel))
        return true;
    const auto set = m_setRanges.constFind(int(m_fieldChannel));
    if (set != m_setRanges.cend()) {
        lowest = set->first;
        highest = set->second;
        return true;
    }
    double low = 0.0, high = 0.0;
    if (m_overAllFrames && m_allFramesRange && m_allFramesRange(m_fieldChannel, low, high)) {
        lowest = low;
        highest = high;
    }
    return true;
}

void ImageViewport::setScaleRange(double lowest, double highest)
{
    if (!(highest > lowest))
        return;
    m_setRanges.insert(int(m_fieldChannel), {lowest, highest});
    scaleChanged();
}

MapScale ImageViewport::mapScale() const
{
    MapScale scale;
    scale.map = QString::fromLatin1(shownColorMap().key);
    scale.given = m_overAllFrames || m_setRanges.contains(int(m_fieldChannel));
    if (scale.given)
        scale.given = scaleRange(scale.lowest, scale.highest);
    return scale;
}

void ImageViewport::rescale(bool overAllFrames)
{
    m_overAllFrames = overAllFrames;
    m_setRanges.remove(int(m_fieldChannel));
    scaleChanged();
}

void ImageViewport::scaleChanged()
{
    if (!m_hasField)
        return;
    drawField();
    updateFieldBar();
    emit fieldChannelChanged(m_fieldChannel);
}

void ImageViewport::buildFieldBar()
{
    m_fieldBar = new QFrame(this);
    m_fieldBar->setObjectName(QStringLiteral("bar"));
    m_fieldBar->setStyleSheet(barStyle());

    // ⚑ TWO ROWS, not one. Beside the selector the note had whatever width the
    // combo box left it -- about 130 px in a viewport 455 px wide -- so it
    // wrapped to eight lines and the bar grew until it covered the specimen
    // being measured. The same lesson the region bar already records one method
    // down: an overlay must not eat the picture it is overlaying. On its own
    // row the note has the full width and wraps to two lines.
    auto *stack = new QVBoxLayout(m_fieldBar);
    stack->setContentsMargins(8, 5, 8, 6);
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

    row->addWidget(new QLabel(tr("Color by:"), m_fieldBar));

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
    buildScaleButtons(row);

    // Direction is legible from none of the scalar maps, so the movement can
    // be drawn over whichever of them is showing.
    m_arrowToggle = new QCheckBox(tr("Arrows"), m_fieldBar);
    m_arrowToggle->setToolTip(tr("Draw which way each measured point moved"));
    m_arrowToggle->setIcon(toolIcon(QStringLiteral("pqGlyph")));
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
    m_cautionToggle->setIcon(toolIcon(QStringLiteral("caution")));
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
    m_fieldNotes = new QWidget;
    // The ground is the bar's, and the words a shade quieter than the controls.
    m_fieldNotesScroll->viewport()->setAutoFillBackground(false);
    m_fieldNotes->setAutoFillBackground(false);
    QPalette quiet = m_fieldNotes->palette();
    quiet.setColor(QPalette::WindowText, QColor(85, 88, 94));
    m_fieldNotes->setPalette(quiet);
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

void ImageViewport::buildScaleButtons(QHBoxLayout *row)
{
    // The colors: a strip of them on the button, the others in its menu.
    m_colorButton = new QToolButton(m_fieldBar);
    m_colorButton->setObjectName(QStringLiteral("colorMap"));
    m_colorButton->setAutoRaise(true);
    m_colorButton->setPopupMode(QToolButton::InstantPopup);
    m_colorButton->setIconSize({34, 14});
    auto *maps = new QMenu(m_colorButton);
    auto *one = new QActionGroup(maps);
    for (const ColorMap &map : colorMaps()) {
        QAction *action = maps->addAction(QIcon(colorStrip(map, {34, 14})), tr(map.name));
        action->setData(QString::fromLatin1(map.key));
        action->setCheckable(true);
        one->addAction(action);
        connect(action, &QAction::triggered, this, [this, action] {
            chooseColorMap(fieldChannelName(m_fieldChannel), action->data().toString(),
                           fieldChannelIsMeasurement(m_fieldChannel));
            scaleChanged();
        });
    }
    m_colorButton->setMenu(maps);
    row->addWidget(m_colorButton);

    // What the colors run over.
    m_rangeButton = new QToolButton(m_fieldBar);
    m_rangeButton->setObjectName(QStringLiteral("scaleRange"));
    m_rangeButton->setAutoRaise(true);
    m_rangeButton->setIconSize({20, 20});
    m_rangeButton->setIcon(toolIcon(QStringLiteral("pqResetRange")));
    m_rangeButton->setPopupMode(QToolButton::InstantPopup);
    m_rangeButton->setToolTip(tr("What the colors run over"));
    auto *over = new QMenu(m_rangeButton);
    auto *kinds = new QActionGroup(over);
    m_overFrame = over->addAction(tr("Over This Frame"), this, [this] { rescale(false); });
    m_overFrames = over->addAction(tr("Over All Frames"), this, [this] { rescale(true); });
    m_overFrames->setToolTip(tr("A color means the same value in every frame"));
    m_overSet = over->addAction(tr("Set the Range…"), this, [this] { emit scaleRangeAsked(); });
    m_overSet->setToolTip(tr("For laying this map beside another with the same scale, such as one predicted"));
    for (QAction *action : {m_overFrame, m_overFrames, m_overSet}) {
        action->setCheckable(true);
        kinds->addAction(action);
    }
    over->setToolTipsVisible(true);
    m_rangeButton->setMenu(over);
    row->addWidget(m_rangeButton);
}

void ImageViewport::updateScaleButtons()
{
    const bool flag = fieldChannelIsFlag(m_fieldChannel);
    const ColorMap &map = shownColorMap();
    m_colorButton->setEnabled(!flag);
    m_colorButton->setIcon(QIcon(colorStrip(map, {34, 14})));
    m_colorButton->setToolTip(flag ? tr("A map of two states has two colors")
                                   : tr("The colors of this map: %1").arg(tr(map.name)));
    const QString usual = QString::fromLatin1(usualColorMap(fieldChannelIsMeasurement(m_fieldChannel)).key);
    for (QAction *action : m_colorButton->menu()->actions()) {
        const QString key = action->data().toString();
        action->setChecked(key == QLatin1String(map.key));
        const QString name = tr(colorMap(key)->name);
        action->setText(key == usual ? tr("%1, the usual").arg(name) : name);
    }
    m_rangeButton->setEnabled(!flag);
    const bool set = m_setRanges.contains(int(m_fieldChannel));
    (set ? m_overSet : m_overAllFrames ? m_overFrames : m_overFrame)->setChecked(true);
    m_rangeButton->setIcon(toolIcon(set ? QStringLiteral("pqResetRangeCustom") : QStringLiteral("pqResetRange")));
}

QString ImageViewport::beyondTheScaleNote() const
{
    double lowest = 0.0, highest = 0.0, least = 0.0, most = 0.0;
    if (fieldChannelIsFlag(m_fieldChannel) || !scaleRange(lowest, highest)
        || !fieldValueRange(m_fieldResult, m_fieldChannel, least, most))
        return {};
    const ColorMap &map = shownColorMap();
    const bool above = m_fieldColours->GetUseAboveRangeColor(), below = m_fieldColours->GetUseBelowRangeColor();
    QStringList beyond;
    if (above)
        beyond << tr("%1 is above %2").arg(tr(map.aboveName)).arg(highest, 0, 'g', 4);
    if (below)
        beyond << tr("%1 is below %2").arg(tr(map.belowName)).arg(lowest, 0, 'g', 4);
    if (beyond.isEmpty())
        return {};
    return tr("On this scale, %1. ").arg(beyond.join(tr(" and ")));
}

void ImageViewport::updateFieldBar()
{
    if (!m_fieldBar)
        buildFieldBar();
    updateScaleButtons();

    const bool strainAvailable = m_fieldResult.hasStrain();

    QSignalBlocker blocked(m_fieldChoice);
    for (int i = 0; i < m_fieldChoice->count(); i++) {
        const auto channel = FieldChannel(m_fieldChoice->itemData(i).toInt());
        // Offered and disabled where it would show nothing.
        const bool usable = fieldChannelHasValues(channel, m_fieldResult);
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
    QString note = fieldChannelNote(m_fieldChannel) + QLatin1Char(' ') + range + beyondTheScaleNote();

    // Said with the field rather than only in the run report: a reader looking
    // at colours over the background has to learn here that nothing confined
    // the measurement to the specimen. FIRST, ahead of even the channel's own
    // note, because it qualifies every channel at once, and because the notes
    // scroll once they outgrow the bar and what scrolls away is the end.
    if (!m_fieldResult.restrictedToRoi)
        note = wholeImageMeasuredNote() + QLatin1Char(' ') + note;

    if (const QString ground = groundMarksNote(m_fieldResult.alignment); !ground.isEmpty())
        note += ground + QLatin1Char(' ');
    if (const QString together = togetherNotKnownNote(m_fieldResult); !together.isEmpty())
        note = together + QLatin1Char(' ') + note;
    if (const QString crack = crackNote(m_fieldResult); !crack.isEmpty())
        note += crack + QLatin1Char(' ');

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
    if (!m_fieldResult.recoveryRequested) {
        note += QLatin1Char(' ')
                + tr("The second pass at poorly correlated points did not run, "
                     "so there is no repair map. Turn it on in the Analysis "
                     "panel and run again.");
    }

    m_fieldNote->setText(note);
    refreshArrows();
    refreshCautions();
    refreshGroundMarks();
    refreshCrackLines();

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

    // Along the whole top edge: the region-drawing bar owns the bottom, and the two
    // are on screen together whenever a region is redrawn over a field.
    const int barWidth = std::max(120, width());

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

    m_fieldBar->setGeometry(0, 0, barWidth, chrome + notesHeight);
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
        refreshCrackLines();
    }
    // After the field is gone, so the fit no longer keeps clear of its bar or
    // its colour scale.
    if (barShown || hadField)
        refitIfStillFitted();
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
