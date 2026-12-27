#include "gui/SurfaceWindow.h"

#include "core/ImageDecode.h"
#include "core/ImageRecord.h"
#include "gui/FieldColours.h"
#include "gui/NoteLabel.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QVTKOpenGLNativeWidget.h>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkCubeAxesActor.h>
#include <vtkFloatArray.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkImageData.h>
#include <vtkImageShiftScale.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkLookupTable.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPolyDataNormals.h>
#include <vtkProperty.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkTextProperty.h>
#include <vtkTexture.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cmath>

SurfaceWindow::SurfaceWindow(QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_renderer(vtkSmartPointer<vtkRenderer>::New())
    , m_surface(vtkSmartPointer<vtkActor>::New())
    , m_axes(vtkSmartPointer<vtkCubeAxesActor>::New())
    , m_scale(vtkSmartPointer<vtkScalarBarActor>::New())
    , m_colors(vtkSmartPointer<vtkLookupTable>::New())
{
    setWindowTitle(tr("The measured surface"));
    resize(1000, 760);

    auto *column = new QVBoxLayout(this);
    m_heading = new QLabel;
    m_heading->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
    column->addWidget(m_heading);
    m_note = new NoteLabel;
    column->addWidget(m_note);

    auto *row = new QHBoxLayout;
    m_map = new QCheckBox(tr("Colors of the map"));
    m_map->setChecked(true);
    m_map->setToolTip(tr("The map chosen in the main window. Read values there: light and photograph darken "
                         "the colors here."));
    m_photo = new QCheckBox(tr("Photograph"));
    m_photo->setChecked(true);
    m_photo->setToolTip(tr("Lay the left reference photograph over the surface"));
    row->addWidget(m_map);
    row->addWidget(m_photo);
    row->addSpacing(12);
    row->addWidget(new QLabel(tr("Enlarge differences in movement")));
    m_exaggeration = new QDoubleSpinBox;
    m_exaggeration->setRange(1.0, 1000.0);
    m_exaggeration->setDecimals(0);
    m_exaggeration->setPrefix(QStringLiteral("× "));
    m_exaggeration->setKeyboardTracking(false);
    row->addWidget(m_exaggeration);
    row->addStretch(1);
    row->addWidget(new QLabel(tr("Look from the")));
    const struct { QString text; Side side; } sides[] = {
        {tr("Front"), Side::Front}, {tr("Side"), Side::Side}, {tr("Top"), Side::Above}};
    for (const auto &one : sides) {
        auto *button = new QPushButton(one.text);
        connect(button, &QPushButton::clicked, this, [this, side = one.side] { lookFrom(side); });
        row->addWidget(button);
    }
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

    m_renderer->SetBackground(0.11, 0.11, 0.13);
    m_renderer->GetActiveCamera()->ParallelProjectionOff();

    // Shaded enough to show the shape, bright enough that a color keeps its hue.
    m_surface->GetProperty()->SetAmbient(0.45);
    m_surface->GetProperty()->SetDiffuse(0.6);
    m_surface->GetProperty()->SetSpecular(0.0);
    m_surface->GetProperty()->SetInterpolationToPhong();

    m_axes->SetCamera(m_renderer->GetActiveCamera());
    m_axes->SetFlyModeToOuterEdges();
    m_axes->SetXTitle("x");
    m_axes->SetYTitle("y");
    m_axes->SetZTitle("z");
    m_axes->SetXUnits("mm");
    m_axes->SetYUnits("mm");
    m_axes->SetZUnits("mm");
    m_axes->SetScreenSize(12.0);
    for (int axis = 0; axis < 3; axis++) {
        m_axes->GetTitleTextProperty(axis)->SetColor(0.91, 0.92, 0.93);
        m_axes->GetLabelTextProperty(axis)->SetColor(0.80, 0.82, 0.85);
    }
    for (vtkProperty *line : {m_axes->GetXAxesLinesProperty(), m_axes->GetYAxesLinesProperty(),
                              m_axes->GetZAxesLinesProperty()})
        line->SetColor(0.55, 0.58, 0.62);

    m_scale->SetLookupTable(m_colors);
    m_scale->SetWidth(0.08);
    m_scale->SetHeight(0.5);
    m_scale->SetPosition(0.86, 0.06);
    m_scale->SetUnconstrainedFontSize(true);
    m_scale->GetLabelTextProperty()->SetFontSize(12);
    m_scale->GetTitleTextProperty()->SetFontSize(13);
    m_scale->SetVerticalTitleSeparation(8);

    connect(m_map, &QCheckBox::toggled, this, &SurfaceWindow::redraw);
    connect(m_photo, &QCheckBox::toggled, this, &SurfaceWindow::redraw);
    connect(m_exaggeration, &QDoubleSpinBox::valueChanged, this, &SurfaceWindow::redraw);
}

void SurfaceWindow::setPhotograph(const QString &path)
{
    if (path == m_photographPath)
        return;
    m_photographPath = path;
    ImageRecord record;
    m_photograph = decodeImage(path, record);
    m_low = record.dataMin;
    m_high = record.dataMax;
}

void SurfaceWindow::showFrame(const CorrelationResult &result, FieldChannel channel, const QString &name)
{
    // The main window says what is on screen far more often than it changes,
    // and a copied result shares its points until one of the two is altered.
    if (!m_shape.isEmpty() && m_channel == channel && m_heading->text() == name
        && m_result.points.constData() == result.points.constData())
        return;
    m_result = result;
    m_channel = channel;
    m_heading->setText(name);
    redraw();
}

void SurfaceWindow::clear()
{
    m_heading->clear();
    m_result = CorrelationResult();
    m_result.twoCameras.used = true;
    m_looking = false;
    redraw();
}

void SurfaceWindow::redraw()
{
    const double enlarged = m_exaggeration->value();
    m_shape = surfaceShape(m_result, enlarged);
    m_note->setText(surfaceNote(m_result, m_shape, enlarged));
    m_renderer->RemoveAllViewProps();
    if (m_shape.isEmpty()) {
        m_view->renderWindow()->Render();
        return;
    }

    vtkNew<vtkPoints> points;
    points->SetDataTypeToDouble();
    for (const std::array<double, 3> &at : m_shape.at)
        points->InsertNextPoint(at.data());
    vtkNew<vtkCellArray> quads;
    for (const FieldMeshQuad &quad : m_shape.quads) {
        // The other way round than in the picture: y is up here, and a corner
        // order that turns left has its face toward the cameras.
        const vtkIdType corners[4] = {quad.a, quad.d, quad.c, quad.b};
        quads->InsertNextCell(4, corners);
    }
    vtkNew<vtkPolyData> surface;
    surface->SetPoints(points);
    surface->SetPolys(quads);

    const bool photograph = m_photo->isChecked() && m_photograph;
    if (photograph) {
        const int *size = m_photograph->GetDimensions();
        vtkNew<vtkFloatArray> where;
        where->SetName("photograph");
        where->SetNumberOfComponents(2);
        for (int source : m_shape.pointSource) {
            const CorrelationPoint &point = m_result.points.at(source);
            where->InsertNextTuple2((point.x + 0.5) / size[0], (point.y + 0.5) / size[1]);
        }
        surface->GetPointData()->SetTCoords(where);
    }

    double lowest = 0.0, highest = 0.0;
    const bool map = m_map->isChecked() && fieldColourRange(m_result, m_channel, lowest, highest);
    if (map) {
        if (highest <= lowest) {
            const double nudge = std::max(1e-6, std::abs(highest) * 1e-3);
            lowest -= nudge;
            highest += nudge;
        }
        buildFieldColourTable(m_colors, fieldChannelIsCentredOnZero(m_channel), fieldChannelIsFlag(m_channel), lowest,
                              highest);
        const QVector<float> laid = layoutField(m_result, m_channel);
        vtkNew<vtkUnsignedCharArray> colors;
        colors->SetNumberOfComponents(3);
        colors->SetName("colors");
        for (int source : m_shape.pointSource) {
            // Surface where the value is missing stays, in the gray of no data.
            const float value = laid.at(m_result.points.at(source).gridIndex);
            colors->InsertNextTypedTuple(m_colors->MapValue(std::isnan(value) ? std::nan("") : double(value)));
        }
        surface->GetPointData()->SetScalars(colors);

        const QString unit = fieldChannelUnit(m_channel);
        m_scale->SetTitle(qPrintable(unit.isEmpty() ? fieldChannelName(m_channel)
                                                    : tr("%1 (%2)").arg(fieldChannelName(m_channel), unit)));
        const bool flag = fieldChannelIsFlag(m_channel);
        m_scale->SetNumberOfLabels(flag ? 2 : 5);
        const QByteArray digits = QByteArray::number(fieldScaleSignificantDigits(lowest, highest));
        m_scale->SetLabelFormat(flag ? "%.0f" : ("%." + digits + "g").constData());
    }

    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputData(surface);
    normals->SplittingOff();
    normals->ConsistencyOff();
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputConnection(normals->GetOutputPort());
    mapper->SetScalarVisibility(map);
    m_surface->SetMapper(mapper);

    m_surface->SetTexture(nullptr);
    if (photograph) {
        // Under a map the photograph is paler, so that a dark speckle still
        // shows the color it lies in.
        const double floor = map ? 110.0 : 0.0;
        const double scale = (255.0 - floor) / std::max(1e-9, m_high - m_low);
        vtkNew<vtkImageShiftScale> bytes;
        bytes->SetInputData(m_photograph);
        bytes->SetScale(scale);
        bytes->SetShift(floor / scale - m_low);
        bytes->SetOutputScalarTypeToUnsignedChar();
        bytes->ClampOverflowOn();
        bytes->Update();
        vtkNew<vtkTexture> texture;
        texture->SetInputData(bytes->GetOutput());
        texture->InterpolateOn();
        texture->MipmapOn();
        texture->SetColorModeToDirectScalars();
        m_surface->SetTexture(texture);
    }

    m_renderer->AddActor(m_surface);
    // A nearly flat specimen still gets an axis long enough for its labels to
    // stand apart. Only the axis is longer; the surface is not touched.
    double bounds[6];
    points->GetBounds(bounds);
    const double longest = std::max({bounds[1] - bounds[0], bounds[3] - bounds[2], bounds[5] - bounds[4]});
    for (int axis = 0; axis < 3; axis++) {
        double *ends = bounds + 2 * axis;
        const double missing = 0.4 * longest - (ends[1] - ends[0]);
        if (missing > 0) {
            ends[0] -= missing / 2;
            ends[1] += missing / 2;
        }
    }
    m_axes->SetBounds(bounds);
    m_renderer->AddActor(m_axes);
    if (map)
        m_renderer->AddViewProp(m_scale);

    if (!m_looking) {
        lookFrom(Side::Front);
        // A little to one side: from straight ahead, any surface looks flat.
        m_renderer->GetActiveCamera()->Azimuth(-30.0);
        m_renderer->GetActiveCamera()->Elevation(20.0);
        m_renderer->ResetCamera();
    }
    m_renderer->ResetCameraClippingRange();
    m_view->renderWindow()->Render();
}

void SurfaceWindow::lookFrom(Side side)
{
    // x along the specimen, y up it, z toward the cameras.
    vtkCamera *camera = m_renderer->GetActiveCamera();
    camera->SetFocalPoint(0, 0, 0);
    camera->SetViewUp(0, 1, 0);
    switch (side) {
    case Side::Front:
        camera->SetPosition(0, 0, 1);
        break;
    case Side::Side:
        camera->SetPosition(1, 0, 0);
        break;
    case Side::Above:
        camera->SetPosition(0, 1, 0);
        camera->SetViewUp(0, 0, -1);
        break;
    }
    m_looking = true;
    m_renderer->ResetCamera();
    m_view->renderWindow()->Render();
}
