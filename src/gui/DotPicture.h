#pragma once

#include <QImage>
#include <QPointF>
#include <QVector>
#include <QWidget>

// A picture with the dots found in it, for looking at whether the board was
// read right. Not for measuring in: the workspace has its own viewport.
class DotPicture : public QWidget
{
    Q_OBJECT

public:
    explicit DotPicture(const QString &name, QWidget *parent = nullptr);

    // `size` is the camera's, for when the picture itself is gone. The dots are
    // in its pixels.
    void show(const QString &path, QSize size, const QVector<QPointF> &dots);
    // Every dot of every photograph in one picture frame: where the lens has
    // been looked through, and where it has not.
    void showCoverage(QSize size, const QVector<QPointF> &dots);
    void clear();

    int dotCount() const { return int(m_dots.size()); }
    bool hasPicture() const { return !m_image.isNull(); }

    // Where a pixel of the camera's picture is drawn.
    QPointF toWidget(const QPointF &pixel) const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QRectF frame() const;

    QString m_name;
    QString m_caption;
    QString m_path;
    QImage m_image;
    QSize m_size;
    QVector<QPointF> m_dots;
    bool m_coverage = false;
};
