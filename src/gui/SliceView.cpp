#include "gui/SliceView.h"
#include "gui/Look.h"

#include "core/FieldLayout.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

const std::array<QString, 3> kAxis{QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
// One color for each axis' own slice, so a line says which slice it is.
const std::array<QColor, 3> kColor{QColor(0xff, 0x6b, 0x5e), QColor(0x4c, 0xd9, 0x64), QColor(0x4d, 0xa3, 0xff)};

} // namespace

SliceView::SliceView(int right, int down, QWidget *parent) : QWidget(parent), m_right(right), m_down(down)
{
    setMinimumSize(200, 160);
    setMouseTracking(false);
}

void SliceView::setVolume(const Volume &volume)
{
    m_volume = volume;
    const VolumeRecord &r = volume.record();
    m_size = {r.x, r.y, r.z};
    for (size_t d = 0; d < 3; d++)
        m_place[d] = std::clamp(m_place[d], 0, std::max(0, m_size[d] - 1));
    m_slice = m_outside = {};
    update();
}

void SliceView::setPlace(std::array<int, 3> place)
{
    for (size_t d = 0; d < 3; d++)
        place[d] = std::clamp(place[d], 0, std::max(0, m_size[d] - 1));
    if (place[size_t(through())] != m_place[size_t(through())])
        m_slice = m_outside = {};
    m_place = place;
    update();
}

void SliceView::setBox(const VolumeBox &box)
{
    m_box = box;
    update();
}

void SliceView::setGround(const QVector<VolumeBox> &ground)
{
    m_ground = ground;
    update();
}

void SliceView::setLandmarks(const QVector<VolumeLandmark> &landmarks)
{
    m_landmarks = landmarks;
    update();
}

void SliceView::setMap(const VolumeResult *result, VolumeChannel channel, std::array<double, 3> movement, Colors colors)
{
    m_result = result;
    m_channel = channel;
    m_movement = movement;
    m_colors = std::move(colors);
    update();
}

void SliceView::setDrawingBox(bool drawing)
{
    m_drawing = drawing;
    m_dragging = false;
    setCursor(drawing ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

void SliceView::setCube(int radius)
{
    m_cube = radius;
    update();
}

void SliceView::setMaterial(std::shared_ptr<const MaterialMask> material)
{
    m_material = std::move(material);
    m_outside = {};
    update();
}

QString SliceView::caption() const
{
    const size_t t = size_t(through());
    if (!m_volume.isValid())
        return tr("%1-%2 slice").arg(kAxis[size_t(m_right)], kAxis[size_t(m_down)]);
    return tr("%1 to the right, %2 down, at %3 = %4 of %5")
        .arg(kAxis[size_t(m_right)], kAxis[size_t(m_down)], kAxis[t]).arg(m_place[t]).arg(m_size[t] - 1);
}

QRectF SliceView::frame() const
{
    const QRectF room = QRectF(rect()).adjusted(4, fontMetrics().height() + 8, -4, -4);
    // drawn in the specimen's own proportions, which are not the voxels' where those are not cubes
    const auto &shape = m_volume.record().voxelShape;
    const double w = m_size[size_t(m_right)] * shape[size_t(m_right)], h = m_size[size_t(m_down)] * shape[size_t(m_down)];
    if (w <= 0 || h <= 0 || room.width() <= 0 || room.height() <= 0)
        return room;
    const double scale = std::min(room.width() / w, room.height() / h);
    QRectF drawn(0, 0, w * scale, h * scale);
    drawn.moveCenter(room.center());
    return drawn;
}

QPointF SliceView::toWidget(double right, double down) const
{
    const QRectF f = frame();
    // a voxel's middle is half a voxel into it
    return f.topLeft() + QPointF((right + 0.5) * f.width() / std::max(1, m_size[size_t(m_right)]),
                                 (down + 0.5) * f.height() / std::max(1, m_size[size_t(m_down)]));
}

std::array<int, 3> SliceView::nearest(QPointF at) const
{
    const QRectF f = frame();
    std::array<int, 3> voxel = m_place;
    const auto one = [](double part, int size) { return std::clamp(int(std::floor(part * size)), 0, std::max(0, size - 1)); };
    voxel[size_t(m_right)] = one((at.x() - f.left()) / f.width(), m_size[size_t(m_right)]);
    voxel[size_t(m_down)] = one((at.y() - f.top()) / f.height(), m_size[size_t(m_down)]);
    return voxel;
}

bool SliceView::voxelAt(QPointF at, std::array<int, 3> *voxel) const
{
    if (!m_volume.isValid() || !frame().contains(at))
        return false;
    *voxel = nearest(at);
    return true;
}

int SliceView::layer() const
{
    if (!m_result || m_result->points.isEmpty())
        return -1;
    const size_t t = size_t(through());
    const VolumeGrid &g = m_result->grid;
    const int k = int(std::lround(double(m_place[t] - g.first[t]) / g.step));
    // ⚑ Only as far as a point reaches: half a step. Past the outermost layer
    // there is no map, however near it lies.
    if (k < 0 || k >= g.count[t] || 2 * std::abs(m_place[t] - g.first[t] - k * g.step) > g.step)
        return -1;
    return k;
}

const VolumePoint *SliceView::pointAt(std::array<int, 3> voxel) const
{
    if (!m_result || m_result->points.isEmpty())
        return nullptr;
    const VolumeGrid &g = m_result->grid;
    std::array<int, 3> at{};
    for (size_t d = 0; d < 3; d++) {
        at[d] = int(std::lround(double(voxel[d] - g.first[d]) / g.step));
        if (at[d] < 0 || at[d] >= g.count[d] || 2 * std::abs(voxel[d] - g.first[d] - at[d] * g.step) > g.step)
            return nullptr;
    }
    return &m_result->points.at(m_result->index(at[0], at[1], at[2]));
}

void SliceView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.drawText(QRectF(4, 4, width() - 8, fontMetrics().height() + 2), Qt::AlignLeft,
                     fontMetrics().elidedText(caption(), Qt::ElideRight, width() - 8));
    const QRectF f = frame();
    painter.fillRect(f, graphite);
    if (!m_volume.isValid())
        return;

    if (m_slice.isNull()) {
        const VolumeRecord &r = m_volume.record();
        const double scale = r.most > r.least ? 255.0 / (r.most - r.least) : 0.0;
        m_slice = QImage(m_size[size_t(m_right)], m_size[size_t(m_down)], QImage::Format_Grayscale8);
        std::array<int, 3> v = m_place;
        for (int j = 0; j < m_slice.height(); j++) {
            uchar *row = m_slice.scanLine(j);
            v[size_t(m_down)] = j;
            for (int i = 0; i < m_slice.width(); i++) {
                v[size_t(m_right)] = i;
                row[i] = uchar(std::clamp((m_volume.at(v[0], v[1], v[2]) - r.least) * scale, 0.0, 255.0));
            }
        }
    }
    painter.drawImage(f, m_slice);
    if (m_material && m_material->x == m_size[0] && m_material->y == m_size[1] && m_material->z == m_size[2]) {
        if (m_outside.isNull()) {
            m_outside = QImage(m_slice.size(), QImage::Format_ARGB32_Premultiplied);
            const auto in = [&](int i, int j) {
                std::array<int, 3> v = m_place;
                v[size_t(m_right)] = std::clamp(i, 0, m_slice.width() - 1);
                v[size_t(m_down)] = std::clamp(j, 0, m_slice.height() - 1);
                return m_material->at(v[0], v[1], v[2]);
            };
            for (int j = 0; j < m_outside.height(); j++) {
                QRgb *row = reinterpret_cast<QRgb *>(m_outside.scanLine(j));
                for (int i = 0; i < m_outside.width(); i++) {
                    const bool edge = in(i, j) && !(in(i - 1, j) && in(i + 1, j) && in(i, j - 1) && in(i, j + 1));
                    row[i] = edge ? qRgba(0x35, 0xd0, 0xc0, 0xff) : in(i, j) ? 0u : qRgba(0, 0, 0, 0x90);
                }
            }
        }
        painter.drawImage(f, m_outside);
    }

    if (const int k = layer(); k >= 0 && m_colors) {
        const VolumeGrid &g = m_result->grid;
        const double half = 0.5 * g.step;
        std::array<int, 3> at{};
        at[size_t(through())] = k;
        painter.setOpacity(0.6);
        for (int j = 0; j < g.count[size_t(m_down)]; j++) {
            for (int i = 0; i < g.count[size_t(m_right)]; i++) {
                at[size_t(m_right)] = i;
                at[size_t(m_down)] = j;
                const double value = volumeValue(m_result->points.at(m_result->index(at[0], at[1], at[2])), m_channel, m_movement,
                                                 m_result->reference.voxelShape);
                // ⚑ Nothing is drawn where nothing was measured: the scan shows through.
                if (!std::isfinite(value))
                    continue;
                const double x = g.first[size_t(m_right)] + i * g.step, y = g.first[size_t(m_down)] + j * g.step;
                painter.fillRect(QRectF(toWidget(x - half, y - half), toWidget(x + half, y + half)), QColor::fromRgb(m_colors(value)));
            }
        }
        painter.setOpacity(1.0);
    }

    // where the other two slices are
    const size_t r = size_t(m_right), d = size_t(m_down);
    const QPointF cross = toWidget(m_place[r], m_place[d]);
    painter.setPen(QPen(kColor[r], 1));
    painter.drawLine(QPointF(cross.x(), f.top()), QPointF(cross.x(), f.bottom()));
    painter.setPen(QPen(kColor[d], 1));
    painter.drawLine(QPointF(f.left(), cross.y()), QPointF(f.right(), cross.y()));
    painter.setPen(QPen(kColor[size_t(through())], 2));
    painter.drawRect(f);
    if (m_cube > 0) {
        const double reach = m_cube + 0.5;
        painter.setClipRect(f);
        painter.setPen(QPen(Qt::white, 1));
        painter.drawRect(QRectF(toWidget(m_place[r] - reach, m_place[d] - reach), toWidget(m_place[r] + reach, m_place[d] + reach)));
        painter.setClipping(false);
    }

    VolumeBox box = m_box;
    if (m_dragging) {
        for (size_t a : {r, d}) {
            box.from[a] = std::min(m_from[a], m_to[a]);
            box.to[a] = std::max(m_from[a], m_to[a]);
        }
        box.from[size_t(through())] = box.to[size_t(through())] = m_place[size_t(through())];
    }
    const auto outline = [&](const VolumeBox &one, QColor color) {
        const size_t t = size_t(through());
        const bool cut = m_place[t] >= one.from[t] && m_place[t] <= one.to[t];
        // dashed where this slice passes beside it
        painter.setPen(QPen(color, 2, cut ? Qt::SolidLine : Qt::DashLine));
        const QRectF square(toWidget(one.from[r] - 0.5, one.from[d] - 0.5), toWidget(one.to[r] + 0.5, one.to[d] + 0.5));
        painter.drawRect(square);
        return square;
    };
    for (const VolumeBox &one : m_ground)
    {
        const QRectF room = outline(one, QColor(0x4d, 0xd0, 0xe1)).adjusted(4, 2, -4, -2);
        const QRectF text = painter.boundingRect(room, Qt::AlignLeft | Qt::AlignTop, tr("still ground"));
        painter.fillRect(text.adjusted(-2, 0, 2, 0), QColor(0, 0, 0, 150));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignTop, tr("still ground"));
    }
    if (box.isValid())
        outline(box, QColor(0xff, 0xd6, 0x3d));
    painter.setClipRect(f);
    for (const VolumeLandmark &mark : m_landmarks) {
        const QPointF at = toWidget(mark.at[r], mark.at[d]);
        const QColor color(0xff, 0x5c, 0xf0);
        // a dot alone where this slice passes beside it
        if (std::abs(mark.at[size_t(through())] - m_place[size_t(through())]) > 0.5) {
            painter.fillRect(QRectF(at - QPointF(2, 2), QSizeF(4, 4)), color);
            continue;
        }
        painter.setPen(QPen(color, 2));
        painter.drawLine(at - QPointF(7, 0), at + QPointF(7, 0));
        painter.drawLine(at - QPointF(0, 7), at + QPointF(0, 7));
        const QRectF text = painter.boundingRect(QRectF(at + QPointF(9, 3), QSizeF(1, 1)), Qt::AlignLeft | Qt::AlignTop | Qt::TextDontClip, mark.name);
        painter.fillRect(text.adjusted(-2, 0, 2, 0), QColor(0, 0, 0, 150));
        painter.drawText(text, Qt::AlignLeft | Qt::AlignTop | Qt::TextDontClip, mark.name);
    }
    painter.setClipping(false);
}

void SliceView::mousePressEvent(QMouseEvent *event)
{
    std::array<int, 3> voxel;
    if (event->button() != Qt::LeftButton || !voxelAt(event->position(), &voxel))
        return;
    if (m_drawing) {
        m_dragging = true;
        m_from = m_to = voxel;
        update();
    } else {
        emit picked(voxel);
    }
}

void SliceView::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_volume.isValid() || !(event->buttons() & Qt::LeftButton))
        return;
    if (m_dragging) {
        m_to = nearest(event->position());
        update();
    } else if (!m_drawing) {
        emit picked(nearest(event->position()));
    }
}

void SliceView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    m_to = nearest(event->position());
    const size_t r = size_t(m_right), d = size_t(m_down);
    update();
    // a click draws no box
    if (m_from[r] != m_to[r] && m_from[d] != m_to[d])
        emit boxDrawn(m_right, std::min(m_from[r], m_to[r]), std::max(m_from[r], m_to[r]), m_down,
                      std::min(m_from[d], m_to[d]), std::max(m_from[d], m_to[d]));
}

void SliceView::wheelEvent(QWheelEvent *event)
{
    if (!m_volume.isValid() || event->angleDelta().y() == 0)
        return;
    std::array<int, 3> place = m_place;
    place[size_t(through())] += event->angleDelta().y() > 0 ? 1 : -1;
    place[size_t(through())] = std::clamp(place[size_t(through())], 0, m_size[size_t(through())] - 1);
    emit picked(place);
    event->accept();
}

ColorScale::ColorScale(QWidget *parent) : QWidget(parent)
{
    setFixedWidth(110);
    setMinimumHeight(140);
}

void ColorScale::show(double least, double most, const QString &unit, bool flag, SliceView::Colors colors)
{
    m_least = least;
    m_most = most;
    m_unit = unit;
    m_flag = flag;
    m_colors = std::move(colors);
    int widest = 0;
    for (const QString &one : labels())
        widest = std::max(widest, fontMetrics().horizontalAdvance(one));
    setFixedWidth(std::max(110, 38 + widest));
    update();
}

void ColorScale::clear()
{
    m_colors = {};
    update();
}

QStringList ColorScale::labels() const
{
    if (!m_colors)
        return {};
    // Two states have two labels: nothing lies between them.
    if (m_flag)
        return {tr("second try"), tr("first try")};
    QStringList all;
    const int digits = fieldScaleSignificantDigits(m_least, m_most);
    const QVector<double> values = fieldScaleValues(m_least, m_most);
    for (auto it = values.crbegin(); it != values.crend(); ++it)
        all << QString::number(*it, 'g', digits);
    return all;
}

void ColorScale::paintEvent(QPaintEvent *)
{
    if (!m_colors)
        return;
    QPainter painter(this);
    const int line = fontMetrics().height();
    painter.drawText(QRectF(4, 2, width() - 8, line + 2), Qt::AlignLeft, m_unit);
    const QRectF bar(6, line + 14, 18, std::min(320, height() - line - 26));
    const QStringList text = labels();
    const QVector<double> values = fieldScaleValues(m_least, m_most);
    const int steps = m_flag ? 2 : int(bar.height());
    for (int i = 0; i < steps; i++) {
        const double part = m_flag ? i : (i + 0.5) / steps;
        painter.fillRect(QRectF(bar.left(), bar.bottom() - (i + 1) * bar.height() / steps, bar.width(), bar.height() / steps + 0.5),
                         QColor::fromRgb(m_colors(m_least + (m_most - m_least) * part)));
    }
    for (int i = 0; i < text.size(); i++) {
        const double at = m_flag ? bar.top() + bar.height() * (0.25 + 0.5 * i) : bar.bottom() - bar.height() * (values.at(text.size() - 1 - i) - m_least) / (m_most - m_least);
        painter.drawText(QRectF(bar.right() + 6, at - line / 2.0, width() - bar.right() - 8, line), Qt::AlignLeft | Qt::AlignVCenter, text.at(i));
    }
}
