#include "core/ScannerDrift.h"

#include "opencorr.h"

#include <Eigen/Dense>

#include <QObject>

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>

using namespace opencorr;

namespace {

constexpr int kLeastOnGround = 10;
constexpr int kRounds = 20, kDraws = 200;
// Of the usual distance from the fit; and what is never too far, voxels, or a ground without
// noise would lose points to rounding.
constexpr double kTimesUsual = 4.0, kNeverTooFar = 0.02;
// Ground this far off one movement, voxels, deformed or moved. A scanner's own bends were 0.11 to
// 0.17 on a published pair a millimeter apart.
constexpr double kMostOff = 0.4;

using Places = Eigen::Matrix<double, 3, Eigen::Dynamic>;

// Eigen's own way of saying this has another name from version 5 on.
Places columns(const Places &of, const std::vector<Eigen::Index> &which)
{
    Places some(3, Eigen::Index(which.size()));
    for (size_t k = 0; k < which.size(); k++)
        some.col(Eigen::Index(k)) = of.col(which[k]);
    return some;
}

} // namespace

void ScannerDrift::takeOut(POI3D &poi) const
{
    Eigen::Matrix3d m;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            m(a, b) = by[size_t(a)][size_t(b)];
    const Eigen::Matrix3d back = m.inverse();
    DeformationVector3D &d = poi.deformation;
    const Eigen::Vector3d x(poi.x, poi.y, poi.z), now = x + Eigen::Vector3d(d.u, d.v, d.w);
    const Eigen::Vector3d moved = back * (now - Eigen::Vector3d(shift[0], shift[1], shift[2])) - x;
    Eigen::Matrix3d slope;
    slope << d.ux, d.uy, d.uz, d.vx, d.vy, d.vz, d.wx, d.wy, d.wz;
    slope = back * (Eigen::Matrix3d::Identity() + slope) - Eigen::Matrix3d::Identity();
    d.u = float(moved[0]);
    d.v = float(moved[1]);
    d.w = float(moved[2]);
    d.ux = float(slope(0, 0)); d.uy = float(slope(0, 1)); d.uz = float(slope(0, 2));
    d.vx = float(slope(1, 0)); d.vy = float(slope(1, 1)); d.vz = float(slope(1, 2));
    d.wx = float(slope(2, 0)); d.wy = float(slope(2, 1)); d.wz = float(slope(2, 2));
}

ScannerDrift findDrift(const std::vector<POI3D> &ground, const std::array<double, 3> &side, double overlap)
{
    ScannerDrift drift;
    drift.tried = int(ground.size());
    std::vector<int> all;
    for (int i = 0; i < int(ground.size()); i++)
        if (ground[size_t(i)].result.zncc > 0.f)
            all.push_back(i);
    if (int(all.size()) < kLeastOnGround) {
        drift.trouble = QObject::tr("Only %1 of the %2 points on the still ground were found again, too few to tell "
                                    "what the scanner did.").arg(all.size()).arg(ground.size());
        return drift;
    }
    // Counted in the voxel's side along x, where a turn is a turn.
    const Eigen::Vector3d s(side[0], side[1], side[2]);
    Places from(3, Eigen::Index(all.size())), to = from;
    for (size_t k = 0; k < all.size(); k++) {
        const POI3D &p = ground[size_t(all[k])];
        const Eigen::Vector3d x(p.x, p.y, p.z), u(p.deformation.u, p.deformation.v, p.deformation.w);
        from.col(Eigen::Index(k)) = x.cwiseProduct(s);
        to.col(Eigen::Index(k)) = (x + u).cwiseProduct(s);
    }
    struct Fit { Eigen::Matrix3d m = Eigen::Matrix3d::Identity(), turn = m; Eigen::Vector3d t = Eigen::Vector3d::Zero(); double scale = 1, spread = 0; };
    // Not where the points lie along one line, or at one place.
    const auto fitTo = [&](const std::vector<Eigen::Index> &which) -> std::optional<Fit> {
        const Places a = columns(from, which), b = columns(to, which);
        const Eigen::Vector3d middleA = a.rowwise().mean(), middleB = b.rowwise().mean();
        const Places ca = a.colwise() - middleA, cb = b.colwise() - middleB;
        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> shape(ca * ca.transpose());
        if (!(shape.eigenvalues()[1] > 1e-3 * shape.eigenvalues()[2]))
            return {};
        const Eigen::JacobiSVD<Eigen::Matrix3d> svd(cb * ca.transpose(), Eigen::ComputeFullU | Eigen::ComputeFullV);
        const Eigen::Vector3d sign(1, 1, (svd.matrixU() * svd.matrixV().transpose()).determinant() < 0 ? -1 : 1);
        Fit fit;
        fit.turn = svd.matrixU() * sign.asDiagonal() * svd.matrixV().transpose();
        fit.spread = ca.squaredNorm();
        fit.scale = svd.singularValues().dot(sign) / fit.spread;
        fit.m = fit.scale * fit.turn;
        fit.t = middleB - fit.m * middleA;
        return fit;
    };
    std::vector<Eigen::Index> kept;
    for (Eigen::Index k = 0; k < from.cols(); k++)
        kept.push_back(k);
    std::optional<Fit> best = fitTo(kept);
    if (!best) {
        // ⚑ Along one line nothing tells how far it was turned about that line.
        drift.trouble = QObject::tr("The still ground lies along one line, which does not tell how the scan was turned about it. "
                                    "Mark some beside it as well.");
        return drift;
    }
    std::vector<double> far(size_t(from.cols()));
    const auto middleOff = [&](const Fit &fit) {
        for (Eigen::Index k = 0; k < from.cols(); k++)
            far[size_t(k)] = (fit.m * from.col(k) + fit.t - to.col(k)).norm();
        std::vector<double> sorted = far;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        return sorted[sorted.size() / 2];
    };
    // Begun from the few points most of the others go with, or a part that moved would carry
    // the fit. The same draws each time, so the same answer.
    double least = middleOff(*best);
    std::mt19937 draw(1);
    for (int i = 0; i < kDraws; i++) {
        std::vector<Eigen::Index> few;
        while (few.size() < 4) {
            const Eigen::Index k = Eigen::Index(draw() % unsigned(from.cols()));
            if (std::find(few.begin(), few.end(), k) == few.end())
                few.push_back(k);
        }
        const std::optional<Fit> fit = fitTo(few);
        const double middle = fit ? middleOff(*fit) : least;
        if (middle < least) {
            least = middle;
            best = fit;
        }
    }
    for (int round = 0; round < kRounds; round++) {
        const double limit = std::max(kNeverTooFar, kTimesUsual * middleOff(*best));
        std::vector<Eigen::Index> now;
        for (Eigen::Index k = 0; k < from.cols(); k++)
            if (far[size_t(k)] <= limit)
                now.push_back(k);
        const std::optional<Fit> fit = fitTo(now);
        if ((round > 0 && now == kept) || !fit)
            break;
        kept = now;
        best = fit;
    }
    const Eigen::Matrix3d m = best->m;
    const Eigen::Vector3d t = best->t;
    const double spread = best->spread;
    drift.scale = best->scale;
    drift.turnDegrees = std::acos(std::clamp((best->turn.trace() - 1) / 2, -1.0, 1.0)) * 180 / M_PI;
    const Places left = columns((m * from).colwise() + t - to, kept);
    drift.off = std::sqrt(left.squaredNorm() / double(std::max<size_t>(1, kept.size())));
    if (drift.off > kMostOff) {
        drift.trouble = QObject::tr("The still ground did not move as one: its points are %1 voxels off any one shift, turn and "
                                    "scale. Mark only what stood still and did not deform.").arg(drift.off, 0, 'f', 2);
        return drift;
    }
    if (2 * kept.size() < all.size()) {
        drift.trouble = QObject::tr("The still ground did not move as one: %1 of its %2 points go together. "
                                    "Mark only what stood still and did not deform.").arg(kept.size()).arg(all.size());
        return drift;
    }
    drift.used = int(kept.size());
    // along each direction a third of that, and seven numbers were taken from it
    const double variance = left.squaredNorm() / std::max(1.0, 3.0 * double(kept.size()) - 7.0);
    drift.scaleError = std::sqrt(variance * std::max(1.0, overlap) / spread);
    for (int a = 0; a < 3; a++) {
        drift.shift[size_t(a)] = t[a] / s[a];
        for (int b = 0; b < 3; b++)
            drift.by[size_t(a)][size_t(b)] = m(a, b) * s[b] / s[a];
    }
    return drift;
}

QString ScannerDrift::describe() const
{
    if (!isValid())
        return trouble;
    return QObject::tr("The scanner's own change was taken out, as the still ground shows it: it magnified %1 times as much, and "
                       "turned the scan by %2 degrees. %3 of %4 points on the ground went into that, %5 voxels off it. "
                       "A strain of %6 in every direction may be left of it.")
        .arg(scale, 0, 'f', 5).arg(turnDegrees, 0, 'f', 3).arg(used).arg(tried).arg(off, 0, 'g', 2).arg(scaleError, 0, 'g', 2);
}
