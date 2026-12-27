#include "core/Marks.h"

#include "core/CodeMarkers.h"

#include "opencorr.h"

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QTextStream>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace opencorr;

namespace {

struct Dot
{
    cv::Point2d center;
    double radius = 0;      // mean of the two half axes
    double noise = 0;       // of the center
    bool dark = true;
};

double sample(const cv::Mat &m, double x, double y)
{
    const int i = int(std::floor(x)), j = int(std::floor(y));
    if (i < 0 || j < 0 || i + 1 >= m.cols || j + 1 >= m.rows)
        return std::numeric_limits<double>::quiet_NaN();
    const double f = x - i, g = y - j;
    return (1 - g) * ((1 - f) * m.at<float>(j, i) + f * m.at<float>(j, i + 1))
           + g * ((1 - f) * m.at<float>(j + 1, i) + f * m.at<float>(j + 1, i + 1));
}

// The outline read along rays, each halfway between ITS OWN inside and outside, so
// light that falls off across the dot moves nothing; then an ellipse through it.
bool outline(const cv::Mat &m, const cv::RotatedRect &rough, bool dark, Dot *dot)
{
    constexpr int kRays = 72;
    const double angle = rough.angle * CV_PI / 180.0;
    const double a = 0.5 * rough.size.width, b = 0.5 * rough.size.height;
    std::vector<cv::Point2f> edge;
    std::vector<double> inside, outside;
    for (int k = 0; k < kRays; k++) {
        const double t = 2 * CV_PI * k / kRays;
        // to the rough outline and past it, so a flat dot is read as well as a round one
        const double ex = a * std::cos(t), ey = b * std::sin(t);
        const double dx = std::cos(angle) * ex - std::sin(angle) * ey, dy = std::sin(angle) * ex + std::cos(angle) * ey;
        const double reach = std::hypot(dx, dy);
        const double ux = dx / reach, uy = dy / reach;
        const double past = std::max(3.0, 0.35 * reach);
        const auto at = [&](double r) { return sample(m, rough.center.x + ux * r, rough.center.y + uy * r); };
        const auto mean = [&](double from, double to) {
            double sum = 0;
            for (int i = 0; i < 4; i++)
                sum += at(from + (to - from) * i / 3.0);
            return sum / 4;
        };
        const double in = mean(0.25 * reach, 0.6 * reach);
        const double out = mean(reach + 0.75 * past, reach + 1.25 * past);
        if (!std::isfinite(in) || !std::isfinite(out))
            return false;       // it runs off the picture
        inside.push_back(in);
        outside.push_back(out);
        const double middle = 0.5 * (in + out);
        const double sign = dark ? 1.0 : -1.0;
        double before = at(0.6 * reach);
        for (double r = 0.6 * reach + 0.25; r <= reach + past; r += 0.25) {
            const double now = at(r);
            if (sign * before < sign * middle && sign * now >= sign * middle) {
                const double cut = r - 0.25 + 0.25 * (middle - before) / (now - before);
                edge.emplace_back(float(rough.center.x + ux * cut), float(rough.center.y + uy * cut));
                break;
            }
            before = now;
        }
    }
    if (edge.size() < size_t(0.9 * kRays))
        return false;
    // Alone on a plain ground: what surrounds it varies little beside its contrast.
    const auto spread = [](const std::vector<double> &v) {
        cv::Scalar mean, deviation;
        cv::meanStdDev(v, mean, deviation);
        return std::pair(mean[0], deviation[0]);
    };
    const auto [in, inSpread] = spread(inside);
    const auto [out, outSpread] = spread(outside);
    const double contrast = std::abs(out - in);
    if ((out > in) != dark || std::max(inSpread, outSpread) > 0.2 * contrast)
        return false;

    const cv::RotatedRect fit = cv::fitEllipseDirect(edge);
    const double fa = 0.5 * fit.size.width, fb = 0.5 * fit.size.height;
    if (!(std::min(fa, fb) > 1.5) || std::min(fa, fb) < 0.35 * std::max(fa, fb))
        return false;
    const double fc = std::cos(fit.angle * CV_PI / 180.0), fs = std::sin(fit.angle * CV_PI / 180.0);
    double squares = 0;
    for (const cv::Point2f &p : edge) {
        const double x = p.x - fit.center.x, y = p.y - fit.center.y;
        const double ex = (fc * x + fs * y) / fa, ey = (-fs * x + fc * y) / fb;
        const double r = std::hypot(ex, ey);
        const double off = std::hypot(x, y) * (1 - 1 / r);
        squares += off * off;
    }
    const double rms = std::sqrt(squares / double(edge.size()));
    // An outline that is no ellipse, whatever its size: a letter, a corner of a marker.
    if (rms > std::max(0.25, 0.03 * std::sqrt(fa * fb)))
        return false;
    dot->center = fit.center;
    dot->radius = std::sqrt(fa * fb);
    dot->dark = dark;
    // Rays closer than a pixel or two at the outline share their pixels.
    const double independent = std::min<double>(double(edge.size()), CV_PI * dot->radius);
    dot->noise = rms * std::sqrt(2.0 / independent);
    return true;
}

std::vector<Dot> dotsIn(const cv::Mat &gray)
{
    double least, most;
    cv::minMaxLoc(gray, &least, &most);
    std::vector<Dot> all;
    if (!(most > least))
        return all;
    cv::Mat eight;
    gray.convertTo(eight, CV_8U, 255.0 / (most - least), -least * 255.0 / (most - least));
    cv::GaussianBlur(eight, eight, {}, 1.0);

    // Against its near surroundings, so that light that falls off matters little. A dot
    // wider than the window still shows its whole rim, and the rim's outline is its own.
    cv::Mat around;
    cv::boxFilter(eight, around, CV_32F, {31, 31});
    cv::Mat values;
    eight.convertTo(values, CV_32F);
    for (bool dark : {true, false}) {
        const cv::Mat apart = dark ? around - values : values - around;
        const cv::Mat mask = apart > 12;
        std::vector<std::vector<cv::Point>> outlines;
        cv::findContours(mask, outlines, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);
        for (const auto &line : outlines) {
            if (line.size() < 14)
                continue;
            const double area = cv::contourArea(line);
            std::vector<cv::Point> hull;
            cv::convexHull(line, hull);
            const cv::RotatedRect rough = cv::fitEllipseDirect(line);
            const double whole = CV_PI * 0.25 * rough.size.width * rough.size.height;
            if (!(rough.size.width > 5) || !(rough.size.height > 5) || !std::isfinite(whole)
                || area < 0.85 * cv::contourArea(hull) || area < 0.75 * whole || area > 1.2 * whole)
                continue;
            Dot dot;
            if (!outline(gray, rough, dark, &dot))
                continue;
            bool known = false;
            for (Dot &other : all) {
                if (cv::norm(other.center - dot.center) < 0.5 * std::max(other.radius, dot.radius)) {
                    known = true;
                    if (dot.noise < other.noise)
                        other = dot;
                }
            }
            if (!known)
                all.push_back(dot);
        }
    }
    return all;
}

} // namespace

struct MarkPhoto::Data
{
    QString path;
    cv::Mat gray;           // 32-bit float, the file's own values
    std::vector<Dot> dots;
    CodeMarkers codes;
};

MarkPhoto::MarkPhoto(const QString &path)
{
    auto data = std::make_shared<Data>();
    data->path = path;
    cv::Mat stored = readStored(QFile::encodeName(path).toStdString());
    if (!stored.empty()) {
        if (stored.channels() > 1)
            cv::cvtColor(stored, stored, cv::COLOR_BGR2GRAY);
        stored.convertTo(data->gray, CV_32F);
        data->codes = readCodeMarkers(path);
        for (const Dot &dot : dotsIn(data->gray)) {
            // the cells of a code marker are no dots
            bool inCode = false;
            for (const CodeMarker &code : data->codes.found)
                inCode = inCode || std::hypot(code.center().x() - dot.center.x, code.center().y() - dot.center.y) < code.side();
            if (!inCode)
                data->dots.push_back(dot);
        }
    }
    m_data = std::move(data);
}

bool MarkPhoto::isValid() const { return !m_data->gray.empty(); }
QString MarkPhoto::path() const { return m_data->path; }
QSize MarkPhoto::size() const { return {m_data->gray.cols, m_data->gray.rows}; }

QString markKindName(Mark::Kind kind)
{
    switch (kind) {
    case Mark::Dot: return QObject::tr("dot");
    case Mark::Code: return QObject::tr("code marker");
    case Mark::Patch: return QObject::tr("patch of pattern");
    }
    return {};
}

namespace {

// Where two lines from corner to corner cross, which is the marker's middle also
// when the camera looks at it from the side.
cv::Point2d middleOf(const CodeMarker &m)
{
    const QPointF p = m.corner[0], r = m.corner[2] - p, q = m.corner[1], s = m.corner[3] - q;
    const double across = r.x() * s.y() - r.y() * s.x();
    if (std::abs(across) < 1e-9)
        return {m.center().x(), m.center().y()};
    const double t = ((q.x() - p.x()) * s.y() - (q.y() - p.y()) * s.x()) / across;
    return {p.x() + t * r.x(), p.y() + t * r.y()};
}

Mark markOf(const Dot &dot)
{
    Mark mark;
    mark.kind = Mark::Dot;
    mark.at = {dot.center.x, dot.center.y};
    mark.radius = dot.radius;
    return mark;
}

Mark markOf(const CodeMarker &code)
{
    Mark mark;
    mark.kind = Mark::Code;
    const cv::Point2d middle = middleOf(code);
    mark.at = {middle.x, middle.y};
    mark.radius = 0.5 * code.side();
    mark.number = code.number;
    mark.name = QStringLiteral("C%1").arg(code.number);
    return mark;
}

} // namespace

QString nextMarkName(const QVector<Mark> &marks)
{
    for (int i = 1;; i++) {
        const QString name = QStringLiteral("M%1").arg(i);
        if (std::none_of(marks.begin(), marks.end(), [&](const Mark &m) { return m.name.compare(name, Qt::CaseInsensitive) == 0; }))
            return name;
    }
}

QVector<Mark> findMarks(const MarkPhoto &photo)
{
    std::vector<Dot> dots = photo.data().dots;
    // As one reads: rows as high as a dot is wide, each from the left.
    std::sort(dots.begin(), dots.end(), [](const Dot &a, const Dot &b) { return a.center.y < b.center.y; });
    for (size_t i = 0; i < dots.size();) {
        size_t end = i + 1;
        while (end < dots.size() && dots[end].center.y - dots[i].center.y < 2 * dots[i].radius)
            end++;
        std::sort(dots.begin() + long(i), dots.begin() + long(end), [](const Dot &a, const Dot &b) { return a.center.x < b.center.x; });
        i = end;
    }
    QVector<Mark> marks;
    for (const CodeMarker &code : photo.data().codes.found)
        marks.append(markOf(code));
    for (const Dot &dot : dots) {
        Mark mark = markOf(dot);
        mark.name = nextMarkName(marks);
        marks.append(mark);
    }
    return marks;
}

Mark markAt(const MarkPhoto &photo, const QPointF &at, int patchRadius, QString *why)
{
    for (const CodeMarker &code : photo.data().codes.found) {
        const Mark mark = markOf(code);
        if (std::hypot(mark.at.x() - at.x(), mark.at.y() - at.y()) <= mark.radius)
            return mark;
    }
    for (const Dot &dot : photo.data().dots) {
        if (std::hypot(dot.center.x - at.x(), dot.center.y - at.y()) <= dot.radius) {
            Mark mark = markOf(dot);
            mark.name = QStringLiteral("M");
            return mark;
        }
    }
    const cv::Mat &gray = photo.data().gray;
    const int x = int(std::lround(at.x())), y = int(std::lround(at.y())), r = patchRadius;
    const auto refuse = [&](const QString &reason) {
        if (why)
            *why = reason;
        return Mark();
    };
    if (x - r < 3 || y - r < 3 || x + r > gray.cols - 4 || y + r > gray.rows - 4)
        return refuse(QObject::tr("A patch of radius %1 px does not fit in the picture there.").arg(r));
    // Something to follow both ways: a plain place or a single edge can slide.
    const cv::Mat patch = gray(cv::Rect(x - r, y - r, 2 * r + 1, 2 * r + 1));
    cv::Mat gx, gy, smooth;
    cv::GaussianBlur(patch, smooth, {}, 1.0);
    cv::Sobel(smooth, gx, CV_32F, 1, 0, 3, 0.125);
    cv::Sobel(smooth, gy, CV_32F, 0, 1, 3, 0.125);
    const double xx = gx.dot(gx), yy = gy.dot(gy), xy = gx.dot(gy);
    const double weak = 0.5 * (xx + yy) - std::sqrt(0.25 * (xx - yy) * (xx - yy) + xy * xy);
    // what noise alone would give, measured by taking the smooth picture away
    cv::Scalar mean, noise;
    cv::meanStdDev(patch - smooth, mean, noise);
    if (weak < 0.15 * noise[0] * noise[0] * double(patch.total()))
        return refuse(QObject::tr("There is no dot there, and no pattern to follow in a patch of radius %1 px.").arg(r));
    Mark mark;
    mark.kind = Mark::Patch;
    mark.name = QStringLiteral("M");
    mark.at = {double(x), double(y)};
    mark.radius = r;
    return mark;
}

int MarkFrame::found() const
{
    return int(std::count_if(readings.begin(), readings.end(), [](const MarkReading &r) { return r.found; }));
}

namespace {

// x' = a x + b y + c, y' = d x + e y + f
using Affine = std::array<double, 6>;
constexpr Affine kStill{1, 0, 0, 0, 1, 0};

cv::Point2d through(const Affine &m, const cv::Point2d &p)
{
    return {m[0] * p.x + m[1] * p.y + m[2], m[3] * p.x + m[4] * p.y + m[5]};
}

// The similarity carrying two points to two others.
Affine similarity(cv::Point2d a, cv::Point2d b, cv::Point2d c, cv::Point2d d)
{
    const cv::Point2d u = b - a, v = d - c;
    const double n = u.dot(u);
    const double p = (u.x * v.x + u.y * v.y) / n, q = (u.x * v.y - u.y * v.x) / n;
    return {p, -q, c.x - p * a.x + q * a.y, q, p, c.y - q * a.x - p * a.y};
}

// Least squares: a similarity from two points on, a free affine where asked.
Affine fitted(const std::vector<cv::Point2d> &from, const std::vector<cv::Point2d> &to, bool affine)
{
    cv::Point2d m(0, 0), n(0, 0);
    for (size_t i = 0; i < from.size(); i++) {
        m += from[i];
        n += to[i];
    }
    m *= 1.0 / double(from.size());
    n *= 1.0 / double(from.size());
    double xx = 0, xy = 0, yy = 0, ux = 0, uy = 0, vx = 0, vy = 0;
    for (size_t i = 0; i < from.size(); i++) {
        const cv::Point2d p = from[i] - m, q = to[i] - n;
        xx += p.x * p.x; xy += p.x * p.y; yy += p.y * p.y;
        ux += q.x * p.x; uy += q.x * p.y; vx += q.y * p.x; vy += q.y * p.y;
    }
    Affine a;
    const double det = xx * yy - xy * xy;
    if (affine && det > 1e-3 * (xx + yy) * (xx + yy)) {
        a = {(ux * yy - uy * xy) / det, (uy * xx - ux * xy) / det, 0, (vx * yy - vy * xy) / det, (vy * xx - vx * xy) / det, 0};
    } else {
        const double p = (ux + vy) / (xx + yy), q = (vx - uy) / (xx + yy);
        a = {p, -q, 0, q, p, 0};
    }
    a[2] = n.x - a[0] * m.x - a[1] * m.y;
    a[5] = n.y - a[3] * m.x - a[4] * m.y;
    return a;
}

// From each place to the nearest other one.
std::vector<double> spacing(const std::vector<cv::Point2d> &places, double alone)
{
    std::vector<double> least(places.size(), alone);
    for (size_t i = 0; i < places.size(); i++)
        for (size_t j = 0; j < places.size(); j++)
            if (i != j)
                least[i] = std::min(least[i], cv::norm(places[i] - places[j]));
    return least;
}

// For each reference dot the one it became, or -1: the nearest of much the same size,
// within its `gate`, which is narrow enough that no two can claim the same one.
std::vector<int> pairs(const std::vector<cv::Point2d> &from, const std::vector<double> &radius, const std::vector<char> &dark,
                       const std::vector<Dot> &dots, const Affine &move, const std::vector<double> &gate, double *off)
{
    const double grown = std::sqrt(std::abs(move[0] * move[4] - move[1] * move[3]));
    std::vector<int> to(from.size(), -1);
    std::vector<double> best = gate;
    for (size_t i = 0; i < from.size(); i++) {
        const cv::Point2d p = through(move, from[i]);
        for (size_t j = 0; j < dots.size(); j++) {
            const double ratio = dots[j].radius / (radius[i] * grown);
            if (bool(dark[i]) != dots[j].dark || ratio < 0.75 || ratio > 1.33)
                continue;
            const double d = cv::norm(p - dots[j].center);
            if (d < best[i]) {
                best[i] = d;
                to[i] = int(j);
            }
        }
    }
    *off = 0;
    for (size_t i = 0; i < from.size(); i++) {
        if (to[i] >= 0)
            *off += best[i];
    }
    return to;
}

int counted(const std::vector<int> &to)
{
    return int(std::count_if(to.begin(), to.end(), [](int j) { return j >= 0; }));
}

struct Constellation
{
    std::vector<int> to;
    QString problem;
};

// Which dot became which. `start` holds where they may be looked for first; `sure`
// says the first of them is known and not guessed.
Constellation identify(const std::vector<cv::Point2d> &from, const std::vector<double> &radius, const std::vector<char> &dark,
                       const std::vector<Dot> &dots, const std::vector<Affine> &start, bool sure)
{
    Constellation answer;
    answer.to.assign(from.size(), -1);
    if (from.empty() || dots.empty())
        return answer;
    double widest = 0;
    for (double r : radius)
        widest = std::max(widest, r);
    const std::vector<double> apart = spacing(from, 20 * widest);
    std::vector<double> gate = apart;
    for (double &g : gate)
        g *= 0.3;

    // ⚑ Settled by fitting again and again with a free affine: a stretched row is
    // off by more than the gate at its ends under any similarity.
    const auto settle = [&](Affine move, double *off) {
        std::vector<int> to = pairs(from, radius, dark, dots, move, gate, off);
        for (int i = 0; i < 6; i++) {
            std::vector<cv::Point2d> a, b;
            for (size_t k = 0; k < from.size(); k++) {
                if (to[k] >= 0) {
                    a.push_back(from[k]);
                    b.push_back(dots[size_t(to[k])].center);
                }
            }
            if (a.size() < 2)
                break;
            move = fitted(a, b, a.size() >= 4);
            const std::vector<int> next = pairs(from, radius, dark, dots, move, gate, off);
            if (next == to)
                break;
            to = next;
        }
        return to;
    };

    struct Way { std::vector<int> to; int count; double off; bool near; };
    std::vector<Way> ways;
    const auto offer = [&](const std::vector<int> &to, double off, bool near) {
        const int count = counted(to);
        if (count == 0)
            return;
        for (Way &way : ways)
            if (way.to == to) {
                way.near = way.near || near;
                return;
            }
        ways.push_back({to, count, off / count, near});
    };
    for (const Affine &move : start) {
        double off;
        const std::vector<int> to = settle(move, &off);
        // Hardly moved from where they were last seen, all of them: a seventh of
        // the way to the next dot.
        bool near = true;
        for (size_t k = 0; k < from.size(); k++)
            if (to[k] >= 0 && cv::norm(through(move, from[k]) - dots[size_t(to[k])].center) > apart[k] / 7)
                near = false;
        offer(to, off, near || sure);
        if (sure)
            break;
    }
    if (!sure && from.size() >= 3) {
        // The two dots farthest apart, laid on every pair there is.
        size_t a = 0, b = 1;
        for (size_t i = 0; i < from.size(); i++)
            for (size_t j = i + 1; j < from.size(); j++)
                if (cv::norm(from[i] - from[j]) > cv::norm(from[a] - from[b]))
                    a = i, b = j;
        // and, for when one of those is lost, the two farthest without them
        std::vector<std::pair<size_t, size_t>> ends{{a, b}};
        size_t c = from.size(), d = 0;
        for (size_t i = 0; i < from.size(); i++)
            for (size_t j = i + 1; j < from.size(); j++)
                if (i != a && i != b && j != a && j != b
                    && (c == from.size() || cv::norm(from[i] - from[j]) > cv::norm(from[c] - from[d])))
                    c = i, d = j;
        if (c < from.size())
            ends.push_back({c, d});
        const size_t most = std::min<size_t>(dots.size(), 150);
        for (const auto &[p, q] : ends) {
            for (size_t i = 0; i < most; i++) {
                for (size_t j = 0; j < most; j++) {
                    if (i == j)
                        continue;
                    const Affine move = similarity(from[p], from[q], dots[i].center, dots[j].center);
                    const double scale = std::hypot(move[0], move[3]);
                    // ⚑ Not turned by a quarter or more, nor half the size: a camera set
                    // up again stands much as it did, and without this every
                    // symmetric pattern would fit in several ways.
                    if (scale < 0.6 || scale > 1.7 || move[0] < 0.75 * scale)
                        continue;
                    double off;
                    std::vector<int> to = pairs(from, radius, dark, dots, move, gate, &off);
                    if (2 * counted(to) < int(from.size()))
                        continue;
                    to = settle(move, &off);
                    offer(to, off, false);
                }
            }
        }
    }
    if (ways.empty())
        return answer;
    std::sort(ways.begin(), ways.end(), [](const Way &a, const Way &b) {
        return a.count != b.count ? a.count > b.count : a.near != b.near ? a.near : a.off < b.off;
    });
    // ⚑ A tie goes to the near answer only when it is very near: a row with one dot
    // flaked off its end fits one place along just as well, and has not moved there.
    if (ways.size() > 1 && ways[1].count == ways[0].count && !ways[0].near) {
        answer.problem = QObject::tr("the dots fit in more than one way, so which is which cannot be told");
        return answer;
    }
    answer.to = ways[0].to;
    return answer;
}

// The patch of the reference found again: by its picture, turned a little each way,
// around where it is expected, and then correlated.
MarkReading patchReading(const MarkPhoto::Data &reference, const Mark &mark, const MarkPhoto::Data &photo, const cv::Point2d &expected,
                         const Affine &move)
{
    MarkReading reading;
    const int r = int(mark.radius);
    const cv::Point2d at(mark.at.x(), mark.at.y());
    const double turned = std::atan2(move[3] - move[1], move[0] + move[4]);
    const double scale = std::sqrt(std::max(0.25, std::abs(move[0] * move[4] - move[1] * move[3])));
    const int search = std::max(20, 2 * r);
    const cv::Rect whole(0, 0, photo.gray.cols, photo.gray.rows);
    const cv::Rect window = cv::Rect(int(std::lround(expected.x)) - r - search, int(std::lround(expected.y)) - r - search,
                                     2 * (r + search) + 1, 2 * (r + search) + 1) & whole;
    if (window.width < 2 * r + 4 || window.height < 2 * r + 4) {
        reading.why = QObject::tr("it would lie outside this photograph");
        return reading;
    }
    double best = -1, angle = 0;
    cv::Point2d place;
    for (int step = -4; step <= 4; step++) {
        const double t = turned + step * 5.0 * CV_PI / 180.0;
        const double c = std::cos(t) / scale, s = std::sin(t) / scale;
        // reference pixel for each pixel of the turned picture
        const cv::Mat back(cv::Matx23d(c, s, at.x - r * c - r * s, -s, c, at.y + r * s - r * c));
        cv::Mat turnedPatch, score;
        cv::warpAffine(reference.gray, turnedPatch, back, {2 * r + 1, 2 * r + 1}, cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
        cv::matchTemplate(photo.gray(window), turnedPatch, score, cv::TM_CCOEFF_NORMED);
        double top;
        cv::Point where;
        cv::minMaxLoc(score, nullptr, &top, nullptr, &where);
        if (top > best) {
            best = top;
            angle = t;
            place = cv::Point2d(window.x + where.x + r, window.y + where.y + r);
        }
    }
    const auto image = [](const cv::Mat &from) {
        auto to = std::make_unique<Image2D>(from.cols, from.rows);
        for (int y = 0; y < from.rows; y++)
            for (int x = 0; x < from.cols; x++)
                to->eg_mat(y, x) = from.at<float>(y, x);
        return to;
    };
    // Only what is around it: the engine prepares whatever it is given.
    const int margin = r + 12;
    const cv::Rect here = cv::Rect(int(at.x) - margin, int(at.y) - margin, 2 * margin + 1, 2 * margin + 1)
                          & cv::Rect(0, 0, reference.gray.cols, reference.gray.rows);
    const int wide = 2 * r + 12;
    const cv::Rect there = cv::Rect(int(place.x) - wide, int(place.y) - wide, 2 * wide + 1, 2 * wide + 1) & whole;
    // ⚑ Both pictures the same size: the engine takes the target's from the reference's.
    cv::Mat a = cv::Mat(2 * wide + 1, 2 * wide + 1, CV_32F, cv::Scalar(cv::mean(reference.gray(here))[0]));
    cv::Mat b = cv::Mat(2 * wide + 1, 2 * wide + 1, CV_32F, cv::Scalar(cv::mean(photo.gray(there))[0]));
    const cv::Point originA(int(at.x) - wide, int(at.y) - wide), originB(int(place.x) - wide, int(place.y) - wide);
    reference.gray(here).copyTo(a(here - originA));
    photo.gray(there).copyTo(b(there - originB));
    auto ra = image(a), rb = image(b);
    ICGN2D1 solver(r, r, 0.001f, 40, 1);
    solver.setImages(*ra, *rb);
    solver.prepare();
    POI2D poi(static_cast<float>(wide), static_cast<float>(wide));
    poi.deformation.ux = float(scale * std::cos(angle) - 1);
    poi.deformation.uy = float(-scale * std::sin(angle));
    poi.deformation.vx = float(scale * std::sin(angle));
    poi.deformation.vy = float(scale * std::cos(angle) - 1);
    solver.compute(&poi);
    // The patch lies on whole pixels and the mark may not: the pattern says where it is from there.
    const double dx = at.x - int(at.x), dy = at.y - int(at.y);
    const cv::Point2d found(originB.x + wide + poi.deformation.u + (1 + poi.deformation.ux) * dx + poi.deformation.uy * dy,
                            originB.y + wide + poi.deformation.v + poi.deformation.vx * dx + (1 + poi.deformation.vy) * dy);
    // its own corners have to lie in the photograph, and not in what was filled in
    const bool inside = found.x - r > 1 && found.y - r > 1 && found.x + r < photo.gray.cols - 2 && found.y + r < photo.gray.rows - 2;
    if (!(poi.result.zncc > 0.7f) || !std::isfinite(poi.deformation.u) || !inside) {
        reading.why = QObject::tr("its pattern was not found again");
        return reading;
    }
    reading.found = true;
    reading.at = {found.x, found.y};
    reading.correlation = poi.result.zncc;
    double gx = 0, gy = 0;
    cv::Scalar mean, deviation;
    const cv::Mat patch = a(cv::Rect(wide - r, wide - r, 2 * r + 1, 2 * r + 1));
    cv::meanStdDev(patch, mean, deviation);
    for (int y = wide - r; y <= wide + r; y++) {
        for (int x = wide - r; x <= wide + r; x++) {
            gx += std::pow(0.5 * (a.at<float>(y, x + 1) - a.at<float>(y, x - 1)), 2);
            gy += std::pow(0.5 * (a.at<float>(y + 1, x) - a.at<float>(y - 1, x)), 2);
        }
    }
    reading.noise = std::sqrt(2 * std::max(0.0, 1.0 - double(poi.result.zncc)) * deviation[0] * deviation[0] / std::max(1e-9, std::min(gx, gy)));
    return reading;
}

} // namespace

MarkFrame followMarks(const MarkPhoto &reference, const QVector<Mark> &marks, const MarkPhoto &photo, const MarkFrame *before, bool alone)
{
    MarkFrame frame;
    frame.path = photo.path();
    frame.readings.resize(marks.size());
    if (!photo.isValid()) {
        frame.problem = QObject::tr("%1 could not be read.").arg(QFileInfo(photo.path()).fileName());
        for (MarkReading &reading : frame.readings)
            reading.why = frame.problem;
        return frame;
    }
    const MarkPhoto::Data &here = photo.data();

    // Code markers first: they say which they are.
    // ⚑ One that stands still says where the camera went and nothing of the specimen.
    std::vector<cv::Point2d> codeFrom, codeTo, benchFrom, benchTo;
    for (int i = 0; i < marks.size(); i++) {
        const Mark &mark = marks.at(i);
        MarkReading &reading = frame.readings[i];
        if (mark.kind != Mark::Code)
            continue;
        const auto numbered = [&](const CodeMarkers &all) -> const CodeMarker * {
            for (const CodeMarker &code : all.found)
                if (code.number == mark.number)
                    return &code;
            return nullptr;
        };
        const CodeMarker *there = numbered(here.codes), *was = numbered(reference.data().codes);
        if (!there || !was || here.codes.family != reference.data().codes.family) {
            reading.why = here.codes.repeated.contains(mark.number) ? QObject::tr("its number is in the photograph more than once")
                                                                    : QObject::tr("its number was not read");
            continue;
        }
        for (int c = 0; c < 4; c++) {
            (mark.still ? benchFrom : codeFrom).emplace_back(was->corner[c].x(), was->corner[c].y());
            (mark.still ? benchTo : codeTo).emplace_back(there->corner[c].x(), there->corner[c].y());
        }
        const cv::Point2d middle = middleOf(*there);
        reading.found = true;
        reading.at = {middle.x, middle.y};
        // corners where fitted edges cross; half a pixel where they could not be
        reading.noise = there->sharp && was->sharp ? 0.03 : 0.5;
    }

    // Where the others may be: as the markers moved, as the frame before had them,
    // or where they were.
    std::vector<Affine> start;
    const bool sure = !codeFrom.empty();
    if (sure)
        start.push_back(fitted(codeFrom, codeTo, codeFrom.size() >= 12));
    if (before && before->readings.size() == marks.size()) {
        std::vector<cv::Point2d> a, b;
        for (int i = 0; i < marks.size(); i++) {
            if (before->readings.at(i).found) {
                a.emplace_back(marks.at(i).at.x(), marks.at(i).at.y());
                b.emplace_back(before->readings.at(i).at.x(), before->readings.at(i).at.y());
            }
        }
        if (a.size() >= 2)
            start.push_back(fitted(a, b, a.size() >= 4));
        else if (a.size() == 1)
            start.push_back({1, 0, b[0].x - a[0].x, 0, 1, b[0].y - a[0].y});
    }
    if (!benchFrom.empty())
        start.push_back(fitted(benchFrom, benchTo, benchFrom.size() >= 12));
    start.push_back(kStill);

    std::vector<cv::Point2d> from;
    std::vector<double> radius;
    std::vector<char> dark;
    std::vector<int> which;
    // Every dot of the reference, followed or not: the ones left out help to tell the
    // others apart.
    const bool any = std::any_of(marks.begin(), marks.end(), [](const Mark &m) { return m.kind == Mark::Dot; });
    if (any) {
        for (const Dot &dot : reference.data().dots) {
            int mark = -1;
            for (int i = 0; i < marks.size(); i++)
                if (marks.at(i).kind == Mark::Dot && std::hypot(dot.center.x - marks.at(i).at.x(), dot.center.y - marks.at(i).at.y()) < 1)
                    mark = i;
            from.push_back(dot.center);
            radius.push_back(dot.radius);
            dark.push_back(dot.dark);
            which.push_back(mark);
        }
    }
    for (int i = 0; i < marks.size(); i++)
        if (marks.at(i).kind == Mark::Dot)
            frame.readings[i].why = QObject::tr("it is no dot in the reference photograph");
    const Constellation dots = identify(from, radius, dark, here.dots, start, sure);
    // what moves with the specimen, and what stands on the bench
    std::vector<cv::Point2d> known[2] = {codeFrom, benchFrom}, knownTo[2] = {codeTo, benchTo};
    for (size_t k = 0; k < which.size(); k++) {
        if (which[k] < 0)
            continue;
        MarkReading &reading = frame.readings[which[k]];
        if (dots.to[k] < 0) {
            reading.why = dots.problem.isEmpty() ? QObject::tr("no dot was found where it should be") : dots.problem;
            continue;
        }
        const Dot &dot = here.dots[size_t(dots.to[k])];
        reading.found = true;
        reading.why.clear();
        reading.at = {dot.center.x, dot.center.y};
        reading.noise = dot.noise;
        known[marks.at(which[k]).still].push_back(from[k]);
        knownTo[marks.at(which[k]).still].push_back(dot.center);
    }

    // Patches where everything found so far says, or where they last were.
    for (int i = 0; i < marks.size(); i++) {
        if (marks.at(i).kind != Mark::Patch)
            continue;
        const cv::Point2d at(marks.at(i).at.x(), marks.at(i).at.y());
        // its own kind's word first, then the other's
        const int own = marks.at(i).still, by = known[own].size() >= 2 ? own : 1 - own;
        Affine move = known[by].size() >= 2 ? fitted(known[by], knownTo[by], known[by].size() >= 6) : start.front();
        cv::Point2d expected = through(move, at);
        // ⚑ Islands move independently, so its own last place beats the others' word.
        if (before && before->readings.size() == marks.size() && before->readings.at(i).found && !sure)
            expected = {before->readings.at(i).at.x(), before->readings.at(i).at.y()};
        frame.readings[i] = patchReading(reference.data(), marks.at(i), here, expected, move);
    }

    // What stands still says how the camera moved, and it is taken out in
    // coordinates: no picture is redrawn.
    std::vector<cv::Point2d> stillFrom, stillTo;
    for (int i = 0; i < marks.size(); i++) {
        if (alone && marks.at(i).still && frame.readings.at(i).found) {
            stillFrom.emplace_back(marks.at(i).at.x(), marks.at(i).at.y());
            stillTo.emplace_back(frame.readings.at(i).at.x(), frame.readings.at(i).at.y());
        }
    }
    frame.stillUsed = int(stillFrom.size());
    cv::Matx33d back = cv::Matx33d::eye();      // photograph to reference
    if (stillFrom.size() >= 2) {
        const Affine move = fitted(stillTo, stillFrom, false);
        back = cv::Matx33d(move[0], move[1], move[2], move[3], move[4], move[5], 0, 0, 1);
        const auto rms = [&](const cv::Matx33d &m, int unknowns) {
            double squares = 0;
            for (size_t i = 0; i < stillFrom.size(); i++) {
                const cv::Vec3d p = m * cv::Vec3d(stillTo[i].x, stillTo[i].y, 1);
                squares += std::pow(p[0] / p[2] - stillFrom[i].x, 2) + std::pow(p[1] / p[2] - stillFrom[i].y, 2);
            }
            // by what is left over after the fit has had its share
            return std::sqrt(squares / std::max(1.0, double(2 * stillFrom.size()) - unknowns));
        };
        frame.cameraRms = stillFrom.size() > 2 ? rms(back, 4) : 0.0;
        // A tilt has eight unknowns: only with enough left over to show it, and
        // only where it follows them twice as well (see groundShowsTilt()).
        if (stillFrom.size() >= 6) {
            const cv::Mat h = cv::findHomography(stillTo, stillFrom, 0);
            if (!h.empty()) {
                const cv::Matx33d tilted(h.ptr<double>());
                const double tiltedRms = rms(tilted, 8);
                if (2 * tiltedRms < frame.cameraRms && frame.cameraRms > 0.02) {
                    back = tilted;
                    frame.cameraRms = tiltedRms;
                    frame.tilt = true;
                }
            }
        }
        frame.cameraOut = true;
    }
    frame.cameraMissed = alone && !frame.cameraOut
                         && std::count_if(marks.begin(), marks.end(), [](const Mark &m) { return m.still; }) >= 2;
    for (int i = 0; i < marks.size(); i++) {
        MarkReading &reading = frame.readings[i];
        if (!reading.found)
            continue;
        const cv::Vec3d p = back * cv::Vec3d(reading.at.x(), reading.at.y(), 1);
        const QPointF place(p[0] / p[2], p[1] / p[2]);
        reading.moved = place - marks.at(i).at;
        if (frame.cameraOut)
            frame.cameraShift = std::max(frame.cameraShift, std::hypot(place.x() - reading.at.x(), place.y() - reading.at.y()));
    }
    return frame;
}

Series markGaugeSeries(const QVector<Mark> &marks, const MarkGauge &gauge, const QVector<MarkFrame> &frames, ExtensometerQuantity quantity)
{
    Series series;
    const Mark &a = marks.at(gauge.a), &b = marks.at(gauge.b);
    series.quantity = extensometerQuantityName(quantity);
    series.name = QObject::tr("%1 to %2, %3").arg(a.name, b.name, series.quantity);
    series.unit = extensometerQuantityUnit(quantity, !frames.isEmpty() && frames.first().twoCameras);
    const QPointF first = b.at - a.at;
    const double was = std::hypot(first.x(), first.y());
    for (int f = 0; f < frames.size(); f++) {
        SeriesPoint point;
        point.frame = f + 1;
        const MarkReading &ra = frames.at(f).readings.at(gauge.a), &rb = frames.at(f).readings.at(gauge.b);
        const auto between = [](const SpacePoint &p, const SpacePoint &q) { return std::hypot(q.x - p.x, q.y - p.y, q.z - p.z); };
        const double before = frames.at(f).twoCameras ? between(ra.from, rb.from) : was;
        // in space the cameras' movement leaves a length as it is; in one picture it does not
        if (ra.found && rb.found && before > 0 && (frames.at(f).twoCameras || !frames.at(f).cameraMissed)) {
            const QPointF now = first + rb.moved - ra.moved;
            const double length = frames.at(f).twoCameras ? between(ra.place, rb.place) : std::hypot(now.x(), now.y());
            point.value = quantity == ExtensometerQuantity::Strain       ? (length - before) / before
                          : quantity == ExtensometerQuantity::Elongation ? length - before
                                                                         : length;
            point.measured = true;
        }
        series.points.append(point);
    }
    return series;
}

Series markMovementSeries(const QVector<Mark> &marks, int mark, const QVector<MarkFrame> &frames)
{
    Series series;
    series.quantity = QObject::tr("Movement");
    series.name = QObject::tr("%1, %2").arg(marks.at(mark).name, series.quantity);
    const bool space = !frames.isEmpty() && frames.first().twoCameras;
    series.unit = space ? QStringLiteral("mm") : QStringLiteral("px");
    for (int f = 0; f < frames.size(); f++) {
        const MarkReading &r = frames.at(f).readings.at(mark);
        SeriesPoint point;
        point.frame = f + 1;
        point.measured = r.found && !frames.at(f).cameraMissed;
        point.value = !point.measured ? 0.0 : space ? std::hypot(r.movement.x, r.movement.y, r.movement.z) : std::hypot(r.moved.x(), r.moved.y());
        series.points.append(point);
    }
    return series;
}

Series markApproachSeries(const QVector<Mark> &marks, int mark, const QVector<MarkFrame> &frames)
{
    Series series;
    series.quantity = QObject::tr("Movement toward the cameras");
    series.name = QObject::tr("%1, %2").arg(marks.at(mark).name, series.quantity);
    series.unit = QStringLiteral("mm");
    for (int f = 0; f < frames.size(); f++) {
        const MarkReading &r = frames.at(f).readings.at(mark);
        SeriesPoint point;
        point.frame = f + 1;
        point.measured = r.found && frames.at(f).twoCameras && !frames.at(f).cameraMissed;
        point.value = point.measured ? r.movement.z : 0.0;
        series.points.append(point);
    }
    return series;
}

QString cameraMissedSentence(int frame)
{
    return QObject::tr("Frame %1: too few of the marks that stand still were found, so the camera's movement could not be "
                       "taken out and no movement is given.").arg(frame);
}

QString marksReport(const QVector<Mark> &marks, const QVector<MarkFrame> &frames)
{
    QStringList said;
    int whole = 0;
    double noise = 0, camera = 0, rms = 0;
    int still = 0, out = 0, tilted = 0;
    for (const Mark &mark : marks)
        still += mark.still;
    QStringList lost;
    for (int f = 0; f < frames.size(); f++) {
        const MarkFrame &frame = frames.at(f);
        whole += frame.found() == marks.size();
        out += frame.cameraOut;
        tilted += frame.tilt;
        camera = std::max(camera, frame.cameraShift);
        rms = std::max(rms, frame.cameraRms);
        if (frame.cameraMissed && frame.problem.isEmpty())
            lost << cameraMissedSentence(f + 1);
        QStringList names;
        QString why;
        for (int i = 0; i < marks.size(); i++) {
            const MarkReading &r = frame.readings.at(i);
            noise = std::max(noise, r.found ? r.noise : 0.0);
            if (!r.found) {
                names << marks.at(i).name;
                why = why.isEmpty() || why == r.why ? r.why : QObject::tr("see the table");
            }
        }
        if (!names.isEmpty())
            lost << QObject::tr("Frame %1: %2 not found, %3.")
                        .arg(f + 1).arg(names.size() > 6 ? QObject::tr("%1 marks").arg(names.size()) : names.join(QStringLiteral(", ")), why);
    }
    said << QObject::tr("%1 marks followed through %2 photographs; all of them in %3.").arg(marks.size()).arg(frames.size()).arg(whole);
    if (noise > 0)
        said << QObject::tr("Each is placed to %1 px or better, by how well its outline or pattern fits.").arg(noise, 0, 'g', 2);
    if (still < 2) {
        said << QObject::tr("The camera's own movement is in the movements, but not in lengths unless it came nearer or was "
                            "tilted. Two marks or more that stand still take it out.");
    } else {
        said << QObject::tr("The camera's movement, up to %1 px, was taken out by the marks that stand still in %2 of the photographs%3.")
                    .arg(camera, 0, 'f', 2).arg(out)
                    .arg(tilted ? QObject::tr(", and a tilt in %1").arg(tilted) : QString());
        if (rms > 0)
            said << QObject::tr("They agree with one another to %1 px.").arg(rms, 0, 'g', 2);
        else
            said << QObject::tr("There are only just enough of them to do it, so none checks the others.");
    }
    said += lost.mid(0, 8);
    if (lost.size() > 8)
        said << QObject::tr("And %1 frames more with marks missing.").arg(lost.size() - 8);
    return said.join(QLatin1Char(' '));
}

QString marksCsv(const QVector<Mark> &marks, const QVector<MarkFrame> &frames, const FrameTimes &times, const FrameForces &forces)
{
    QString text;
    QTextStream out(&text);
    out.setRealNumberPrecision(9);
    out << "# Marks followed by SurView. Positions and movements in pixels of the reference photograph, x right, y down.\n";
    out << "# x and y are where the mark is in its own photograph; u and v how it moved, with the camera's movement taken out "
           "where camera_out is 1. They are empty where that was asked for and could not be done.\n";
    out << "frame,photograph,time_s,force_N,mark,kind,still,x_reference,y_reference,x,y,u,v,noise_px,camera_out\n";
    const auto quoted = [](QString s) { return QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"'); };
    for (int f = 0; f < frames.size(); f++) {
        const MarkFrame &frame = frames.at(f);
        for (int i = 0; i < marks.size(); i++) {
            const Mark &mark = marks.at(i);
            const MarkReading &r = frame.readings.at(i);
            out << f + 1 << ',' << quoted(QFileInfo(frame.path).fileName()) << ',';
            if (f < times.frames.size() && times.frames.at(f).known)
                out << times.frames.at(f).seconds;
            out << ',';
            if (f < forces.frames.size() && forces.frames.at(f).known)
                out << forces.frames.at(f).newtons;
            out << ',' << quoted(mark.name) << ',' << (mark.kind == Mark::Dot ? "dot" : mark.kind == Mark::Code ? "code" : "patch")
                << ',' << int(mark.still) << ',' << mark.at.x() << ',' << mark.at.y() << ',';
            if (r.found)
                out << r.at.x() << ',' << r.at.y() << ','
                    << (frame.cameraMissed ? QStringLiteral(",") : QString::number(r.moved.x(), 'g', 9) + QLatin1Char(',') + QString::number(r.moved.y(), 'g', 9))
                    << ',' << r.noise;
            else
                out << ",,,,";
            out << ',' << int(frame.cameraOut) << '\n';
        }
    }
    return text;
}
