#pragma once

#include "core/MarkStrain.h"

#include <QImage>
#include <QWidget>

#include <functional>

// A photograph with the marks on it. The wheel enlarges about the pointer and the
// right button moves the picture.
class MarkView : public QWidget
{
    Q_OBJECT

public:
    explicit MarkView(QWidget *parent = nullptr);

    void setPicture(const QImage &picture);     // a new size shows all of it again
    // `frame` is the photograph shown, or null for the reference itself.
    void setMarks(const QVector<Mark> &marks, const MarkFrame *frame, const QVector<MarkGauge> &gauges, const QVector<int> &chosen);

    // Colors the triangles between the marks, where they are in the photograph shown; empty takes them away.
    // One without a value is not drawn.
    void setTriangles(const QVector<MarkTriangle> &triangles, const QVector<double> &values, std::function<QRgb(double)> colors);

    QPointF toWidget(QPointF pixel) const;
    QPointF toPixel(QPointF at) const;
    // What is drawn, for the tests and for what the pointer is over.
    int markNear(QPointF widget) const;
    QSize sizeHint() const override { return {720, 560}; }

signals:
    void clicked(QPointF pixel, int mark, bool more);   // more: with Ctrl held

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    double scale() const;
    bool placeOf(int mark, QPointF *at) const;

    QImage m_picture;
    QVector<Mark> m_marks;
    QVector<MarkReading> m_readings;    // empty on the reference
    bool m_reference = true;
    QVector<MarkGauge> m_gauges;
    QVector<int> m_chosen;
    QVector<MarkTriangle> m_triangles;
    QVector<double> m_values;
    std::function<QRgb(double)> m_colors;
    double m_zoom = 1.0;
    QPointF m_middle;       // the pixel in the middle of the widget
    QPointF m_grabbed;
};
