#pragma once

#include "core/VolumeSeries.h"

#include <QWidget>

#include <vtkSmartPointer.h>

#include <atomic>
#include <functional>

class ColorScale;
class NoteLabel;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableWidget;
class QThread;
class QTimer;
class SliceView;
class vtkLookupTable;

// Analysis > Measure Inside a Specimen: CT volumes in, movement and strain of the
// material's interior out, looked at in three slices. Two scans, or a series, each
// against the first; what is shown belongs to the scan chosen in the list.
//
// Apart from the workspace, because nothing in there has a third direction: a
// region, a photograph, a frame time.
//
// ⚑ THE MAP ON SCREEN ALWAYS BELONGS TO THE VOLUMES ON SCREEN. Another volume, or one
// more or fewer, takes it away. Settings changed after a run do not, and the report and
// the file state the ones the run used; nor do times and forces, which change nothing
// that is measured.
//
// ⚑ One later scan is in memory at a time, so a run reads the files again, and refuses
// one that is no longer the file it was.
class VolumeWindow : public QWidget
{
    Q_OBJECT

public:
    explicit VolumeWindow(QWidget *parent = nullptr);
    ~VolumeWindow() override;

    // What the buttons do once files have been chosen.
    void openReference(const QStringList &files);
    void addScans(const QStringList &files);
    void removeScan();                      // the chosen one
    void choose(int scan);                  // -1 is the reference
    void save(const QString &path);

    bool isBusy() const { return m_worker != nullptr; }
    // Finding what the specimen is, which leaves the window usable but for a run.
    bool isFinding() const;
    void setMaterialFile(const QStringList &files);
    const VolumeResult &result() const { return m_result; }     // of the chosen scan
    const QVector<VolumeResult> &results() const { return m_results; }
    const QVector<VolumeScan> &scans() const { return m_scans; }

    // For a project. The files are read again, the reference at once.
    VolumeSession session() const;
    void setSession(const VolumeSession &session);

    // For the Plot panel, with when and under what force.
    QVector<Series> curves() const { return volumeCurves(m_results, m_place); }
    FrameTimes times() const { return volumeTimes(m_first, m_scans); }
    FrameForces forces() const { return volumeForces(m_first, m_scans); }
    VolumeSettings settings() const;
    void goTo(std::array<int, 3> place);

signals:
    void said(const QString &sentence);     // for the log
    void finished();                        // the work in the background
    void curvesChanged();

private:
    void ask(bool reference);
    void fillScans();
    void cellChanged(int row, int column);
    double timeUnit() const;
    // `why` said where it is no longer the file that was added
    static Volume readAgain(const VolumeRecord &known, QString *why);
    void measure();
    void work(std::function<void()> inBackground, std::function<void()> then);
    void setBox(const VolumeBox &box);
    void dropResult();
    void fillChannels();
    QString report() const;
    bool anythingFound() const;
    void describe();        // what is open, and what a run would be
    void chooseMaterialFile();
    void fillMarks(const std::vector<VolumeMark> &marks, int chosen);
    void materialChanged();     // shows what is chosen, and finds it a moment later
    void findTheMaterial();
    void setMaterial(const VolumeMaterial &material);
    void setGround(const QVector<VolumeBox> &ground);
    void setLandmarks(const QVector<VolumeLandmark> &landmarks);
    void landmarkEdited(int row, int column);
    VolumeMaterial material() const;
    void showVolumes();
    void showMap();
    void readOut();
    void updateButtons();
    VolumeChannelInfo channel() const;

    Volume m_reference, m_target;           // m_target is the scan m_loaded
    VolumeScan m_first;
    QVector<VolumeScan> m_scans;
    int m_loaded = -1, m_chosen = -1;
    QVector<VolumeResult> m_results;
    VolumeResult m_result;                  // m_results at m_chosen
    std::array<double, 3> m_average{};
    std::array<int, 3> m_place{};
    QThread *m_worker = nullptr;
    QTimer *m_soon = nullptr;
    QThread *m_finder = nullptr;
    QTimer *m_findSoon = nullptr;
    int m_materialAsked = 0;                // a finding older than this says nothing any more
    std::shared_ptr<const MaterialMask> m_material;     // of the reference, as chosen now
    QString m_materialTrouble;
    VolumeRecord m_materialFile;
    std::atomic<bool> m_stop{false};
    bool m_filling = false;
    QString m_lastChannel;

    QPushButton *m_openReference = nullptr, *m_addScans = nullptr, *m_remove = nullptr;
    QTableWidget *m_list = nullptr;
    QComboBox *m_timeUnit = nullptr;
    NoteLabel *m_referenceNote = nullptr, *m_targetNote = nullptr;
    QWidget *m_choices = nullptr;       // every setting, for greying at once
    QSpinBox *m_radius = nullptr, *m_step = nullptr;
    QDoubleSpinBox *m_least = nullptr;
    QCheckBox *m_again = nullptr, *m_through = nullptr, *m_leaveChanged = nullptr, *m_ownSide = nullptr, *m_strain = nullptr, *m_card = nullptr;
    QSpinBox *m_strainRadius = nullptr;
    QComboBox *m_strainForm = nullptr;
    std::array<QSpinBox *, 3> m_from{}, m_to{};
    QPushButton *m_drawBox = nullptr, *m_whole = nullptr, *m_addGround = nullptr, *m_noGround = nullptr;
    NoteLabel *m_groundNote = nullptr;
    QVector<VolumeBox> m_ground;
    QComboBox *m_rule = nullptr;
    QWidget *m_grayRow = nullptr;
    QDoubleSpinBox *m_grayFrom = nullptr, *m_grayTo = nullptr;
    QSpinBox *m_pores = nullptr;
    QPushButton *m_materialOpen = nullptr;
    QComboBox *m_mark = nullptr;            // which value in the marking file
    NoteLabel *m_materialNote = nullptr;
    QFormLayout *m_form = nullptr;
    QDoubleSpinBox *m_voxel = nullptr;
    QVector<VolumeLandmark> m_landmarks;    // in the reference; no part of the measurement
    QTableWidget *m_landmarkList = nullptr;
    QPushButton *m_addLandmark = nullptr, *m_removeLandmark = nullptr;
    NoteLabel *m_landmarkNote = nullptr;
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
