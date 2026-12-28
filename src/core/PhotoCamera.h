#pragma once

#include "core/StereoCalibration.h"

#include <QPointF>

#include <Eigen/Dense>

// One camera with its lens, standing somewhere. For the code that measures places with it.
struct PhotoCamera
{
    CameraNumbers n;
    // A point p is at turn * p + shift of the camera's own frame.
    Eigen::Matrix3d turn = Eigen::Matrix3d::Identity();
    Eigen::Vector3d shift = Eigen::Vector3d::Zero();

    Eigen::Vector3d stands() const { return -(turn.transpose() * shift); }

    // Pixel of a point, and how it changes with the point in the camera's own frame.
    Eigen::Vector2d see(const Eigen::Vector3d &point, Eigen::Matrix<double, 2, 3> &change) const
    {
        const Eigen::Vector3d p = turn * point + shift;
        const double x = p.x() / p.z(), y = p.y() / p.z(), r2 = x * x + y * y;
        const double radial = 1 + r2 * (n.k1 + r2 * (n.k2 + r2 * n.k3));
        const double slope = n.k1 + r2 * (2 * n.k2 + 3 * r2 * n.k3);    // of radial, by r2
        Eigen::Matrix2d lens;
        lens << radial + 2 * x * x * slope + 2 * n.p1 * y + 6 * n.p2 * x, 2 * x * y * slope + 2 * n.p1 * x + 2 * n.p2 * y,
            2 * x * y * slope + 2 * n.p1 * x + 2 * n.p2 * y, radial + 2 * y * y * slope + 6 * n.p1 * y + 2 * n.p2 * x;
        Eigen::Matrix<double, 2, 3> flat;
        flat << 1 / p.z(), 0, -x / p.z(), 0, 1 / p.z(), -y / p.z();
        change = Eigen::Vector2d(n.fx, n.fy).asDiagonal() * lens * flat;
        return {n.fx * (x * radial + 2 * n.p1 * x * y + n.p2 * (r2 + 2 * x * x)) + n.cx,
                n.fy * (y * radial + n.p1 * (r2 + 2 * y * y) + 2 * n.p2 * x * y) + n.cy};
    }

    // The direction a pixel looks in, 1 along the camera's own axis; near enough to start from.
    Eigen::Vector3d sight(const QPointF &pixel) const
    {
        const double x0 = (pixel.x() - n.cx) / n.fx, y0 = (pixel.y() - n.cy) / n.fy;
        double x = x0, y = y0;
        for (int i = 0; i < 5; i++) {
            const double r2 = x * x + y * y, radial = 1 + r2 * (n.k1 + r2 * (n.k2 + r2 * n.k3));
            const double nextX = (x0 - 2 * n.p1 * x * y - n.p2 * (r2 + 2 * x * x)) / radial;
            y = (y0 - n.p1 * (r2 + 2 * y * y) - 2 * n.p2 * x * y) / radial;
            x = nextX;
        }
        return turn.transpose() * Eigen::Vector3d(x, y, 1);
    }
};

inline Eigen::Matrix3d turnedBy(const Eigen::Vector3d &turn)
{
    if (!(turn.norm() > 0))
        return Eigen::Matrix3d::Identity();
    return Eigen::AngleAxisd(turn.norm(), turn.normalized()).toRotationMatrix();
}
