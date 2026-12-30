#pragma once

#include "core/ImageRecord.h"
#include "core/Marks.h"
#include "core/MarkAgainstMap.h"
#include "core/MarkStrain.h"
#include "core/StereoMarks.h"

#include <vtkSmartPointer.h>

#include <QHash>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class ColorScale;
class MarkView;
class vtkLookupTable;
class QCheckBox;
class NoteLabel;
class QScrollArea;
class QComboBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QThread;

// A project measured with two cameras, as this window needs it.
struct MarkCameras
{
    bool on = false;
    QString problem;            // why nothing can be measured with them yet
    StereoCalibration calibration;
    ImageRecord reference;      // the right camera's
    QStringList targets;        // the right photograph of each left target; empty where there is none

    bool operator==(const MarkCameras &other) const;
};

// Analysis > Follow Separate Marks: dots, code markers and islands of pattern on
// the reference, and the same ones in every target.
//
// The photographs are the project's, never opened here, and the curves are drawn in
// the Plot panel, where the frames' times and forces already are.
//
// ⚑ WHAT IS ON SCREEN WAS FOUND WITH THE MARKS ON SCREEN. A mark added, taken away or
// said to stand still, or another photograph, takes the result off.
class MarksWindow : public QWidget
{
    Q_OBJECT

public:
    explicit MarksWindow(QWidget *parent = nullptr);
    ~MarksWindow() override;

    // The project's photographs, whenever they may have changed.
    void setPhotographs(const ImageRecord &reference, const QStringList &targets);
    // Before setPhotographs(), when both change.
    void setCameras(const MarkCameras &cameras);
    void setFrameTimes(const FrameTimes &times, const FrameForces &forces);
    void setMarks(const QVector<Mark> &marks, const QVector<MarkGauge> &gauges);     // from a project

    const QVector<Mark> &marks() const { return m_marks; }
    const QVector<MarkGauge> &gauges() const { return m_gauges; }
    const QVector<MarkFrame> &frames() const { return m_frames; }
    const std::optional<MarkPairs> &pairs() const { return m_pairs; }     // with two cameras, after a run
    bool isBusy() const { return m_worker != nullptr; }

    // Every curve there is to draw: the lengths first, then each mark's movement.
    QVector<Series> curves() const;
    void save(const QString &path);
    // The strain between the marks, after a run.
    const MarkTriangles &triangles() const { return m_triangles; }
    const QVector<QVector<MarkStrain>> &strains() const { return m_strains; }
    void saveStrain(const QString &path);
    // The full maps measured in the main window, by the photograph each is of, whenever they change.
    void setMaps(const QHash<QString, CorrelationResult> &maps);
    const MapStrains &mapStrains() const { return m_mapStrains; }

signals:
    void said(const QString &sentence);
    void curvesChanged();
    void finished();

protected:
    void showEvent(QShowEvent *) override;

private:
    void work(const QString &stage, std::function<void()> inBackground, std::function<void()> then);
    void withReference(std::function<void()> then);     // opened on first need
    void find();
    void clicked(QPointF pixel, int mark, bool more);
    void removeChosen();
    void addLength();
    void follow();
    void dropResult();
    void showStrain();
    void holdAgainstMaps();
    void bringReport();
    void scrollToReport();
    void write(const QString &path, const QString &text, const QString &what);
    void fill();            // table, lengths and buttons from what is held
    void showPhotograph();
    void updateButtons();
    void tell(const QString &sentence);
    QVector<int> chosen() const;

    ImageRecord m_reference;
    QStringList m_targets;
    std::optional<MarkPhoto> m_referencePhoto;
    MarkCameras m_cameras;
    std::optional<MarkPairs> m_pairs;
    QVector<Mark> m_marks;
    QVector<MarkGauge> m_gauges;
    QVector<MarkFrame> m_frames;
    MarkTriangles m_triangles;
    QVector<QVector<MarkStrain>> m_strains;     // for each frame, of each triangle
    QHash<QString, CorrelationResult> m_maps;
    MapStrains m_mapStrains;
    QString m_found;        // the report without what the maps say
    FrameTimes m_times;
    FrameForces m_forces;
    QThread *m_worker = nullptr;
    std::atomic<bool> m_stop{false};
    int m_generation = 0;   // of photographs and marks: what was read of others is dropped
    bool m_filling = false;

    NoteLabel *m_intro = nullptr;
    QPushButton *m_find = nullptr, *m_add = nullptr, *m_remove = nullptr, *m_length = nullptr, *m_dropLength = nullptr;
    QSpinBox *m_patch = nullptr;
    QTableWidget *m_table = nullptr;
    QListWidget *m_lengths = nullptr;
    QPushButton *m_follow = nullptr, *m_stopButton = nullptr, *m_save = nullptr;
    QScrollArea *m_column = nullptr;
    bool m_bringing = false;
    NoteLabel *m_note = nullptr, *m_report = nullptr, *m_stillNote = nullptr;
    QLabel *m_stage = nullptr;
    QProgressBar *m_progress = nullptr;
    QComboBox *m_shown = nullptr;
    QCheckBox *m_right = nullptr;       // the right camera's photograph instead
    QComboBox *m_map = nullptr;
    QCheckBox *m_lessMap = nullptr;     // the difference instead
    QPushButton *m_saveStrain = nullptr;
    vtkSmartPointer<vtkLookupTable> m_colors;
    ColorScale *m_scale = nullptr;
    MarkView *m_view = nullptr;
};
