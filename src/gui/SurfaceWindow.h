#pragma once

#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/SurfaceShape.h"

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

    // The left reference photograph, laid over the surface.
    void setPhotograph(const QString &path);
    void showFrame(const CorrelationResult &result, FieldChannel channel, const QString &name);
    void clear();

    const SurfaceShape &shape() const { return m_shape; }
    vtkRenderer *renderer() const { return m_renderer; }
    FieldChannel channel() const { return m_channel; }

private:
    enum class Side { Front, Side, Above };
    void lookFrom(Side side);
    void redraw();

    CorrelationResult m_result;
    FieldChannel m_channel = FieldChannel::Movement;
    QString m_photographPath;
    vtkSmartPointer<vtkImageData> m_photograph;
    double m_low = 0.0, m_high = 1.0;
    SurfaceShape m_shape;
    bool m_looking = false;     // a view was chosen, and a new frame keeps it

    QLabel *m_heading = nullptr;
    NoteLabel *m_note = nullptr;
    QCheckBox *m_map = nullptr;
    QCheckBox *m_photo = nullptr;
    QDoubleSpinBox *m_exaggeration = nullptr;
    QVTKOpenGLNativeWidget *m_view = nullptr;

    vtkSmartPointer<vtkRenderer> m_renderer;
    vtkSmartPointer<vtkActor> m_surface;
    vtkSmartPointer<vtkCubeAxesActor> m_axes;
    vtkSmartPointer<vtkScalarBarActor> m_scale;
    vtkSmartPointer<vtkLookupTable> m_colors;
};
