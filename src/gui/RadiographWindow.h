#pragma once

#include "core/RadiographSeries.h"

#include <QWidget>

#include <atomic>
#include <functional>

class NoteLabel;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QThread;

// How much each piece of the specimen stretched at one visit, the first slice on top. One scale for all visits.
class StretchView : public QWidget
{
    Q_OBJECT

public:
    explicit StretchView(QWidget *parent = nullptr);
    void show(const RadiographReading &reading, int slices, double least, double most);
    void clear();
    // Where a slice lies in this widget, for tests that look at the picture.
    double rowOf(double slice) const;
    double columnOf(double strain) const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    RadiographReading m_reading;
    QVector<StretchPiece> m_pieces;
    int m_slices = 0;
    double m_least = 0, m_most = 0;
};

// Analysis > Strain from Two Radiographs: one scan and the radiographs it was made from, then two radiographs of
// each later visit. For long tests in a CT scanner. Everything measured is in core/RadiographSeries.h.
//
// ⚑ What is on screen always belongs to the files and settings on screen: anything changed that is measured with takes
// the strain away. Times and forces are not.
class RadiographWindow : public QWidget
{
    Q_OBJECT

public:
    explicit RadiographWindow(QWidget *parent = nullptr);
    ~RadiographWindow() override;

    // What the buttons do once files have been chosen.
    void openScan(const QStringList &files);
    void openOwn(const QString &file);
    void addVisits(const QStringList &files);
    void removeVisit();                     // the chosen one
    void save(const QString &path);

    bool isBusy() const { return m_worker != nullptr; }
    const RadiographSeriesResult &result() const { return m_result; }
    const QVector<RadiographPair> &visits() const { return m_visits; }

    // For a project. The files are read again.
    RadiographSession session() const;
    void setSession(const RadiographSession &session);

    // For the Plot panel.
    QVector<Series> curves() const;
    FrameTimes times() const { return radiographTimes(m_visits); }
    FrameForces forces() const { return radiographForces(m_visits); }

signals:
    void said(const QString &sentence);
    void finished();                        // the work in the background
    void curvesChanged();

private:
    RadiographSeriesSettings settings() const;
    void work(const QString &stage, std::function<void()> inBackground, std::function<void()> then);
    void readScan(const QStringList &files, const QString &knownHash);
    void measure();
    void dropResult();
    void fill();
    void cellChanged(int row, int column);
    void describe();
    void showChosen();
    double timeUnit() const;

    Volume m_scan;
    VolumeRecord m_record;                  // of the scan, also when its file is away
    QString m_scanTrouble;
    RadiographOwn m_own;
    QVector<RadiographPair> m_visits;
    RadiographSeriesResult m_result;
    int m_chosen = -1;
    bool m_filling = false;
    QThread *m_worker = nullptr;
    std::atomic<bool> m_stop{false};

    QPushButton *m_openScan = nullptr, *m_openOwn = nullptr, *m_add = nullptr, *m_remove = nullptr;
    NoteLabel *m_scanNote = nullptr, *m_ownNote = nullptr, *m_visitNote = nullptr, *m_plan = nullptr, *m_report = nullptr;
    QTableWidget *m_list = nullptr, *m_heights = nullptr;
    QComboBox *m_timeUnit = nullptr;
    QWidget *m_choices = nullptr;
    QDoubleSpinBox *m_voxel = nullptr;
    QSpinBox *m_nodes = nullptr, *m_from = nullptr, *m_to = nullptr;
    QPushButton *m_measure = nullptr, *m_stopButton = nullptr, *m_save = nullptr;
    QLabel *m_stage = nullptr, *m_shownName = nullptr;
    QProgressBar *m_progress = nullptr;
    StretchView *m_view = nullptr;
};
