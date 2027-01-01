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

namespace {

using Vector5 = Eigen::Matrix<double, 5, 1>;
using Matrix5 = Eigen::Matrix<double, 5, 5>;

// One point as the two cameras see it, along their own axes: 1 forward.
struct Sights { Vector3d left, right; int which; };

struct Pair
{
    Matrix3d turn;
    Vector3d shift;

    // Turned by the first three; the other camera's direction by the last two, its distance kept.
    Eigen::Matrix<double, 3, 2> aside() const
    {
        const Vector3d along = shift.normalized(), any = std::abs(along.y()) < 0.9 ? Vector3d::UnitY() : Vector3d::UnitX();
        Eigen::Matrix<double, 3, 2> two;
        two.col(0) = along.cross(any).normalized();
        two.col(1) = along.cross(two.col(0));
        return two * shift.norm();
    }
    Pair by(const Vector5 &step) const
    {
        const Matrix3d more = turnedBy(step.head<3>());
        const Vector3d moved = (shift + aside() * step.tail<2>()).normalized() * shift.norm();
        return {more * turn, more * moved};
    }
    // How far the two sights are from meeting, px.
    double off(const Sights &one, double focal) const
    {
        const Vector3d a = shift.cross(turn * one.left), b = turn.transpose() * one.right.cross(shift);
        return focal * one.right.dot(a) / std::sqrt(a.head<2>().squaredNorm() + b.head<2>().squaredNorm());
    }
};

struct TurnFit { Pair pair; Matrix5 normal; std::vector<Vector5> by; };

std::optional<TurnFit> settle(TurnFit fit, const std::vector<Sights> &on, double focal)
{
    constexpr double kStep = 1e-6;
    for (int round = 0; round < 15; round++) {
        Pair more[5], less[5];
        for (int k = 0; k < 5; k++) {
            more[k] = fit.pair.by(kStep * Vector5::Unit(k));
            less[k] = fit.pair.by(-kStep * Vector5::Unit(k));
        }
        fit.normal.setZero();
        fit.by.clear();
        Vector5 slope = Vector5::Zero();
        for (const Sights &one : on) {
            Vector5 by;
            for (int k = 0; k < 5; k++)
                by[k] = (more[k].off(one, focal) - less[k].off(one, focal)) / (2 * kStep);
            fit.normal += by * by.transpose();
            slope -= by * fit.pair.off(one, focal);
            fit.by.push_back(by);
        }
        const Vector5 step = fit.normal.ldlt().solve(slope);
        if (!step.allFinite() || step.norm() > 0.5)
            return {};
        fit.pair = fit.pair.by(step);
        if (step.norm() < 1e-10)
            break;
    }
    return fit;
}

double middleOff(const Pair &pair, const std::vector<Sights> &all, double focal)
{
    std::vector<double> off;
    for (const Sights &one : all)
        off.push_back(std::abs(pair.off(one, focal)));
    std::nth_element(off.begin(), off.begin() + off.size() / 2, off.end());
    return off[off.size() / 2];
}

} // namespace

CamerasMoved findTurned(const StereoCalibration &calibration, const QVector<GroundSight> &sights, bool rough,
                        const SharedPattern *shared)
{
    CamerasMoved found;
    found.bySpeckle = true;
    found.tried = int(sights.size());
    found.right = rightPlace(calibration);
    const PhotoCamera left = cameraAt(calibration.left, CameraPlace()), before = cameraAt(calibration.right, found.right);
    const PhotoCamera own = cameraAt(calibration.right, CameraPlace());
    const double focal = (calibration.left.fx + calibration.left.fy + calibration.right.fx + calibration.right.fy) / 4;
    std::vector<Sights> all;
    for (int i = 0; i < sights.size(); i++) {
        const GroundSight &one = sights.at(i);
        if (std::isfinite(one.left.x() + one.left.y() + one.right.x() + one.right.y()))
            all.push_back({left.sight(one.left), own.sight(one.right), i});
    }
    // Of a small or flat patch little is told; how little is stated. Fewer than these are no fit at all.
    constexpr size_t kLeast = 20;
    if (all.size() < kLeast) {
        found.problem = QObject::tr("Only %1 points were seen by both cameras, too few to tell from the speckle how they "
                                    "were turned.").arg(all.size());
        return found;
    }
    const QString none = QObject::tr("The sights of the two cameras do not meet however the cameras are turned: the photographs may "
                                     "not be of one moment.");
    const TurnFit start{{before.turn, before.shift}, Matrix5()};
    std::optional<TurnFit> best;
    double least = 0;
    const auto consider = [&](const std::vector<Sights> &few) {
        const auto fit = settle(start, few, focal);
        const double off = fit ? middleOff(fit->pair, all, focal) : SpacePoint::kNone;
        if (std::isfinite(off) && (!best || off < least)) {
            best = fit;
            least = off;
        }
    };
    consider(all);
    std::mt19937 draw(1);
    for (int i = 0; i < kDraws; i++) {
        std::vector<Sights> few;
        for (int k = 0; k < 10; k++)
            few.push_back(all[draw() % all.size()]);
        consider(few);
    }
    std::vector<Sights> kept;
    for (int round = 0; best && round < 20; round++) {
        const double limit = std::max(kNeverTooFar, kTimesUsual * middleOff(best->pair, all, focal));
        std::vector<Sights> now;
        for (const Sights &one : all)
            if (std::abs(best->pair.off(one, focal)) <= limit)
                now.push_back(one);
        const bool same = now.size() == kept.size();
        kept = now;
        if (kept.size() < kLeast)
            best.reset();
        else
            best = settle(*best, kept, focal);
        if (same)
            break;
    }
    if (!best) {
        found.problem = none;
        return found;
    }
    double squares = 0;
    for (const Sights &one : kept)
        squares += std::pow(best->pair.off(one, focal), 2);
    found.off = std::sqrt(squares / double(kept.size()));
    found.used = int(kept.size());
    if (found.off > (rough ? kMostOffRough : kMostOff)) {
        found.problem = none;
        return found;
    }
    const PhotoCamera now{calibration.right, best->pair.turn, best->pair.shift};
    found.right = placeOf(now);
    found.rightBy = (now.stands() - before.stands()).norm();
    found.rightTurned = Eigen::AngleAxisd(now.turn * before.turn.transpose()).angle() * 180 / M_PI;
    Eigen::Matrix<double, 6, 5> as = Eigen::Matrix<double, 6, 5>::Zero();
    as.topLeftCorner<3, 3>().setIdentity();
    as.bottomRightCorner<3, 2>() = best->pair.aside();
    // Whose subsets share pattern err together.
    Matrix5 together = best->normal;
    if (shared) {
        together.setZero();
        for (size_t i = 0; i < kept.size(); i++) {
            const QPointF a = sights.at(kept[i].which).left;
            for (size_t j = 0; j < kept.size(); j++) {
                const QPointF b = sights.at(kept[j].which).left;
                if (const double alike = (*shared)(int(std::lround(a.x() - b.x())), int(std::lround(a.y() - b.y()))); alike > 0)
                    together += alike * best->by[i] * best->by[j].transpose();
            }
        }
    }
    const Matrix5 inverse = best->normal.inverse();
    Eigen::Map<Matrix6>(found.rightSpread.data()) = squares / double(kept.size() - 5) * as * inverse * together * inverse * as.transpose();
    return found;
}

static double between(const SpacePoint &a, const SpacePoint &b)
{
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

void heldToLength(const StereoCalibration &calibration, CamerasMoved &cameras, const std::array<SpacePoint, 2> &before,
                  const std::array<GroundSight, 2> &now)
{
    const StereoSurface surface(calibration, cameras.left, cameras.right);
    const double times = between(before[0], before[1])
                         / between(surface.locate(now[0].left, now[0].right), surface.locate(now[1].left, now[1].right));
    if (!(times > 0) || !std::isfinite(times)) {
        cameras.problem = QObject::tr("The length that stayed the same could not be measured on both moments.");
        return;
    }
    const PhotoCamera stood = cameraAt(calibration.right, rightPlace(calibration));
    cameras.apart = times;
    // as seen from the left camera, which is where it was
    for (double &along : cameras.right.shift)
        along *= times;
    Eigen::Map<Matrix6> spread(cameras.rightSpread.data());
    spread.bottomRows<3>() *= times;
    spread.rightCols<3>() *= times;
    cameras.rightBy = (cameraAt(calibration.right, cameras.right).stands() - stood.stands()).norm();
}

void heldStill(const StereoCalibration &calibration, CamerasMoved &cameras, const QVector<SpacePoint> &before, const QVector<SpacePoint> &now)
{
    Eigen::Matrix3Xd was(3, before.size()), is(3, before.size());
    int n = 0;
    for (int i = 0; i < before.size(); i++) {
        const SpacePoint &a = before.at(i), &b = now.at(i);
        if (!a.isMeasured() || !b.isMeasured())
            continue;
        was.col(n) = Vector3d(a.x, a.y, a.z);
        is.col(n++) = Vector3d(b.x, b.y, b.z);
    }
    if (n < 3)
        return;
    const Eigen::Matrix4d back = Eigen::umeyama(is.leftCols(n), was.leftCols(n), false);
    // A place seen as it is now, p, lies at back * p: the cameras stand to that as they stood to p.
    const Matrix3d turn = back.topLeftCorner<3, 3>().transpose();
    const Vector3d shift = -(turn * back.topRightCorner<3, 1>());
    for (CameraPlace *place : {&cameras.left, &cameras.right}) {
        const PhotoCamera one = cameraAt(calibration.left, *place);
        *place = placeOf({one.n, one.turn * turn, one.turn * shift + one.shift});
    }
}

TurnUncertain turnUncertain(const StereoCalibration &calibration, const CamerasMoved &cameras, const QVector<GroundSight> &sights,
                            const QVector<GroundSight> &length)
{
    TurnUncertain left;
    left.places.assign(size_t(sights.size()), {});
    const Eigen::SelfAdjointEigenSolver<Matrix6> spread(Eigen::Map<const Matrix6>(cameras.rightSpread.data()));
    const PhotoCamera right = cameraAt(calibration.right, cameras.right);
    double held = 0;
    const auto placed = [&](const PhotoCamera &by) {
        const StereoSurface surface(calibration, cameras.left, placeOf(by));
        double times = 1;
        if (length.size() == 2) {
            const double is = between(surface.locate(length[0].left, length[0].right), surface.locate(length[1].left, length[1].right));
            held = held > 0 ? held : is;
            times = held / is;
        }
        Eigen::Matrix3Xd at(3, sights.size());
        for (int i = 0; i < sights.size(); i++) {
            const SpacePoint p = surface.locate(sights.at(i).left, sights.at(i).right);
            at.col(i) = times * Vector3d(p.x, p.y, p.z);
        }
        return at;
    };
    const Eigen::Matrix3Xd is = placed(right);
    if (is.cols() < 3 || !is.allFinite())
        return left;
    const Vector3d middle = is.rowwise().mean();
    const Eigen::Matrix3Xd about = is.colwise() - middle;
    const Eigen::SelfAdjointEigenSolver<Matrix3d> shape(about * about.transpose());
    // What the length itself may be off by stretches everything about the middle.
    const double even = length.size() == 2 ? cameras.lengthSure * cameras.lengthSure : 0.0;
    double squares[2] = {even, even};
    for (int i = 0; even > 0 && i < about.cols(); i++) {
        const Vector3d e = about.col(i);
        left.places[size_t(i)] = {even * e.x() * e.x(), even * e.x() * e.y(), even * e.x() * e.z(),
                                  even * e.y() * e.y(), even * e.y() * e.z(), even * e.z() * e.z()};
    }
    for (int k = 0; k < 6; k++) {
        if (!(spread.eigenvalues()[k] > 0))
            continue;
        const Vector6 step = std::sqrt(spread.eigenvalues()[k]) * spread.eigenvectors().col(k);
        const Matrix3d turn = turnedBy(step.head<3>());
        const Eigen::Matrix3Xd other = placed({right.n, turn * right.turn, turn * right.shift + step.tail<3>()});
        if (!other.allFinite())
            return left;
        const Eigen::Matrix4d back = Eigen::umeyama(other, is, false);
        const Eigen::Matrix3Xd off = ((back.topLeftCorner<3, 3>() * other).colwise() + back.topRightCorner<3, 1>()) - is;
        for (int i = 0; i < off.cols(); i++) {
            const Vector3d e = off.col(i);
            const double add[6] = {e.x() * e.x(), e.x() * e.y(), e.x() * e.z(), e.y() * e.y(), e.y() * e.z(), e.z() * e.z()};
            for (int a = 0; a < 6; a++)
                left.places[size_t(i)][size_t(a)] += add[a];
        }
        // how the two long directions of the points stretch
        for (int d = 0; d < 2; d++) {
            const Vector3d way = shape.eigenvectors().col(2 - d);
            squares[d] += std::pow(way.dot(off * about.transpose() * way) / shape.eigenvalues()[2 - d], 2);
        }
    }
    left.stretch = std::sqrt(std::max(squares[0], squares[1]));
    return left;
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
