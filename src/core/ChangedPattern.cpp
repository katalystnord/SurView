#include "core/ChangedPattern.h"

#include "opencorr.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace opencorr;

namespace {

// Of the usual difference around it, and of the pattern's contrast. Both must be passed: the
// first alone would find faults in a picture without noise, the second alone in a noisy one.
constexpr double kTimesUsual = 4.0;
constexpr double kShareOfContrast = 0.2;
constexpr int kStrip = 64;      // px of the picture's width that one thread takes at a time

} // namespace

POI2D movedWith(const POI2D &poi, const POI2D &other)
{
    const DeformationVector2D &d = other.deformation;
    const float dx = poi.x - other.x, dy = poi.y - other.y;
    POI2D moved = poi;
    DeformationVector2D &m = moved.deformation;
    m = d;
    m.u = d.u + d.ux * dx + d.uy * dy + 0.5f * d.uxx * dx * dx + d.uxy * dx * dy + 0.5f * d.uyy * dy * dy;
    m.v = d.v + d.vx * dx + d.vy * dy + 0.5f * d.vxx * dx * dx + d.vxy * dx * dy + 0.5f * d.vyy * dy * dy;
    m.ux = d.ux + d.uxx * dx + d.uxy * dy;
    m.uy = d.uy + d.uxy * dx + d.uyy * dy;
    m.vx = d.vx + d.vxx * dx + d.vxy * dy;
    m.vy = d.vy + d.vxy * dx + d.vyy * dy;
    return moved;
}

namespace {

// For each point the nearest one that correlates far better, within twice a subset's radius:
// at the edge of a painted patch the one beside it may be astray as well.
// For one given up any that was not will do.
std::vector<int> betterBeside(const std::vector<POI2D> &points, int radius, int width, int height, const std::vector<char> *givenUp,
                              int threads)
{
    const auto lost = [&](size_t i) { return givenUp && (*givenUp)[i]; };
    const int side = std::max(1, radius), across = width / side + 1, down = height / side + 1;
    std::vector<std::vector<int>> cell(size_t(across) * size_t(down));
    const auto cellOf = [&](const POI2D &p) {
        return std::pair<int, int>(std::clamp(int(p.x) / side, 0, across - 1), std::clamp(int(p.y) / side, 0, down - 1));
    };
    for (size_t i = 0; i < points.size(); i++) {
        if (points[i].result.zncc > 0.f && !lost(i)) {
            const auto [a, b] = cellOf(points[i]);
            cell[size_t(b) * size_t(across) + size_t(a)].push_back(int(i));
        }
    }
    std::vector<int> better(points.size(), -1);
#pragma omp parallel for num_threads(threads) schedule(dynamic, 64)
    for (int index = 0; index < int(points.size()); index++) {
        const size_t i = size_t(index);
        const POI2D &poi = points[i];
        if (!(poi.result.zncc > 0.f))
            continue;
        const auto [a, b] = cellOf(poi);
        const float limit = lost(i) ? 2.f : (1.f - poi.result.zncc) / kFarBetter;
        double nearest = 2.0 * radius;
        for (int y = std::max(0, b - 2); y <= std::min(down - 1, b + 2); y++)
            for (int x = std::max(0, a - 2); x <= std::min(across - 1, a + 2); x++)
                for (int k : cell[size_t(y) * size_t(across) + size_t(x)]) {
                    const POI2D &other = points[size_t(k)];
                    const double away = std::hypot(double(other.x) - poi.x, double(other.y) - poi.y);
                    if (1.f - other.result.zncc < limit && away <= nearest) {
                        nearest = away;
                        better[i] = k;
                    }
                }
    }
    return better;
}

} // namespace

ChangedPixels changedPixels(const Eigen::MatrixXf &reference, QuinticBspline &target, const std::vector<POI2D> &points, int radius,
                            int shapeOrder, const ValidPixelMask2D *valid, int threads, const std::vector<char> *givenUp)
{
    const int width = int(reference.cols()), height = int(reference.rows()), n = 2 * radius + 1;
    ChangedPixels found;
    found.judgedBy = betterBeside(points, radius, width, height, givenUp, threads);
    const auto silent = [&](size_t i) { return !(points[i].result.zncc > 0.f) || (givenUp && (*givenUp)[i] && found.judgedBy[i] < 0); };
    // Every pixel is judged by the nearest point that was measured, whose movement holds there best.
    Eigen::ArrayXXi owner = Eigen::ArrayXXi::Constant(height, width, -1), distance = Eigen::ArrayXXi::Constant(height, width, 1 << 30);
    // In strips of the picture, each asking the points in their order: of two equally near the first has it.
#pragma omp parallel for num_threads(threads) schedule(dynamic, 1)
    for (int left = 0; left < width; left += kStrip)
        for (size_t i = 0; i < points.size(); i++) {
            const POI2D &poi = points[i];
            const int cx = int(poi.x), cy = int(poi.y);
            const int x0 = std::max({1, left, cx - radius}), x1 = std::min({width - 2, left + kStrip - 1, cx + radius});
            if (x0 > x1 || silent(i))
                continue;
            for (int x = x0; x <= x1; x++)
                for (int y = std::max(1, cy - radius); y <= std::min(height - 2, cy + radius); y++) {
                    const int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                    if (d < distance(y, x)) {
                        distance(y, x) = d;
                        owner(y, x) = int(i);
                    }
                }
        }
    found.at.setZero(height, width);
    found.judged = int((owner >= 0).count());

    // The target laid back over one subset, by a movement not always the point's own.
    struct Laid { Eigen::ArrayXXd was, is, counts; };
    const auto laidBack = [&](const POI2D &poi, const DeformationVector2D &d) {
        const int cx = int(poi.x), cy = int(poi.y);
        Laid laid{Eigen::ArrayXXd::Zero(n, n), Eigen::ArrayXXd::Zero(n, n), Eigen::ArrayXXd::Zero(n, n)};
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                const int x = cx - radius + a, y = cy - radius + b;
                if (x < 1 || y < 1 || x > width - 2 || y > height - 2)
                    continue;
                const float dx = float(x) - poi.x, dy = float(y) - poi.y;
                float u = d.u + d.ux * dx + d.uy * dy, v = d.v + d.vx * dx + d.vy * dy;
                if (shapeOrder == 2) {
                    u += 0.5f * d.uxx * dx * dx + d.uxy * dx * dy + 0.5f * d.uyy * dy * dy;
                    v += 0.5f * d.vxx * dx * dx + d.vxy * dx * dy + 0.5f * d.vyy * dy * dy;
                }
                Point2D there(float(x) + u, float(y) + v);
                const float value = target.compute(there);
                if (value == QuinticBspline::OUT_OF_BOUNDS)
                    continue;
                laid.was(b, a) = double(reference(y, x));
                laid.is(b, a) = double(value);
                laid.counts(b, a) = 1;
            }
        return laid;
    };
    // What is usual around a point: its brightness and contrast in both, and how far the two differ.
    struct Usual { double wasMean = 0, isMean = 0, gain = 0, limit = 0; };
    const auto differences = [&](const Laid &laid, const Usual &usual) {
        const Eigen::ArrayXXd left = ((laid.is - usual.isMean) * usual.gain - (laid.was - usual.wasMean)) * laid.counts;
        Eigen::ArrayXXd smooth = Eigen::ArrayXXd::Constant(n, n, -1);
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                if (laid.counts(b, a) == 0)
                    continue;
                const int b0 = std::max(0, b - 1), a0 = std::max(0, a - 1), h = std::min(n, b + 2) - b0, w = std::min(n, a + 2) - a0;
                smooth(b, a) = std::abs(left.block(b0, a0, h, w).sum() / laid.counts.block(b0, a0, h, w).sum());
            }
        return smooth;
    };
    const auto mark = [&](int i, const Eigen::ArrayXXd &smooth, double limit) {
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                const int x = int(points[size_t(i)].x) - radius + a, y = int(points[size_t(i)].y) - radius + b;
                // each pixel has one owner, so no two threads write the same
                if (smooth(b, a) > limit && owner(y, x) == i)
                    found.at(y, x) = 1;
            }
    };
    std::vector<Usual> usual(points.size());
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
    for (int i = 0; i < int(points.size()); i++) {
        const POI2D &poi = points[size_t(i)];
        if (silent(size_t(i)))
            continue;
        const Laid laid = laidBack(poi, poi.deformation);
        // by the pixels that count so far
        Eigen::ArrayXXd fair = laid.counts;
        if (valid) {
            Eigen::MatrixXf kept;
            valid->fillWeight(int(poi.x), int(poi.y), radius, radius, kept);
            fair *= kept.cast<double>().array();
        }
        const double many = fair.sum();
        if (many < 25)
            continue;
        Usual &of = usual[size_t(i)];
        of.wasMean = (laid.was * fair).sum() / many;
        of.isMean = (laid.is * fair).sum() / many;
        const double wasSize = std::sqrt(((laid.was - of.wasMean).square() * fair).sum() / many),
                     isSize = std::sqrt(((laid.is - of.isMean).square() * fair).sum() / many);
        if (!(wasSize > 0) || !(isSize > 0))
            continue;
        of.gain = wasSize / isSize;
        const Eigen::ArrayXXd smooth = differences(laid, of);
        std::vector<double> sizes;
        for (double size : smooth.reshaped())
            if (size >= 0)
                sizes.push_back(size);
        std::nth_element(sizes.begin(), sizes.begin() + sizes.size() / 2, sizes.end());
        of.limit = std::max(kTimesUsual * 1.4826 * sizes[sizes.size() / 2], kShareOfContrast * wasSize);
        if (found.judgedBy[size_t(i)] < 0)
            mark(i, smooth, of.limit);
    }
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
    for (int i = 0; i < int(points.size()); i++) {
        const POI2D &poi = points[size_t(i)];
        // ⚑ Where another is asked how the point moves, it is asked what is usual as well: with
        // most of a subset changed, the change is what is usual there.
        const int by = found.judgedBy[size_t(i)];
        if (by < 0 || !(usual[size_t(by)].limit > 0))
            continue;
        const Usual &of = usual[size_t(by)];
        mark(i, differences(laidBack(poi, movedWith(poi, points[size_t(by)]).deformation), of), of.limit);
    }
    found.changed = int(found.at.cast<int>().sum());
    return found;
}

namespace {

// What the cuts leave, if there are any, without the pixels that no longer show what they did.
class WholePicture : public Shape2D
{
public:
    explicit WholePicture(const Image2D &image) : m_width(image.width), m_height(image.height) {}
    bool contains(int, int) const override { return true; }
    int getMinX() const override { return 0; }
    int getMinY() const override { return 0; }
    int getMaxX() const override { return m_width - 1; }
    int getMaxY() const override { return m_height - 1; }

private:
    int m_width, m_height;
};

std::unique_ptr<ValidPixelMask2D> stillThePattern(const ChangedPixels &found, const ValidPixelMask2D *cuts, const Image2D &image)
{
    auto still = cuts ? std::make_unique<ValidPixelMask2D>(*cuts)
                      : std::make_unique<ValidPixelMask2D>(WholePicture(image), image.width, image.height, 0);
    Eigen::Array<uint8_t, Eigen::Dynamic, Eigen::Dynamic> grown = found.at;
    for (int y = 0; y < image.height; y++)
        for (int x = 0; x < image.width; x++)
            if (found.at(y, x))
                for (int b = std::max(0, y - kChangedPullIn); b <= std::min(image.height - 1, y + kChangedPullIn); b++)
                    for (int a = std::max(0, x - kChangedPullIn); a <= std::min(image.width - 1, x + kChangedPullIn); a++)
                        grown(b, a) = 1;
    still->leaveOut(grown);
    return still;
}

} // namespace

WithoutChanged::WithoutChanged() = default;
WithoutChanged::WithoutChanged(WithoutChanged &&) noexcept = default;
WithoutChanged &WithoutChanged::operator=(WithoutChanged &&) noexcept = default;
WithoutChanged::~WithoutChanged() = default;

WithoutChanged leaveOutChanged(const Image2D &reference, Image2D &target, std::vector<POI2D> &queue, int radius, int shapeOrder,
                               const ValidPixelMask2D *cuts, const ChangedPixels *already, int threads,
                               const std::function<bool(const ValidPixelMask2D &, std::vector<POI2D> &)> &solve, GivenUp *givenUp)
{
    const auto lost = [&](size_t i) { return givenUp && givenUp->points[i]; };
    WithoutChanged result;
    result.without.assign(queue.size(), 0);
    QuinticBspline moved(target);
    moved.prepare();
    const int whole = (2 * radius + 1) * (2 * radius + 1);
    int before = 0;
    // The new answers lie better and show more of it, hence the rounds.
    for (int round = 0; round < kChangedRounds; round++) {
        ChangedPixels found = changedPixels(reference.eg_mat, moved, queue, radius, shapeOrder,
                                            result.kept ? result.kept.get() : cuts, threads,
                                            givenUp ? &givenUp->points : nullptr);
        if (already) {
            found.at = (found.at != 0 && already->at == 0).cast<uint8_t>();
            found.changed = int(found.at.cast<int>().sum());
        }
        if (found.changed == before)
            break;
        before = found.changed;
        result.share = found.judged > 0 ? double(found.changed) / found.judged : 0.0;
        result.kept = stillThePattern(found, cuts, reference);

        std::vector<char> reached(queue.size(), 0);
#pragma omp parallel for num_threads(threads) schedule(dynamic, 64)
        for (int i = 0; i < int(queue.size()); i++) {
            const POI2D &poi = queue[size_t(i)];
            if (!(poi.result.zncc > 0.f))
                continue;
            const int x = int(std::lround(poi.x)), y = int(std::lround(poi.y));
            reached[size_t(i)] = result.kept->validCount(x, y, radius, radius)
                                 != (cuts ? cuts->validCount(x, y, radius, radius) : whole);
        }
        std::vector<int> which;
        std::vector<POI2D> again;
        for (int i = 0; i < int(queue.size()); i++) {
            const POI2D &poi = queue[size_t(i)];
            // ⚑ One that an earlier round reached and this one does not has its whole subset back, and
            // is measured on it, or it would keep an answer from less than is stated.
            if (!reached[size_t(i)] && !result.without[size_t(i)])
                continue;
            const int by = found.judgedBy[size_t(i)];
            if (by < 0 && lost(size_t(i)))
                continue;
            which.push_back(i);
            again.push_back(by < 0 ? poi : movedWith(poi, queue[size_t(by)]));
        }
        const std::vector<POI2D> begun = again;
        if (!solve(*result.kept, again))
            break;
        result.stayed.assign(queue.size(), 0);
        for (size_t k = 0; k < which.size(); k++) {
            // With too little left, or no answer, the point keeps the one it had.
            const size_t i = size_t(which[k]);
            if (lost(i)) {
                const DeformationVector2D &is = again[k].deformation, &said = begun[k].deformation;
                if (!(again[k].result.zncc >= givenUp->least) || std::hypot(is.u - said.u, is.v - said.v) > kNearNeighbor)
                    continue;
                givenUp->points[i] = 0;
            }
            const bool answered = again[k].result.zncc > 0.f;
            result.without[i] = answered && reached[i];
            if (answered)
                queue[i] = again[k];
            else if (reached[i])
                result.stayed[i] = 1;
        }
        result.tooMuch = int(std::count(result.stayed.begin(), result.stayed.end(), 1));
    }
    return result;
}
