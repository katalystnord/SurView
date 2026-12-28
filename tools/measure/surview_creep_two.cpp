// The creep test of surview_creep.cpp, never held either, seen by two cameras: a strip under a constant
// weight in front of a wall that stands still, on ten days of half a year. Every photograph is drawn from
// a formula, so the shape, movement and strain of every day are known.
//
// Usage: surview_creep_two OUTDIR [--keep-changed] [--no-ground] [--turned] [scenario]...

#include "core/Roi.h"
#include "core/StereoRunner.h"

#include "../../tests/stereo_photos.h"

#include <QCoreApplication>
#include <QDir>

#include <opencv2/imgcodecs.hpp>

#include <cstdio>

using namespace stereo_photos;

namespace {

constexpr double kDays[] = {1, 3, 7, 14, 30, 60, 90, 120, 150, 180};
constexpr int kVisits = int(std::size(kDays));
constexpr double kHalf = 20, kHeld = 45;    // mm: half the strip's width; how far above the middle it is held

struct Scenario { const char *name; bool knocked, refocused, light, focus, wear, fade, stain, onlyTurned = false; };
constexpr Scenario kScenarios[] = {
    {"nothing", false, false, false, false, false, false, false}, {"knocked", true, false, false, false, false, false, false},
    // each where it stood, so as far apart as before
    {"turned", false, false, false, false, false, false, false, true},
    {"refocused", false, true, false, false, false, false, false}, {"light", false, false, true, false, false, false, false},
    {"focus", false, false, false, true, false, false, false},     {"wear", false, false, false, false, true, false, false},
    {"fade", false, false, false, false, false, true, false},      {"stain", false, false, false, false, false, false, true},
    {"all", true, false, true, true, true, true, true},
};

double strain(int visit) { return visit < 0 ? 0 : 0.002 + 0.0035 * std::cbrt(kDays[visit] / 180.0); }

// Reproducible and different on every visit, from -1 to 1.
double any(int visit, int which)
{
    std::mt19937 random(1000u * unsigned(which) + unsigned(visit) + 17u);
    random.discard(5);
    return 2.0 * (random() / 4294967295.0) - 1.0;
}

Surface specimen(int visit)
{
    Surface s{0.0, 0.12, {0, 0, 415}};
    s.stretchY = strain(visit);
    s.stretchX = -0.35 * s.stretchY;
    s.middle[1] += kHeld * s.stretchY;      // the picture's y runs down, and so does the weight pull
    return s;
}

// The strip's paint. What is lost by one visit stays lost, and what fades fades further.
cv::Mat paint(const Scenario &s, int visit)
{
    const double by = visit < 0 ? 0 : kDays[visit] / 180.0;
    const int side = int(170 * kPxPerMm);
    cv::Mat drawing(side, side, CV_8U, cv::Scalar(225));
    std::mt19937 random(11);
    const auto one = [&] { return random() / 4294967296.0; };
    for (int i = 0; i < 17000; i++) {
        const double radius = 0.28 + 0.22 * one(), x = one(), y = one(), fate = one(), x2 = one(), y2 = one();
        const bool lost = s.wear && fate < 0.10 * by;
        cv::circle(drawing, cv::Point(int((lost ? x2 : x) * side * 16), int((lost ? y2 : y) * side * 16)), int(radius * kPxPerMm * 16),
                   cv::Scalar(30), cv::FILLED, cv::LINE_AA, 4);
    }
    // Faded: the dark goes pale and the white yellows, to about a third of the contrast.
    if (s.fade && visit >= 0)
        drawing.convertTo(drawing, CV_8U, 1 - 0.65 * by, 75 * by);
    // Stained: the same in patches some millimeters across, their edges soft.
    if (s.stain && visit >= 0)
        cv::parallel_for_(cv::Range(0, side), [&](const cv::Range &rows) {
            for (int r = rows.start; r < rows.end; r++)
                for (int c = 0; c < side; c++) {
                    const double x = c / kPxPerMm, y = r / kPxPerMm;
                    const double much = by * (0.5 + 0.5 * std::sin(x / 1.9 + 1) * std::sin(y / 2.3 + 0.4 * std::sin(x / 5)));
                    drawing.at<uchar>(r, c) = cv::saturate_cast<uchar>(drawing.at<uchar>(r, c) * (1 - 0.5 * much));
                }
        });
    return drawing;
}

Rig cameras(const Scenario &s, int visit)
{
    Rig rig;
    if (visit < 0)
        return rig;
    if (s.knocked || s.onlyTurned)
        for (int k = 0; k < 2; k++) {
            const auto of = [&](int which) { return any(visit, 20 + 10 * k + which); };
            cv::Matx33d by;
            cv::Rodrigues(cv::Vec3d(0.012 * of(0), 0.012 * of(1), 0.012 * of(2)), by);
            rig.turn[k] = by * rig.turn[k];
            rig.shift[k] = by * rig.shift[k] + (s.knocked ? cv::Vec3d(2 * of(3), 2 * of(4), 2 * of(5)) : cv::Vec3d());
        }
    if (s.refocused) {
        // Focused anew, a lens has a slightly different focal length.
        for (CameraNumbers *n : {&rig.c.left, &rig.c.right}) {
            const double scale = 1 + 0.002 * any(visit, n == &rig.c.left ? 40 : 41);
            n->fx *= scale;
            n->fy *= scale;
        }
        std::vector<cv::Point2d> samples;
        for (int y = 0; y < kPhoto.height * 2; y++)
            for (int x = 0; x < kPhoto.width * 2; x++)
                samples.push_back({(x + 0.5) / 2 - 0.5, (y + 0.5) / 2 - 0.5});
        for (int k = 0; k < 2; k++)
            rig.rays[k] = rig.undone(k, samples).reshape(2, kPhoto.height * 2).clone();
    }
    return rig;
}

cv::Mat photograph(const Scenario &s, int visit, int k, const Rig &rig, const cv::Mat &strip, const cv::Mat &wall)
{
    const Surface front = specimen(visit), behind{0.0, -0.05, {0, 0, 445}};
    const int seed = 100 + 4 * (visit + 1) + 2 * k;
    const cv::Mat near = rig.photograph(k, front, strip, seed);
    cv::Mat picture = rig.photograph(k, behind, wall, seed + 1);
    for (int y = 0; y < kPhoto.height; y++)
        for (int x = 0; x < kPhoto.width; x++) {
            cv::Vec3d at;
            cv::Point2d on;
            if (rig.follow(k, rig.rays[k].at<cv::Vec2d>(2 * y, 2 * x), front, at, on) && std::fabs(on.x) < kHalf)
                picture.at<uchar>(y, x) = near.at<uchar>(y, x);
        }
    if (visit < 0)
        return picture;
    if (s.focus)
        cv::GaussianBlur(picture, picture, cv::Size(), 0.4 + 0.4 * (1 + any(visit, 50 + k)));
    if (s.light) {
        const double gain = 0.85 + 0.25 * any(visit, 60 + k), lx = 0.25 * any(visit, 62 + k), ly = 0.25 * any(visit, 64 + k);
        for (int y = 0; y < kPhoto.height; y++)
            for (int x = 0; x < kPhoto.width; x++)
                picture.at<uchar>(y, x) = cv::saturate_cast<uchar>(picture.at<uchar>(y, x) * gain * (1 + lx * (x - 400) / 400.0 + ly * (y - 320) / 320.0));
    }
    return picture;
}

double middle(std::vector<double> v)
{
    if (v.empty())
        return -1;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    const bool keep = args.removeAll(QStringLiteral("--keep-changed")) > 0, bare = args.removeAll(QStringLiteral("--no-ground")) > 0,
               turned = args.removeAll(QStringLiteral("--turned")) > 0;
    if (args.isEmpty()) {
        std::fprintf(stderr, "usage: surview_creep_two OUTDIR [--keep-changed] [--no-ground] [--turned] [scenario]...\n");
        return 2;
    }
    const cv::Mat wall = pattern(23);
    const Rig first;
    for (const Scenario &s : kScenarios) {
        if (args.size() > 1 && !args.mid(1).contains(QLatin1String(s.name)))
            continue;
        const QDir dir(args.first() + QLatin1Char('/') + QLatin1String(s.name));
        dir.mkpath(QStringLiteral("."));
        QStringList files[2];
        for (int visit = -1; visit < kVisits; visit++) {
            const Rig rig = cameras(s, visit);
            const cv::Mat strip = paint(s, visit);
            for (int k = 0; k < 2; k++) {
                files[k] << dir.filePath(QStringLiteral("%1_%2.png").arg(k == 0 ? QStringLiteral("left") : QStringLiteral("right")).arg(visit + 1, 2, 10, QLatin1Char('0')));
                cv::imwrite(files[k].last().toStdString(), photograph(s, visit, k, rig, strip, wall));
            }
        }
        CorrelationSettings settings;
        settings.gridStep = 12;
        settings.strainRadius = 60;
        settings.leaveOutChanged = !keep;
        settings.camerasTurned = turned;
        RegionOfInterest region;
        const auto box = [&](int l, int t, int r, int b, RegionShape::Role role) {
            RegionShape shape;
            shape.kind = RegionShape::Rectangle;
            shape.role = role;
            shape.points = {QPoint(l, t), QPoint(r, b)};
            region.shapes << shape;
        };
        box(325, 60, 490, 570, RegionShape::Add);
        if (!bare) {
            box(20, 20, 240, 620, RegionShape::Ground);
            box(580, 20, 780, 620, RegionShape::Ground);
        }
        std::printf("\n%s\n day  solved    strain  mean off  points off  stated | along mm  out mm  stated | together out | mismatch  ground off, px\n", s.name);
        StereoRunner runner(settings, region, first.c, files[0].first(), files[1].first(), files[0].mid(1), files[1].mid(1));
        QObject::connect(&runner, &SequenceRunner::failed, [](const QString &why) { std::printf("failed: %s\n", qPrintable(why)); });
        QObject::connect(&runner, &SequenceRunner::frameFinished, [&](int visit, const CorrelationResult &r) {
            const SpecimenAxes &axes = r.twoCameras.axes;
            double sum = 0, squares = 0, along = 0, out = 0, outMean = 0;
            int n = 0, m = 0;
            std::vector<double> statedStrain, statedMove;
            for (const CorrelationPoint &p : r.points) {
                cv::Vec3d from, to;
                if (!p.space.measured || !first.moved({int(p.x), int(p.y)}, specimen(-1), specimen(visit), from, to))
                    continue;
                const cv::Vec3d gone = to - from;
                const auto wrong = [&](double is, const double (&axis)[3]) { return is - gone.dot(cv::Vec3d(axis[0], axis[1], axis[2])); };
                const double x = wrong(p.space.dx, axes.x), y = wrong(p.space.dy, axes.y), z = wrong(p.space.dz, axes.z);
                along += (x * x + y * y) / 2;
                out += z * z;
                outMean += z;
                m++;
                if (p.space.error() >= 0)
                    statedMove.push_back(p.space.error());
                if (!p.strainFitted)
                    continue;
                const double e = p.exx - strain(visit);     // x runs along the strip
                sum += e;
                squares += e * e;
                n++;
                if (p.strainError >= 0)
                    statedStrain.push_back(p.strainError);
            }
            std::printf("%4.0f  %5.1f %%  %7.0f  %+8.1f  %10.1f  %6.1f | %8.4f  %6.4f  %6.4f | %+12.4f | %.3f  %.3f\n", kDays[visit],
                        100.0 * m / std::max<int>(1, int(r.points.size())), 1e6 * strain(visit), 1e6 * sum / n, 1e6 * std::sqrt(squares / n), 1e6 * middle(statedStrain),
                        std::sqrt(along / m), std::sqrt(out / m), middle(statedMove), outMean / m, r.twoCameras.mismatch, r.twoCameras.cameras.off);
            if (r.twoCameras.byGround() && !r.twoCameras.cameras.problem.isEmpty())
                std::printf("      %s\n", qPrintable(r.twoCameras.cameras.problem));
            if (r.twoCameras.bySpeckle())
                std::printf("      even stretch stated uncertain by %.0f microstrain\n", 1e6 * r.twoCameras.stretchUncertain);
            for (const QString &line : crackReport(r))
                std::printf("      %s\n", qPrintable(line));
            std::fflush(stdout);
        });
        runner.run();
    }
    return 0;
}
