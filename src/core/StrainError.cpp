#include "core/StrainError.h"

#include "core/SameGround.h"

#include "core/Correlation.h"
#include "core/StrainFit.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>

SharedPattern::SharedPattern(int subsetRadius, int shapeOrder) : m_side(2 * std::max(1, subsetRadius) + 1)
{
    const int r = (m_side - 1) / 2;
    // What each pixel counts for in the movement of the middle: all alike at first order, and
    // a + b (x^2 + y^2) where the curvature is solved for as well.
    double a = 1, b = 0;
    if (shapeOrder == 2) {
        Eigen::Matrix3d normal = Eigen::Matrix3d::Zero();
        for (int y = -r; y <= r; y++)
            for (int x = -r; x <= r; x++) {
                const Eigen::Vector3d row(1, x * x, y * y);
                normal += row * row.transpose();
            }
        const Eigen::Vector3d first = normal.ldlt().solve(Eigen::Vector3d::UnitX());
        a = first[0];
        b = first[1];
    }
    // products along one side, of 1 or x^2 with the same `d` further on
    std::vector<double> along[2][2];
    for (int p = 0; p < 2; p++)
        for (int q = 0; q < 2; q++) {
            along[p][q].assign(size_t(m_side), 0.0);
            for (int d = 0; d < m_side; d++)
                for (int x = -r; x + d <= r; x++)
                    along[p][q][size_t(d)] += (p ? double(x) * x : 1.0) * (q ? double(x + d) * (x + d) : 1.0);
        }
    const struct { double by; int x, y; } terms[3] = {{a, 0, 0}, {b, 1, 0}, {b, 0, 1}};
    m_table.assign(size_t(m_side) * size_t(m_side), 0.0);
    for (int dy = 0; dy < m_side; dy++)
        for (int dx = 0; dx < m_side; dx++)
            for (const auto &one : terms)
                for (const auto &other : terms)
                    m_table[size_t(dy) * size_t(m_side) + size_t(dx)] +=
                        one.by * other.by * along[one.x][other.x][size_t(dx)] * along[one.y][other.y][size_t(dy)];
    const double itself = m_table[0];
    for (double &v : m_table)
        v /= itself;
}

double SharedPattern::operator()(int dx, int dy) const
{
    dx = std::abs(dx);
    dy = std::abs(dy);
    return dx < m_side && dy < m_side ? m_table[size_t(dy) * size_t(m_side) + size_t(dx)] : 0.0;
}

double strainError(const QVector<StrainSupport> &points, const SharedPattern &shared)
{
    const Eigen::Index n = points.size();
    if (n < 3)
        return -1.0;
    double mx = 0, my = 0;
    for (const StrainSupport &p : points) {
        if (!(p.varianceX >= 0) || !(p.varianceY >= 0))
            return -1.0;
        mx += p.x / double(n);
        my += p.y / double(n);
    }
    double xx = 0, xy = 0, yy = 0;
    for (const StrainSupport &p : points) {
        xx += (p.x - mx) * (p.x - mx);
        xy += (p.x - mx) * (p.y - my);
        yy += (p.y - my) * (p.y - my);
    }
    const double area = xx * yy - xy * xy;
    if (!(area > 1e-9 * (xx + yy) * (xx + yy)))
        return -1.0;
    // How much the slope along x, and along y, changes with each movement; times how far off
    // that movement may be, across and along.
    Eigen::Matrix<double, 4, Eigen::Dynamic> by(4, n);
    for (Eigen::Index i = 0; i < n; i++) {
        const StrainSupport &p = points.at(i);
        const double alongX = (yy * (p.x - mx) - xy * (p.y - my)) / area, alongY = (xx * (p.y - my) - xy * (p.x - mx)) / area;
        const double u = std::sqrt(p.varianceX), v = std::sqrt(p.varianceY);
        by.col(i) << alongX * u, alongY * v, alongY * u, alongX * v;
    }
    Eigen::Array4d variance = Eigen::Array4d::Zero();
    for (Eigen::Index i = 0; i < n; i++) {
        Eigen::Array4d rest = 0.5 * by.col(i).array();
        for (Eigen::Index j = 0; j < i; j++) {
            const QPoint apart = points.at(i).pixel - points.at(j).pixel;
            rest += shared(apart.x(), apart.y()) * by.col(j).array();
        }
        variance += 2.0 * by.col(i).array() * rest;
    }
    const double most = std::max({variance[0], variance[1], 0.25 * (variance[2] + variance[3])});
    return std::isfinite(most) ? std::sqrt(std::max(0.0, most)) : -1.0;
}

StrainBend strainBend(const QVector<StrainSupport> &points, const SharedPattern &shared)
{
    const Eigen::Index n = points.size();
    constexpr int kTerms = 10;
    if (n < 2 * kTerms)
        return {};
    double far = 0;
    for (const StrainSupport &p : points) {
        if (!(p.varianceX >= 0) || !(p.varianceY >= 0))
            return {};
        far = std::max({far, std::abs(p.x), std::abs(p.y)});
    }
    if (!(far > 0))
        return {};
    Eigen::MatrixXd cubic(n, kTerms);
    for (Eigen::Index i = 0; i < n; i++) {
        const double x = points.at(i).x / far, y = points.at(i).y / far;
        cubic.row(i) << 1, x, y, x * x, x * y, y * y, x * x * x, x * x * y, x * y * y, y * y * y;
    }
    // Rows 1 and 2 of each inverse are what the slopes make of every movement.
    const auto slopes = [&](int terms, bool &enough) -> Eigen::MatrixXd {
        const Eigen::MatrixXd some = cubic.leftCols(terms);
        const Eigen::LDLT<Eigen::MatrixXd> solved(some.transpose() * some);
        enough = solved.info() == Eigen::Success && solved.vectorD().minCoeff() > 1e-6 * double(n);
        return solved.solve(some.transpose()).middleRows(1, 2) / far;
    };
    bool plane = false, curved = false;
    const Eigen::MatrixXd straight = slopes(3, plane), by = slopes(kTerms, curved) - straight;
    if (!plane || !curved)
        return {};

    // exx, eyy and exy, each from u and from v
    StrainBend found;
    double clearest = -1;
    for (int which = 0; which < 3; which++) {
        double lost = 0, variance = 0;
        for (int along = 0; along < 2; along++) {
            if (which < 2 && along != which)
                continue;
            const int slope = which < 2 ? which : 1 - along;
            const double weight = which < 2 ? 1.0 : 0.5;
            Eigen::VectorXd part(n);
            for (Eigen::Index i = 0; i < n; i++) {
                const StrainSupport &p = points.at(i);
                lost += weight * by(slope, i) * (along ? p.v : p.u);
                part[i] = weight * by(slope, i) * std::sqrt(along ? p.varianceY : p.varianceX);
            }
            for (Eigen::Index i = 0; i < n; i++) {
                double rest = 0.5 * part[i];
                for (Eigen::Index j = 0; j < i; j++) {
                    const QPoint apart = points.at(i).pixel - points.at(j).pixel;
                    rest += shared(apart.x(), apart.y()) * part[j];
                }
                variance += 2.0 * part[i] * rest;
            }
        }
        // Movements are floats: with no error at all, their rounding is what is left.
        const double sure = std::sqrt(std::max(0.0, variance)) + 1e-7;
        if (std::isfinite(lost) && std::abs(lost) / sure > clearest) {
            clearest = std::abs(lost) / sure;
            found = {std::abs(lost), sure};
        }
    }
    return found;
}

double leastSeen(const std::vector<StrainBend> &bends)
{
    std::vector<double> seen;
    for (const StrainBend &bend : bends)
        if (bend.lost >= 0)
            seen.push_back(kBendStandsOut * bend.sure);
    std::nth_element(seen.begin(), seen.begin() + std::ptrdiff_t(seen.size() / 2), seen.end());
    return seen.empty() ? 0.0 : seen[seen.size() / 2];
}

Flattening flattening(const CorrelationResult &result)
{
    std::vector<double> lost;
    for (const CorrelationPoint &p : result.points)
        if (p.strainFitted && p.strainFlattened >= 0.f)
            lost.push_back(double(p.strainFlattened));
    return flattening(std::move(lost));
}

Flattening flattening(std::vector<double> lost)
{
    Flattening all;
    all.looked = int(lost.size());
    std::erase(lost, 0.0);
    all.points = int(lost.size());
    if (!lost.empty()) {
        std::sort(lost.begin(), lost.end());
        all.middle = lost[lost.size() / 2];
        all.most = lost[size_t(0.95 * double(lost.size() - 1))];
    }
    return all;
}

QString flatteningReport(const CorrelationResult &result) { return flatteningReport(flattening(result), result.leastFlatteningSeen); }

QString flatteningReport(const Flattening &found, double leastSeen)
{
    if (found.looked == 0)
        return {};
    const QString unseen = QObject::tr("Less than about %1 cannot be told from noise here.").arg(leastSeen, 0, 'g', 2);
    // One in three thousand was noise after all; ten times that, or a small hole in a large field is not told of.
    if (found.points <= 0.003 * found.looked)
        return QObject::tr("No sign of strain that changes within the radius of the fit and was flattened by it.") + QLatin1Char(' ') + unseen;
    return QObject::tr("At %1 of the %2 strains looked at, strain changes within the radius of the fit and the fit flattened it: by "
                       "about %3 or more at the middle one of them. A smaller radius loses less, and has more noise.")
               .arg(found.points).arg(found.looked).arg(found.middle, 0, 'g', 2) + QLatin1Char(' ') + unseen;
}

namespace {

// A point of a surface laid into the plane its strain was fitted in, as the engine lays that: square to where
// they spread least, its x the specimen's x laid down on it. Counted from `here`.
void layFlat(QVector<StrainSupport> &used, const QVector<const SpaceReading *> &at, const SpaceReading &here)
{
    Eigen::MatrixX3d places(at.size(), 3);
    for (Eigen::Index i = 0; i < places.rows(); i++)
        places.row(i) << double(at.at(i)->x), double(at.at(i)->y), double(at.at(i)->z);
    const Eigen::MatrixX3d off = places.rowwise() - places.colwise().mean();
    const Eigen::Vector3d out = Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d>(off.transpose() * off).eigenvectors().col(0);
    const Eigen::Vector3d x = (Eigen::Vector3d::UnitX() - out.x() * out).normalized(), y = out.cross(x);
    const Eigen::Vector3d own(double(here.x), double(here.y), double(here.z));
    for (Eigen::Index i = 0; i < places.rows(); i++) {
        const SpaceReading &its = *at.at(i);
        StrainSupport &one = used[i];
        const Eigen::Vector3d from = places.row(i).transpose() - own, gone(double(its.dx), double(its.dy), double(its.dz));
        // How the errors along the three axes go together is not kept with a point; each counts for itself.
        const Eigen::Vector3d errors = its.error() >= 0.f
            ? Eigen::Vector3d(Eigen::Vector3d(double(its.errorX), double(its.errorY), double(its.errorZ)).cwiseAbs2())
            : Eigen::Vector3d(-1, -1, -1);
        one.x = from.dot(x), one.y = from.dot(y);
        one.u = gone.dot(x), one.v = gone.dot(y);
        one.varianceX = x.cwiseAbs2().dot(errors), one.varianceY = y.cwiseAbs2().dot(errors);
    }
}

void stateStrains(CorrelationResult &result, int subsetRadius, int shapeOrder, bool errorsToo)
{
    const int columns = result.gridColumns, rows = result.gridRows, step = result.step;
    if (!result.strainRequested || columns <= 0 || rows <= 0 || step <= 0)
        return;
    const SharedPattern shared(subsetRadius, shapeOrder);
    const SameGround ground = result.restrictedToRoi
        ? SameGround(result.roi, QRect(QPoint(0, 0), result.picture)) : SameGround();
    std::vector<int> at(size_t(columns) * size_t(rows), -1);
    for (int i = 0; i < result.points.size(); i++) {
        const CorrelationPoint &p = result.points.at(i);
        // the ones the fit was allowed to use
        if (p.converged && p.zncc >= kStrainFitCorrelationFloor && p.gridIndex >= 0 && p.gridIndex < int(at.size()))
            at[size_t(p.gridIndex)] = i;
    }
    CorrelationPoint *points = result.points.data();
    std::vector<StrainBend> bends(size_t(result.points.size()));
#pragma omp parallel for schedule(dynamic, 64)
    for (int i = 0; i < int(result.points.size()); i++) {
        CorrelationPoint &p = points[i];
        if (errorsToo)
            p.strainError = -1.f;
        p.strainFlattened = -1.f;
        if (!p.converged || !p.strainFitted || !(p.strainReach >= 0.f))
            continue;
        const int column = p.gridIndex % columns, row = p.gridIndex / columns;
        const int reach = int(double(p.strainReach) / step + 1e-3);
        const int around = int(std::ceil(result.strainRadius)), side = 2 * around + 1;
        const std::vector<char> same = ground.around(qRound(p.x), qRound(p.y), around);
        QVector<StrainSupport> used;
        QVector<const SpaceReading *> places;
        for (int b = std::max(0, row - reach); b <= std::min(rows - 1, row + reach); b++) {
            for (int a = std::max(0, column - reach); a <= std::min(columns - 1, column + reach); a++) {
                const int which = at[size_t(b) * size_t(columns) + size_t(a)];
                const int dx = (a - column) * step, dy = (b - row) * step;
                // The farthest it used, as the engine found it, so this is right as well where
                // it had to go beyond the radius.
                if (which < 0 || std::hypot(dx, dy) > double(p.strainReach) + 1e-3)
                    continue;
                if (!same.empty()
                    && (std::abs(dx) > around || std::abs(dy) > around || !same[size_t(dy + around) * size_t(side) + size_t(dx + around)]))
                    continue;
                const double error = double(points[which].expectedError);
                const double variance = error >= 0 ? error * error : -1.0;
                used.append({QPoint(dx, dy), double(dx), double(dy), variance, variance, points[which].u, points[which].v});
                places.append(&points[which].space);
            }
        }
        if (result.twoCameras.used && !used.isEmpty())
            layFlat(used, places, p.space);
        if (errorsToo)
            p.strainError = float(strainError(used, shared));
        bends[size_t(i)] = strainBend(used, shared);
        p.strainFlattened = flattened(bends[size_t(i)]);
    }
    result.leastFlatteningSeen = leastSeen(bends);
}

} // namespace

void stateStrainErrors(CorrelationResult &result, int subsetRadius, int shapeOrder)
{
    stateStrains(result, subsetRadius, shapeOrder, true);
}

void stateFlattening(CorrelationResult &result, int subsetRadius, int shapeOrder)
{
    stateStrains(result, subsetRadius, shapeOrder, false);
}

namespace {

// The variance of a sum of errors in a box of points, each as `by` counts it: how alike two cubes'
// errors are is the share they have in common, one side at a time.
double variance(const std::vector<double> &by, const int (&n)[3], int step, int subsetRadius)
{
    const double width = 2.0 * subsetRadius + 1.0;
    std::vector<double> spread = by, next;
    size_t apart = 1;
    for (int e = 0; e < 3; e++) {
        next.assign(spread.size(), 0.0);
        for (size_t i = 0; i < spread.size(); i++) {
            const int here = int(i / apart) % n[e];
            for (int k = 0; k < n[e]; k++) {
                const double share = 1.0 - std::abs(k - here) * step / width;
                if (share > 0)
                    next[i] += share * spread[i + size_t(k) * apart - size_t(here) * apart];
            }
        }
        spread.swap(next);
        apart *= size_t(n[e]);
    }
    double sum = 0;
    for (size_t i = 0; i < by.size(); i++)
        sum += by[i] * spread[i];
    return sum;
}

} // namespace

double volumeStrainError(const std::vector<double> &errors, const int (&reach)[3], int step, const double (&side)[3],
                         int subsetRadius)
{
    const int n[3] = {2 * reach[0] + 1, 2 * reach[1] + 1, 2 * reach[2] + 1};
    if (errors.size() != size_t(n[0]) * size_t(n[1]) * size_t(n[2]) || step <= 0)
        return -1.0;
    const auto each = [&](const auto &what) {
        size_t i = 0;
        for (int c = 0; c < n[2]; c++)
            for (int b = 0; b < n[1]; b++)
                for (int a = 0; a < n[0]; a++, i++)
                    if (errors[i] >= 0)
                        what(i, Eigen::Vector4d(1, step * side[0] * (a - reach[0]), step * side[1] * (b - reach[1]),
                                                step * side[2] * (c - reach[2])));
    };
    Eigen::Matrix4d normal = Eigen::Matrix4d::Zero();
    each([&](size_t, const Eigen::Vector4d &row) { normal += row * row.transpose(); });
    const Eigen::LDLT<Eigen::Matrix4d> solved(normal);
    if (solved.info() != Eigen::Success || !(solved.vectorD().minCoeff() > 1e-9))
        return -1.0;
    const Eigen::Matrix4d slopes = solved.solve(Eigen::Matrix4d::Identity());

    double slope[3];        // variance of the slope along each, of movements counted in the side along x
    std::vector<double> by(errors.size());
    for (int d = 0; d < 3; d++) {
        std::fill(by.begin(), by.end(), 0.0);
        each([&](size_t i, const Eigen::Vector4d &row) { by[i] = slopes.row(d + 1).dot(row) * errors[i]; });
        slope[d] = variance(by, n, step, subsetRadius);
    }
    // A movement along y or z is that many voxels of another side.
    double most = 0;
    for (int d = 0; d < 3; d++) {
        const int e = (d + 1) % 3;
        most = std::max({most, slope[d] * side[d] * side[d],
                         0.25 * (slope[d] * side[e] * side[e] + slope[e] * side[d] * side[d])});
    }
    return std::isfinite(most) ? std::sqrt(most) : -1.0;
}

StrainBend volumeStrainBend(const std::vector<double> &errors, const std::vector<std::array<double, 3>> &moved, const int (&reach)[3],
                            int step, const double (&side)[3], int subsetRadius)
{
    const int n[3] = {2 * reach[0] + 1, 2 * reach[1] + 1, 2 * reach[2] + 1};
    constexpr int kTerms = 20;
    if (errors.size() != size_t(n[0]) * size_t(n[1]) * size_t(n[2]) || moved.size() != errors.size() || step <= 0)
        return {};
    std::vector<size_t> used;
    for (size_t i = 0; i < errors.size(); i++)
        if (errors[i] >= 0)
            used.push_back(i);
    if (used.size() < size_t(2 * kTerms))
        return {};
    const double far = step * std::max({side[0] * reach[0], side[1] * reach[1], side[2] * reach[2]});
    Eigen::MatrixXd cubic(Eigen::Index(used.size()), kTerms);
    for (size_t k = 0; k < used.size(); k++) {
        const int a = int(used[k]) % n[0], b = int(used[k]) / n[0] % n[1], c = int(used[k]) / n[0] / n[1];
        const double x = step * side[0] * (a - reach[0]) / far, y = step * side[1] * (b - reach[1]) / far,
                     z = step * side[2] * (c - reach[2]) / far;
        cubic.row(Eigen::Index(k)) << 1, x, y, z, x * x, y * y, z * z, x * y, y * z, z * x, x * x * x, y * y * y, z * z * z, x * x * y,
            x * x * z, y * y * x, y * y * z, z * z * x, z * z * y, x * y * z;
    }
    const auto slopes = [&](int terms, bool &enough) -> Eigen::MatrixXd {
        const Eigen::MatrixXd some = cubic.leftCols(terms);
        const Eigen::LDLT<Eigen::MatrixXd> solved(some.transpose() * some);
        enough = solved.info() == Eigen::Success && solved.vectorD().minCoeff() > 1e-6 * double(used.size());
        return solved.solve(some.transpose()).middleRows(1, 3) / far;
    };
    bool plane = false, curved = false;
    const Eigen::MatrixXd straight = slopes(4, plane), by = slopes(kTerms, curved) - straight;
    if (!plane || !curved)
        return {};
    // Of the slope along each: its variance, for movements counted in the side along x, and
    // what it makes of the movement along each.
    double sure[3], lost[3][3] = {};
    std::vector<double> box(errors.size());
    for (int d = 0; d < 3; d++) {
        std::fill(box.begin(), box.end(), 0.0);
        for (size_t k = 0; k < used.size(); k++) {
            const double weight = by(d, Eigen::Index(k));
            box[used[k]] = weight * errors[used[k]];
            for (int e = 0; e < 3; e++)
                lost[d][e] += weight * moved[used[k]][size_t(e)] * side[e];
        }
        sure[d] = variance(box, n, step, subsetRadius);
    }
    StrainBend found;
    double clearest = -1;
    const auto one = [&](double what, double spread) {
        const double off = std::sqrt(std::max(0.0, spread)) + 1e-7;    // the rounding of movements kept as floats
        if (std::isfinite(what) && std::abs(what) / off > clearest) {
            clearest = std::abs(what) / off;
            found = {std::abs(what), off};
        }
    };
    for (int d = 0; d < 3; d++) {
        const int e = (d + 1) % 3;
        one(lost[d][d], sure[d] * side[d] * side[d]);
        one(0.5 * (lost[d][e] + lost[e][d]), 0.25 * (sure[d] * side[e] * side[e] + sure[e] * side[d] * side[d]));
    }
    return found;
}
