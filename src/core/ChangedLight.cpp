#include "core/ChangedLight.h"

#include "core/ChangedPattern.h"

#include "opencorr.h"

#include <opencv2/core.hpp>
#include <opencv2/core/eigen.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

using namespace opencorr;

namespace {

// How far the light within a subset may differ, in times what the picture's noise alone gives, and at what share of the points.
//
// ⚑ Steep strain and cracks leave differences as well, a speckle wide and no wider, and followed they made strain worse
// and a crack out of none. Looked at this wide they came to less than 4.8 at 99 points in 100, and a faint stain or slanted
// light to 7 and more at half of them.
constexpr double kTimesNoise = 5.0;
constexpr double kWidthToTell = 6.0;
constexpr double kLeastShare = 0.02;
constexpr float kSettled = 0.002f;      // px; the middle one of the points moves no more than this

struct LaidBack { cv::Mat1f was, is, counts; };

// Every pixel by the nearest point that was measured, whose movement holds there best.
//
// ⚑ One much of whose subset shows something else is not asked, but one beside it that matches far better: it
// would take what it went astray on for a change of light, and match all the better for it.
LaidBack laidBack(const Image2D &reference, QuinticBspline &target, const std::vector<POI2D> &points, const std::vector<int> &better, int radius, int shapeOrder,
                  const std::function<const ValidPixelMask2D *(int)> &masks, int threads)
{
    const int width = reference.width, height = reference.height, n = 2 * radius + 1;
    LaidBack laid{cv::Mat1f::zeros(height, width), cv::Mat1f::zeros(height, width), cv::Mat1f::zeros(height, width)};
    cv::Mat1i owner(height, width, -1), distance(height, width, 1 << 30);
    constexpr int kStrip = 64;
#pragma omp parallel for num_threads(threads) schedule(dynamic, 1)
    for (int top = 0; top < height; top += kStrip)
        for (size_t i = 0; i < points.size(); i++) {
            const POI2D &p = points[i];
            const int cx = int(p.x), cy = int(p.y);
            if (!(p.result.zncc > 0.f))
                continue;
            for (int y = std::max({1, top, cy - radius}); y <= std::min({height - 2, top + kStrip - 1, cy + radius}); y++)
                for (int x = std::max(1, cx - radius); x <= std::min(width - 2, cx + radius); x++) {
                    const int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                    if (d < distance(y, x)) {
                        distance(y, x) = d;
                        owner(y, x) = int(i);
                    }
                }
        }
#pragma omp parallel for num_threads(threads) schedule(dynamic, 16)
    for (int i = 0; i < int(points.size()); i++) {
        const POI2D &p = points[size_t(i)];
        const DeformationVector2D d = (better[size_t(i)] < 0 ? p : movedWith(p, points[size_t(better[size_t(i)])])).deformation;
        if (!(p.result.zncc > 0.f))
            continue;
        const int cx = int(p.x), cy = int(p.y);
        Eigen::MatrixXf kept;
        if (const ValidPixelMask2D *mask = masks ? masks(i) : nullptr)
            mask->fillWeight(cx, cy, radius, radius, kept);
        for (int b = 0; b < n; b++)
            for (int a = 0; a < n; a++) {
                const int x = cx - radius + a, y = cy - radius + b;
                if (x < 0 || y < 0 || x >= width || y >= height || owner(y, x) != i || (kept.size() > 0 && !(kept(b, a) > 0)))
                    continue;
                const float dx = float(x) - p.x, dy = float(y) - p.y;
                float u = d.u + d.ux * dx + d.uy * dy, v = d.v + d.vx * dx + d.vy * dy;
                if (shapeOrder == 2) {
                    u += 0.5f * d.uxx * dx * dx + d.uxy * dx * dy + 0.5f * d.uyy * dy * dy;
                    v += 0.5f * d.vxx * dx * dx + d.vxy * dx * dy + 0.5f * d.vyy * dy * dy;
                }
                Point2D there(float(x) + u, float(y) + v);
                const float value = target.compute(there);
                if (value == QuinticBspline::OUT_OF_BOUNDS)
                    continue;
                // each pixel has one owner, so no two threads write the same
                laid.was(y, x) = reference.eg_mat(y, x);
                laid.is(y, x) = value;
                laid.counts(y, x) = 1.f;
            }
    }
    return laid;
}

// The reference as it would look in the target's light: around every pixel the straight line
// that best leads from what it was to what it is.
cv::Mat1f inItsLight(const cv::Mat1f &whole, const LaidBack &laid, double width)
{
    const auto around = [](const cv::Mat &m, double by) {
        cv::Mat1f smooth;
        cv::GaussianBlur(m, smooth, {}, by, by, cv::BORDER_CONSTANT);
        return smooth;
    };
    struct Line { cv::Mat1f gain, was, is, sure; };
    const cv::Mat1f squares = laid.was.mul(laid.was), products = laid.was.mul(laid.is);
    cv::Scalar mean, deviation;
    cv::meanStdDev(laid.was, mean, deviation, laid.counts > 0);
    const float bare = float(1e-3 * deviation[0] * deviation[0]);     // where there is no pattern there is no gain to tell
    const auto line = [&](double by) {
        Line l;
        l.sure = around(laid.counts, by);
        const cv::Mat1f many = cv::max(l.sure, 1e-6f);
        l.was = around(laid.was, by) / many;
        l.is = around(laid.is, by) / many;
        const cv::Mat1f spread = around(squares, by) / many - l.was.mul(l.was), both = around(products, by) / many - l.was.mul(l.is);
        l.gain = cv::max(both / cv::max(spread + bare, bare), 0.f);
        return l;
    };
    // Where nothing was laid back, by what lies farther round.
    const Line near = line(width), wide = line(8 * width);
    cv::Mat1f made = whole.clone();
    const cv::Mat1f byNear = near.gain.mul(whole - near.was) + near.is, byWide = wide.gain.mul(whole - wide.was) + wide.is;
    byWide.copyTo(made, wide.sure > 1e-3);
    byNear.copyTo(made, near.sure > 0.1);
    return made;
}

// For each point, how far the light within its subset differs from one line for all of it, in
// times what the noise gives.
std::vector<float> uneven(const LaidBack &laid, const cv::Mat1f &made, const std::vector<POI2D> &points, int radius, double width, int threads)
{
    std::vector<float> times(points.size(), 0.f);
    // of a line told from the pixels a Gaussian takes in, two numbers of it
    const double fromNoise = std::sqrt(2.0 / (4 * M_PI * width * width));
#pragma omp parallel for num_threads(threads) schedule(dynamic, 64)
    for (int i = 0; i < int(points.size()); i++) {
        const POI2D &p = points[size_t(i)];
        if (!(p.result.zncc > 0.f))
            continue;
        const cv::Rect box = cv::Rect(int(p.x) - radius, int(p.y) - radius, 2 * radius + 1, 2 * radius + 1) & cv::Rect({}, made.size());
        double n = 0, r = 0, m = 0, rr = 0, rm = 0, mm = 0, left = 0;
        for (int y = box.y; y < box.br().y; y++)
            for (int x = box.x; x < box.br().x; x++) {
                if (!(laid.counts(y, x) > 0))
                    continue;
                const double a = laid.was(y, x), b = made(y, x), c = laid.is(y, x) - b;
                n++, r += a, m += b, rr += a * a, rm += a * b, mm += b * b, left += c * c;
            }
        if (n < 25)
            continue;
        const double spread = rr - r * r / n, both = rm - r * m / n, all = mm - m * m / n;
        const double light = std::sqrt(std::max(0.0, all - both * both / std::max(1e-12, spread)) / n), noise = std::sqrt(left / n);
        times[size_t(i)] = float(light / std::max(1e-12, fromNoise * noise));
    }
    return times;
}

} // namespace

ChangedLight::ChangedLight() = default;
ChangedLight::ChangedLight(ChangedLight &&) noexcept = default;
ChangedLight &ChangedLight::operator=(ChangedLight &&) noexcept = default;
ChangedLight::~ChangedLight() = default;

ChangedLight followLight(const Image2D &reference, Image2D &target, std::vector<POI2D> &queue, int radius, int shapeOrder,
                         const std::function<const ValidPixelMask2D *(int)> &masks, int threads,
                         const std::function<bool(Image2D &, const std::vector<int> &, std::vector<POI2D> &)> &solve)
{
    ChangedLight light;
    QuinticBspline moved(target);
    moved.prepare();
    cv::Mat1f whole;
    cv::eigen2cv(reference.eg_mat, whole);
    std::vector<int> which;
    for (int i = 0; i < int(queue.size()); i++)
        if (queue[size_t(i)].result.zncc > 0.f)
            which.push_back(i);
    if (which.empty())
        return light;
    std::unique_ptr<Image2D> made;
    for (int round = 0; round < kLightRounds; round++) {
        const std::vector<int> better = betterBeside(queue, radius, reference.width, reference.height, nullptr, threads);
        const LaidBack laid = laidBack(reference, moved, queue, better, radius, shapeOrder, masks, threads);
        const cv::Mat1f now = inItsLight(whole, laid, kLightWidth);
        if (round == 0) {
            const std::vector<float> times = uneven(laid, inItsLight(whole, laid, kWidthToTell), queue, radius, kWidthToTell, threads);
            const int many = int(std::count_if(times.begin(), times.end(), [](float t) { return t > kTimesNoise; }));
            light.share = double(many) / double(which.size());
            if (light.share < kLeastShare)
                return light;
        }
        made = std::make_unique<Image2D>(reference.width, reference.height);
        cv::cv2eigen(now, made->eg_mat);
        std::vector<POI2D> again;
        for (int i : which)
            again.push_back(better[size_t(i)] < 0 ? queue[size_t(i)] : movedWith(queue[size_t(i)], queue[size_t(better[size_t(i)])]));
        if (!solve(*made, which, again))
            break;
        std::vector<float> moves;
        for (size_t k = 0; k < which.size(); k++) {
            POI2D &was = queue[size_t(which[k])];
            // one that finds no answer now keeps the one it had
            if (!(again[k].result.zncc > 0.f))
                continue;
            moves.push_back(std::hypot(again[k].deformation.u - was.deformation.u, again[k].deformation.v - was.deformation.v));
            was = again[k];
        }
        light.reference = std::move(made);
        light.rounds = round + 1;
        if (moves.empty())
            break;
        std::nth_element(moves.begin(), moves.begin() + std::ptrdiff_t(moves.size() / 2), moves.end());
        if (moves[moves.size() / 2] < kSettled)
            break;
    }
    return light;
}
