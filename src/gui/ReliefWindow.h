#pragma once

#include "gui/FieldColours.h"
#include "core/Correlation.h"
#include "core/Relief.h"

#include <QWidget>

#include <vtkSmartPointer.h>

#include <vector>

class NoteLabel;
class QDoubleSpinBox;
class QLabel;
class QVTKOpenGLNativeWidget;
class vtkActor;
class vtkLookupTable;
class vtkProp;
class vtkRenderer;
class vtkScalarBarActor;
class vtkTextActor;

// The strain map on screen as a relief, to be turned.
//
// ⚑ MUST NOT BE TAKEN FOR THE MEASURED SURFACE (David; gui/SurfaceWindow.h). That one is a
// shaded solid with the photograph on it, in perspective, with axes in mm. This is an
// unshaded lattice without a photograph, in parallel projection, on blue ground, and
// its third axis is in strain. How tall it is drawn stands in the picture itself, so that
// a picture of it passed on says so too.
//
// It follows the main window's frame and map, as that one does.
class ReliefWindow : public QWidget
{
    Q_OBJECT

public:
    explicit ReliefWindow(QWidget *parent = nullptr);

    void showFrame(const CorrelationResult &result, FieldChannel channel, const QString &name, const MapScale &scale = {});
    void clear();

    const Relief &relief() const { return m_relief; }
    vtkRenderer *renderer() const { return m_renderer; }
    double tallness() const;

private:
    void lookFromAbove();
    void lookAslant();
    void redraw();

    CorrelationResult m_result;
    MapScale m_onScale;
    FieldChannel m_channel = FieldChannel::DisplacementMagnitude;
    Relief m_relief;
    bool m_looking = false;     // a view was chosen, and a new frame keeps it
    bool m_fitted = false;      // so does how tall it is drawn, for as long as the map is the same

    QLabel *m_heading = nullptr;
    NoteLabel *m_note = nullptr;
    QDoubleSpinBox *m_tallness = nullptr;
    QVTKOpenGLNativeWidget *m_view = nullptr;

    vtkSmartPointer<vtkRenderer> m_renderer;
    vtkSmartPointer<vtkActor> m_lattice, m_between, m_zero;
    vtkSmartPointer<vtkScalarBarActor> m_scale;
    vtkSmartPointer<vtkLookupTable> m_colors;
    vtkSmartPointer<vtkTextActor> m_words;
    std::vector<vtkSmartPointer<vtkProp>> m_marks;      // the numbers on the axis of strain
};
