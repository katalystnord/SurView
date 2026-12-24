#pragma once

#include "core/Correlation.h"

#include <QImage>
#include <QWidget>

class NoteLabel;
class QCheckBox;
class QLabel;
class QPushButton;
class QTimer;

// One picture, fitted to its space; the wheel zooms at the pointer, dragging
// moves it, a double click fits it again. Both photographs share the view, or
// flipping would show the view changing and not the specimen.
class FlipPicture : public QWidget
{
    Q_OBJECT

public:
    explicit FlipPicture(QWidget *parent = nullptr);
    void setPicture(const QImage &picture);
    void fit();
    // The rectangle of the picture on screen, in picture pixels.
    QRectF view() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    double scale() const;
    QPointF origin() const;

    QImage m_picture;
    double m_zoom = 1.0;         // 1 is fitted
    QPointF m_center;            // of the picture, in its pixels
    QPointF m_dragFrom;
};

// The reference and the target of the frame on screen, in the same place, one at
// a time: the eye finds a crack that grew far sooner by flipping than by looking
// from one to the other. Across sessions the target is lined up first.
class FlipWindow : public QWidget
{
    Q_OBJECT

public:
    explicit FlipWindow(QWidget *parent = nullptr);

    void showPair(const QString &reference, const QString &target, const QString &name,
                  const SessionAlignmentRecord &alignment);
    void clear();
    bool showsTarget() const { return m_onTarget; }
    const QImage &picture() const { return m_onTarget ? m_target : m_reference; }

private:
    void flip();
    void redraw();

    QString m_referencePath, m_targetPath, m_name;
    SessionAlignmentRecord m_alignment;
    QImage m_reference, m_target;
    bool m_onTarget = false;

    QLabel *m_heading = nullptr;
    NoteLabel *m_note = nullptr;
    FlipPicture *m_view = nullptr;
    QPushButton *m_flip = nullptr;
    QCheckBox *m_keep = nullptr;
    QTimer *m_timer = nullptr;
};
