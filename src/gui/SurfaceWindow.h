#pragma once

#include "gui/FieldColours.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/SurfaceShape.h"

#include <QMap>
#include <QWidget>

#include <vtkSmartPointer.h>

class NoteLabel;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QVTKOpenGLNativeWidget;
class vtkActor;
class vtkCubeAxesActor;
class vtkImageData;
class vtkLookupTable;
class vtkRenderer;
class vtkScalarBarActor;

// The surface two cameras measured, to be turned and looked at from any side.
//
// ⚑ A SHADED SOLID, the photograph on it, seen in perspective, with axes in mm.
// Those four belong to a shape that was measured, and no other picture in
// SurView may have them (ROADMAP.md, "One visual language").
//
// It follows the main window: the same frame and the same map, so there is one
// control for each. The flat map stays where it was, and is the one to read
// values from: light and photograph darken the colors here.
class SurfaceWindow : public QWidget
{
    Q_OBJECT

public:
    explicit SurfaceWindow(QWidget *parent = nullptr);

    // One, or for a specimen measured from all round, one for each side.
    struct Side
    {
        CorrelationResult result;
        QString photograph;     // its reference photograph, laid over the surface
    };
    void showFrame(const QVector<Side> &sides, FieldChannel channel, const QString &name, const MapScale &scale = {});
    void clear();

    int sides() const { return int(m_sides.size()); }
    SurfaceShape shape(int side = 0) const { return m_shapes.value(side); }
    vtkRenderer *renderer() const { return m_renderer; }
    FieldChannel channel() const { return m_channel; }

private:
    enum class View { Front, Side, Above };
    void lookFrom(View view);
    void fit();
    void redraw();

    struct Photograph
    {
        vtkSmartPointer<vtkImageData> pixels;
        double low = 0.0, high = 1.0;
    };
    vtkSmartPointer<vtkActor> actorOf(int side, bool map, bool photograph) const;

    QVector<Side> m_sides;
    QMap<QString, Photograph> m_photographs;    // of the sides shown, read once
    MapScale m_onScale;
    FieldChannel m_channel = FieldChannel::Movement;
    QVector<SurfaceShape> m_shapes;
    bool m_looking = false;     // a view was chosen, and a new frame keeps it

    QLabel *m_heading = nullptr;
    NoteLabel *m_note = nullptr;
    QCheckBox *m_map = nullptr;
    QCheckBox *m_photo = nullptr;
    QDoubleSpinBox *m_exaggeration = nullptr;
    QVTKOpenGLNativeWidget *m_view = nullptr;

    vtkSmartPointer<vtkRenderer> m_renderer;
    vtkSmartPointer<vtkCubeAxesActor> m_axes;
    vtkSmartPointer<vtkScalarBarActor> m_scale;
    vtkSmartPointer<vtkLookupTable> m_colors;
};
