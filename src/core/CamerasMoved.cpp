#include "core/CamerasMoved.h"

#include "core/PhotoCamera.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>

using Eigen::Matrix3d;
using Eigen::Vector2d;
using Eigen::Vector3d;
using Matrix6 = Eigen::Matrix<double, 6, 6>;
using Vector6 = Eigen::Matrix<double, 6, 1>;

namespace {

constexpr int kLeastPlaces = 6;
constexpr int kDraws = 200;
// Of the usual distance, and what is never too far, px.
constexpr double kTimesUsual = 4.0, kNeverTooFar = 0.05;
// Ground this far off standing still, px, did not. Features are found that much more roughly.
constexpr double kMostOff = 0.3, kMostOffRough = 2.0;

struct Seen { Vector3d place; Vector2d at; int which; };

PhotoCamera cameraAt(const CameraNumbers &numbers, const CameraPlace &place)
{
    return {numbers, turnedBy(Vector3d(place.turn[0], place.turn[1], place.turn[2])),
            Vector3d(place.shift[0], place.shift[1], place.shift[2])};
}

// How a pixel changes with the camera: a small turn, then a shift.
Eigen::Matrix<double, 2, 6> byCamera(const PhotoCamera &camera, const Vector3d &place, const Eigen::Matrix<double, 2, 3> &change)
{
    const Vector3d p = camera.turn * place;
    Matrix3d cross;
    cross << 0, p.z(), -p.y(), -p.z(), 0, p.x(), p.y(), -p.x(), 0;
    Eigen::Matrix<double, 2, 6> by;
    by << change * cross, change;
    return by;
}

double offAt(const PhotoCamera &camera, const Seen &one)
{
    Eigen::Matrix<double, 2, 3> unused;
    return (one.at - camera.see(one.place, unused)).norm();
}

struct Fit { PhotoCamera camera; Matrix6 normal; };

std::optional<Fit> settle(Fit fit, const std::vector<Seen> &on)
{
    for (int round = 0; round < 15; round++) {
        fit.normal.setZero();
        Vector6 slope = Vector6::Zero();
        for (const Seen &one : on) {
            Eigen::Matrix<double, 2, 3> change;
            const Vector2d off = one.at - fit.camera.see(one.place, change);
            const Eigen::Matrix<double, 2, 6> by = byCamera(fit.camera, one.place, change);
            fit.normal += by.transpose() * by;
            slope += by.transpose() * off;
        }
        const Vector6 step = fit.normal.ldlt().solve(slope);
        if (!step.allFinite() || step.head<3>().norm() > 1.0)
            return {};
        const Matrix3d turn = turnedBy(step.head<3>());
        fit.camera.turn = turn * fit.camera.turn;
        // the turn is about where the camera stands in its own frame, and leaves the shift
        fit.camera.shift += step.tail<3>();
        if (step.head<3>().norm() < 1e-11 && step.tail<3>().norm() < 1e-8)
            break;
    }
    return fit;
}

double middleOff(const PhotoCamera &camera, const std::vector<Seen> &all)
{
    std::vector<double> off;
    for (const Seen &one : all)
        off.push_back(offAt(camera, one));
    std::nth_element(off.begin(), off.begin() + off.size() / 2, off.end());
    return off[off.size() / 2];
}

// Where the camera stands by most of what it sees, and which go with that.
std::optional<Fit> standing(const PhotoCamera &before, const std::vector<Seen> &all, std::vector<Seen> &kept)
{
    std::optional<Fit> best;
    double least = 0;
    const auto consider = [&](const std::vector<Seen> &few) {
        const auto fit = settle({before, Matrix6()}, few);
        const double off = fit ? middleOff(fit->camera, all) : SpacePoint::kNone;
        if (std::isfinite(off) && (!best || off < least)) {
            best = fit;
            least = off;
        }
    };
    consider(all);
    // A part that moved would carry the fit, so it is begun from the few most others go with. The
    // same draws each time, so the same answer.
    std::mt19937 draw(1);
    for (int i = 0; i < kDraws; i++) {
        std::vector<Seen> few;
        std::vector<size_t> taken;
        while (few.size() < 5) {
            const size_t k = draw() % all.size();
            if (std::find(taken.begin(), taken.end(), k) == taken.end()) {
                taken.push_back(k);
                few.push_back(all[k]);
            }
        }
        consider(few);
    }
    for (int round = 0; best && round < 20; round++) {
        const double limit = std::max(kNeverTooFar, kTimesUsual * middleOff(best->camera, all));
        std::vector<Seen> now;
        for (const Seen &one : all)
            if (offAt(best->camera, one) <= limit)
                now.push_back(one);
        if (now.size() < size_t(kLeastPlaces))
            return {};
        const bool same = now.size() == kept.size();
        kept = now;
        best = settle(*best, kept);
        if (same)
            break;
    }
    return best;
}

CameraPlace placeOf(const PhotoCamera &camera)
{
    CameraPlace place;
    const Eigen::AngleAxisd turn(camera.turn);
    const Vector3d about = turn.angle() * turn.axis();
    Eigen::Map<Vector3d>(place.turn) = about;
    Eigen::Map<Vector3d>(place.shift) = camera.shift;
    return place;
}

// Along a line nothing tells how the cameras turned about it.
bool alongALine(const std::vector<Seen> &on)
{
    Vector3d middle = Vector3d::Zero();
    for (const Seen &one : on)
        middle += one.place / double(on.size());
    Matrix3d about = Matrix3d::Zero();
    for (const Seen &one : on)
        about += (one.place - middle) * (one.place - middle).transpose();
    const Vector3d shape = Eigen::SelfAdjointEigenSolver<Matrix3d>(about).eigenvalues();
    return !(shape[1] > 1e-3 * shape[2]);
}

} // namespace

CamerasMoved findCameras(const StereoCalibration &calibration, const QVector<GroundSight> &ground, bool rough)
{
    CamerasMoved found;
    found.tried = int(ground.size());
    found.right = rightPlace(calibration);
    const PhotoCamera before[2] = {cameraAt(calibration.left, found.left), cameraAt(calibration.right, found.right)};
    std::vector<Seen> all[2], kept[2];
    for (int i = 0; i < ground.size(); i++) {
        const GroundSight &one = ground.at(i);
        const bool both = std::isfinite(one.left.x() + one.left.y() + one.right.x() + one.right.y());
        for (int k = 0; k < 2; k++) {
            const QPointF &at = k == 0 ? one.left : one.right;
            if (one.place.isMeasured() && (both || (rough && std::isfinite(at.x() + at.y()))))
                all[k].push_back({Vector3d(one.place.x, one.place.y, one.place.z), Vector2d(at.x(), at.y()), i});
        }
    }
    if (std::min(all[0].size(), all[1].size()) < size_t(kLeastPlaces)) {
        found.problem = QObject::tr("Only %1 of the %2 places on the still ground were found again by both cameras, too few "
                                    "to tell where the cameras stand now.")
                            .arg(std::min(all[0].size(), all[1].size())).arg(found.tried);
        return found;
    }
    if (alongALine(all[0]) || alongALine(all[1])) {
        found.problem = QObject::tr("The still ground lies along one line, which does not tell how the cameras were turned "
                                    "about it. Mark some beside it as well.");
        return found;
    }
    const QString restless = QObject::tr("The still ground did not stay still: its places do not go with any one position of "
                                         "the cameras. Mark only what cannot have moved or bent.");
    std::optional<Fit> now[2];
    for (int k = 0; k < 2; k++) {
        now[k] = standing(before[k], all[k], kept[k]);
        if (!now[k]) {
            found.problem = restless;
            return found;
        }
    }
    if (!rough) {
        // What one camera saw move, moved for the other too.
        const auto has = [](const std::vector<Seen> &in, int which) {
            return std::any_of(in.begin(), in.end(), [which](const Seen &one) { return one.which == which; });
        };
        const std::vector<Seen> first = kept[0];
        std::erase_if(kept[0], [&](const Seen &one) { return !has(kept[1], one.which); });
        std::erase_if(kept[1], [&](const Seen &one) { return !has(first, one.which); });
        for (const Seen &one : all[0])
            if (!has(kept[0], one.which))
                found.leftOut.append(one.which);
    }
    double squares = 0;
    int numbers = 0;
    for (int k = 0; k < 2; k++) {
        if (kept[k].size() < size_t(kLeastPlaces) || alongALine(kept[k]) || !(now[k] = settle(*now[k], kept[k]))) {
            found.problem = restless;
            return found;
        }
        double own = 0;
        for (const Seen &one : kept[k])
            own += std::pow(offAt(now[k]->camera, one), 2);
        squares += own;
        numbers += int(kept[k].size());
        Eigen::Map<Matrix6>((k == 0 ? found.leftSpread : found.rightSpread).data()) =
            own / double(2 * kept[k].size() - 6) * now[k]->normal.inverse();
        (k == 0 ? found.left : found.right) = placeOf(now[k]->camera);
        (k == 0 ? found.leftBy : found.rightBy) = (now[k]->camera.stands() - before[k].stands()).norm();
        (k == 0 ? found.leftTurned : found.rightTurned) =
            Eigen::AngleAxisd(now[k]->camera.turn * before[k].turn.transpose()).angle() * 180 / M_PI;
    }
    found.off = std::sqrt(squares / numbers);
    found.used = int(std::min(kept[0].size(), kept[1].size()));
    if (found.off > (rough ? kMostOffRough : kMostOff))
        found.problem = restless;
    return found;
}

std::array<double, 6> spreadFrom(const StereoCalibration &calibration, const CamerasMoved &cameras, const SpacePoint &place)
{
    const Vector3d at(place.x, place.y, place.z);
    double slopes[3][4];
    StereoSurface(calibration, cameras.left, cameras.right).slopes(place, slopes);
    const Eigen::Map<const Eigen::Matrix<double, 3, 4, Eigen::RowMajor>> by(&slopes[0][0]);
    Matrix3d all = Matrix3d::Zero();
    for (int k = 0; k < 2; k++) {
        const PhotoCamera camera = k == 0 ? cameraAt(calibration.left, cameras.left) : cameraAt(calibration.right, cameras.right);
        Eigen::Matrix<double, 2, 3> change;
        camera.see(at, change);
        const Eigen::Matrix<double, 3, 6> carried = by.middleCols<2>(2 * k) * byCamera(camera, at, change);
        all += carried * Eigen::Map<const Matrix6>((k == 0 ? cameras.leftSpread : cameras.rightSpread).data()) * carried.transpose();
    }
    return {all(0, 0), all(0, 1), all(0, 2), all(1, 1), all(1, 2), all(2, 2)};
}
