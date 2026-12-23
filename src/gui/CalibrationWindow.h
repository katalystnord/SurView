#pragma once

#include "core/StereoCalibration.h"

#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>

class DotPicture;
class NoteLabel;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;

// Analysis > Calibrate Two Cameras: from photographs of a board to two cameras
// known well enough to measure with.
//
// ⚑ THE PROGRAM POINTS AND THE USER DECIDES. The photograph that agrees least
// with the others is named, with the numbers that say so, and stays in until
// it is unticked. A calibration that quietly drops what does not fit always
// looks good.
//
// ⚑ AND THE NUMBERS SHOWN ALWAYS BELONG TO WHAT IS TICKED. Whatever is changed
// after a calibration takes its result off the screen and out of reach of
// Save, because cameras printed beside a list that did not make them read
// exactly like cameras that it did.
class CalibrationWindow : public QWidget
{
    Q_OBJECT

public:
    explicit CalibrationWindow(QWidget *parent = nullptr);
    ~CalibrationWindow() override;

    // What the buttons do once a file has been chosen.
    void openBoard(const QString &path);
    void addPhotos(const QStringList &left, const QStringList &right);
    // Photographs that are only measured, by cameras that never saw them: is a
    // calibration made before still true?
    void checkWith(const QStringList &left, const QStringList &right);
    void openCalibration(const QString &path);
    void saveCalibration(const QString &path);

    bool isBusy() const { return m_worker != nullptr; }
    // The one on screen; not valid when there is none.
    const StereoCalibration &calibration() const { return m_result; }

signals:
    void said(const QString &sentence);     // for the log
    void finished();                        // the work in the background

private:
    void add(const QStringList &left, const QStringList &right, bool onlyCheck);
    void askForPhotos(bool onlyCheck);
    void setBoard(const CalibrationBoard &board);
    void calibrate();
    void dropResult();
    void work(std::function<void()> inBackground, std::function<void()> then);
    void fillPhotos();
    void showSelected();
    void showResult();
    void updateButtons();
    void say(const QString &sentence);

    CalibrationBoard m_board;
    std::shared_ptr<StereoCalibrator> m_calibrator;     // the worker's while busy
    QVector<StereoPhoto> m_photos;                      // as last seen, for the screen
    StereoCalibration m_result;
    QThread *m_worker = nullptr;
    std::atomic<bool> m_stop{false};
    bool m_filling = false;
    int m_newFrom = -1;     // the first photograph of the latest check, or none

    NoteLabel *m_boardNote = nullptr;
    QWidget *m_lengths = nullptr;
    QDoubleSpinBox *m_lengthX = nullptr;
    QDoubleSpinBox *m_lengthY = nullptr;
    QTreeWidget *m_list = nullptr;
    NoteLabel *m_photoNote = nullptr;
    QPushButton *m_openBoard = nullptr;
    QPushButton *m_addPhotos = nullptr;
    QPushButton *m_calibrate = nullptr;
    QPushButton *m_check = nullptr;
    QPushButton *m_stopButton = nullptr;
    QPushButton *m_open = nullptr;
    QPushButton *m_save = nullptr;
    QProgressBar *m_progress = nullptr;
    QTreeWidget *m_numbers = nullptr;
    NoteLabel *m_summary = nullptr;
    QCheckBox *m_coverage = nullptr;
    DotPicture *m_leftPicture = nullptr;
    DotPicture *m_rightPicture = nullptr;
};
