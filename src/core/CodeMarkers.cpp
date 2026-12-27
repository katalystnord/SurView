#include "core/CodeMarkers.h"

#include <QCoreApplication>
#include <QFile>

#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect/aruco_detector.hpp>

#include "oc_image.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("CodeMarkers", text);
}

// A marker with its white border is 8 cells of which 6 are the black square.
constexpr double kBorder = 1.0 / 6.0;

bool onGround(const CodeMarker &marker, const RegionOfInterest &ground)
{
    return std::all_of(std::begin(marker.corner), std::end(marker.corner),
                       [&ground](const QPointF &c) {
                           return regionContains(ground, qRound(c.x()), qRound(c.y()));
                       });
}

// ⚑ Whether a black frame in a white border runs all round it. The detector
// takes a corner of some markers, seen close up, for a small marker number 190,
// and mostly misses the marker itself: 7 times in 12000 simulated pictures of
// all 250 (2026-12-24). At most 57 per cent of such a frame looked right, and at
// least 85 per cent of every true one, down to 15 px wide.
bool isFramed(const cv::Mat &gray, const std::vector<cv::Point2f> &corners)
{
    const std::vector<cv::Point2f> cells = {{0, 0}, {6, 0}, {6, 6}, {0, 6}};
    const cv::Mat toPicture = cv::getPerspectiveTransform(cells, corners);
    constexpr int kAlong = 23;
    // half a cell out, in the border, and half a cell in, on the frame
    std::vector<float> values[2];
    for (int inside = 0; inside < 2; inside++) {
        const float across = inside ? 0.5f : -0.5f;
        std::vector<cv::Point2f> at;
        for (int k = 0; k < kAlong; k++) {
            const float t = 0.25f + 5.5f * float(k) / float(kAlong - 1);
            for (const cv::Point2f &p : {cv::Point2f(t, across), cv::Point2f(6 - across, t),
                                         cv::Point2f(t, 6 - across), cv::Point2f(across, t)})
                at.push_back(p);
        }
        cv::perspectiveTransform(at, at, toPicture);
        cv::Mat seen;
        cv::remap(gray, seen, at, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
        for (int k = 0; k < int(at.size()); k++)
            values[inside].push_back(float(seen.at<uchar>(k)));
    }
    const auto middle = [](std::vector<float> v) {
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    const float between = (middle(values[0]) + middle(values[1])) / 2.0f;
    const auto light = [between](float v) { return v > between; };
    const auto white = std::count_if(values[0].begin(), values[0].end(), light);
    const auto black = std::count_if(values[1].begin(), values[1].end(),
                                     [between](float v) { return v < between; });
    return 4 * std::min(white, black) > 3 * std::ptrdiff_t(values[0].size());
}

// ⚑ Where the marker's four edges cross. Blur pulls a corner inward and leaves the
// middle of a straight edge where it is, so corners found as corners make every
// marker too small: by 0.4 to 2.5 per cent at 1.5 px of blur, and all four sides
// alike, so nothing in them shows it. Edges read within 0.06 per cent on the same
// pictures, down to 60 px wide (2026-12-24, 40 markers of each size).
//
// An edge is where the picture is halfway from the frame's black to the border's
// white. False, and nothing changed, where the blur reaches across a cell: neither
// is then seen in full, and halfway between them is somewhere else.
bool readEdges(const cv::Mat &gray, CodeMarker &marker)
{
    constexpr double kReach = 0.75;       // cells, either way from the edge
    constexpr double kCellsPerBlur = 5.0;
    QPointF corner[4];
    std::copy(std::begin(marker.corner), std::end(marker.corner), corner);
    for (int round = 0; round < 3; round++) {
        cv::Vec3d edge[4];
        for (int i = 0; i < 4; i++) {
            const QPointF from = corner[i];
            const QPointF side = corner[(i + 1) % 4] - from;
            const double length = std::hypot(side.x(), side.y());
            const double cell = length / 6.0;
            const QPointF along = side / length;
            const QPointF out(along.y(), -along.x());
            const int places = std::max(12, int(0.7 * length));
            const int steps = std::max(8, int(std::ceil(2.0 * kReach * cell / 0.4)));
            const double step = 2.0 * kReach * cell / steps;
            const auto at = [&](int place) { return (0.15 + 0.7 * place / (places - 1)) * length; };
            cv::Mat toX(places, steps + 1, CV_32F), toY(places, steps + 1, CV_32F), seen;
            for (int p = 0; p < places; p++) {
                for (int k = 0; k <= steps; k++) {
                    const QPointF q = from + at(p) * along + (k * step - kReach * cell) * out;
                    toX.at<float>(p, k) = float(q.x());
                    toY.at<float>(p, k) = float(q.y());
                }
            }
            cv::remap(gray, seen, toX, toY, cv::INTER_CUBIC, cv::BORDER_REPLICATE);

            const auto middle = [](std::vector<double> v) {
                std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
                return v[v.size() / 2];
            };
            std::vector<double> darkest, lightest;
            for (int p = 0; p < places; p++) {
                double least = 0.0, most = 0.0;
                cv::minMaxLoc(seen.row(p), &least, &most);
                darkest.push_back(least);
                lightest.push_back(most);
            }
            const double black = middle(darkest);
            const double white = middle(lightest);
            const double half = (black + white) / 2.0;

            std::vector<cv::Point2d> crossings;   // how far along, how far out
            std::vector<double> slopes;
            for (int p = 0; p < places; p++) {
                double best = kReach * cell;
                double slope = 0.0;
                for (int k = 0; k < steps; k++) {
                    const double a = seen.at<float>(p, k);
                    const double b = seen.at<float>(p, k + 1);
                    if (a >= half || b < half)
                        continue;
                    const double where = (k + (half - a) / (b - a)) * step - kReach * cell;
                    if (std::abs(where) < std::abs(best)) {
                        best = where;
                        slope = (b - a) / step;
                    }
                }
                if (slope > 0.0) {
                    crossings.emplace_back(at(p), best);
                    slopes.push_back(slope);
                }
            }
            if (4 * crossings.size() < size_t(3 * places))
                return false;
            const double blur = (white - black) / (middle(slopes) * std::sqrt(2.0 * CV_PI));
            if (cell < kCellsPerBlur * blur)
                return false;

            // A line through them, twice more without what lies off it: dirt, or
            // a crease in the paper.
            double tilt = 0.0, offset = 0.0;
            double limit = std::numeric_limits<double>::infinity();
            for (int fit = 0; fit < 3; fit++) {
                double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
                for (const cv::Point2d &c : crossings) {
                    if (std::abs(c.y - tilt * c.x - offset) > limit)
                        continue;
                    n++;
                    sx += c.x;
                    sy += c.y;
                    sxx += c.x * c.x;
                    sxy += c.x * c.y;
                }
                tilt = (n * sxy - sx * sy) / (n * sxx - sx * sx);
                offset = (sy - tilt * sx) / n;
                std::vector<double> off;
                for (const cv::Point2d &c : crossings)
                    off.push_back(std::abs(c.y - tilt * c.x - offset));
                limit = std::max(0.05, 2.5 * middle(off));
            }
            const QPointF a = from + offset * out;
            const QPointF b = from + length * along + (offset + tilt * length) * out;
            edge[i] = cv::Vec3d(a.x(), a.y(), 1.0).cross(cv::Vec3d(b.x(), b.y(), 1.0));
        }
        for (int i = 0; i < 4; i++) {
            const cv::Vec3d meet = edge[(i + 3) % 4].cross(edge[i]);
            corner[i] = QPointF(meet[0] / meet[2], meet[1] / meet[2]);
        }
    }
    // Not finite, or gone off to another edge.
    for (int i = 0; i < 4; i++) {
        const QPointF moved = corner[i] - marker.corner[i];
        if (!(std::hypot(moved.x(), moved.y()) < marker.side() / 6.0))
            return false;
    }
    std::copy(std::begin(corner), std::end(corner), marker.corner);
    return true;
}

const CodeMarker *numbered(const CodeMarkers &markers, int number)
{
    for (const CodeMarker &m : markers.found)
        if (m.number == number)
            return &m;
    return nullptr;
}

QString numbersText(const QVector<int> &numbers)
{
    QStringList words;
    for (int n : numbers)
        words << QString::number(n);
    if (words.size() < 2)
        return words.join(QString());
    const QString last = words.takeLast();
    return tr("%1 and %2").arg(words.join(QStringLiteral(", ")), last);
}

} // namespace

double CodeMarker::side() const
{
    double least = 0.0;
    for (int i = 0; i < 4; i++) {
        const QPointF d = corner[(i + 1) % 4] - corner[i];
        const double length = std::hypot(d.x(), d.y());
        least = i == 0 ? length : std::min(least, length);
    }
    return least;
}

QPointF CodeMarker::center() const
{
    return (corner[0] + corner[1] + corner[2] + corner[3]) / 4.0;
}

CodeMarkers readCodeMarkers(const QString &path)
{
    // By the engine's own reader, so a marker is where the engine has its pixels,
    // and stretched to the range it holds: 12-bit data in a 16-bit file, taken
    // down by its type, would be all but black.
    const cv::Mat image = opencorr::readStored(QFile::encodeName(path).toStdString());
    CodeMarkers best;
    if (image.empty())
        return best;
    cv::Mat gray;
    cv::normalize(opencorr::to8Bits(image), gray, 0, 255, cv::NORM_MINMAX);

    cv::aruco::DetectorParameters how;
    how.cornerRefinementMethod = cv::aruco::CORNER_REFINE_SUBPIX;
    // ⚑ OpenCV 5 leaves out a marker whose white paper comes this near the picture's edge, not only one that
    // does so itself. So it is asked for all, and a marker at the edge is left out below.
    const int edge = how.minDistanceToBorder;
    how.minDistanceToBorder = 0;
    const auto atTheEdge = [&](const std::vector<cv::Point2f> &corner) {
        return std::any_of(corner.begin(), corner.end(), [&](const cv::Point2f &c) {
            return c.x < edge || c.y < edge || c.x > gray.cols - 1 - edge || c.y > gray.rows - 1 - edge;
        });
    };
    const std::pair<int, const char *> families[] = {
        {cv::aruco::DICT_4X4_250, "ArUco 4 x 4"},
        {cv::aruco::DICT_5X5_250, "ArUco 5 x 5"},
        {cv::aruco::DICT_6X6_250, "ArUco 6 x 6"},
        {cv::aruco::DICT_APRILTAG_36h11, "AprilTag 36h11"},
    };
    for (const auto &family : families) {
        const cv::aruco::ArucoDetector detector(
            cv::aruco::getPredefinedDictionary(family.first), how);
        std::vector<std::vector<cv::Point2f>> corners;
        std::vector<int> numbers;
        detector.detectMarkers(gray, corners, numbers);

        for (size_t i = numbers.size(); i-- > 0;) {
            if (atTheEdge(corners[i]) || !isFramed(gray, corners[i])) {
                corners.erase(corners.begin() + std::ptrdiff_t(i));
                numbers.erase(numbers.begin() + std::ptrdiff_t(i));
            }
        }

        std::map<int, int> times;
        for (int n : numbers)
            times[n]++;
        CodeMarkers read;
        read.family = QString::fromLatin1(family.second);
        for (size_t i = 0; i < numbers.size(); i++) {
            if (times[numbers[i]] > 1)
                continue;
            CodeMarker marker;
            marker.number = numbers[i];
            for (int c = 0; c < 4; c++)
                marker.corner[c] = QPointF(corners[i][size_t(c)].x, corners[i][size_t(c)].y);
            read.found.append(marker);
        }
        for (const auto &[number, count] : times)
            if (count > 1)
                read.repeated.append(number);
        std::sort(read.found.begin(), read.found.end(),
                  [](const CodeMarker &a, const CodeMarker &b) { return a.number < b.number; });
        if (read.found.size() + read.repeated.size() > best.found.size() + best.repeated.size())
            best = read;
    }
    cv::Mat smooth;
    gray.convertTo(smooth, CV_32F);
    for (CodeMarker &marker : best.found)
        marker.sharp = readEdges(smooth, marker);
    return best;
}

RegionShape groundOfMarker(const CodeMarker &marker, const QSize &image)
{
    RegionShape shape;
    shape.kind = RegionShape::Polygon;
    shape.role = RegionShape::Ground;
    for (int i = 0; i < 4; i++) {
        // out along both sides that meet here
        const QPointF at = marker.corner[i];
        const QPointF out = at + kBorder * (at - marker.corner[(i + 1) % 4])
            + kBorder * (at - marker.corner[(i + 3) % 4]);
        shape.points.append(QPoint(std::clamp(qRound(out.x()), 0, image.width() - 1),
                                   std::clamp(qRound(out.y()), 0, image.height() - 1)));
    }
    return shape;
}

SharedMarkers markersOnGround(const CodeMarkers &reference, const CodeMarkers &target,
                              const RegionOfInterest &ground)
{
    SharedMarkers shared;
    if (reference.family != target.family)
        return shared;
    for (const CodeMarker &m : reference.found) {
        const CodeMarker *same = numbered(target, m.number);
        if (!same || !onGround(m, ground))
            continue;
        shared.reference.append(m);
        shared.target.append(*same);
    }
    return shared;
}

int markerSubsetRadius(const QVector<CodeMarker> &markers, int radius)
{
    for (const CodeMarker &m : markers) {
        // a square turned by 45 degrees needs sqrt(2) times its own width
        const double fits = m.side() * (1.0 + 2.0 * kBorder) / std::sqrt(2.0);
        radius = std::min(radius, int((fits - 1.0) / 2.0));
    }
    return radius;
}

bool markersCanAlign(const QVector<CodeMarker> &markers)
{
    return markers.size() >= 2 && markerSubsetRadius(markers, 5) >= 5;
}

QString differentMarkersNote(const CodeMarkers &reference, const CodeMarkers &target,
                             const RegionOfInterest &ground)
{
    QVector<int> missing, other;
    for (const CodeMarker &m : reference.found)
        if (!onGround(m, ground) && !target.repeated.contains(m.number)
            && (reference.family != target.family || !numbered(target, m.number)))
            missing.append(m.number);
    for (const CodeMarker &m : target.found)
        if (!reference.repeated.contains(m.number)
            && (reference.family != target.family || !numbered(reference, m.number)))
            other.append(m.number);
    // ⚑ Both, or nothing is said: a marker out of the picture is ordinary, and
    // so is one added since. One in place of another is a different specimen.
    if (missing.isEmpty() || other.isEmpty())
        return QString();
    return tr("The target may not show the same specimen: the reference shows code marker "
              "%1, and the target does not but shows %2.")
        .arg(numbersText(missing), numbersText(other));
}

QString markerNumbers(const QVector<CodeMarker> &markers)
{
    QVector<int> numbers;
    for (const CodeMarker &m : markers)
        numbers.append(m.number);
    return numbersText(numbers);
}

QString markCodeMarkersLabel()
{
    return tr("Mark Code Markers as Ground");
}
