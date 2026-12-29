#pragma once

#include "core/Landmark.h"
#include "core/VolumeCorrelation.h"

#include <QColor>
#include <QImage>
#include <QWidget>

#include <functional>
#include <memory>

// One slice through a volume, straight across one of its axes, with the measured
// map over it and lines where the other two slices cut it.
//
// Three of these side by side show a place in a volume from three sides; a click
// in one moves the other two there.
class SliceView : public QWidget
{
    Q_OBJECT

public:
    // By what runs to the right and what runs down; the third axis is the one the
    // slices are counted along.
    SliceView(int right, int down, QWidget *parent = nullptr);

    using Colors = std::function<QRgb(double value)>;

    void setVolume(const Volume &volume);       // an empty one: nothing to show
    void setPlace(std::array<int, 3> place);
    void setBox(const VolumeBox &box);          // not valid: none drawn
    void setGround(const QVector<VolumeBox> &ground);
    void setLandmarks(const QVector<VolumeLandmark> &landmarks);
    // `result` has to outlive its being shown; none: no map.
    void setMap(const VolumeResult *result, VolumeChannel channel, std::array<double, 3> movement, Colors colors);
    void setDrawingBox(bool drawing);
    // The cube a point is followed as, drawn round the place; 0 for none.
    void setCube(int radius);
    // Where the specimen ends: a line along its edge, and the rest darkened. Null: none.
    void setMaterial(std::shared_ptr<const MaterialMask> material);

    int through() const { return 3 - m_right - m_down; }
    QString caption() const;
    // Where a voxel of this slice is drawn, and which one is under a point.
    QPointF toWidget(double right, double down) const;
    bool voxelAt(QPointF at, std::array<int, 3> *voxel) const;
    // The map's square over that voxel; nothing where there is none.
    const VolumePoint *pointAt(std::array<int, 3> voxel) const;

signals:
    void picked(std::array<int, 3> place);
    void boxDrawn(int axisRight, int from, int to, int axisDown, int fromDown, int toDown);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    QRectF frame() const;
    std::array<int, 3> nearest(QPointF at) const;
    int layer() const;      // of the grid, or -1

    int m_right, m_down;
    Volume m_volume;
    std::array<int, 3> m_size{};
    std::array<int, 3> m_place{};
    VolumeBox m_box;
    QVector<VolumeBox> m_ground;
    QVector<VolumeLandmark> m_landmarks;
    const VolumeResult *m_result = nullptr;
    VolumeChannel m_channel = VolumeChannel::Movement;
    std::array<double, 3> m_movement{};
    Colors m_colors;
    QImage m_slice;         // empty until painted
    int m_cube = 0;
    std::shared_ptr<const MaterialMask> m_material;
    QImage m_outside;       // empty until painted
    bool m_drawing = false, m_dragging = false;
    std::array<int, 3> m_from{}, m_to{};
};

// The colors of the maps, least at the bottom.
class ColorScale : public QWidget
{
    Q_OBJECT

public:
    explicit ColorScale(QWidget *parent = nullptr);
    void show(double least, double most, const QString &unit, bool flag, SliceView::Colors colors);
    void clear();
    QStringList labels() const;     // from the top

protected:
    void paintEvent(QPaintEvent *) override;

private:
    double m_least = 0, m_most = 0;
    QString m_unit;
    bool m_flag = false;
    SliceView::Colors m_colors;
};
