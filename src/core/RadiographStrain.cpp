#include "core/RadiographStrain.h"

#include <QObject>

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace {

constexpr int kKinds = 5;                                       // along, x, y, wider in x, wider in y
constexpr std::array<double, kKinds> kStep{1, 1, 1, .01, .01};  // what each is tried with, and counted in
constexpr std::array<double, kKinds> kHeld{.02, .02, .02, .6, .6};      // how firmly neighbors are held to a straight line
// Measured with surview_radiograph_materials: readings wrong by half a per cent and more had 0.68 at most.
constexpr double kLeastLengthwise = 0.75;
constexpr int kPieces = 20;
constexpr double kLeastFound = 0.5, kLeastShare = 0.75;

cv::Mat sharp(const cv::Mat &picture, double coarseness)
{
    cv::Mat fine, coarse;
    cv::GaussianBlur(picture, fine, {}, 0.7, 0.7, cv::BORDER_REFLECT);
    cv::GaussianBlur(picture, coarse, {}, coarseness, coarseness, cv::BORDER_REFLECT);
    return fine - coarse;
}

// Straight between the known ones, level beyond them. `at` rises.
double between(const std::vector<double> &at, const std::vector<double> &values, double where)
{
    const size_t i = size_t(std::upper_bound(at.begin(), at.end(), where) - at.begin());
    if (i == 0)
        return values.front();
    if (i == at.size())
        return values.back();
    const double t = (where - at[i - 1]) / (at[i] - at[i - 1]);
    return (1 - t) * values[i - 1] + t * values[i];
}

// The coefficients of a polynomial through points, by least squares; counted from the middle of `at`.
cv::Mat fitted(const std::vector<double> &at, const std::vector<double> &values, int degree)
{
    const double middle = (at.front() + at.back()) / 2;
    cv::Mat lines(int(at.size()), degree + 1, CV_64F), by;
    for (int i = 0; i < lines.rows; i++)
        for (int k = 0; k <= degree; k++)
            lines.at<double>(i, k) = std::pow(at[size_t(i)] - middle, k);
    // ⚑ A column, said outright: cv::Mat(values) has one dimension since OpenCV 5, and is refused.
    const cv::Mat right(lines.rows, 1, CV_64F, const_cast<double *>(values.data()));
    cv::solve(lines, right, by, cv::DECOMP_SVD);
    return by;
}

} // namespace

RadiographReading measureRadiographs(const Matter &scan, const ScannerView &scanView, const ScannerAxis &axis, const RadiographVisit &visit,
                                     const RadiographSettings &settings, int threads, const std::atomic<bool> *stop)
{
    RadiographReading reading;
    const auto refuse = [&](const QString &why) {
        reading.trouble = why;
        return reading;
    };
    const ScannerView &view = visit.view;
    const size_t whole = size_t(view.width) * size_t(view.height);
    if (visit.pictures[0].size() != whole || visit.pictures[1].size() != whole || view.width != scanView.width || view.height != scanView.height)
        return refuse(QObject::tr("The visit's radiographs are not of the size of the scan's own."));
    if (std::abs(view.source / scanView.source - 1) > 1e-4 || std::abs(view.pixel / scanView.pixel - 1) > 1e-4)
        return refuse(QObject::tr("The source, the detector or the lens stood elsewhere than for the scan. That looks just like stretch, so there is none told."));
    // ⚑ A specimen nearer the source looks larger, just like one that stretched. Two directions tell them apart.
    if (std::abs(std::sin(visit.places[0].angle - visit.places[1].angle)) < 0.5)
        return refuse(QObject::tr("The two radiographs were taken from almost the same direction. They need to be at least 30 degrees apart, and 90 is best."));

    const int nodes = std::clamp(settings.heights, 4, 40);
    std::vector<double> at;
    for (int n = 0; n < nodes; n++)
        at.push_back(scan.z * (0.06 + 0.887 * n / (nodes - 1)));

    // where the material is, seen from above
    double most = 0;
    for (float v : scan.much)
        most = std::max(most, double(v));
    double x0 = scan.x, x1 = 0, y0 = scan.y, y1 = 0, sumX = 0, sumY = 0, many = 0;
    for (int z = scan.z / 10; z < scan.z - scan.z / 10; z += std::max(1, scan.z / 20))
        for (int y = 0; y < scan.y; y++)
            for (int x = 0; x < scan.x; x++)
                if (double(scan.much[(size_t(z) * size_t(scan.y) + size_t(y)) * size_t(scan.x) + size_t(x)]) > most / 4) {
                    x0 = std::min(x0, double(x)), x1 = std::max(x1, double(x)), y0 = std::min(y0, double(y)), y1 = std::max(y1, double(y));
                    sumX += x, sumY += y, many++;
                }
    if (many == 0)
        return refuse(QObject::tr("The scan holds no material."));

    Movement moved;
    moved.middleX = sumX / many;
    moved.middleY = sumY / many;
    reading.middleX = moved.middleX;
    reading.middleY = moved.middleY;
    moved.at.resize(size_t(scan.z));

    // The part of each radiograph the specimen can be in, whatever way it is turned, with room to move.
    const int step = std::max(1, int(std::lround(scan.z / view.pixel / 500)));
    const double along = 1.5 * step;
    const double reach = std::hypot(x1 - x0, y1 - y0) / 2 / view.pixel;
    std::array<PixelPart, 2> parts;
    std::array<cv::Mat, 2> seen;
    const auto rowOf = [&](size_t j, double z) { return (view.height - 1) / 2.0 - visit.places[j].shiftY + axis.down * (z - axis.z) / view.pixel; };
    for (size_t j = 0; j < 2; j++) {
        const ShotPlace &place = visit.places[j];
        const double turn = axis.sense * place.angle;
        const double middle = (view.width - 1) / 2.0 + axis.column - place.shiftX
            + (std::cos(turn) * (moved.middleX - axis.x) + std::sin(turn) * (moved.middleY - axis.y)) / view.pixel;
        PixelPart &part = parts[j];
        part.step = step;
        part.column = std::clamp(int(middle - reach - 12 * step), 0, view.width - 1);
        part.columns = (std::clamp(int(middle + reach + 12 * step), 0, view.width - 1) - part.column) / step + 1;
        const double top = std::min(rowOf(j, at.front()), rowOf(j, at.back())), bottom = std::max(rowOf(j, at.front()), rowOf(j, at.back()));
        part.row = std::clamp(int(top), 0, view.height - 1);
        part.rows = (std::clamp(int(bottom), 0, view.height - 1) - part.row) / step + 1;
        if (part.columns < 40 || part.rows < 100)
            return refuse(QObject::tr("Too little of the specimen is in the radiographs."));
        seen[j] = cv::Mat(part.rows, part.columns, CV_32F);
        for (int r = 0; r < part.rows; r++)
            for (int c = 0; c < part.columns; c++)
                seen[j].at<float>(r, c) = visit.pictures[j][size_t(part.row + r * step) * size_t(view.width) + size_t(part.column + c * step)];
    }
    const auto look = [&](size_t j, const PixelPart &part, const Movement *how) {
        std::vector<float> made = shadowOf(scan, view, axis, visit.places[j], part, along, threads, how);
        return cv::Mat(part.rows, part.columns, CV_32F, made.data()).clone();
    };

    // 1. Strips of the radiographs looked for in the shadow of the scan as it was.
    const size_t count = size_t(nodes);
    std::array<std::vector<double>, 2> alongs, acrosses;
    std::vector<double> matches(count, 1);
    for (size_t j = 0; j < 2; j++) {
        const int rows = parts[j].rows, half = std::max(20, rows / 10), far = rows / 5, side = 10;
        PixelPart tall = parts[j];
        tall.row -= far * step;
        tall.rows += 2 * far;
        const cv::Mat first = sharp(look(j, tall, nullptr), 8), now = sharp(seen[j], 8);
        for (size_t n = 0; n < count; n++) {
            const int r = int(std::lround((rowOf(j, at[n]) - parts[j].row) / step));
            const int low = std::max(0, r - half), high = std::min(rows, r + half);
            const cv::Mat strip = now(cv::Range(low, high), cv::Range(side, now.cols - side));
            const cv::Mat field = first(cv::Range(low, high + 2 * far), cv::Range::all());
            cv::Mat score;
            cv::matchTemplate(field, strip, score, cv::TM_CCOEFF_NORMED);
            double best = 0;
            cv::Point where;
            cv::minMaxLoc(score, nullptr, &best, nullptr, &where);
            matches[n] = std::min(matches[n], best);
            // the strip shows what lay there; it has come the other way
            alongs[j].push_back(axis.down * (far - where.y) * step * view.pixel);
            acrosses[j].push_back((side - where.x) * step * view.pixel);
        }
    }
    const cv::Matx22d turned(std::cos(axis.sense * visit.places[0].angle), std::sin(axis.sense * visit.places[0].angle),
                             std::cos(axis.sense * visit.places[1].angle), std::sin(axis.sense * visit.places[1].angle));
    std::vector<double> good;
    std::array<std::vector<double>, 3> rough;
    for (size_t n = 0; n < count; n++) {
        if (matches[n] < kLeastFound) {
            reading.notFound++;
            continue;
        }
        const cv::Vec2d xy = turned.inv() * cv::Vec2d(acrosses[0][n], acrosses[1][n]);
        good.push_back(at[n]);
        rough[0].push_back((alongs[0][n] + alongs[1][n]) / 2);
        rough[1].push_back(xy[0]);
        rough[2].push_back(xy[1]);
    }
    if (double(good.size()) < kLeastShare * nodes)
        return refuse(QObject::tr("The specimen was found again at only %1 of %2 heights, too few to tell how it stretched.").arg(good.size()).arg(nodes));

    // 2. Moved until both shadows fit.
    const int all = nodes * kKinds;
    cv::Mat p = cv::Mat::zeros(all, 1, CV_64F);     // counted in kStep
    for (size_t n = 0; n < count; n++)
        for (size_t k = 0; k < 3; k++)
            p.at<double>(int(n) * kKinds + int(k)) = between(good, rough[k], at[n]);
    std::vector<double> leanX(count), leanY(count);
    const auto how = [&](const cv::Mat &q) {
        std::array<std::vector<double>, kKinds> of;
        for (int k = 0; k < kKinds; k++)
            for (int n = 0; n < nodes; n++)
                of[size_t(k)].push_back(q.at<double>(n * kKinds + k) * kStep[size_t(k)]);
        Movement m = moved;
        for (size_t z = 0; z < m.at.size(); z++) {
            const auto value = [&](const std::vector<double> &v) { return between(at, v, double(z)); };
            m.at[z] = {value(of[0]), value(of[1]), value(of[2]), value(of[3]), value(of[4]), value(leanX), value(leanY)};
        }
        return m;
    };
    cv::Mat bend = cv::Mat::zeros(nodes - 2, nodes, CV_64F), hold = cv::Mat::zeros(all, all, CV_64F);
    for (int i = 0; i < nodes - 2; i++) {
        bend.at<double>(i, i) = bend.at<double>(i, i + 2) = 1;
        bend.at<double>(i, i + 1) = -2;
    }
    const cv::Mat stiff = bend.t() * bend;
    for (int a = 0; a < nodes; a++)
        for (int b = 0; b < nodes; b++)
            for (int k = 0; k < kKinds; k++)
                hold.at<double>(a * kKinds + k, b * kKinds + k) = stiff.at<double>(a, b) * kHeld[size_t(k)];

    for (double coarseness : {8., 6., 5., 5., 5.}) {
        // ⚑ Its cross-sections stay square to a specimen that bends, so one side is carried further.
        for (size_t n = 0; n < count; n++) {
            const size_t a = n ? n - 1 : 0, b = std::min(n + 1, count - 1);
            leanX[n] = (p.at<double>(int(b) * kKinds + 1) - p.at<double>(int(a) * kKinds + 1)) / (at[b] - at[a]);
            leanY[n] = (p.at<double>(int(b) * kKinds + 2) - p.at<double>(int(a) * kKinds + 2)) / (at[b] - at[a]);
        }
        cv::Mat h = cv::Mat::zeros(all, all, CV_64F), g = cv::Mat::zeros(all, 1, CV_64F);
        for (size_t j = 0; j < 2; j++) {
            const auto inner = [&](const cv::Mat &m) {
                const int edge = 6;
                return cv::Mat(sharp(m, coarseness)(cv::Range(edge, m.rows - edge), cv::Range(edge, m.cols - edge))).clone();
            };
            const Movement here = how(p);
            const cv::Mat a = inner(look(j, parts[j], &here)), b = inner(seen[j]);
            const double gain = a.dot(b) / std::max(1e-30, a.dot(a));
            const cv::Mat left = b - gain * a;
            reading.match[j] = a.dot(b) / std::max(1e-30, std::sqrt(a.dot(a) * b.dot(b)));
            std::vector<float> sizes;
            for (int i = 0; i < int(left.total()); i++)
                sizes.push_back(std::abs(left.at<float>(i / left.cols, i % left.cols)));
            std::nth_element(sizes.begin(), sizes.begin() + qint64(sizes.size() / 2), sizes.end());
            const double usual = 2.96 * std::max(1e-12, double(sizes[sizes.size() / 2]));
            cv::Mat weight = left / usual;
            weight = 1 / (1 + weight.mul(weight));

            // a height reaches only its neighbors, so every third is moved at once
            std::array<std::array<cv::Mat, 3>, kKinds> slopes;
            for (int k = 0; k < kKinds; k++)
                for (int o = 0; o < 3; o++) {
                    if (stop && stop->load())
                        return refuse(QObject::tr("Stopped."));
                    cv::Mat e = cv::Mat::zeros(all, 1, CV_64F);
                    for (int n = o; n < nodes; n += 3)
                        e.at<double>(n * kKinds + k) = 1;
                    const Movement more = how(p + e), less = how(p - e);
                    slopes[size_t(k)][size_t(o)] = inner((look(j, parts[j], &more) - look(j, parts[j], &less)) / 2) * gain;
                }
            const double gap = 1.02 * (at[1] - at[0]);
#pragma omp parallel for schedule(dynamic) num_threads(threads)
            for (int r = 0; r < left.rows; r++) {
                const double z = axis.z + axis.down * view.pixel * (parts[j].row + (r + 6) * step - (view.height - 1) / 2.0 + visit.places[j].shiftY);
                std::vector<std::pair<int, const float *>> lines;
                for (int n = 0; n < nodes; n++)
                    if (std::abs(at[size_t(n)] - z) < gap)
                        for (int k = 0; k < kKinds; k++)
                            lines.push_back({n * kKinds + k, slopes[size_t(k)][size_t(n % 3)].ptr<float>(r)});
                std::vector<double> products(lines.size() * (lines.size() + 1));
                const float *w = weight.ptr<float>(r), *l = left.ptr<float>(r);
                for (size_t s = 0; s < lines.size(); s++)
                    for (size_t t = s; t <= lines.size(); t++) {
                        const float *other = t < lines.size() ? lines[t].second : l;
                        double sum = 0;
                        for (int c = 0; c < left.cols; c++)
                            sum += double(w[c]) * double(lines[s].second[c]) * double(other[c]);
                        products[s * (lines.size() + 1) + t] = sum;
                    }
#pragma omp critical
                for (size_t s = 0; s < lines.size(); s++) {
                    g.at<double>(lines[s].first) += products[s * (lines.size() + 1) + lines.size()];
                    for (size_t t = s; t < lines.size(); t++) {
                        const double v = products[s * (lines.size() + 1) + t];
                        h.at<double>(lines[s].first, lines[t].first) += v;
                        if (s != t)
                            h.at<double>(lines[t].first, lines[s].first) += v;
                    }
                }
            }
        }
        const double size = cv::trace(h)[0] / all * 0.002;
        const cv::Mat held = hold * size;
        cv::Mat change;
        cv::solve(h + held + cv::Mat::eye(all, all, CV_64F) * (1e-6 * size), g - held * p, change, cv::DECOMP_CHOLESKY);
        for (int i = 0; i < all; i++)
            p.at<double>(i) += std::clamp(change.at<double>(i), -8.0, 8.0);
    }

    // Is there anything to follow along it? What looks the same a little further along (edges, a lean, wood's grain) is taken
    // from both, and the rest compared by how it changes along the specimen.
    std::array<std::array<double, 3>, kPieces> alike{};
    for (size_t j = 0; j < 2; j++) {
        const Movement here = how(p);
        const cv::Mat a = look(j, parts[j], &here);
        cv::Mat same = cv::Mat::zeros(a.size(), CV_32F);
        for (int i : {-4, -3, -2, -1, 1, 2, 3, 4}) {
            if (stop && stop->load())
                return refuse(QObject::tr("Stopped."));
            Movement further = here;
            for (Movement::At &one : further.at)
                one.along += i * scan.z / 40.;
            same += look(j, parts[j], &further) / 8;
        }
        const auto changes = [&](const cv::Mat &m) {
            cv::Mat smooth, slope;
            cv::GaussianBlur(sharp(m, 5), smooth, {}, 1.5, 1.5, cv::BORDER_REFLECT);
            cv::Sobel(smooth, slope, CV_32F, 0, 1);
            const int edge = 6;
            return cv::Mat(slope(cv::Range(edge, m.rows - edge), cv::Range(edge, m.cols - edge))).clone();
        };
        const cv::Mat flat = sharp(same, 5), whole = sharp(seen[j], 5);
        const double gain = flat.dot(whole) / std::max(1e-30, flat.dot(flat));
        const cv::Mat made = changes(a - same), taken = changes(seen[j] - gain * same);
        for (int r = 0; r < made.rows; r++) {
            const size_t piece = size_t(r * kPieces / made.rows);
            const cv::Mat m = made.row(r), t = taken.row(r);
            alike[piece][0] += m.dot(t), alike[piece][1] += m.dot(m), alike[piece][2] += t.dot(t);
        }
    }
    // ⚑ Short pieces each count the same: strong detail beside a bare part would otherwise speak for it.
    reading.lengthwise = 1;
    for (size_t q = 0; q < kPieces; q += kPieces / 4) {
        double sum = 0;
        for (size_t i = q; i < q + kPieces / 4; i++)
            sum += alike[i][0] / std::max(1e-30, std::sqrt(alike[i][1] * alike[i][2]));
        reading.lengthwise = std::min(reading.lengthwise, std::max(0., sum / (kPieces / 4)));
    }
    if (reading.lengthwise < kLeastLengthwise)
        return refuse(QObject::tr("Too little in this specimen shows how it moved along its length. A smooth bar, or wood's grain, looks the same all along; metal "
                                  "powder on its surface gives something to follow. Or it has stretched too far since the scan, and needs a new one."));

    // 3. The strain, over the length the piece had in the scan.
    std::vector<double> was, came, x, y;
    for (int n = 0; n < nodes; n++) {
        const auto value = [&](int k) { return p.at<double>(n * kKinds + k) * kStep[size_t(k)]; };
        reading.heights.push_back({at[size_t(n)] - value(0), value(0), value(1), value(2), value(3), value(4), matches[size_t(n)]});
        was.push_back(reading.heights.back().height);
        came.push_back(value(0)), x.push_back(value(1)), y.push_back(value(2));
    }
    if (!std::is_sorted(was.begin(), was.end()))
        return refuse(QObject::tr("The heights came out in another order than they were in, so the specimen was not followed."));
    reading.from = settings.to > settings.from ? settings.from : 0.116 * scan.z;
    reading.to = settings.to > settings.from ? settings.to : 0.891 * scan.z;
    std::vector<double> piece, movedAlong, movedX, movedY;
    for (int i = 0; i < 15; i++) {
        piece.push_back(reading.from + (reading.to - reading.from) * i / 14);
        movedAlong.push_back(between(was, came, piece.back()));
        movedX.push_back(between(was, x, piece.back()));
        movedY.push_back(between(was, y, piece.back()));
    }
    reading.strain = fitted(piece, movedAlong, 1).at<double>(1);
    reading.acrossX = 2 * fitted(piece, movedX, 2).at<double>(2) * (x1 - x0);
    reading.acrossY = 2 * fitted(piece, movedY, 2).at<double>(2) * (y1 - y0);
    return reading;
}
