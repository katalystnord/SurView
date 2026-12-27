#include "core/BoardStill.h"

#include <QMap>

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kViews = 3;               // with two, nothing tells a marker read wrong
constexpr double kCorner = 0.05;        // px, how well a corner is read at best
// Its places miss each other by more than this part of its own side, rms: a number read wrong, or two markers
// alike. ⚑ Not so many pixels: where the camera stood is unsure too, by more of them in a larger picture.
constexpr double kNotTheSame = 0.05;
// Of three numbers that are only noise, the square of their size over the uncertainty is above this once in
// 10,000 times.
constexpr double kNoise = 21.1;

using Bs = Eigen::Matrix<double, 3, Eigen::Dynamic>;

struct Seen
{
    bool known = false;
    Located corner[4];
    double sigma = kCorner;     // px
    SpacePoint middle;
};

Eigen::Vector3d at(const SpacePoint &p) { return {p.x, p.y, p.z}; }

Seen place(const ViewNetwork &network, const QVector<const MarkerSight *> &its)
{
    Seen seen;
    if (its.size() < kViews)
        return seen;
    double squares = 0;
    Eigen::Vector3d middle = Eigen::Vector3d::Zero();
    for (int c = 0; c < 4; c++) {
        QVector<Sight> sights;
        for (const MarkerSight *s : its)
            sights.append({s->view, 0, s->corner[c], kCorner});
        seen.corner[c] = locateFully(network, sights);
        if (!seen.corner[c].point.isMeasured())
            return seen;
        squares += std::pow(seen.corner[c].point.mismatch, 2) * double(its.size());
        middle += at(seen.corner[c].point) / 4;
    }
    // what is left over, for the three numbers a corner took: `mismatch` is over both directions together
    const double left = std::sqrt(squares / (4.0 * double(2 * its.size() - 3)));
    double side = 0;
    for (const MarkerSight *s : its)
        side += std::hypot(s->corner[1].x() - s->corner[0].x(), s->corner[1].y() - s->corner[0].y()) / double(its.size());
    if (left > kNotTheSame * side)
        return seen;
    seen.sigma = std::max(kCorner, left);
    seen.middle.x = middle[0];
    seen.middle.y = middle[1];
    seen.middle.z = middle[2];
    seen.known = true;
    return seen;
}

Eigen::Matrix3d spreadOf(const ViewNetwork &network, const Seen &a, const Seen &b, int c)
{
    const Bs cameras = b.corner[c].byCameras - a.corner[c].byCameras;
    return cameras * network.spread * cameras.transpose()
           + a.sigma * a.sigma * a.corner[c].bySights * a.corner[c].bySights.transpose()
           + b.sigma * b.sigma * b.corner[c].bySights * b.corner[c].bySights.transpose();
}

MarkerAgainstBoard compare(const ViewNetwork &network, int number, const Seen &a, const Seen &b)
{
    MarkerAgainstBoard m;
    m.marker = number;
    m.by = -1;
    for (int c = 0; c < 4; c++) {
        const Eigen::Vector3d by = at(b.corner[c].point) - at(a.corner[c].point);
        const Eigen::Matrix3d spread = spreadOf(network, a, b, c);
        m.moved = m.moved || by.dot(spread.ldlt().solve(by)) > kNoise;
        if (by.norm() > m.by) {
            m.by = by.norm();
            m.sigma = std::sqrt(spread.trace() / 3);
        }
    }
    return m;
}

// Whether the markers lie to each other as they did.
bool asOne(const ViewNetwork &network, const QVector<QPair<Seen, Seen>> &went)
{
    for (int i = 0; i < went.size(); i++)
        for (int k = i + 1; k < went.size(); k++)
            for (int c = 0; c < 4; c++) {
                const Seen &a = went.at(i).first, &b = went.at(i).second, &d = went.at(k).first, &e = went.at(k).second;
                const Eigen::Vector3d was = at(d.corner[c].point) - at(a.corner[c].point), is = at(e.corner[c].point) - at(b.corner[c].point);
                const Eigen::Vector3d way = was.normalized();
                const double sure = way.dot((spreadOf(network, a, b, c) + spreadOf(network, d, e, c)) * way);
                if (std::pow(is.norm() - was.norm(), 2) > kNoise * sure)
                    return false;
            }
    return true;
}

// Whether `one` is shown not to have gone as `other` did.
bool apart(const ViewNetwork &network, const QPair<Seen, Seen> &one, const QPair<Seen, Seen> &other)
{
    for (int c = 0; c < 4; c++) {
        const auto by = [c](const QPair<Seen, Seen> &m) -> Eigen::Vector3d { return at(m.second.corner[c].point) - at(m.first.corner[c].point); };
        const Eigen::Vector3d between = by(one) - by(other);
        const Eigen::Matrix3d spread = spreadOf(network, one.first, one.second, c) + spreadOf(network, other.first, other.second, c);
        if (between.dot(spread.ldlt().solve(between)) > kNoise)
            return true;
    }
    return false;
}

} // namespace

double BoardStill::largest() const
{
    double most = 0;
    for (const MarkerAgainstBoard &m : markers)
        if (m.moved == (verdict != Stood) && !m.cannotTell)
            most = std::max(most, m.by);
    return most;
}

double BoardStill::sure() const
{
    double least = 0;
    for (const MarkerAgainstBoard &m : markers)
        if (m.moved == (verdict != Stood) && !m.cannotTell)
            least = least > 0 ? std::min(least, m.sigma) : m.sigma;
    return least;
}

QVector<int> BoardStill::numbers(bool moved) const
{
    QVector<int> all;
    for (const MarkerAgainstBoard &m : markers)
        if (m.moved == moved && !m.cannotTell)
            all.append(m.marker);
    return all;
}

QVector<int> BoardStill::untold() const
{
    QVector<int> all;
    for (const MarkerAgainstBoard &m : markers)
        if (m.cannotTell)
            all.append(m.marker);
    return all;
}

BoardStill boardAgainstMarkers(const ViewNetwork &byBoard, const QVector<int> &before, const QVector<int> &after,
                               const QVector<MarkerSight> &sights, const std::function<bool(const SpacePoint &)> &counts)
{
    BoardStill result;
    QMap<int, QPair<QVector<const MarkerSight *>, QVector<const MarkerSight *>>> of;
    for (const MarkerSight &s : sights) {
        if (before.contains(s.view))
            of[s.marker].first.append(&s);
        else if (after.contains(s.view))
            of[s.marker].second.append(&s);
    }
    QVector<QPair<Seen, Seen>> all, went;
    for (auto it = of.cbegin(); it != of.cend(); ++it) {
        const Seen a = place(byBoard, it->first), b = place(byBoard, it->second);
        if (!a.known || !b.known || (counts && !counts(a.middle)))
            continue;
        result.markers.append(compare(byBoard, it.key(), a, b));
        all.append({a, b});
        if (result.markers.last().moved)
            went.append({a, b});
    }
    if (result.markers.isEmpty())
        return result;
    bool stood = went.isEmpty();
    for (int i = 0; i < all.size() && !went.isEmpty(); i++) {
        MarkerAgainstBoard &m = result.markers[i];
        if (m.moved)
            continue;
        m.cannotTell = !std::all_of(went.begin(), went.end(), [&](const auto &other) { return apart(byBoard, all.at(i), other); });
        stood = stood || !m.cannotTell;
    }
    if (stood)
        result.verdict = BoardStill::Stood;
    else
        result.verdict = went.size() > 1 && asOne(byBoard, went) ? BoardStill::Moved : BoardStill::BoardOrMarker;
    return result;
}
