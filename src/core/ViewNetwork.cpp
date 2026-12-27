#include "core/ViewNetwork.h"

#include <QMap>
#include <QObject>

#include <opencv2/calib3d.hpp>

#include <Eigen>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kLens = 8;        // fx fy cx cy k1 k2 p1 p2

struct State
{
    Eigen::Matrix<double, kLens, 1> lens;
    std::vector<cv::Vec3d> turn, shift;
    std::vector<cv::Point3d> points;
};

cv::Matx33d cameraMatrix(const Eigen::Matrix<double, kLens, 1> &l) { return {l[0], 0, l[2], 0, l[1], l[3], 0, 0, 1}; }
cv::Vec4d lensOf(const Eigen::Matrix<double, kLens, 1> &l) { return {l[4], l[5], l[6], l[7]}; }

// What one photograph shows: dots with a known place, then points without one.
struct Shown
{
    std::vector<cv::Point3d> dots;
    std::vector<cv::Point2d> dotsAt;
    std::vector<int> points;
    std::vector<cv::Point2d> pointsAt;
    std::vector<double> sigma;
};

// Least squares by Levenberg and Marquardt, the points taken out of the equations: there are
// hundreds of them, and each has to do only with the photographs that show it.
class Solver
{
public:
    Solver(std::vector<Shown> shown, State state) : m_shown(std::move(shown)), m_state(std::move(state)) {}

    double dotSigma = 1.0;

    double cost(const State &s, std::vector<double> *dots = nullptr, std::vector<double> *sights = nullptr) const
    {
        double sum = 0;
        for (size_t v = 0; v < m_shown.size(); v++) {
            const Shown &shown = m_shown[v];
            const std::vector<cv::Point2d> at = project(s, v);
            double d = 0, p = 0;
            for (size_t i = 0; i < at.size(); i++) {
                const bool dot = i < shown.dots.size();
                const cv::Point2d off = at[i] - (dot ? shown.dotsAt[i] : shown.pointsAt[i - shown.dots.size()]);
                const double square = off.dot(off), sigma = dot ? dotSigma : shown.sigma[i - shown.dots.size()];
                (dot ? d : p) += square;
                sum += square / (sigma * sigma);
            }
            if (dots)
                dots->push_back(shown.dots.empty() ? 0 : std::sqrt(d / double(shown.dots.size())));
            if (sights)
                sights->push_back(shown.points.empty() ? 0 : std::sqrt(p / double(shown.points.size())));
        }
        return sum;
    }

    bool solve()
    {
        double now = cost(m_state), damping = 1e-4;
        for (int round = 0; round < 100; round++) {
            assemble();
            bool better = false;
            for (int tries = 0; tries < 12 && !better; tries++) {
                State next = m_state;
                if (step(damping, &next)) {
                    const double then = cost(next);
                    if (std::isfinite(then) && then <= now) {
                        const bool settled = now - then < 1e-10 * now;
                        m_state = next;
                        now = then;
                        damping = std::max(1e-12, damping / 10);
                        if (settled)
                            return true;
                        better = true;
                        continue;
                    }
                }
                damping *= 10;
            }
            if (!better)
                return true;        // no step helps: this is the bottom, to rounding
        }
        return false;
    }

    // The uncertainty of the lens, and of every point with all it hangs on.
    bool uncertainties(Eigen::MatrixXd *spread, std::vector<Eigen::Matrix3d> *points)
    {
        assemble();
        const Eigen::MatrixXd reduced = reduce(0, nullptr);
        const Eigen::LDLT<Eigen::MatrixXd> solver(reduced);
        if (solver.info() != Eigen::Success || !solver.isPositive())
            return false;
        const Eigen::MatrixXd all = solver.solve(Eigen::MatrixXd::Identity(reduced.rows(), reduced.cols()));
        *spread = all;
        points->clear();
        for (size_t p = 0; p < m_state.points.size(); p++) {
            const Eigen::Matrix3d inverse = m_own[p].inverse();
            const std::vector<int> &at = m_where[p];
            Eigen::MatrixXd part(at.size(), at.size());
            for (size_t i = 0; i < at.size(); i++)
                for (size_t j = 0; j < at.size(); j++)
                    part(Eigen::Index(i), Eigen::Index(j)) = all(at[i], at[j]);
            const Eigen::MatrixXd carried = m_shared[p] * inverse;
            points->push_back(inverse + carried.transpose() * part * carried);
        }
        return true;
    }

    const State &state() const { return m_state; }

private:
    std::vector<cv::Point2d> project(const State &s, size_t v, cv::Mat *slopes = nullptr) const
    {
        std::vector<cv::Point3d> all = m_shown[v].dots;
        for (int p : m_shown[v].points)
            all.push_back(s.points[size_t(p)]);
        std::vector<cv::Point2d> at;
        if (all.empty())
            return at;
        if (slopes)
            cv::projectPoints(all, s.turn[v], s.shift[v], cameraMatrix(s.lens), lensOf(s.lens), at, *slopes);
        else
            cv::projectPoints(all, s.turn[v], s.shift[v], cameraMatrix(s.lens), lensOf(s.lens), at);
        return at;
    }

    void assemble()
    {
        const int size = kLens + 6 * int(m_shown.size());
        m_cameras = Eigen::MatrixXd::Zero(size, size);
        m_right = Eigen::VectorXd::Zero(size);
        const size_t count = m_state.points.size();
        m_own.assign(count, Eigen::Matrix3d::Zero());
        m_pull.assign(count, Eigen::Vector3d::Zero());
        m_where.assign(count, {});
        std::vector<std::vector<size_t>> seen(count);
        for (size_t v = 0; v < m_shown.size(); v++)
            for (int p : m_shown[v].points)
                seen[size_t(p)].push_back(v);
        m_shared.assign(count, {});
        for (size_t p = 0; p < count; p++) {
            for (int i = 0; i < kLens; i++)
                m_where[p].push_back(i);
            for (size_t v : seen[p])
                for (int i = 0; i < 6; i++)
                    m_where[p].push_back(kLens + 6 * int(v) + i);
            m_shared[p] = Eigen::MatrixXd::Zero(Eigen::Index(m_where[p].size()), 3);
        }
        for (size_t v = 0; v < m_shown.size(); v++) {
            const Shown &shown = m_shown[v];
            cv::Mat slopes;
            const std::vector<cv::Point2d> at = project(m_state, v, &slopes);
            cv::Matx33d turned;
            cv::Rodrigues(m_state.turn[v], turned);
            for (size_t i = 0; i < at.size(); i++) {
                const bool dot = i < shown.dots.size();
                const size_t k = dot ? 0 : i - shown.dots.size();
                const cv::Point2d off = (dot ? shown.dotsAt[i] : shown.pointsAt[k]) - at[i];
                const double weight = 1 / (dot ? dotSigma : shown.sigma[k]);
                Eigen::Matrix<double, 2, kLens + 6> a;
                // OpenCV's columns: turn, shift, f, c, k1 k2 p1 p2
                for (int r = 0; r < 2; r++) {
                    const double *row = slopes.ptr<double>(int(2 * i) + r);
                    for (int c = 0; c < kLens; c++)
                        a(r, c) = weight * row[6 + c];
                    for (int c = 0; c < 6; c++)
                        a(r, kLens + c) = weight * row[c];
                }
                const Eigen::Vector2d miss = weight * Eigen::Vector2d(off.x, off.y);
                const int here = kLens + 6 * int(v);
                m_cameras.topLeftCorner<kLens, kLens>() += a.leftCols<kLens>().transpose() * a.leftCols<kLens>();
                m_cameras.block<kLens, 6>(0, here) += a.leftCols<kLens>().transpose() * a.rightCols<6>();
                m_cameras.block<6, 6>(here, here) += a.rightCols<6>().transpose() * a.rightCols<6>();
                m_right.head<kLens>() += a.leftCols<kLens>().transpose() * miss;
                m_right.segment<6>(here) += a.rightCols<6>().transpose() * miss;
                if (dot)
                    continue;
                Eigen::Matrix<double, 2, 3> b;
                const Eigen::Matrix<double, 2, 3> byShift = a.rightCols<3>();
                for (int r = 0; r < 2; r++)
                    for (int c = 0; c < 3; c++)
                        b(r, c) = byShift(r, 0) * turned(0, c) + byShift(r, 1) * turned(1, c) + byShift(r, 2) * turned(2, c);
                const size_t p = size_t(shown.points[k]);
                m_own[p] += b.transpose() * b;
                m_pull[p] += b.transpose() * miss;
                const Eigen::Index place = kLens + 6 * Eigen::Index(std::find(seen[p].begin(), seen[p].end(), v) - seen[p].begin());
                m_shared[p].topRows(kLens) += a.leftCols<kLens>().transpose() * b;
                m_shared[p].middleRows(place, 6) += a.rightCols<6>().transpose() * b;
            }
        }
        m_cameras.triangularView<Eigen::StrictlyLower>() = m_cameras.transpose().triangularView<Eigen::StrictlyLower>();
    }

    Eigen::MatrixXd reduce(double damping, Eigen::VectorXd *right) const
    {
        Eigen::MatrixXd reduced = m_cameras;
        reduced.diagonal() *= 1 + damping;
        if (right)
            *right = m_right;
        for (size_t p = 0; p < m_own.size(); p++) {
            Eigen::Matrix3d own = m_own[p];
            own.diagonal() *= 1 + damping;
            const Eigen::MatrixXd times = m_shared[p] * own.inverse();
            const Eigen::MatrixXd off = times * m_shared[p].transpose();
            const std::vector<int> &at = m_where[p];
            for (size_t i = 0; i < at.size(); i++)
                for (size_t j = 0; j < at.size(); j++)
                    reduced(at[i], at[j]) -= off(Eigen::Index(i), Eigen::Index(j));
            if (right) {
                const Eigen::VectorXd pulled = times * m_pull[p];
                for (size_t i = 0; i < at.size(); i++)
                    (*right)[at[i]] -= pulled[Eigen::Index(i)];
            }
        }
        return reduced;
    }

    bool step(double damping, State *next) const
    {
        Eigen::VectorXd right;
        const Eigen::MatrixXd reduced = reduce(damping, &right);
        const Eigen::LDLT<Eigen::MatrixXd> solver(reduced);
        if (solver.info() != Eigen::Success || !solver.isPositive())
            return false;
        const Eigen::VectorXd by = solver.solve(right);
        next->lens += by.head<kLens>();
        for (size_t v = 0; v < m_shown.size(); v++)
            for (int i = 0; i < 3; i++) {
                next->turn[v][i] += by[kLens + 6 * int(v) + i];
                next->shift[v][i] += by[kLens + 6 * int(v) + 3 + i];
            }
        for (size_t p = 0; p < m_own.size(); p++) {
            Eigen::Matrix3d own = m_own[p];
            own.diagonal() *= 1 + damping;
            Eigen::Vector3d pull = m_pull[p];
            for (size_t i = 0; i < m_where[p].size(); i++)
                pull -= m_shared[p].row(Eigen::Index(i)).transpose() * by[m_where[p][i]];
            const Eigen::Vector3d move = own.ldlt().solve(pull);
            next->points[p] += cv::Point3d(move[0], move[1], move[2]);
        }
        return by.allFinite();
    }

    std::vector<Shown> m_shown;
    State m_state;
    Eigen::MatrixXd m_cameras;
    Eigen::VectorXd m_right;
    std::vector<Eigen::Matrix3d> m_own;
    std::vector<Eigen::Vector3d> m_pull;
    std::vector<Eigen::MatrixXd> m_shared;      // rows as m_where says, a column for x, y and z
    std::vector<std::vector<int>> m_where;
};

struct Ray
{
    cv::Vec3d about;
    cv::Matx33d turn;
    cv::Vec3d shift;
    cv::Vec2d at;       // on the plane one away, the lens undone
};

cv::Vec2d undone(const cv::Matx33d &matrix, const cv::Vec4d &lens, QPointF place)
{
    cv::Mat out;
    cv::undistortPoints(std::vector<cv::Point2d>{{place.x(), place.y()}}, out, matrix, lens, cv::noArray(), cv::noArray(),
                        cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 50, 1e-12));
    return out.at<cv::Vec2d>(0);
}

// Straight to a place: the least sum of squares of the rays' own equations.
bool start(const std::vector<Ray> &rays, cv::Vec3d *place)
{
    Eigen::Matrix3d a = Eigen::Matrix3d::Zero();
    Eigen::Vector3d b = Eigen::Vector3d::Zero();
    for (const Ray &r : rays)
        for (int i = 0; i < 2; i++) {
            Eigen::Vector3d row;
            for (int c = 0; c < 3; c++)
                row[c] = r.turn(i, c) - r.at[i] * r.turn(2, c);
            a += row * row.transpose();
            b -= row * (r.shift[i] - r.at[i] * r.shift[2]);
        }
    const Eigen::Vector3d x = a.ldlt().solve(b);
    *place = {x[0], x[1], x[2]};
    return x.allFinite();
}

} // namespace

std::array<double, 3> ViewPlace::camera() const
{
    cv::Matx33d r;
    cv::Rodrigues(cv::Vec3d(turn[0], turn[1], turn[2]), r);
    const cv::Vec3d at = -(r.t() * cv::Vec3d(shift[0], shift[1], shift[2]));
    return {at[0], at[1], at[2]};
}

QPointF seenBy(const ViewNetwork &network, int view, const SpacePoint &place)
{
    const ViewPlace &v = network.views.at(view);
    const CameraNumbers &n = network.camera;
    cv::Matx33d turn;
    cv::Rodrigues(cv::Vec3d(v.turn[0], v.turn[1], v.turn[2]), turn);
    const cv::Vec3d c = turn * cv::Vec3d(place.x, place.y, place.z) + cv::Vec3d(v.shift[0], v.shift[1], v.shift[2]);
    if (!(c[2] > 0))
        return {SpacePoint::kNone, SpacePoint::kNone};
    const double x = c[0] / c[2], y = c[1] / c[2], r = x * x + y * y, out = 1 + r * (n.k1 + r * n.k2);
    return {n.fx * (x * out + 2 * n.p1 * x * y + n.p2 * (r + 2 * x * x)) + n.cx,
            n.fy * (y * out + n.p1 * (r + 2 * y * y) + 2 * n.p2 * x * y) + n.cy};
}

Located locateFully(const ViewNetwork &network, const QVector<Sight> &sights)
{
    Located found;
    if (sights.size() < 2)
        return found;
    const CameraNumbers &n = network.camera;
    const cv::Matx33d matrix(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1);
    const cv::Vec4d lens(n.k1, n.k2, n.p1, n.p2);
    std::vector<Ray> rays;
    for (const Sight &s : sights) {
        const ViewPlace &v = network.views.at(s.view);
        Ray r;
        r.about = {v.turn[0], v.turn[1], v.turn[2]};
        cv::Rodrigues(r.about, r.turn);
        r.shift = {v.shift[0], v.shift[1], v.shift[2]};
        r.at = undone(matrix, lens, s.place);
        rays.push_back(r);
    }
    cv::Vec3d at;
    if (!start(rays, &at))
        return found;
    const Eigen::Index count = sights.size();
    Eigen::Matrix<double, Eigen::Dynamic, 3> a(2 * count, 3);
    Eigen::MatrixXd byCamera = Eigen::MatrixXd::Zero(2 * count, network.spread.cols());
    Eigen::VectorXd miss(2 * count), weight(2 * count);
    Eigen::Matrix3d sure;
    for (int round = 0; round < 10; round++) {
        for (Eigen::Index i = 0; i < count; i++) {
            const Ray &r = rays[size_t(i)];
            if (!((r.turn * at + r.shift)[2] > 0))
                return found;
            std::vector<cv::Point2d> seen;
            cv::Mat slopes;
            cv::projectPoints(std::vector<cv::Point3d>{{at[0], at[1], at[2]}}, r.about, r.shift, matrix, lens, seen, slopes);
            const QPointF off = sights.at(i).place - QPointF(seen[0].x, seen[0].y);
            for (int k = 0; k < 2; k++) {
                const Eigen::Index row = 2 * i + k;
                const double *by = slopes.ptr<double>(k);
                miss[row] = k ? off.y() : off.x();
                weight[row] = 1 / (sights.at(i).sigma * sights.at(i).sigma);
                for (int c = 0; c < 3; c++)
                    a(row, c) = by[3] * r.turn(0, c) + by[4] * r.turn(1, c) + by[5] * r.turn(2, c);
                if (byCamera.cols() > 0) {
                    for (int c = 0; c < kLens; c++)
                        byCamera(row, c) = by[6 + c];
                    for (int c = 0; c < 6; c++)
                        byCamera(row, kLens + 6 * sights.at(i).view + c) = by[c];
                }
            }
        }
        sure = (a.transpose() * weight.asDiagonal() * a).inverse();
        const Eigen::Vector3d by = sure * (a.transpose() * (weight.asDiagonal() * miss));
        if (!by.allFinite())
            return found;
        at += cv::Vec3d(by[0], by[1], by[2]);
        if (by.norm() < 1e-9 * cv::norm(at) + 1e-12)
            break;
    }
    if (!sure.allFinite() || !(sure.diagonal().minCoeff() > 0))
        return found;
    found.bySights = sure * a.transpose() * weight.asDiagonal();
    found.byCameras = -found.bySights * byCamera;
    SpacePoint &point = found.point;
    point.x = at[0];
    point.y = at[1];
    point.z = at[2];
    point.mismatch = std::sqrt(miss.squaredNorm() / double(count));
    const double six[6] = {sure(0, 0), sure(0, 1), sure(0, 2), sure(1, 1), sure(1, 2), sure(2, 2)};
    std::copy_n(six, 6, point.covariance);
    return found;
}

SpacePoint locate(const ViewNetwork &network, const QVector<Sight> &sights)
{
    return locateFully(network, sights).point;
}

namespace {

constexpr int kLeastDots = 8;
constexpr int kLeastMarkers = 2;    // of one alone, seen small, two places fit nearly alike

// The photographs in the order they can be placed, the board's first; a marker is known from two on.
QVector<int> inReach(const QVector<BoardView> &views, const QVector<FixedMarker> &markers)
{
    QVector<int> order;
    QMap<int, int> seen;
    const auto take = [&](int view) {
        order.append(view);
        for (const FixedMarker &m : markers)
            if (m.view == view)
                seen[m.number]++;
    };
    for (int v = 0; v < views.size(); v++)
        if (views.at(v).dots.size() >= kLeastDots)
            take(v);
    while (true) {
        QMap<int, int> known;
        for (const FixedMarker &m : markers)
            if (!order.contains(m.view) && seen.value(m.number) >= 2)
                known[m.view]++;
        int best = -1;
        for (auto it = known.cbegin(); it != known.cend(); ++it)
            if (it.value() >= kLeastMarkers && (best < 0 || it.value() > known.value(best)))
                best = it.key();
        if (best < 0)
            return order;
        take(best);
    }
}

} // namespace

QVector<int> outOfReach(const QVector<BoardView> &views, const QVector<FixedMarker> &markers)
{
    const QVector<int> order = inReach(views, markers);
    QVector<int> out;
    for (int v = 0; v < views.size(); v++)
        if (!order.contains(v))
            out.append(v);
    return out;
}

ViewNetwork solveViews(const QVector<std::array<double, 3>> &board, QSize picture, const QVector<BoardView> &views,
                       const QVector<Sight> &sights, const QVector<FixedMarker> &markers)
{
    ViewNetwork network;
    const auto refuse = [&](const QString &why) {
        ViewNetwork none;
        none.problem = why;
        return none;
    };
    std::vector<Shown> shown(size_t(views.size()));
    std::vector<std::vector<cv::Point3f>> flat;
    std::vector<std::vector<cv::Point2f>> flatAt;
    QVector<int> withBoard;
    for (qsizetype v = 0; v < views.size(); v++) {
        const BoardView &view = views.at(v);
        if (view.dots.size() < kLeastDots) {
            if (markers.isEmpty())
                return refuse(QObject::tr("Photograph %1 shows %2 of the board's dots. At least %3 are needed.")
                                  .arg(v + 1).arg(view.dots.size()).arg(kLeastDots));
            continue;
        }
        withBoard.append(int(v));
        flat.emplace_back();
        flatAt.emplace_back();
        for (qsizetype i = 0; i < view.dots.size(); i++) {
            const auto &p = board.at(view.dots.at(i));
            const QPointF at = view.places.at(i);
            shown[size_t(v)].dots.push_back({p[0], p[1], p[2]});
            shown[size_t(v)].dotsAt.push_back({at.x(), at.y()});
            flat.back().push_back(cv::Point3f(float(p[0]), float(p[1]), float(p[2])));
            flatAt.back().push_back(cv::Point2f(float(at.x()), float(at.y())));
        }
    }
    // four numbers for the lens need the board from several sides, or none of them means anything
    if (withBoard.size() < 3)
        return refuse(QObject::tr("%n photograph(s) of the board. At least three are needed, from places well apart.", nullptr, int(withBoard.size())));
    const QVector<int> order = inReach(views, markers);
    if (order.size() < views.size())
        return refuse(QObject::tr("Photograph %1 shows neither the board nor enough markers that others show too.")
                          .arg(outOfReach(views, markers).first() + 1));

    // On the board alone, which says how sure a dot is.
    State state;
    std::vector<Shown> boardOnly;
    try {
        const cv::Matx33d first = cv::initCameraMatrix2D(flat, flatAt, cv::Size(picture.width(), picture.height()));
        state.lens << first(0, 0), first(1, 1), first(0, 2), first(1, 2), 0, 0, 0, 0;
        if (!state.lens.allFinite() || !(state.lens[0] > 0) || !(state.lens[1] > 0))
            return refuse(QObject::tr("The camera could not be found from the board. Photograph it from more sides."));
        for (int v : withBoard) {
            const Shown &s = shown[size_t(v)];
            cv::Vec3d turn, shift;
            if (!cv::solvePnP(s.dots, s.dotsAt, cameraMatrix(state.lens), cv::noArray(), turn, shift, false, cv::SOLVEPNP_IPPE))
                return refuse(QObject::tr("The place of the camera could not be found from the board."));
            state.turn.push_back(turn);
            state.shift.push_back(shift);
            boardOnly.push_back(s);
        }
    } catch (const cv::Exception &) {
        return refuse(QObject::tr("The camera could not be found from the board. Photograph it from more sides."));
    }
    Solver first(boardOnly, state);
    if (!first.solve())
        return refuse(QObject::tr("The places of the camera did not settle. Is it the same camera, with the same focus, in every photograph?"));
    double squares = first.cost(first.state());
    qsizetype numbers = -(kLens + 6 * withBoard.size());
    for (const Shown &s : boardOnly)
        numbers += 2 * qsizetype(s.dots.size());
    if (numbers < 1)
        return refuse(QObject::tr("The photographs show too few of the board's dots."));
    network.dotSigma = std::max(1e-6, std::sqrt(squares / double(numbers)));

    // The others by the markers, one after another. Only a start: nothing is held to it.
    state = first.state();
    state.turn.assign(shown.size(), {});
    state.shift.assign(shown.size(), {});
    for (qsizetype i = 0; i < withBoard.size(); i++) {
        state.turn[size_t(withBoard.at(i))] = first.state().turn[size_t(i)];
        state.shift[size_t(withBoard.at(i))] = first.state().shift[size_t(i)];
    }
    // The markers' corners, numbered after the specimen's points.
    int count = 0;
    for (const Sight &s : sights)
        count = std::max(count, s.point + 1);
    const int points = count;
    QMap<int, int> cornersOf;
    QVector<Sight> corners;
    for (const FixedMarker &m : markers) {
        if (!cornersOf.contains(m.number)) {
            cornersOf[m.number] = count;
            count += 4;
        }
        for (int c = 0; c < 4; c++)
            corners.append({m.view, cornersOf.value(m.number) + c, m.corner[size_t(c)], m.sigma});
    }
    const auto setPlaces = [&](const State &s) {
        CameraNumbers &c = network.camera;
        c = {s.lens[0], s.lens[1], s.lens[2], s.lens[3], s.lens[4], s.lens[5], s.lens[6], s.lens[7], 0};
        network.views.clear();
        for (size_t v = 0; v < shown.size(); v++) {
            ViewPlace place;
            for (size_t i = 0; i < 3; i++) {
                place.turn[i] = s.turn[v][int(i)];
                place.shift[i] = s.shift[v][int(i)];
            }
            network.views.append(place);
        }
    };
    setPlaces(state);
    for (qsizetype n = withBoard.size(); n < order.size(); n++) {
        const QVector<int> placed = order.first(n);
        std::vector<cv::Point3d> known;
        std::vector<cv::Point2d> at;
        for (const Sight &here : std::as_const(corners)) {
            if (here.view != order.at(n))
                continue;
            QVector<Sight> its;
            for (const Sight &s : std::as_const(corners))
                if (s.point == here.point && placed.contains(s.view))
                    its.append(s);
            const SpacePoint place = locate(network, its);
            if (place.isMeasured()) {
                known.push_back({place.x, place.y, place.z});
                at.push_back({here.place.x(), here.place.y()});
            }
        }
        cv::Vec3d turn, shift;
        bool found = false;
        try {
            found = known.size() >= 4 * size_t(kLeastMarkers)
                    && cv::solvePnP(known, at, cameraMatrix(state.lens), lensOf(state.lens), turn, shift, false, cv::SOLVEPNP_SQPNP);
        } catch (const cv::Exception &) {
        }
        if (!found)
            return refuse(QObject::tr("The place of the camera in photograph %1 could not be found from the markers.").arg(order.at(n) + 1));
        state.turn[size_t(order.at(n))] = turn;
        state.shift[size_t(order.at(n))] = shift;
        setPlaces(state);
    }

    const auto fill = [&](Solver &solver, int points) {
        const State &s = solver.state();
        std::vector<double> dots, others;
        solver.cost(s, &dots, &others);
        setPlaces(s);
        for (size_t v = 0; v < shown.size(); v++) {
            network.views[qsizetype(v)].error = dots[v];
            network.views[qsizetype(v)].sightError = others[v];
        }
        network.points.fill(SpacePoint(), points);
    };
    QVector<QVector<Sight>> of(count);
    for (const Sight &s : sights)
        of[s.point].append(s);
    for (const Sight &s : std::as_const(corners))
        of[s.point].append(s);
    std::vector<int> kept(size_t(count), -1);
    for (int p = 0; p < count; p++) {
        const SpacePoint at = locate(network, of.at(p));
        if (!at.isMeasured())
            continue;
        kept[size_t(p)] = int(state.points.size());
        state.points.push_back({at.x, at.y, at.z});
        for (const Sight &s : of.at(p)) {
            shown[size_t(s.view)].points.push_back(kept[size_t(p)]);
            shown[size_t(s.view)].pointsAt.push_back({s.place.x(), s.place.y()});
            shown[size_t(s.view)].sigma.push_back(s.sigma);
        }
    }

    Solver all(shown, state);
    all.dotSigma = network.dotSigma;
    if (!all.solve())
        return refuse(QObject::tr("The places of the camera did not settle with the specimen's points in them."));
    fill(all, points);
    std::vector<Eigen::Matrix3d> sure;
    if (!all.uncertainties(&network.spread, &sure))
        return refuse(QObject::tr("These photographs do not say where the camera stood. Take them from places farther apart."));
    const Eigen::VectorXd lens = network.spread.diagonal().head(kLens).cwiseMax(0).cwiseSqrt();
    network.cameraUncertainty = {lens[0], lens[1], lens[2], lens[3], lens[4], lens[5], lens[6], lens[7], 0};
    for (int p = 0; p < points; p++) {
        if (kept[size_t(p)] < 0)
            continue;
        const cv::Point3d &at = all.state().points[size_t(kept[size_t(p)])];
        const Eigen::Matrix3d &c = sure[size_t(kept[size_t(p)])];
        SpacePoint &point = network.points[p];
        point = locate(network, of.at(p));      // for its mismatch
        point.x = at.x;
        point.y = at.y;
        point.z = at.z;
        const double six[6] = {c(0, 0), c(0, 1), c(0, 2), c(1, 1), c(1, 2), c(2, 2)};
        std::copy_n(six, 6, point.covariance);
    }
    return network;
}

Drift driftOver(const ViewNetwork &byBoard, const QVector<int> &views, const QVector<Sight> &sights)
{
    Drift drift;
    const Eigen::Index cameras = byBoard.spread.cols();
    if (views.size() < 3 || cameras == 0)
        return drift;
    QMap<int, QVector<Sight>> points;
    for (const Sight &s : sights)
        if (views.contains(s.view))
            points[s.point].append(s);

    const CameraNumbers &n = byBoard.camera;
    const cv::Matx33d matrix(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1);
    const cv::Vec4d lens(n.k1, n.k2, n.p1, n.p2);
    // The cameras' places as far as the board leaves them open, and the movement; every point is taken
    // out of the equations as it comes.
    Eigen::MatrixXd all = Eigen::MatrixXd::Zero(cameras + 3, cameras + 3);
    Eigen::VectorXd right = Eigen::VectorXd::Zero(cameras + 3);
    double squares = 0;
    qsizetype numbers = -3;
    for (const QVector<Sight> &its : std::as_const(points)) {
        if (its.size() < 3)
            continue;       // two place it, and say nothing else
        const SpacePoint at = locate(byBoard, its);
        if (!at.isMeasured())
            continue;
        const Eigen::Index rows = 2 * its.size();
        Eigen::MatrixXd a = Eigen::MatrixXd::Zero(rows, cameras + 3);
        Eigen::Matrix<double, Eigen::Dynamic, 3> b(rows, 3);
        Eigen::VectorXd miss(rows);
        for (Eigen::Index i = 0; i < its.size(); i++) {
            const Sight &s = its.at(i);
            const ViewPlace &v = byBoard.views.at(s.view);
            const cv::Vec3d about(v.turn[0], v.turn[1], v.turn[2]), shift(v.shift[0], v.shift[1], v.shift[2]);
            cv::Matx33d turn;
            cv::Rodrigues(about, turn);
            std::vector<cv::Point2d> seen;
            cv::Mat slopes;
            cv::projectPoints(std::vector<cv::Point3d>{{at.x, at.y, at.z}}, about, shift, matrix, lens, seen, slopes);
            const double when = double(views.indexOf(s.view)) / double(views.size() - 1) - 0.5;
            for (int k = 0; k < 2; k++) {
                const Eigen::Index row = 2 * i + k;
                const double *by = slopes.ptr<double>(k);
                miss[row] = (k ? s.place.y() - seen[0].y : s.place.x() - seen[0].x) / s.sigma;
                for (int c = 0; c < 3; c++)
                    b(row, c) = (by[3] * turn(0, c) + by[4] * turn(1, c) + by[5] * turn(2, c)) / s.sigma;
                for (int c = 0; c < kLens; c++)
                    a(row, c) = by[6 + c] / s.sigma;
                for (int c = 0; c < 6; c++)
                    a(row, kLens + 6 * s.view + c) = by[c] / s.sigma;
                for (int c = 0; c < 3; c++)
                    a(row, cameras + c) = when * b(row, c);
            }
        }
        const Eigen::Matrix<double, 3, Eigen::Dynamic> out = (b.transpose() * b).ldlt().solve(b.transpose());
        a -= (b * (out * a)).eval();
        miss -= (b * (out * miss)).eval();
        if (!a.allFinite() || !miss.allFinite())
            continue;
        all += a.transpose() * a;
        right += a.transpose() * miss;
        squares += miss.squaredNorm();
        numbers += rows - 3;
    }
    if (numbers < 3)
        return drift;
    // The board's say on where the cameras were, in their own units, which differ a millionfold.
    const Eigen::VectorXd unit = byBoard.spread.diagonal().cwiseSqrt();
    if (!(unit.minCoeff() > 0))
        return drift;
    const Eigen::MatrixXd scaled = unit.cwiseInverse().asDiagonal() * byBoard.spread * unit.cwiseInverse().asDiagonal();
    all.topLeftCorner(cameras, cameras) += unit.cwiseInverse().asDiagonal()
                                           * scaled.ldlt().solve(Eigen::MatrixXd::Identity(cameras, cameras)).eval()
                                           * unit.cwiseInverse().asDiagonal();
    const Eigen::LDLT<Eigen::MatrixXd> solver(all);
    if (solver.info() != Eigen::Success || !solver.isPositive())
        return drift;
    const Eigen::VectorXd found = solver.solve(right);
    // Where the matches are worse than was said of them, so is this.
    const double left = std::max(1.0, (squares - found.dot(right)) / double(numbers));
    Eigen::MatrixXd ends = Eigen::MatrixXd::Zero(cameras + 3, 3);
    ends.bottomRows<3>().setIdentity();
    drift.by = found.tail<3>();
    drift.spread = left * solver.solve(ends).bottomRows<3>();
    drift.known = drift.by.allFinite() && drift.spread.allFinite();
    return drift;
}
