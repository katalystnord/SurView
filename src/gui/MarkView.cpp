#include "gui/MarkView.h"
#include "gui/Look.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
const QColor kFollowed(255, 176, 0);    // stands out on gray, also to the color blind
const QColor kStill(86, 180, 233);
}

MarkView::MarkView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(320, 240);
}

void MarkView::setPicture(const QImage &picture)
{
    if (picture.size() != m_picture.size()) {
        m_zoom = 1.0;
        m_middle = {0.5 * picture.width() - 0.5, 0.5 * picture.height() - 0.5};
    }
    m_picture = picture;
    update();
}

void MarkView::setMarks(const QVector<Mark> &marks, const MarkFrame *frame, const QVector<MarkGauge> &gauges, const QVector<int> &chosen)
{
    m_marks = marks;
    m_reference = !frame;
    m_readings = frame ? frame->readings : QVector<MarkReading>();
    m_gauges = gauges;
    m_chosen = chosen;
    update();
}

void MarkView::setTriangles(const QVector<MarkTriangle> &triangles, const QVector<double> &values, std::function<QRgb(double)> colors)
{
    m_triangles = triangles;
    m_values = values;
    m_colors = std::move(colors);
    update();
}

double MarkView::scale() const
{
    if (m_picture.isNull())
        return 1.0;
    return m_zoom * std::min(double(width()) / m_picture.width(), double(height()) / m_picture.height());
}

QPointF MarkView::toWidget(QPointF pixel) const
{
    return QPointF(0.5 * width(), 0.5 * height()) + (pixel - m_middle) * scale();
}

QPointF MarkView::toPixel(QPointF at) const
{
    return m_middle + (at - QPointF(0.5 * width(), 0.5 * height())) / scale();
}

bool MarkView::placeOf(int mark, QPointF *at) const
{
    if (m_reference) {
        *at = m_marks.at(mark).at;
        return true;
    }
    if (mark >= m_readings.size() || !m_readings.at(mark).found)
        return false;
    *at = m_readings.at(mark).at;
    return true;
}

int MarkView::markNear(QPointF widget) const
{
    int best = -1;
    double least = 1e9;
    for (int i = 0; i < m_marks.size(); i++) {
        QPointF at;
        if (!placeOf(i, &at))
            continue;
        const QPointF off = toWidget(at) - widget;
        const double d = std::hypot(off.x(), off.y());
        if (d < std::max(7.0, m_marks.at(i).radius * scale()) && d < least) {
            least = d;
            best = i;
        }
    }
    return best;
}

void MarkView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), graphite);
    if (m_picture.isNull())
        return;
    const double s = scale();
    p.setRenderHint(QPainter::SmoothPixmapTransform, s < 1);
    // a pixel's middle is where its number says, so the picture begins half before
    p.drawImage(QRectF(toWidget({-0.5, -0.5}), QSizeF(m_picture.size()) * s), m_picture);
    p.setRenderHint(QPainter::Antialiasing);

    for (int t = 0; t < m_triangles.size() && t < m_values.size() && m_colors; t++) {
        if (std::isnan(m_values.at(t)))
            continue;
        QPolygonF corners;
        for (int i : m_triangles.at(t))
            if (QPointF at; i < m_marks.size() && placeOf(i, &at))
                corners << toWidget(at);
        if (corners.size() != 3)
            continue;
        QColor color = QColor::fromRgb(m_colors(m_values.at(t)));
        color.setAlpha(190);        // the photograph stays to be seen
        p.setPen(QPen(QColor(0, 0, 0, 110), 1));
        p.setBrush(color);
        p.drawPolygon(corners);
    }
    p.setBrush(Qt::NoBrush);
    for (const MarkGauge &gauge : m_gauges) {
        QPointF a, b;
        if (!placeOf(gauge.a, &a) || !placeOf(gauge.b, &b))
            continue;
        p.setPen(QPen(QColor(0, 0, 0, 170), 3.5));
        p.drawLine(toWidget(a), toWidget(b));
        p.setPen(QPen(kFollowed, 1.5));
        p.drawLine(toWidget(a), toWidget(b));
    }
    for (int i = 0; i < m_marks.size(); i++) {
        QPointF at;
        if (!placeOf(i, &at))
            continue;
        const Mark &mark = m_marks.at(i);
        const QPointF c = toWidget(at);
        const double r = std::max(4.0, mark.radius * s + 2);
        const bool chosen = m_chosen.contains(i);
        const auto shape = [&] {
            if (mark.kind == Mark::Patch)
                p.drawRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r));
            else
                p.drawEllipse(c, r, r);
            p.drawLine(QPointF(c.x() - 3, c.y()), QPointF(c.x() + 3, c.y()));
            p.drawLine(QPointF(c.x(), c.y() - 3), QPointF(c.x(), c.y() + 3));
        };
        p.setPen(QPen(QColor(0, 0, 0, 170), chosen ? 5.5 : 3.5));
        shape();
        p.setPen(QPen(mark.still ? kStill : kFollowed, chosen ? 3.0 : 1.5, mark.still ? Qt::DashLine : Qt::SolidLine));
        shape();
        // The name on a plate: on speckle, letters alone cannot be read.
        const QRectF words = QRectF(p.fontMetrics().boundingRect(mark.name)).translated(c + QPointF(r + 5, 4));
        p.fillRect(words.adjusted(-3, -1, 3, 1), QColor(0, 0, 0, 180));
        p.setPen(Qt::white);
        p.drawText(c + QPointF(r + 5, 4), mark.name);
    }
}

void MarkView::mousePressEvent(QMouseEvent *event)
{
    m_grabbed = event->position();
    if (event->button() != Qt::LeftButton || m_picture.isNull())
        return;
    const QPointF pixel = toPixel(event->position());
    if (pixel.x() < -0.5 || pixel.y() < -0.5 || pixel.x() > m_picture.width() - 0.5 || pixel.y() > m_picture.height() - 0.5)
        return;
    emit clicked(pixel, markNear(event->position()), event->modifiers() & Qt::ControlModifier);
}

void MarkView::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & (Qt::RightButton | Qt::MiddleButton)) {
        m_middle -= (event->position() - m_grabbed) / scale();
        m_grabbed = event->position();
        update();
    }
}

void MarkView::wheelEvent(QWheelEvent *event)
{
    if (m_picture.isNull())
        return;
    const QPointF under = toPixel(event->position());
    m_zoom = std::clamp(m_zoom * std::pow(1.0015, event->angleDelta().y()), 1.0, 60.0);
    m_middle += under - toPixel(event->position());
    if (m_zoom == 1.0)
        m_middle = {0.5 * m_picture.width() - 0.5, 0.5 * m_picture.height() - 0.5};
    update();
    event->accept();
}
