#include "core/CrackSearch.h"

#include "core/Correlation.h"
#include "core/Roi.h"
#include "core/RoiDetect.h"

#include "opencorr.h"

#include <QObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

using namespace opencorr;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kDirections = 12;
// Two planes must part by so many of their own errors, and by so much, to be looked at.
constexpr double kErrors = 5.0, kLeastJump = 0.05;
// How much more a wide step leaves over than a narrow one, in pixels' worth of noise: to begin a
// line, and to follow one. Steep strain and even strain gave 8 at most, once in 85 tries.
constexpr double kBegin = 12.0, kFollow = 6.0;
constexpr int kNarrow[] = {0, 2, 4}, kWide[] = {8, 12, 18, 26};
constexpr int kFarthest = 12;       // px from the middle of the window that a step is looked for
constexpr int kWithin = 8;          // and that it may lie: one at the very edge belongs elsewhere
constexpr double kPattern = 0.4;    // of the contrast around it, along the line itself
constexpr double kStride = 12.0;    // px between places along a line
constexpr int kStridesOver = 3;
constexpr int kLeastPlaces = 3;

using Plane = Eigen::Matrix<double, 3, 2>;      // 1, x, y by u, v

// What was measured at the points on either side of a line.
struct Beside
{
    const PointLattice &lattice;
    double gap, reach, along;
    double floor;       // the least error ever stated
    std::vector<const POI2D *> at;

    // ⚑ A subset over the crack answers in between, so the planes begin where none reaches it.
    Beside(const PointLattice &of, int radius, double least, const std::vector<POI2D> &points, const std::vector<int> &gridIndex)
        : lattice(of), gap(radius), reach(std::max(1.75 * radius, 3.5 * of.step)), along(std::max(1.25 * radius, 2.5 * of.step)), floor(least),
          at(size_t(of.columns) * size_t(of.rows), nullptr)
    {
        for (size_t i = 0; i < points.size(); i++)
            if (gridIndex[i] >= 0 && gridIndex[i] < int(at.size()) && points[i].result.zncc > 0.f)
                at[size_t(gridIndex[i])] = &points[i];
    }

    // The planes on either side of a line through (x, y), and how uncertain their difference there is.
    struct Sides { Plane plus, minus; double jump = 0, error = 0; };
    std::optional<Sides> sides(double x, double y, double angle) const
    {
        const double s = std::sin(angle), c = std::cos(angle), far = std::hypot(gap + reach, along);
        const int i0 = std::max(0, int(std::ceil((x - far - lattice.originX) / lattice.step))),
                  i1 = std::min(lattice.columns - 1, int(std::floor((x + far - lattice.originX) / lattice.step))),
                  j0 = std::max(0, int(std::ceil((y - far - lattice.originY) / lattice.step))),
                  j1 = std::min(lattice.rows - 1, int(std::floor((y + far - lattice.originY) / lattice.step)));
        std::array<Eigen::Matrix3d, 2> normal{Eigen::Matrix3d::Zero(), Eigen::Matrix3d::Zero()};
        std::array<Plane, 2> right{Plane::Zero(), Plane::Zero()};
        std::array<double, 2> squares{};
        std::array<int, 2> many{};
        for (int j = j0; j <= j1; j++)
            for (int i = i0; i <= i1; i++) {
                const POI2D *poi = at[size_t(j) * size_t(lattice.columns) + size_t(i)];
                if (!poi)
                    continue;
                const double dx = double(poi->x) - x, dy = double(poi->y) - y, n = -dx * s + dy * c, t = dx * c + dy * s;
                if (std::abs(t) > along || std::abs(n) < gap || std::abs(n) > gap + reach)
                    continue;
                const size_t side = n > 0 ? 0 : 1;
                const Eigen::Vector3d row(1, dx, dy);
                const Eigen::RowVector2d uv(double(poi->deformation.u), double(poi->deformation.v));
                normal[side] += row * row.transpose();
                right[side] += row * uv;
                squares[side] += uv.squaredNorm();
                many[side]++;
            }
        std::array<Plane, 2> plane;
        double variance = 0;
        for (size_t k = 0; k < 2; k++) {
            if (many[k] < 6)
                return std::nullopt;
            const Eigen::FullPivLU<Eigen::Matrix3d> lu(normal[k]);
            if (!lu.isInvertible())
                return std::nullopt;
            plane[k] = lu.solve(right[k]);
            const double left = std::max(0.0, squares[k] - (plane[k].array() * right[k].array()).sum());
            // Points that overlap err together, hence twice the error.
            variance += 4.0 * left / (2.0 * (many[k] - 3)) * lu.inverse()(0, 0);
        }
        const double jump = (plane[0].row(0) - plane[1].row(0)).norm();
        return Sides{plane[0], plane[1], jump, std::max(std::sqrt(variance), floor)};
    }
};

struct Search : Beside
{
    const Eigen::MatrixXf &reference;
    QuinticBspline &target;
    const std::function<bool(int, int)> &inside;
    int threads, half;

    struct Pixels { std::vector<double> dx, dy, was; };
    Pixels window(double x, double y) const
    {
        const int cx = int(std::lround(x)), cy = int(std::lround(y)), k = half + kFarthest;
        Pixels p;
        for (int b = std::max(1, cy - k); b <= std::min(int(reference.rows()) - 2, cy + k); b++)
            for (int a = std::max(1, cx - k); a <= std::min(int(reference.cols()) - 2, cx + k); a++)
                if (inside(a, b)) {
                    p.dx.push_back(a - x);
                    p.dy.push_back(b - y);
                    p.was.push_back(double(reference(b, a)));
                }
        return p;
    }

    // What is left between the photographs with a step of this width, `off` px from the middle. ⚑ Or with
    // no step: `smooth` px to either side of the line the movement leaves one plane, bending evenly,
    // and arrives at the other with its slope.
    double left(const Pixels &p, const Sides &of, double x, double y, double angle, double off, double width, double smooth = 0) const
    {
        const double s = std::sin(angle), c = std::cos(angle);
        const Eigen::RowVector3d across1(0, -s, c);
        double n = 0, w = 0, i = 0, ww = 0, ii = 0, wi = 0;
        for (size_t k = 0; k < p.was.size(); k++) {
            const double dx = p.dx[k], dy = p.dy[k], across = -dx * s + dy * c;
            if (std::abs(across) > half || std::abs(dx * c + dy * s) > half)
                continue;
            const double share = width > 0 ? std::clamp((across - off) / width + 0.5, 0.0, 1.0) : double(across > off);
            const Eigen::RowVector3d row(1, dx, dy);
            Eigen::RowVector2d uv = share * (row * of.plus) + (1 - share) * (row * of.minus);
            if (smooth > 0 && std::abs(across) < smooth) {
                const double t = (across + smooth) / (2 * smooth), u = 1 - t;
                const Eigen::RowVector2d from = (row - (across + smooth) * across1) * of.minus, to = (row + (smooth - across) * across1) * of.plus;
                uv = u * u * (1 + 2 * t) * from + t * t * (3 - 2 * t) * to
                     + 2 * smooth * (t * u * u * (across1 * of.minus) - t * t * u * (across1 * of.plus));
            }
            Point2D there(float(x + dx + uv(0)), float(y + dy + uv(1)));
            const float value = target.compute(there);
            if (value == QuinticBspline::OUT_OF_BOUNDS)
                continue;
            const double a = p.was[k], b = double(value);
            n++; w += a; i += b; ww += a * a; ii += b * b; wi += a * b;
        }
        const double all = double((2 * half + 1) * (2 * half + 1));
        if (n < 0.5 * all)
            return -1;
        ww -= w * w / n; ii -= i * i / n; wi -= w * i / n;
        return ii > 0 ? std::max(0.0, ww - wi * wi / ii) / n : -1;
    }

    struct Step { double left = -1, off = 0, angle = 0, width = 0; };
    // Placed by one width of each kind, then the others of its kind tried around there.
    template <size_t N> Step best(const Pixels &p, const Sides &of, double x, double y, double angle, const int (&widths)[N], int first) const
    {
        std::vector<Step> tried;
        for (int turn = -9; turn <= 9; turn += 3)
            for (int off = -kFarthest; off <= kFarthest; off += 2)
                tried.push_back({-1, double(off), angle + turn * kPi / 180, double(first)});
        const auto smallest = [](const std::vector<Step> &from) {
            Step b;
            for (const Step &one : from)
                if (one.left >= 0 && (b.left < 0 || one.left < b.left))
                    b = one;
            return b;
        };
#pragma omp parallel for num_threads(threads) schedule(dynamic, 4)
        for (int k = 0; k < int(tried.size()); k++)
            tried[size_t(k)].left = left(p, of, x, y, tried[size_t(k)].angle, tried[size_t(k)].off, first);
        const Step rough = smallest(tried);
        if (rough.left < 0)
            return rough;
        tried = {rough};
        for (int width : widths)
            for (int off = -2; off <= 2; off++)
                tried.push_back({-1, rough.off + off, rough.angle, double(width)});
#pragma omp parallel for num_threads(threads) schedule(dynamic, 2)
        for (int k = 1; k < int(tried.size()); k++)
            tried[size_t(k)].left = left(p, of, x, y, tried[size_t(k)].angle, tried[size_t(k)].off, tried[size_t(k)].width);
        return smallest(tried);
    }

    // ⚑ Pattern at the line itself, onward and back. Beside bare ground a step fits anywhere on it, and
    // the line would run off along its rim, 18 px in a test.
    bool patternAlong(const Pixels &p, double angle, double off) const
    {
        const double s = std::sin(angle), c = std::cos(angle);
        std::array<double, 3> n{}, sum{}, squares{};
        for (size_t k = 0; k < p.was.size(); k++) {
            const double across = -p.dx[k] * s + p.dy[k] * c, along = p.dx[k] * c + p.dy[k] * s;
            if (std::abs(across) > half || std::abs(along) > half)
                continue;
            const auto add = [&](size_t to) { n[to]++; sum[to] += p.was[k]; squares[to] += p.was[k] * p.was[k]; };
            add(0);
            if (std::abs(across - off) <= kWithin)
                add(along > 0 ? 1 : 2);
        }
        const auto contrast = [&](size_t of) { return n[of] > 25 ? std::sqrt(std::max(0.0, squares[of] / n[of] - std::pow(sum[of] / n[of], 2))) : 0.0; };
        return contrast(1) > kPattern * contrast(0) && contrast(2) > kPattern * contrast(0);
    }

    // Whether there is a crack here, and where its line runs.
    std::optional<CrackPlace> judge(double x, double y, double angle, double least) const
    {
        const std::optional<Sides> of = sides(x, y, angle);
        if (!of || !(of->jump > kLeastJump) || !(of->jump > kErrors * of->error))
            return std::nullopt;
        const Pixels p = window(x, y);
        const Step narrow = best(p, *of, x, y, angle, kNarrow, 2);
        if (narrow.left < 0 || std::abs(narrow.off) > kWithin)
            return std::nullopt;
        const double nx = x - narrow.off * std::sin(narrow.angle), ny = y + narrow.off * std::cos(narrow.angle);
        const Step wide = best(p, *of, x, y, angle, kWide, 18);
        const double pixels = double((2 * half + 1) * (2 * half + 1));
        const auto clearlyMore = [&](double over) { return over >= 0 && pixels * (over - narrow.left) > least * std::max(narrow.left, 1e-9); };
        if (!clearlyMore(wide.left))
            return std::nullopt;
        // ⚑ Strain that goes on rising beyond the window is fitted by no step, and best by a narrow one a
        // little beside it. So it must be told from a movement that bends evenly between the middles of
        // what the planes rest on.
        if (!clearlyMore(left(p, *of, x, y, angle, 0, 0, gap + reach / 2)))
            return std::nullopt;
        if (!patternAlong(p, narrow.angle, narrow.off))
            return std::nullopt;
        // ⚑ Not on a cut: one already made would be found again.
        if (!inside(int(std::lround(nx)), int(std::lround(ny))))
            return std::nullopt;
        const std::optional<Sides> here = sides(nx, ny, narrow.angle);
        return CrackPlace{QPointF(nx, ny), narrow.angle, here ? here->jump : of->jump};
    }
};

double apart(const QPointF &a, const QPointF &b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

// ⚑ Two lines that end facing each other are one: a cut with a gap in it divides nothing.
void joinEnds(QVector<CrackLine> &lines)
{
    // Out of its last place, by the last hundred pixels: the places at an end are the least sure.
    const auto onward = [](const CrackLine &line) {
        const QPointF way = line.places.last().at - line.places.at(std::max(0, int(line.places.size()) - 10)).at;
        return way / std::hypot(way.x(), way.y());
    };
    for (bool joined = true; joined;) {
        joined = false;
        for (int a = 0; a < lines.size() && !joined; a++)
            for (int b = 0; b < lines.size() && !joined; b++)
                for (int turned = 0; a != b && turned < 4 && !joined; turned++) {
                    CrackLine one = lines.at(a), two = lines.at(b);
                    if (turned & 1)
                        std::reverse(one.places.begin(), one.places.end());
                    if (turned & 2)
                        std::reverse(two.places.begin(), two.places.end());
                    CrackLine back = two;
                    std::reverse(back.places.begin(), back.places.end());
                    const QPointF gap = two.places.first().at - one.places.last().at;
                    const double far = std::hypot(gap.x(), gap.y());
                    // Close by, within 30 degrees of straight on from both; farther off within 15, and
                    // no farther than either is long.
                    const bool close = far <= (kStridesOver + 1) * kStride;
                    const double least = (close ? 0.866 : 0.966) * far;
                    if ((!close && far > std::min(one.length(), two.length())) || QPointF::dotProduct(gap, onward(one)) < least
                        || QPointF::dotProduct(gap, onward(back)) > -least)
                        continue;
                    one.places += two.places;
                    lines[a] = one;
                    lines.remove(b);
                    joined = true;
                }
    }
}

} // namespace

double CrackLine::length() const
{
    double sum = 0;
    for (int i = 1; i < places.size(); i++)
        sum += apart(places.at(i).at, places.at(i - 1).at);
    return sum;
}

double CrackLine::largestJump() const
{
    double most = 0;
    for (const CrackPlace &place : places)
        most = std::max(most, place.jump);
    return most;
}

QVector<CrackLine> findCracks(const Eigen::MatrixXf &reference, QuinticBspline &target, const std::vector<POI2D> &points,
                              const std::vector<int> &gridIndex, const PointLattice &lattice, int radius,
                              const RegionOfInterest &region, int threads)
{
    QVector<CrackLine> found;
    const int width = int(reference.cols()), height = int(reference.rows());
    const std::shared_ptr<ValidPixelMask2D> measured = strainGround(region, QSize(width, height));
    const std::function<bool(int, int)> inside = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < width && y < height && (!measured || measured->isValid(x, y));
    };
    const int nodes = lattice.columns * lattice.rows;
    if (nodes <= 0 || points.size() != gridIndex.size())
        return found;
    const Search search{Beside(lattice, radius, 0.003, points, gridIndex), reference, target, inside, std::max(1, threads), std::max(20, radius + 4)};

    // --- where planes on either side disagree ---
    struct Hint { double jump = 0, angle = 0; };
    std::vector<Hint> hints(static_cast<size_t>(nodes));
#pragma omp parallel for num_threads(threads) schedule(dynamic, 64)
    for (int k = 0; k < nodes; k++) {
        const double x = lattice.originX + (k % lattice.columns) * lattice.step, y = lattice.originY + (k / lattice.columns) * lattice.step;
        double most = kErrors;
        for (int d = 0; d < kDirections; d++) {
            const double angle = kPi * d / kDirections;
            const auto of = search.sides(x, y, angle);
            if (of && of->jump > kLeastJump && of->jump > most * of->error) {
                most = of->jump / of->error;
                hints[size_t(k)] = {of->jump, angle};
            }
        }
    }
    // One of each stretch speaks for it.
    std::vector<int> begin;
    for (int k = 0; k < nodes; k++) {
        const int i = k % lattice.columns, j = k / lattice.columns;
        bool most = hints[size_t(k)].jump > 0;
        for (int b = std::max(0, j - 2); most && b <= std::min(lattice.rows - 1, j + 2); b++)
            for (int a = std::max(0, i - 2); most && a <= std::min(lattice.columns - 1, i + 2); a++) {
                const int other = b * lattice.columns + a;
                const double theirs = hints[size_t(other)].jump, own = hints[size_t(k)].jump;
                most = theirs < own || (theirs == own && other >= k);
            }
        if (most)
            begin.push_back(k);
    }
    std::sort(begin.begin(), begin.end(), [&](int a, int b) { return hints[size_t(a)].jump > hints[size_t(b)].jump; });

    // --- each of them asked of the photographs, and followed both ways ---
    const auto known = [&](const QPointF &at) {
        for (const CrackLine &line : found)
            for (const CrackPlace &place : line.places)
                if (apart(place.at, at) < kStride)
                    return true;
        return false;
    };
    // Most of them are nothing, so a lot is asked at once, each by one thread. What a line found
    // on the way makes needless is thrown away.
    const auto place = [&](int k) {
        return QPointF(lattice.originX + (k % lattice.columns) * lattice.step, lattice.originY + (k / lattice.columns) * lattice.step);
    };
    const size_t lot = 4 * size_t(search.threads);
    std::vector<std::optional<CrackPlace>> asked(begin.size());
    for (size_t b = 0; b < begin.size(); b++) {
        if (b % lot == 0) {
            const int end = int(std::min(begin.size(), b + lot));
#pragma omp parallel for num_threads(threads) schedule(dynamic, 1)
            for (int i = int(b); i < end; i++) {
                const QPointF at = place(begin[size_t(i)]);
                if (!known(at))
                    asked[size_t(i)] = search.judge(at.x(), at.y(), hints[size_t(begin[size_t(i)])].angle, kBegin);
            }
        }
        const std::optional<CrackPlace> &first = asked[b];
        if (!first || known(place(begin[b])) || known(first->at))
            continue;
        CrackLine line;
        line.places << *first;
        for (double way : {1.0, -1.0}) {
            CrackPlace last = *first;
            for (;;) {
                // A place where the pattern is too thin to tell is stepped over.
                std::optional<CrackPlace> next;
                for (int strides = 1; !next && strides <= kStridesOver; strides++) {
                    const double far = strides * kStride;
                    const QPointF ahead = last.at + way * far * QPointF(std::cos(last.angle), std::sin(last.angle));
                    next = search.judge(ahead.x(), ahead.y(), last.angle, kFollow);
                    // onward, and not onto another
                    if (next && (apart(next->at, last.at) < kStride / 2 || apart(next->at, last.at) > far + kStride || known(next->at)))
                        next.reset();
                }
                if (!next)
                    break;
                bool again = false;
                for (const CrackPlace &place : line.places)
                    again = again || (&place != &(way > 0 ? line.places.last() : line.places.first()) && apart(place.at, next->at) < kStride / 2);
                if (again)
                    break;
                way > 0 ? line.places.append(*next) : line.places.prepend(*next);
                last = *next;
            }
        }
        if (line.places.size() >= kLeastPlaces)
            found << line;
    }
    joinEnds(found);
    std::sort(found.begin(), found.end(), [](const CrackLine &a, const CrackLine &b) { return a.length() > b.length(); });
    return found;
}

QVector<CrackLine> thoseThatMoved(QVector<CrackLine> lines, const std::vector<std::array<float, 3>> &movements,
                                  const std::vector<int> &gridIndex, const PointLattice &lattice, int radius)
{
    // Two of the three at a time, as the points have two.
    std::array<std::vector<POI2D>, 2> as;
    for (size_t i = 0; i < movements.size(); i++) {
        const int column = gridIndex[i] % lattice.columns, row = gridIndex[i] / lattice.columns;
        for (size_t k = 0; k < 2; k++) {
            POI2D poi(float(lattice.originX + column * lattice.step), float(lattice.originY + row * lattice.step));
            poi.deformation.u = k == 0 ? movements[i][0] : movements[i][2];
            poi.deformation.v = k == 0 ? movements[i][1] : 0.f;
            poi.result.zncc = movements[i][2] == movements[i][2] ? 1.f : -1.f;
            as[k].push_back(poi);
        }
    }
    const Beside alongIt(lattice, radius, 1e-6, as[0], gridIndex), outOfIt(lattice, radius, 1e-6, as[1], gridIndex);
    QVector<CrackLine> kept;
    for (CrackLine &line : lines) {
        int told = 0, stepped = 0;
        for (CrackPlace &place : line.places) {
            const auto a = alongIt.sides(place.at.x(), place.at.y(), place.angle), b = outOfIt.sides(place.at.x(), place.at.y(), place.angle);
            place.jump = a && b ? std::hypot(a->jump, b->jump) : 0;
            told += a && b;
            stepped += a && b && (a->jump > kErrors * a->error || b->jump > kErrors * b->error);
        }
        if (2 * stepped > told)
            kept << line;
    }
    return kept;
}

RegionShape cutAlong(const CrackLine &line, const std::function<bool(int, int)> &inside)
{
    RegionShape cut;
    cut.kind = RegionShape::Polygon;
    cut.role = RegionShape::Cut;
    if (line.places.size() < 2)
        return cut;
    QVector<QPointF> path;
    for (const CrackPlace &place : line.places)
        path << place.at;
    // A place is judged on what lies around it, so the last ones stop short of the edge.
    const auto carriedOn = [&](const QPointF &from, QPointF way) {
        way /= std::hypot(way.x(), way.y());
        for (int d = 1; d <= int(3 * kStride); d++) {
            const QPointF p = from + d * way;
            if (!inside(int(std::lround(p.x())), int(std::lround(p.y()))))
                return p + 3 * way;
        }
        return from;
    };
    const QPointF front = carriedOn(path.first(), path.first() - path.at(1)),
                  back = carriedOn(path.last(), path.last() - path.at(path.size() - 2));
    if (front != path.first())
        path.prepend(front);
    if (back != path.last())
        path.append(back);
    constexpr double kHalfWidth = 2.0;
    QVector<QPoint> there, returning;
    for (int i = 0; i < path.size(); i++) {
        QPointF way = path.at(std::min(int(path.size()) - 1, i + 1)) - path.at(std::max(0, i - 1));
        way *= kHalfWidth / std::hypot(way.x(), way.y());
        const QPointF side(-way.y(), way.x());
        there << (path.at(i) + side).toPoint();
        returning.prepend((path.at(i) - side).toPoint());
    }
    cut.points = there + returning;
    return cut;
}

QString cutAlongCracksLabel()
{
    return QObject::tr("Cut Along the Cracks Found");
}

QStringList crackReport(const CorrelationResult &result)
{
    QStringList lines;
    if (result.cracks.isEmpty())
        return lines;
    for (const CrackLine &line : result.cracks) {
        const QPointF a = line.places.first().at, b = line.places.last().at;
        lines << (result.twoCameras.carried
                      ? QObject::tr("The movement jumps by up to %1 mm across a line from (%2, %3) to (%4, %5): a crack, or the edge between "
                                    "two things.")
                  : result.twoCameras.used
                      ? QObject::tr("In the left photograph the movement jumps by up to %1 px across a line from (%2, %3) to (%4, %5): a "
                                    "crack, or the edge between two things.")
                      : QObject::tr("The movement jumps by up to %1 px across a line from (%2, %3) to (%4, %5): a crack, or the edge between "
                                    "two things."))
                     .arg(line.largestJump(), 0, 'f', result.twoCameras.carried ? 3 : 2).arg(qRound(a.x())).arg(qRound(a.y())).arg(qRound(b.x())).arg(qRound(b.y()));
    }
    lines << QObject::tr("Points within a subset of it are off, and strain across it is not the material's. Analysis > %1, and run again.")
                 .arg(cutAlongCracksLabel());
    return lines;
}

QString crackNote(const CorrelationResult &result)
{
    if (result.cracks.isEmpty())
        return {};
    return QObject::tr("Orange line: the movement jumps across it. A crack?");
}

QString crackStatement(const CorrelationResult &result)
{
    if (!result.cracksLookedFor)
        return QObject::tr("not looked for");
    if (result.cracks.isEmpty())
        return QObject::tr("none found");
    QStringList lines = crackReport(result);
    lines.removeLast();
    return lines.join(QLatin1Char(' '));
}
