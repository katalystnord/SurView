#include "core/Shadow.h"

#include <QObject>

#include <algorithm>
#include <array>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace {

constexpr double kLeastMatch = 0.3;
constexpr int kLeastViews = 5;
constexpr double kMostLeft = 3;        // pixels: two real bars left 0.9, radiographs of the wrong one over 100

// The middle one of the values that `take` lets through.
template <typename Take>
double middle(std::vector<float> values, const Take &take)
{
    std::erase_if(values, [&](float v) { return !take(v); });
    if (values.empty())
        return 0;
    const auto at = values.begin() + qint64(values.size() / 2);
    std::nth_element(values.begin(), at, values.end());
    return double(*at);
}

cv::Mat sharp(const std::vector<float> &picture, int rows)
{
    const cv::Mat from(rows, int(picture.size()) / rows, CV_32F, const_cast<float *>(picture.data()));
    cv::Mat fine, coarse;
    cv::GaussianBlur(from, fine, {}, 0.7, 0.7, cv::BORDER_REPLICATE);
    cv::GaussianBlur(from, coarse, {}, 12, 12, cv::BORDER_REPLICATE);
    return fine - coarse;
}

struct Off { double x = 0, y = 0, match = 0; };

// How far `b` lies from `a`, and how well they match there.
Off offset(const cv::Mat &a, const cv::Mat &b)
{
    cv::Mat fa, fb, product, all;
    cv::dft(a, fa, cv::DFT_COMPLEX_OUTPUT);
    cv::dft(b, fb, cv::DFT_COMPLEX_OUTPUT);
    cv::mulSpectrums(fb, fa, product, 0, true);
    cv::dft(product, all, cv::DFT_INVERSE | cv::DFT_REAL_OUTPUT | cv::DFT_SCALE);
    double most = 0;
    cv::Point at;
    cv::minMaxLoc(all, nullptr, &most, nullptr, &at);
    const auto value = [&](int x, int y) { return double(all.at<float>((y + all.rows) % all.rows, (x + all.cols) % all.cols)); };
    const auto top = [](double before, double here, double after) {
        const double bend = before - 2 * here + after;
        return bend < 0 ? (before - after) / (2 * bend) : 0.0;
    };
    Off off{at.x + top(value(at.x - 1, at.y), most, value(at.x + 1, at.y)), at.y + top(value(at.x, at.y - 1), most, value(at.x, at.y + 1)),
            most / std::max(1e-30, std::sqrt(a.dot(a) * b.dot(b)))};
    if (off.x > all.cols / 2.0)
        off.x -= all.cols;
    if (off.y > all.rows / 2.0)
        off.y -= all.rows;
    return off;
}

} // namespace

Matter matterOf(const Volume &scan, std::array<int, 3> from, std::array<int, 3> size)
{
    Matter m{size[0], size[1], size[2], {}};
    m.much.resize(size_t(m.x) * size_t(m.y) * size_t(m.z));
#pragma omp parallel for
    for (int z = 0; z < m.z; z++)
        for (int y = 0; y < m.y; y++)
            for (int x = 0; x < m.x; x++)
                m.much[(size_t(z) * size_t(m.y) + size_t(y)) * size_t(m.x) + size_t(x)] = scan.at(from[0] + x, from[1] + y, from[2] + z);
    std::vector<float> some;
    const size_t every = std::max<size_t>(1, m.much.size() / 200000);
    for (size_t i = 0; i < m.much.size(); i += every)
        some.push_back(m.much[i]);
    const auto [low, high] = std::minmax_element(some.begin(), some.end());
    // Between the two halves' means, moved until it stays. A few voxels far brighter do not decide.
    double between = (double(*low) + double(*high)) / 2;
    for (int round = 0; round < 100; round++) {
        double sum[2] = {}, many[2] = {};
        for (float v : some) {
            sum[double(v) > between] += double(v);
            many[double(v) > between]++;
        }
        if (many[0] == 0 || many[1] == 0)
            break;
        const double next = (sum[0] / many[0] + sum[1] / many[1]) / 2;
        if (std::abs(next - between) < 1e-6 * (double(*high) - double(*low)))
            break;
        between = next;
    }
    const double air = middle(some, [&](float v) { return double(v) <= between; });
    const double material = middle(some, [&](float v) { return double(v) > between; });
    const float nothing = float(air + 0.25 * (material - air));
    for (float &v : m.much)
        v = std::max(0.f, v - nothing);
    return m;
}

std::vector<float> shadowOf(const Matter &matter, const ScannerView &view, const ScannerAxis &axis, const ShotPlace &place,
                            const PixelPart &part, double along, int threads, const Movement *moved)
{
    std::vector<float> shadow(size_t(part.columns) * size_t(part.rows), 0.f);
    const double a = std::cos(axis.sense * place.angle), b = std::sin(axis.sense * place.angle);
    // from the axis to the matter's farthest corner
    double most = 0;
    for (double x : {0.0, matter.x - 1.0})
        for (double y : {0.0, matter.y - 1.0})
            most = std::max(most, std::hypot(x - axis.x, y - axis.y));
    const int steps = int(std::ceil(most / along));
    const double column = (view.width - 1) / 2.0 + axis.column - place.shiftX, row = (view.height - 1) / 2.0 - place.shiftY;
    const qint64 line = matter.x, slice = qint64(matter.x) * matter.y;
#pragma omp parallel for schedule(dynamic, 4) num_threads(threads)
    for (int r = 0; r < part.rows; r++) {
        const double w = axis.down * view.pixel * (part.row + r * part.step - row);
        for (int c = 0; c < part.columns; c++) {
            const double u = view.pixel * (part.column + c * part.step - column);
            double sum = 0;
            for (int k = -steps; k <= steps; k++) {
                const double s = k * along, wide = 1 + s / view.source, deep = axis.mirrored * s;
                double x = axis.x + a * u * wide - b * deep, y = axis.y + b * u * wide + a * deep, z = axis.z + w * wide;
                if (moved) {    // where what is here now was in the scan
                    const double h = std::clamp(z, 0.0, matter.z - 1.001);
                    const Movement::At &m = moved->at[size_t(h)], &n = moved->at[size_t(h) + 1];
                    const double g = h - std::floor(h);
                    const auto mix = [&](double Movement::At::*of) { return (1 - g) * m.*of + g * n.*of; };
                    x -= mix(&Movement::At::x);
                    y -= mix(&Movement::At::y);
                    // ⚑ from where its middle is now: from where it was, a specimen that bends seems to stretch
                    const double dx = x - moved->middleX, dy = y - moved->middleY;
                    x -= dx * mix(&Movement::At::widerX);
                    y -= dy * mix(&Movement::At::widerY);
                    z -= mix(&Movement::At::along) - dx * mix(&Movement::At::leanX) - dy * mix(&Movement::At::leanY);
                }
                if (!(x >= 0 && y >= 0 && z >= 0 && x < matter.x - 1 && y < matter.y - 1 && z < matter.z - 1))
                    continue;
                const int i = int(x), j = int(y), l = int(z);
                const float p = float(x - i), q = float(y - j), t = float(z - l);
                const float *v = matter.much.data() + l * slice + j * line + i;
                const auto flat = [&](const float *f) {
                    return (1 - q) * ((1 - p) * f[0] + p * f[1]) + q * ((1 - p) * f[line] + p * f[line + 1]);
                };
                sum += double((1 - t) * flat(v) + t * flat(v + slice));
            }
            // a ray that goes aslant passes through more
            shadow[size_t(r) * size_t(part.columns) + size_t(c)] = float(sum * along * std::sqrt(1 + (u * u + w * w) / (view.source * view.source)));
        }
    }
    return shadow;
}

AxisFound findAxis(const Matter &matter, const ScannerView &view, const std::vector<std::vector<float>> &radiographs,
                   const std::vector<ShotPlace> &places, int threads, const std::atomic<bool> *stop)
{
    AxisFound found;
    const size_t n = radiographs.size();
    const auto refuse = [&](const QString &why) {
        found.trouble = why;
        return found;
    };
    if (n < size_t(kLeastViews) || !matter.isValid() || !(view.source > 0) || !(view.pixel > 0))
        return refuse(QObject::tr("Where the scanner's axis stood takes the scan and at least %1 of its own radiographs.").arg(kLeastViews));

    // The middle of the radiograph, where all of what is seen is in the scan whatever way it stands, if it can be.
    PixelPart part;
    part.step = std::max(1, std::max(view.width, view.height) / 500);
    const int tall = std::min(view.height, std::max(64, int(0.6 * matter.z / view.pixel)));
    part.rows = tall / part.step;
    part.row = (view.height - tall) / 2;
    part.columns = view.width / part.step;
    std::vector<cv::Mat> seen;
    for (const auto &radiograph : radiographs) {
        std::vector<float> piece;
        for (int r = 0; r < part.rows; r++)
            for (int c = 0; c < part.columns; c++)
                piece.push_back(radiograph[size_t(part.row + r * part.step) * size_t(view.width) + size_t(c * part.step)]);
        seen.push_back(sharp(piece, part.rows));
    }
    const auto look = [&](const ScannerAxis &axis, size_t i) {
        return offset(sharp(shadowOf(matter, view, axis, places[i], part, 2, threads), part.rows), seen[i]);
    };

    // Which way round the scan lies: a few radiographs in all eight, and the best as it is and in a mirror followed
    // to the end. ⚑ Before the axis is found the two are too alike to choose by.
    std::array<ScannerAxis, 2> starts;
    std::array<double, 2> best{-1, -1};
    for (int way = 0; way < 8; way++) {
        ScannerAxis axis;
        axis.x = (matter.x - 1) / 2.0;
        axis.y = (matter.y - 1) / 2.0;
        axis.z = (matter.z - 1) / 2.0;
        axis.sense = way & 1 ? -1 : 1;
        axis.down = way & 2 ? -1 : 1;
        axis.mirrored = way & 4 ? -1 : 1;
        double sum = 0;
        for (size_t k = 0; k < size_t(kLeastViews); k++) {
            if (stop && stop->load())
                return refuse(QObject::tr("Stopped."));
            sum += look(axis, k * (n - 1) / size_t(kLeastViews - 1)).match;
        }
        const size_t mirror = size_t(way / 4);
        if (sum > best[mirror]) {
            best[mirror] = sum;
            starts[mirror] = axis;
        }
    }
    const auto follow = [&](ScannerAxis axis) {
        AxisFound found;
        const auto refuse = [&](const QString &why) {
            found.trouble = why;
            return found;
        };
        // An axis beside where it was taken to be shows as a shadow that swings from side to side.
        for (int round = 0; round < 6; round++) {
            std::vector<Off> off(n);
            std::vector<double> matches;
            for (size_t i = 0; i < n; i++) {
                if (stop && stop->load())
                    return refuse(QObject::tr("Stopped."));
                off[i] = look(axis, i);
                matches.push_back(off[i].match);
            }
            std::nth_element(matches.begin(), matches.begin() + qint64(n / 2), matches.end());
            found.match = matches[n / 2];
            cv::Mat lines, across;
            double along = 0;
            std::vector<double> alongs;
            for (size_t i = 0; i < n; i++) {
                if (off[i].match < std::max(kLeastMatch, 0.5 * found.match))
                    continue;
                const double turn = axis.sense * places[i].angle;
                lines.push_back(cv::Mat(cv::Matx13d(1, std::cos(turn), std::sin(turn))));
                across.push_back(off[i].x * part.step);
                alongs.push_back(off[i].y * part.step);
                along += alongs.back();
            }
            found.used = lines.rows;
            const QString wrong = QObject::tr("The scan's shadow does not match its radiographs. Check that they are the ones the scan was made from, and "
                                              "that the scan's voxel size is right.");
            if (found.used < kLeastViews || 3 * size_t(found.used) < 2 * n)
                return refuse(wrong);
            cv::Mat by, sizes, left, right;
            cv::SVD::compute(lines, sizes, left, right);
            // a scan over 180 degrees has 0.25; at 0.1 the axis is still good to half a voxel, 0.005 per cent of strain
            if (sizes.at<double>(2) < 0.1 * sizes.at<double>(0))
                return refuse(QObject::tr("The radiographs lie too much in one direction to tell where the axis stood; take some from all round."));
            cv::solve(lines, across, by, cv::DECOMP_SVD);
            const cv::Mat rest = across - lines * by;
            along /= double(alongs.size());
            double spread = 0;
            for (double v : alongs)
                spread += (v - along) * (v - along);
            found.leftAcross = cv::norm(rest) / std::sqrt(double(rest.rows));
            found.leftAlong = std::sqrt(spread / double(alongs.size()));
            // ⚑ Something else can match well at each place and be somewhere else in every one.
            if (round > 0 && std::hypot(found.leftAcross, found.leftAlong) > kMostLeft)
                return refuse(wrong);
            axis.column += by.at<double>(0);
            axis.x -= by.at<double>(1) * view.pixel;
            axis.y -= by.at<double>(2) * view.pixel;
            axis.z -= axis.down * along * view.pixel;
            found.axis = axis;
            if (std::max({std::abs(by.at<double>(0)), std::abs(by.at<double>(1)), std::abs(by.at<double>(2)), std::abs(along)}) < 0.01)
                break;
        }
        return found;
    };
    const AxisFound straight = follow(starts[0]), mirrored = follow(starts[1]);
    if (straight.trouble.isEmpty() != mirrored.trouble.isEmpty())
        return straight.trouble.isEmpty() ? straight : mirrored;
    return mirrored.match > straight.match ? mirrored : straight;
}
