#include "core/StereoSurface.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using Eigen::Matrix3d;
using Eigen::Vector2d;
using Eigen::Vector3d;

namespace {

struct Camera
{
    CameraNumbers n;
    Matrix3d turn = Matrix3d::Identity();
    Vector3d shift = Vector3d::Zero();

    // Pixel of a point, and how it changes with the point.
    Vector2d see(const Vector3d &point, Eigen::Matrix<double, 2, 3> &change) const
    {
        const Vector3d p = turn * point + shift;
        const double x = p.x() / p.z(), y = p.y() / p.z(), r2 = x * x + y * y;
        const double radial = 1 + r2 * (n.k1 + r2 * (n.k2 + r2 * n.k3));
        const double slope = n.k1 + r2 * (2 * n.k2 + 3 * r2 * n.k3);    // of radial, by r2
        Eigen::Matrix2d lens;
        lens << radial + 2 * x * x * slope + 2 * n.p1 * y + 6 * n.p2 * x, 2 * x * y * slope + 2 * n.p1 * x + 2 * n.p2 * y,
            2 * x * y * slope + 2 * n.p1 * x + 2 * n.p2 * y, radial + 2 * y * y * slope + 6 * n.p1 * y + 2 * n.p2 * x;
        Eigen::Matrix<double, 2, 3> flat;
        flat << 1 / p.z(), 0, -x / p.z(), 0, 1 / p.z(), -y / p.z();
        change = Vector2d(n.fx, n.fy).asDiagonal() * lens * flat * turn;
        return {n.fx * (x * radial + 2 * n.p1 * x * y + n.p2 * (r2 + 2 * x * x)) + n.cx,
                n.fy * (y * radial + n.p1 * (r2 + 2 * y * y) + 2 * n.p2 * x * y) + n.cy};
    }

    // The direction a pixel looks in, near enough to start from.
    Vector3d sight(const QPointF &pixel) const
    {
        const double x0 = (pixel.x() - n.cx) / n.fx, y0 = (pixel.y() - n.cy) / n.fy;
        double x = x0, y = y0;
        for (int i = 0; i < 5; i++) {
            const double r2 = x * x + y * y, radial = 1 + r2 * (n.k1 + r2 * (n.k2 + r2 * n.k3));
            const double nextX = (x0 - 2 * n.p1 * x * y - n.p2 * (r2 + 2 * x * x)) / radial;
            y = (y0 - n.p1 * (r2 + 2 * y * y) - 2 * n.p2 * x * y) / radial;
            x = nextX;
        }
        return turn.transpose() * Vector3d(x, y, 1);
    }
};

Vector3d vec(const SpacePoint &p) { return {p.x, p.y, p.z}; }

Matrix3d spreadOf(const SpacePoint &p)
{
    const double *c = p.covariance;
    Matrix3d m;
    m << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
    return m;
}

void keep(const Matrix3d &m, SpacePoint &p)
{
    const double c[6] = {m(0, 0), m(0, 1), m(0, 2), m(1, 1), m(1, 2), m(2, 2)};
    std::copy_n(c, 6, p.covariance);
}

} // namespace

struct StereoSurface::Private
{
    Camera left, right;
};

StereoSurface::StereoSurface(const StereoCalibration &c) : d(new Private)
{
    d->left.n = c.left;
    d->right.n = c.right;
    const Vector3d turn(c.turn[0], c.turn[1], c.turn[2]);
    if (turn.norm() > 0)
        d->right.turn = Eigen::AngleAxisd(turn.norm(), turn.normalized()).toRotationMatrix();
    d->right.shift = Vector3d(c.shift[0], c.shift[1], c.shift[2]);
}

StereoSurface::~StereoSurface() = default;

SpacePoint StereoSurface::locate(QPointF left, QPointF right, double leftSigma, double rightSigma) const
{
    SpacePoint found;
    if (!std::isfinite(left.x() + left.y() + right.x() + right.y()) || !(leftSigma > 0) || !(rightSigma > 0))
        return found;

    // Start where the two sights pass closest, then settle on the pixels.
    const Vector3d a = d->left.sight(left), b = d->right.sight(right);
    const Vector3d second = -(d->right.turn.transpose() * d->right.shift);
    Eigen::Matrix<double, 3, 2> sights;
    sights << a, -b;
    const Vector2d far = (sights.transpose() * sights).ldlt().solve(sights.transpose() * second);
    if (!(far.x() > 0) || !(far.y() > 0) || !far.allFinite())
        return found;       // they meet behind a camera, or not at all
    Vector3d at = 0.5 * (far.x() * a + second + far.y() * b);

    const double weights[2] = {1 / leftSigma, 1 / rightSigma};
    Matrix3d normal;
    double pixels = 0;
    for (int round = 0; round < 10; round++) {
        normal.setZero();
        Vector3d slope = Vector3d::Zero();
        pixels = 0;
        for (int k = 0; k < 2; k++) {
            const QPointF &seen = k == 0 ? left : right;
            Eigen::Matrix<double, 2, 3> change;
            const Vector2d off = Vector2d(seen.x(), seen.y()) - (k == 0 ? d->left : d->right).see(at, change);
            normal += weights[k] * weights[k] * change.transpose() * change;
            slope += weights[k] * weights[k] * change.transpose() * off;
            pixels += off.squaredNorm();
        }
        const Vector3d step = normal.ldlt().solve(slope);
        at += step;
        if (step.norm() < 1e-10 * at.norm())
            break;
    }
    if (!at.allFinite() || at.z() <= 0 || (d->right.turn * at + d->right.shift).z() <= 0)
        return found;

    keep(normal.inverse(), found);
    found.x = at.x();
    found.y = at.y();
    found.z = at.z();
    found.mismatch = std::sqrt(pixels / 2);
    return found;
}

void StereoSurface::slopes(const SpacePoint &place, double (&by)[3][4]) const
{
    const Vector3d at = vec(place);
    Eigen::Matrix<double, 2, 3> change[2];
    d->left.see(at, change[0]);
    d->right.see(at, change[1]);
    const Matrix3d back = (change[0].transpose() * change[0] + change[1].transpose() * change[1]).inverse();
    for (int k = 0; k < 2; k++) {
        const Eigen::Matrix<double, 3, 2> own = back * change[k].transpose();
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 2; j++)
                by[i][2 * k + j] = own(i, j);
    }
}

QPointF StereoSurface::across(QPointF left, double inverseDepth) const
{
    const Vector3d at = d->left.sight(left) / inverseDepth;
    Eigen::Matrix<double, 2, 3> unused;
    if (!(inverseDepth > 0) || !((d->right.turn * at + d->right.shift).z() > 0))
        return {SpacePoint::kNone, SpacePoint::kNone};
    const Vector2d seen = d->right.see(at, unused);
    return {seen.x(), seen.y()};
}

SpacePoint SpecimenAxes::place(const SpacePoint &point) const
{
    SpacePoint from{origin[0], origin[1], origin[2]};
    std::fill_n(from.covariance, 6, 0.0);       // the origin is where it is by definition
    return movement(from, point);
}

SpacePoint SpecimenAxes::movement(const SpacePoint &from, const SpacePoint &to) const
{
    if (!isValid() || !from.isMeasured() || !to.isMeasured())
        return {};
    const Vector3d by = vec(to) - vec(from);
    Matrix3d axes;
    axes << Eigen::Map<const Vector3d>(x), Eigen::Map<const Vector3d>(y), Eigen::Map<const Vector3d>(z);
    const Vector3d along = axes.transpose() * by;
    SpacePoint moved{along.x(), along.y(), along.z()};
    moved.mismatch = to.mismatch;
    keep(axes.transpose() * (spreadOf(from) + spreadOf(to)) * axes, moved);
    return moved;
}

SpecimenAxes specimenAxes(const QVector<SpacePoint> &points)
{
    SpecimenAxes axes;
    std::vector<Vector3d> use;
    for (const SpacePoint &p : points) {
        if (p.isMeasured())
            use.push_back(vec(p));
    }
    const std::vector<Vector3d> all = use;

    // A wrong match can lie centimeters off, and a few of them swing a fitted
    // plane right round. So it starts from the plane through three points that
    // lies closest to half of them all, and is then fitted, again and again, to
    // the points not far from it against the usual distance. The usual distance
    // of a curved specimen is large, so it keeps its points.
    const auto usualDistance = [&all](const Vector3d &through, const Vector3d &normal, std::vector<double> &away) {
        away.clear();
        for (const Vector3d &p : all)
            away.push_back(std::fabs((p - through).dot(normal)));
        std::vector<double> sorted = away;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        return sorted[sorted.size() / 2];
    };
    const auto near = [&all](const std::vector<double> &away, double usual, double size) {
        std::vector<Vector3d> kept;
        const double limit = std::max(5.0 * 1.4826 * usual, 1e-9 * size);
        for (size_t i = 0; i < all.size(); i++) {
            if (away[i] <= limit)
                kept.push_back(all[i]);
        }
        return kept;
    };
    std::vector<double> away;
    if (all.size() >= 3) {
        std::mt19937 any(1);    // the same specimen, the same axes, every time
        double best = std::numeric_limits<double>::infinity();
        for (int i = 0; i < 200; i++) {
            const Vector3d &a = all[any() % all.size()], &b = all[any() % all.size()], &c = all[any() % all.size()];
            const Vector3d normal = (b - a).cross(c - a);
            if (!(normal.norm() > 1e-6 * (b - a).norm() * (c - a).norm()))
                continue;
            const double usual = usualDistance(a, normal.normalized(), away);
            if (usual < best) {
                best = usual;
                use = near(away, usual, a.norm());
            }
        }
    }
    Vector3d middle, z;
    Eigen::SelfAdjointEigenSolver<Matrix3d> spread;
    for (int round = 0; round < 20; round++) {
        if (use.size() < 3)
            return axes;
        middle.setZero();
        for (const Vector3d &p : use)
            middle += p / double(use.size());
        Matrix3d about = Matrix3d::Zero();
        for (const Vector3d &p : use)
            about += (p - middle) * (p - middle).transpose() / double(use.size());
        spread.compute(about);
        if (!(spread.eigenvalues()(1) > 1e-9 * spread.eigenvalues()(2)))
            return axes;    // a line has no plane
        z = spread.eigenvectors().col(0);

        const double usual = usualDistance(middle, z, away);
        std::vector<Vector3d> next = near(away, usual, middle.norm());
        if (next.size() == use.size())
            break;
        use = next;
    }

    if (z.dot(middle) > 0)
        z = -z;             // toward the cameras
    const Vector3d right = (Vector3d::UnitX() - z.x() * z).normalized();
    const Vector3d up = z.cross(right);

    // A rectangle's spread goes as its sides, so this asks for a tenth more.
    axes.lengthDecides = spread.eigenvalues()(2) > 1.1 * 1.1 * spread.eigenvalues()(1);
    Vector3d x = right;
    if (axes.lengthDecides) {
        x = spread.eigenvectors().col(2);
        x = (x - x.dot(z) * z).normalized();
        const double across = x.dot(right), along = x.dot(up);
        // To the right, or upward when it stands more than it lies.
        if ((std::fabs(across) >= std::fabs(along) ? across : along) < 0)
            x = -x;
    }
    const Vector3d y = z.cross(x);
    axes.lean = std::atan2(x.dot(up), x.dot(right)) * 180 / M_PI;
    double squares = 0;
    for (const Vector3d &p : use)
        squares += std::pow((p - middle).dot(z), 2);
    axes.flatness = std::sqrt(squares / double(use.size()));
    Eigen::Map<Vector3d>(axes.origin) = middle;
    Eigen::Map<Vector3d>(axes.x) = x;
    Eigen::Map<Vector3d>(axes.y) = y;
    Eigen::Map<Vector3d>(axes.z) = z;
    return axes;
}
