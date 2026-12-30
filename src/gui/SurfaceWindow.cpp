#include "gui/SurfaceWindow.h"
#include "gui/Look.h"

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
#include <vtkBoundingBox.h>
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
    m_photo->setToolTip(tr("Lay the reference photograph over the surface"));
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
    const struct { QString text; View view; } views[] = {
        {tr("Front"), View::Front}, {tr("Side"), View::Side}, {tr("Top"), View::Above}};
    for (const auto &one : views) {
        auto *button = new QPushButton(one.text);
        connect(button, &QPushButton::clicked, this, [this, view = one.view] { lookFrom(view); });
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

    groundOf(m_renderer);
    m_renderer->GetActiveCamera()->ParallelProjectionOff();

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
    styleScale(m_scale, 13);

    connect(m_map, &QCheckBox::toggled, this, &SurfaceWindow::redraw);
    connect(m_photo, &QCheckBox::toggled, this, &SurfaceWindow::redraw);
    connect(m_exaggeration, &QDoubleSpinBox::valueChanged, this, &SurfaceWindow::redraw);
}

void SurfaceWindow::showFrame(const QVector<Side> &sides, FieldChannel channel, const QString &name, const MapScale &scale)
{
    // The main window says what is on screen far more often than it changes,
    // and a copied result shares its points until one of the two is altered.
    const bool same = std::equal(sides.cbegin(), sides.cend(), m_sides.cbegin(), m_sides.cend(), [](const Side &a, const Side &b) {
        return a.photograph == b.photograph && a.result.points.constData() == b.result.points.constData();
    });
    if (same && !m_shapes.isEmpty() && m_channel == channel && m_onScale == scale && m_heading->text() == name)
        return;
    m_sides = sides;
    m_channel = channel;
    m_onScale = scale;
    m_heading->setText(name);
    QMap<QString, Photograph> photographs;
    for (const Side &side : sides) {
        Photograph one = m_photographs.value(side.photograph);
        if (!one.pixels) {
            ImageRecord record;
            one.pixels = decodeImage(side.photograph, record);
            one.low = record.dataMin;
            one.high = record.dataMax;
        }
        photographs.insert(side.photograph, one);
    }
    m_photographs = photographs;
    redraw();
}

void SurfaceWindow::clear()
{
    m_heading->clear();
    Side none;
    none.result.twoCameras.used = true;
    m_sides = {none};
    m_looking = false;
    redraw();
}

vtkSmartPointer<vtkActor> SurfaceWindow::actorOf(int side, bool map, bool withPhotograph) const
{
    const CorrelationResult &result = m_sides.at(side).result;
    const SurfaceShape &shape = m_shapes.at(side);
    const Photograph photo = m_photographs.value(m_sides.at(side).photograph);
    vtkNew<vtkPoints> points;
    points->SetDataTypeToDouble();
    for (const std::array<double, 3> &at : shape.at)
        points->InsertNextPoint(at.data());
    vtkNew<vtkCellArray> quads;
    for (const FieldMeshQuad &quad : shape.quads) {
        // The other way round than in the picture: y is up here, and a corner
        // order that turns left has its face toward the cameras.
        const vtkIdType corners[4] = {quad.a, quad.d, quad.c, quad.b};
        quads->InsertNextCell(4, corners);
    }
    vtkNew<vtkPolyData> surface;
    surface->SetPoints(points);
    surface->SetPolys(quads);

    const bool photograph = withPhotograph && photo.pixels;
    if (photograph) {
        const int *size = photo.pixels->GetDimensions();
        vtkNew<vtkFloatArray> where;
        where->SetName("photograph");
        where->SetNumberOfComponents(2);
        for (int source : shape.pointSource) {
            const CorrelationPoint &point = result.points.at(source);
            where->InsertNextTuple2((point.x + 0.5) / size[0], (point.y + 0.5) / size[1]);
        }
        surface->GetPointData()->SetTCoords(where);
    }
    if (map) {
        const QVector<float> laid = layoutField(result, m_channel);
        vtkNew<vtkUnsignedCharArray> colors;
        colors->SetNumberOfComponents(3);
        colors->SetName("colors");
        for (int source : shape.pointSource) {
            // Surface where the value is missing stays, in the gray of no data.
            const float value = laid.at(result.points.at(source).gridIndex);
            colors->InsertNextTypedTuple(m_colors->MapValue(std::isnan(value) ? std::nan("") : double(value)));
        }
        surface->GetPointData()->SetScalars(colors);
    }

    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputData(surface);
    normals->SplittingOff();
    normals->ConsistencyOff();
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputConnection(normals->GetOutputPort());
    mapper->SetScalarVisibility(map);
    vtkNew<vtkActor> actor;
    actor->SetMapper(mapper);
    // Shaded enough to show the shape, bright enough that a color keeps its hue.
    actor->GetProperty()->SetAmbient(0.45);
    actor->GetProperty()->SetDiffuse(0.6);
    actor->GetProperty()->SetSpecular(0.0);
    actor->GetProperty()->SetInterpolationToPhong();

    if (photograph) {
        // Under a map the photograph is paler, so that a dark speckle still
        // shows the color it lies in.
        const double floor = map ? 110.0 : 0.0;
        const double scale = (255.0 - floor) / std::max(1e-9, photo.high - photo.low);
        vtkNew<vtkImageShiftScale> bytes;
        bytes->SetInputData(photo.pixels);
        bytes->SetScale(scale);
        bytes->SetShift(floor / scale - photo.low);
        bytes->SetOutputScalarTypeToUnsignedChar();
        bytes->ClampOverflowOn();
        bytes->Update();
        vtkNew<vtkTexture> texture;
        texture->SetInputData(bytes->GetOutput());
        texture->InterpolateOn();
        texture->MipmapOn();
        texture->SetColorModeToDirectScalars();
        actor->SetTexture(texture);
    }
    return actor;
}

void SurfaceWindow::redraw()
{
    const double enlarged = m_exaggeration->value();
    QVector<CorrelationResult> results;
    for (const Side &side : m_sides)
        results.append(side.result);
    m_shapes = surfaceShapes(results, enlarged);
    m_note->setText(surfaceNote(results, m_shapes, enlarged));
    m_renderer->RemoveAllViewProps();
    if (std::all_of(m_shapes.cbegin(), m_shapes.cend(), [](const SurfaceShape &shape) { return shape.isEmpty(); })) {
        m_view->renderWindow()->Render();
        return;
    }

    // One scale for all sides, or two colors would mean the same and one color two things.
    double lowest = 0.0, highest = 0.0;
    bool map = false;
    for (const CorrelationResult &result : results) {
        double low = 0.0, high = 0.0;
        if (!m_map->isChecked() || !fieldColourRange(result, m_channel, low, high))
            continue;
        lowest = map ? std::min(lowest, low) : low;
        highest = map ? std::max(highest, high) : high;
        map = true;
    }
    if (map) {
        const double least = lowest, most = highest;
        if (m_onScale.given) {
            lowest = m_onScale.lowest;
            highest = m_onScale.highest;
        }
        if (highest <= lowest) {
            const double nudge = std::max(1e-6, std::abs(highest) * 1e-3);
            lowest -= nudge;
            highest += nudge;
        }
        const ColorMap &colors = colorMapOf(fieldChannelName(m_channel), fieldChannelIsMeasurement(m_channel));
        buildFieldColourTable(m_colors, colors, fieldChannelIsCentredOnZero(m_channel), fieldChannelIsFlag(m_channel), lowest, highest);
        if (!fieldChannelIsFlag(m_channel))
            markBeyondTheScale(m_colors, colors, least, most);
        const QString unit = fieldChannelUnit(m_channel);
        m_scale->SetTitle(qPrintable(unit.isEmpty() ? fieldChannelName(m_channel)
                                                    : tr("%1 (%2)").arg(fieldChannelName(m_channel), unit)));
        labelScale(m_scale, lowest, highest, fieldChannelIsFlag(m_channel));
    }

    vtkBoundingBox box;
    for (int side = 0; side < m_sides.size(); side++) {
        if (m_shapes.at(side).isEmpty())
            continue;
        const auto actor = actorOf(side, map, m_photo->isChecked());
        m_renderer->AddActor(actor);
        box.AddBounds(actor->GetBounds());
    }
    // A nearly flat specimen still gets an axis long enough for its labels to
    // stand apart. Only the axis is longer; the surface is not touched.
    double bounds[6];
    box.GetBounds(bounds);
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
        lookFrom(View::Front);
        // A little to one side: from straight ahead, any surface looks flat.
        m_renderer->GetActiveCamera()->Azimuth(-30.0);
        m_renderer->GetActiveCamera()->Elevation(20.0);
        fit();
    }
    m_renderer->ResetCameraClippingRange();
    m_view->renderWindow()->Render();
}

// ⚑ ResetCamera() fits the surface and its axes, but not the numbers and names, which stand outside
// them, keep their size on screen, and were cut off in a small window.
void SurfaceWindow::fit()
{
    m_renderer->ResetCamera();
    m_renderer->GetActiveCamera()->Dolly(0.8);
    m_renderer->ResetCameraClippingRange();
}

void SurfaceWindow::lookFrom(View view)
{
    // x along the specimen, y up it, z toward the cameras.
    vtkCamera *camera = m_renderer->GetActiveCamera();
    camera->SetFocalPoint(0, 0, 0);
    camera->SetViewUp(0, 1, 0);
    switch (view) {
    case View::Front:
        camera->SetPosition(0, 0, 1);
        break;
    case View::Side:
        camera->SetPosition(1, 0, 0);
        break;
    case View::Above:
        camera->SetPosition(0, 1, 0);
        camera->SetViewUp(0, 0, -1);
        break;
    }
    m_looking = true;
    fit();
    m_view->renderWindow()->Render();
}
