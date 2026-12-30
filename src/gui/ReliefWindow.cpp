#include "gui/ReliefWindow.h"

#include "gui/FieldColours.h"
#include "gui/NoteLabel.h"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QVTKOpenGLNativeWidget.h>

#include <vtkActor.h>
#include <vtkBillboardTextActor3D.h>
#include <vtkCallbackCommand.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkDoubleArray.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkLookupTable.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkTextActor.h>
#include <vtkTextProperty.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace {
// Blue like a drawing, and dark, for the colors of small strains are pale.
constexpr double kGround[3] = {0.07, 0.13, 0.25};
constexpr double kInk[3] = {0.88, 0.91, 0.96};
}

ReliefWindow::ReliefWindow(QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_renderer(vtkSmartPointer<vtkRenderer>::New())
    , m_lattice(vtkSmartPointer<vtkActor>::New())
    , m_between(vtkSmartPointer<vtkActor>::New())
    , m_zero(vtkSmartPointer<vtkActor>::New())
    , m_scale(vtkSmartPointer<vtkScalarBarActor>::New())
    , m_colors(vtkSmartPointer<vtkLookupTable>::New())
    , m_words(vtkSmartPointer<vtkTextActor>::New())
{
    setWindowTitle(tr("Strain as a relief"));
    resize(1000, 760);

    auto *column = new QVBoxLayout(this);
    m_heading = new QLabel;
    m_heading->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
    column->addWidget(m_heading);
    m_note = new NoteLabel;
    column->addWidget(m_note);

    auto *row = new QHBoxLayout;
    auto *label = new QLabel(tr("0.01 of strain stands"));
    row->addWidget(label);
    m_tallness = new QDoubleSpinBox;
    m_tallness->setRange(0.001, 1e6);
    m_tallness->setDecimals(3);
    m_tallness->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_tallness->setSuffix(tr(" px tall"));
    m_tallness->setKeyboardTracking(false);
    label->setBuddy(m_tallness);
    row->addWidget(m_tallness);
    row->addStretch(1);
    row->addWidget(new QLabel(tr("Look")));
    auto *above = new QPushButton(tr("From Above"));
    above->setToolTip(tr("Straight down, where nothing hides anything"));
    connect(above, &QPushButton::clicked, this, &ReliefWindow::lookFromAbove);
    row->addWidget(above);
    auto *aslant = new QPushButton(tr("Aslant"));
    connect(aslant, &QPushButton::clicked, this, &ReliefWindow::lookAslant);
    row->addWidget(aslant);
    column->addLayout(row);
    column->addWidget(new QLabel(tr("Drag to turn it, scroll to come closer, hold Shift and drag to move it.")));

    vtkNew<vtkGenericOpenGLRenderWindow> window;
    window->AddRenderer(m_renderer);
    m_view = new QVTKOpenGLNativeWidget;
    m_view->setRenderWindow(window);
    vtkNew<vtkInteractorStyleTrackballCamera> style;
    if (window->GetInteractor())
        window->GetInteractor()->SetInteractorStyle(style);
    column->addWidget(m_view, 1);

    m_renderer->SetBackground(kGround);
    m_renderer->GetActiveCamera()->ParallelProjectionOn();

    m_lattice->GetProperty()->SetRepresentationToWireframe();
    m_lattice->GetProperty()->SetLineWidth(1.0f);
    m_lattice->GetProperty()->LightingOff();
    // The ground's own color between the lines, so that what is behind stays behind.
    m_between->GetProperty()->LightingOff();
    m_between->GetProperty()->SetColor(kGround[0], kGround[1], kGround[2]);
    m_zero->GetProperty()->LightingOff();
    m_zero->GetProperty()->SetColor(kInk[0], kInk[1], kInk[2]);
    m_zero->GetProperty()->SetOpacity(0.55);

    m_scale->SetLookupTable(m_colors);
    m_scale->SetWidth(0.08);
    m_scale->SetHeight(0.5);
    m_scale->SetPosition(0.88, 0.06);
    styleScale(m_scale, 13);
    for (vtkTextProperty *text : {m_scale->GetLabelTextProperty(), m_scale->GetTitleTextProperty(), m_words->GetTextProperty()}) {
        text->SetColor(kInk[0], kInk[1], kInk[2]);
        text->SetFontSize(13);
        text->ShadowOff();
    }
    m_words->GetPositionCoordinate()->SetCoordinateSystemToNormalizedViewport();
    m_words->SetPosition(0.015, 0.95);

    // Seen along the post, its marks all lie on one spot.
    vtkNew<vtkCallbackCommand> before;
    before->SetClientData(this);
    before->SetCallback([](vtkObject *, unsigned long, void *self, void *) {
        auto *window = static_cast<ReliefWindow *>(self);
        double along[3];
        window->m_renderer->GetActiveCamera()->GetDirectionOfProjection(along);
        for (const auto &mark : window->m_marks)
            mark->SetVisibility(std::abs(along[2]) < 0.97);
    });
    m_renderer->AddObserver(vtkCommand::StartEvent, before);

    connect(m_tallness, &QDoubleSpinBox::valueChanged, this, &ReliefWindow::redraw);
}

double ReliefWindow::tallness() const { return m_tallness->value(); }

void ReliefWindow::showFrame(const CorrelationResult &result, FieldChannel channel, const QString &name, const MapScale &scale)
{
    if (!m_relief.isEmpty() && m_channel == channel && m_onScale == scale && m_heading->text() == name
        && m_result.points.constData() == result.points.constData())
        return;
    if (channel != m_channel)
        m_fitted = false;
    m_result = result;
    m_channel = channel;
    m_onScale = scale;
    m_heading->setText(name);
    m_relief = strainRelief(m_result, m_channel);
    if (!m_fitted) {
        const double fits = reliefTallness(m_result, m_relief);
        if (fits > 0) {
            const QSignalBlocker quiet(m_tallness);
            m_tallness->setValue(fits);
            m_fitted = true;
        }
    }
    redraw();
}

void ReliefWindow::clear()
{
    m_heading->clear();
    m_result = CorrelationResult();
    m_relief = Relief();
    m_looking = m_fitted = false;
    redraw();
    m_note->setText(tr("Nothing has been measured yet."));
}

void ReliefWindow::redraw()
{
    m_note->setText(reliefNote(m_result, m_channel, m_relief));
    m_renderer->RemoveAllViewProps();
    if (m_relief.isEmpty()) {
        m_view->renderWindow()->Render();
        return;
    }
    const double tall = 100.0 * m_tallness->value();    // px to a strain of 1

    vtkNew<vtkPoints> points;
    points->SetDataTypeToDouble();
    vtkNew<vtkDoubleArray> values;
    double least = 0, most = 0;
    for (int i = 0; i < m_relief.value.size(); i++) {
        const CorrelationPoint &p = m_result.points.at(m_relief.pointSource.at(i));
        const double value = m_relief.value.at(i);
        points->InsertNextPoint(p.x, -p.y, tall * value);   // y counts down the picture
        values->InsertNextValue(value);
        least = std::min(least, value);
        most = std::max(most, value);
    }
    vtkNew<vtkCellArray> quads;
    for (const FieldMeshQuad &quad : m_relief.quads) {
        const vtkIdType corners[4] = {quad.a, quad.d, quad.c, quad.b};
        quads->InsertNextCell(4, corners);
    }
    vtkNew<vtkPolyData> cells;
    cells->SetPoints(points);
    cells->SetPolys(quads);
    cells->GetPointData()->SetScalars(values);

    double lowest = 0.0, highest = 0.0;
    fieldColourRange(m_result, m_channel, lowest, highest);
    if (m_onScale.given) {
        lowest = m_onScale.lowest;
        highest = m_onScale.highest;
    }
    if (highest <= lowest) {
        lowest -= 1e-6;
        highest += 1e-6;
    }
    const ColorMap &map = colorMapOf(fieldChannelName(m_channel), fieldChannelIsMeasurement(m_channel));
    buildFieldColourTable(m_colors, map, fieldChannelIsCentredOnZero(m_channel), false, lowest, highest);
    markBeyondTheScale(m_colors, map, least, most);
    vtkNew<vtkPolyDataMapper> lines;
    lines->SetInputData(cells);
    lines->SetLookupTable(m_colors);
    lines->UseLookupTableScalarRangeOn();
    m_lattice->SetMapper(lines);
    vtkNew<vtkPolyDataMapper> between;
    between->SetInputData(cells);
    between->ScalarVisibilityOff();
    between->SetResolveCoincidentTopologyToPolygonOffset();
    between->SetRelativeCoincidentTopologyPolygonOffsetParameters(2.0, 2.0);
    m_between->SetMapper(between);

    double bounds[6];
    points->GetBounds(bounds);
    // Its frame: the edge of the field where the strain is zero, and at one corner a post
    // marked in strain. Its labels turn to face the reader.
    vtkNew<vtkPoints> ends;
    vtkNew<vtkCellArray> frame;
    const auto line = [&](std::array<double, 3> from, std::array<double, 3> to) {
        const vtkIdType both[2] = {ends->InsertNextPoint(from.data()), ends->InsertNextPoint(to.data())};
        frame->InsertNextCell(2, both);
    };
    m_marks.clear();
    const auto label = [&](const QString &text, double x, double y, double z, bool onRight = false) {
        vtkNew<vtkBillboardTextActor3D> words;
        words->SetInput(text.toUtf8().constData());
        words->SetPosition(x, y, z);
        words->GetTextProperty()->SetColor(kInk[0], kInk[1], kInk[2]);
        words->GetTextProperty()->SetFontSize(14);
        if (onRight)
            words->GetTextProperty()->SetJustificationToLeft();
        else
            words->GetTextProperty()->SetJustificationToRight();
        words->GetTextProperty()->SetVerticalJustificationToCentered();
        words->SetDisplayOffset(onRight ? 10 : -10, 0);
        m_renderer->AddActor(words);
        return vtkSmartPointer<vtkProp>(words);
    };
    const double left = bounds[0], right = bounds[1], down = bounds[2], up = bounds[3];
    line({left, down, 0}, {right, down, 0});
    line({right, down, 0}, {right, up, 0});
    line({right, up, 0}, {left, up, 0});
    line({left, up, 0}, {left, down, 0});
    // the corner to the left of the reader, looking aslant
    const double postX = left, postY = up - down > right - left ? up : down;
    const double tick = 0.02 * std::max(right - left, up - down);
    const QVector<double> ticks = reliefTicks(least, most);
    // Drawn low, the marks stand too close for a word on each.
    const double apart = ticks.size() > 1 ? tall * (ticks[1] - ticks[0]) : 1.0;
    const int every = std::max(1, int(std::ceil(2.2 * tick / apart)));
    const int zeroth = int(std::min_element(ticks.begin(), ticks.end(), [](double a, double b) { return std::abs(a) < std::abs(b); }) - ticks.begin());
    for (int i = 0; i < ticks.size(); i++) {
        const double value = ticks[i];
        line({postX, postY, tall * value}, {postX - tick, postY, tall * value});
        if ((i - zeroth) % every == 0)
            m_marks.push_back(label(QString::number(value, 'g', 3), postX - tick, postY, tall * value));
    }
    line({postX, postY, tall * least}, {postX, postY, tall * most});
    // at the two corners beside the post's
    const double farY = postY == up ? down : up;
    label(tr("x %1, y %2 px").arg(left, 0, 'f', 0).arg(-farY, 0, 'f', 0), left, farY, 0);
    label(tr("x %1, y %2 px").arg(right, 0, 'f', 0).arg(-postY, 0, 'f', 0), right, postY, 0, true);
    vtkNew<vtkPolyData> zero;
    zero->SetPoints(ends);
    zero->SetLines(frame);
    vtkNew<vtkPolyDataMapper> zeroLine;
    zeroLine->SetInputData(zero);
    m_zero->SetMapper(zeroLine);

    const QByteArray name = fieldChannelName(m_channel).toUtf8();
    m_scale->SetTitle(name.constData());
    labelScale(m_scale, lowest, highest, false);
    m_words->SetInput(tr("A graph of strain, not a shape: %1").arg(reliefScale(m_tallness->value())).toUtf8().constData());

    m_renderer->AddActor(m_between);
    m_renderer->AddActor(m_lattice);
    m_renderer->AddActor(m_zero);
    m_renderer->AddViewProp(m_scale);
    m_renderer->AddViewProp(m_words);
    if (!m_looking)
        lookAslant();
    m_renderer->ResetCameraClippingRange();
    m_view->renderWindow()->Render();
}

void ReliefWindow::lookFromAbove()
{
    // As the picture lies on the main window's screen.
    vtkCamera *camera = m_renderer->GetActiveCamera();
    camera->SetFocalPoint(0, 0, 0);
    camera->SetPosition(0, 0, 1);
    camera->SetViewUp(0, 1, 0);
    m_looking = true;
    m_renderer->ResetCamera();
    camera->Zoom(0.85);     // room for the words beside it
    m_view->renderWindow()->Render();
}

void ReliefWindow::lookAslant()
{
    vtkCamera *camera = m_renderer->GetActiveCamera();
    camera->SetFocalPoint(0, 0, 0);
    // With the longer side across the window.
    double bounds[6] = {0, 1, 0, 1, 0, 1};
    if (m_lattice->GetMapper())
        m_lattice->GetMapper()->GetBounds(bounds);
    if (bounds[3] - bounds[2] > bounds[1] - bounds[0])
        camera->SetPosition(-1.0, -0.45, 0.75);
    else
        camera->SetPosition(-0.45, -1.0, 0.75);
    camera->SetViewUp(0, 0, 1);
    m_looking = true;
    m_renderer->ResetCamera();
    camera->Zoom(0.85);     // room for the words beside it
    m_view->renderWindow()->Render();
}
