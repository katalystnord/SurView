#pragma once

#include "gui/Figure.h"

#include <QDialog>

class NoteLabel;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;

// The map on screen made ready for an article, with the picture as it will come out beside the settings.
//
// It follows the main window's frame, map, colors and scale, as the other windows do, so a series of pictures is
// made by going from frame to frame. How they look stays from one to the next, and to the next day.
class FigureWindow : public QDialog
{
    Q_OBJECT

public:
    explicit FigureWindow(QWidget *parent = nullptr);

    void show(const FigureContent &content, const QString &frame);
    using QWidget::show;

    FigureLook look() const;
    void setLook(const FigureLook &look);
    bool saveTo(const QString &path);

signals:
    void said(const QString &what);
    // Come back to, after which the main window may be zoomed elsewhere.
    void returnedTo();

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;

private:
    void redraw();
    void askWhere();

    FigureContent m_content;
    QDoubleSpinBox *m_width = nullptr;
    QDoubleSpinBox *m_letters = nullptr;
    QComboBox *m_resolution = nullptr;
    QComboBox *m_bar = nullptr;
    QComboBox *m_part = nullptr;
    QSpinBox *m_cover = nullptr;
    QCheckBox *m_photograph = nullptr;
    QCheckBox *m_smooth = nullptr;
    QCheckBox *m_lengthBar = nullptr;
    QLabel *m_heading = nullptr;
    QLabel *m_preview = nullptr;
    NoteLabel *m_note = nullptr;
    QPushButton *m_save = nullptr;
};

// Off until the application says so: a test must not read or write the user's own.
void rememberFigureLook();
