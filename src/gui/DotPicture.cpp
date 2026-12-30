#include "gui/DotPicture.h"
#include "gui/Look.h"

#include "core/ImageDecode.h"

#include <QFileInfo>
#include <QPainter>

#include <vtkImageData.h>

#include <algorithm>

namespace {

// Eight bits for the screen, stretched over what the picture holds.
QImage toScreen(vtkImageData *data)
{
    int size[3];
    data->GetDimensions(size);
    double range[2];
    data->GetScalarRange(range);
    const double scale = range[1] > range[0] ? 255.0 / (range[1] - range[0]) : 0.0;
    QImage image(size[0], size[1], QImage::Format_Grayscale8);
    for (int y = 0; y < size[1]; y++) {
        uchar *row = image.scanLine(y);
        for (int x = 0; x < size[0]; x++)
            row[x] = uchar(std::clamp((data->GetScalarComponentAsDouble(x, y, 0, 0) - range[0]) * scale, 0.0, 255.0));
    }
    return image;
}

} // namespace

DotPicture::DotPicture(const QString &name, QWidget *parent) : QWidget(parent), m_name(name)
{
    setMinimumSize(260, 200);
    clear();
}

void DotPicture::clear()
{
    m_path.clear();
    m_image = QImage();
    m_size = QSize();
    m_dots.clear();
    m_coverage = false;
    m_caption = tr("%1: no photograph selected").arg(m_name);
    update();
}

void DotPicture::show(const QString &path, QSize size, const QVector<QPointF> &dots)
{
    if (path != m_path || m_coverage) {
        ImageRecord record;
        const auto data = decodeImage(path, record);
        m_image = data ? toScreen(data) : QImage();
        m_path = path;
    }
    m_coverage = false;
    m_size = m_image.isNull() ? size : m_image.size();
    m_dots = dots;
    const QString file = QFileInfo(path).fileName();
    m_caption = m_image.isNull()
                    ? tr("%1: %2 is not where it was; its dots are drawn without it").arg(m_name, file)
                    : tr("%1: %2").arg(m_name, file);
    update();
}

void DotPicture::showCoverage(QSize size, const QVector<QPointF> &dots)
{
    m_path.clear();
    m_image = QImage();
    m_size = size;
    m_dots = dots;
    m_coverage = true;
    m_caption = tr("%1: every dot of every photograph in use").arg(m_name);
    update();
}

QRectF DotPicture::frame() const
{
    const QRectF room = QRectF(rect()).adjusted(4, fontMetrics().height() + 8, -4, -4);
    if (m_size.isEmpty() || room.width() <= 0 || room.height() <= 0)
        return room;
    const double scale = std::min(room.width() / m_size.width(), room.height() / m_size.height());
    QRectF drawn(0, 0, m_size.width() * scale, m_size.height() * scale);
    drawn.moveCenter(room.center());
    return drawn;
}

QPointF DotPicture::toWidget(const QPointF &pixel) const
{
    const QRectF f = frame();
    // A pixel's own middle is half a pixel into the picture as it is drawn.
    return f.topLeft() + QPointF((pixel.x() + 0.5) * f.width() / std::max(1, m_size.width()),
                                 (pixel.y() + 0.5) * f.height() / std::max(1, m_size.height()));
}

void DotPicture::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter.drawText(QRectF(4, 4, width() - 8, fontMetrics().height() + 2), Qt::AlignLeft,
                     fontMetrics().elidedText(m_caption, Qt::ElideMiddle, width() - 8));
    const QRectF f = frame();
    painter.fillRect(f, graphite);
    if (!m_image.isNull())
        painter.drawImage(f, m_image);
    painter.setPen(QPen(QColor(0x1e, 0xc8, 0xff), m_coverage ? 1.0 : 1.5));
    const double arm = m_coverage ? 1.5 : 4.0;
    for (const QPointF &dot : m_dots) {
        const QPointF at = toWidget(dot);
        painter.drawLine(at - QPointF(arm, 0), at + QPointF(arm, 0));
        painter.drawLine(at - QPointF(0, arm), at + QPointF(0, arm));
    }
}
