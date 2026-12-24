#pragma once

#include "core/VolumeCorrelation.h"

#include <QWidget>

#include <vtkSmartPointer.h>

#include <atomic>
#include <functional>

class ColorScale;
class NoteLabel;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QThread;
class SliceView;
class vtkLookupTable;

// Analysis > Measure Inside a Specimen: two CT volumes in, movement and strain of
// the material's interior out, looked at in three slices.
//
// Apart from the workspace, because nothing in there has a third direction: a
// region, a photograph, a frame time.
//
// ⚑ THE MAP ON SCREEN ALWAYS BELONGS TO THE VOLUMES ON SCREEN. Another volume
// takes it away. Settings changed after a run do not, and the report and the file
// state the ones the run used.
class VolumeWindow : public QWidget
{
    Q_OBJECT

public:
    explicit VolumeWindow(QWidget *parent = nullptr);
    ~VolumeWindow() override;

    // What the buttons do once files have been chosen.
    void openReference(const QStringList &files);
    void openTarget(const QStringList &files);
    void save(const QString &path);

    bool isBusy() const { return m_worker != nullptr; }
    const VolumeResult &result() const { return m_result; }
    VolumeSettings settings() const;
    void goTo(std::array<int, 3> place);

signals:
    void said(const QString &sentence);     // for the log
    void finished();                        // the work in the background

private:
    void ask(bool reference);
    void open(const QStringList &files, bool reference);
    void measure();
    void work(std::function<void()> inBackground, std::function<void()> then);
    void setBox(const VolumeBox &box);
    void dropResult();
    void describe();        // what is open, and what a run would be
    void showVolumes();
    void showMap();
    void readOut();
    void updateButtons();
    VolumeChannelInfo channel() const;

    Volume m_reference, m_target;
    VolumeResult m_result;
    std::array<double, 3> m_average{};
    std::array<int, 3> m_place{};
    QThread *m_worker = nullptr;
    std::atomic<bool> m_stop{false};
    bool m_filling = false;

    QPushButton *m_openReference = nullptr, *m_openTarget = nullptr;
    NoteLabel *m_referenceNote = nullptr, *m_targetNote = nullptr;
    QWidget *m_choices = nullptr;       // every setting, for greying at once
    QSpinBox *m_radius = nullptr, *m_step = nullptr;
    QDoubleSpinBox *m_least = nullptr;
    QCheckBox *m_again = nullptr, *m_strain = nullptr;
    QSpinBox *m_strainRadius = nullptr;
    QComboBox *m_strainForm = nullptr;
    std::array<QSpinBox *, 3> m_from{}, m_to{};
    QPushButton *m_drawBox = nullptr, *m_whole = nullptr;
    QDoubleSpinBox *m_voxel = nullptr;
    NoteLabel *m_plan = nullptr;
    QPushButton *m_measure = nullptr, *m_stopButton = nullptr, *m_save = nullptr;
    QLabel *m_stage = nullptr;
    QProgressBar *m_progress = nullptr;
    NoteLabel *m_report = nullptr;

    QComboBox *m_shown = nullptr, *m_channel = nullptr;
    QCheckBox *m_leaveOut = nullptr;
    NoteLabel *m_channelNote = nullptr;
    std::array<SliceView *, 3> m_views{};
    std::array<QSlider *, 3> m_sliders{};       // by axis
    ColorScale *m_scale = nullptr;
    NoteLabel *m_readout = nullptr;
    vtkSmartPointer<vtkLookupTable> m_table;
};
