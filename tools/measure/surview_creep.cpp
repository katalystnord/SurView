// A creep test that never took place: a strip under a constant weight, photographed on ten days
// of half a year beside a frame that stands still. Everything is drawn from a formula, so the
// strain of every day is known, and what can go wrong between two visits is put in one at a time.
//
// Usage: surview_creep OUTDIR [--keep-changed] [scenario]...

#include "core/Correlation.h"
#include "core/Roi.h"
#include "core/SequenceRunner.h"

#include <QCoreApplication>
#include <QDir>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {

constexpr int kWidth = 640, kHeight = 480;
constexpr double kDays[] = {1, 3, 7, 14, 30, 60, 90, 120, 150, 180};
constexpr int kVisits = int(std::size(kDays));

struct Scenario { const char *name; bool camera, tilt, light, focus, wear, behind; };
constexpr Scenario kScenarios[] = {
    {"nothing", false, false, false, false, false, false}, {"camera", true, false, false, false, false, false},
    {"tilt", true, true, false, false, false, false},      {"light", false, false, true, false, false, false},
    {"focus", false, false, false, true, false, false},    {"wear", false, false, false, false, true, false},
    {"behind", true, false, false, false, false, true},    {"all", true, true, true, true, true, false},
};

struct Speckle { double x, y, radius, dark; bool specimen; };

// Primary creep: fast at first, then ever slower.
double strain(int visit) { return visit < 0 ? 0 : 0.002 + 0.0035 * std::cbrt(kDays[visit] / 180.0); }

cv::Point2d moved(double x, double y, int visit)
{
    const double e = strain(visit);
    return {x - 0.35 * e * (x - 320), y + e * (y - 40)};   // held at its top, the weight below
}

// Reproducible and different on every visit, from -1 to 1.
double any(int visit, int which)
{
    std::mt19937 random(1000u * unsigned(which) + unsigned(visit) + 17u);
    random.discard(5);
    return 2.0 * (random() / 4294967295.0) - 1.0;
}

cv::Matx33d cameraOf(const Scenario &s, int visit)
{
    if (visit < 0 || !s.camera)
        return cv::Matx33d::eye();
    const double scale = 1 + 0.02 * any(visit, 1), turn = 0.015 * any(visit, 2);
    cv::Matx33d m(scale * std::cos(turn), -scale * std::sin(turn), 0, scale * std::sin(turn), scale * std::cos(turn), 0, 0, 0, 1);
    if (s.tilt) {
        m(2, 0) = 6e-5 * any(visit, 3);
        m(2, 1) = 6e-5 * any(visit, 4);
    }
    // about the middle of the picture, and a shift
    const cv::Matx33d back(1, 0, -320, 0, 1, -240, 0, 0, 1);
    const cv::Matx33d out(1, 0, 320 + 10 * any(visit, 5), 0, 1, 240 + 10 * any(visit, 6), 0, 0, 1);
    return out * m * back;
}

cv::Mat photograph(const Scenario &s, int visit)
{
    std::mt19937 random(4);
    std::uniform_real_distribution<double> one(0, 1);
    std::vector<Speckle> all;
    const auto cover = [&](double left, double right, bool specimen) {
        const int n = int((right - left) * 500 * 0.033);
        for (int i = 0; i < n; i++)
            all.push_back({left + (right - left) * one(random), -10 + 500 * one(random), 1.75 + 1.5 * one(random), 60 + 60 * one(random), specimen});
    };
    cover(-15, 190, false);
    cover(232, 408, true);
    cover(450, 655, false);
    if (s.wear && visit >= 0) {
        // the same speckles stay lost from one visit to the next
        std::mt19937 loss(9);
        const double share = 0.10 * kDays[visit] / 180.0;
        for (Speckle &p : all) {
            const double fate = one(loss), x = one(loss), y = one(loss);
            if (p.specimen && fate < share) {
                p.x = 232 + 176 * x;
                p.y = 480 * y;
            }
        }
    }
    const cv::Matx33d camera = cameraOf(s, visit);
    const double wide = s.focus && visit >= 0 ? 1.0 + 0.12 * (1 + any(visit, 7)) : 1.0;
    // The frame stands 1 per cent farther off than the specimen: a camera shifted sideways sees it shift less.
    const cv::Point2d farther = s.behind && visit >= 0 ? cv::Point2d(0.10 * any(visit, 5), 0.10 * any(visit, 6)) : cv::Point2d();
    const auto seen = [&](const Speckle &p, double x, double y) {
        const cv::Point2d at = p.specimen ? moved(x, y, visit) : cv::Point2d(x, y) - farther;
        const cv::Vec3d v = camera * cv::Vec3d(at.x, at.y, 1);
        return cv::Point2d(v[0] / v[2], v[1] / v[2]);
    };
    cv::Mat1d picture(kHeight, kWidth, 210.0);
    for (const Speckle &p : all) {
        const cv::Point2d at = seen(p, p.x, p.y), ax = seen(p, p.x + 0.5, p.y) - seen(p, p.x - 0.5, p.y),
                          ay = seen(p, p.x, p.y + 0.5) - seen(p, p.x, p.y - 0.5);
        const cv::Matx22d back = cv::Matx22d(ax.x, ay.x, ax.y, ay.y).inv();
        const double radius = p.radius * wide;
        const int reach = int(3.6 * radius + 2);
        for (int y = std::max(0, int(at.y) - reach); y <= std::min(kHeight - 1, int(at.y) + reach); y++)
            for (int x = std::max(0, int(at.x) - reach); x <= std::min(kWidth - 1, int(at.x) + reach); x++) {
                const cv::Vec2d from = back * cv::Vec2d(x - at.x, y - at.y);
                picture(y, x) -= p.dark / (wide * wide) * std::exp(-from.dot(from) / (radius * radius));
            }
    }
    const double gain = s.light && visit >= 0 ? 0.85 + 0.25 * any(visit, 8) : 1.0;
    const double lx = s.light && visit >= 0 ? 0.25 * any(visit, 9) : 0.0, ly = s.light && visit >= 0 ? 0.25 * any(visit, 10) : 0.0;
    std::mt19937 grain(100u + unsigned(visit + 1));
    std::normal_distribution<double> noise(0, 2);
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++)
            picture(y, x) = std::max(picture(y, x), 0.0) * gain * (1 + lx * (x - 320) / 320.0 + ly * (y - 240) / 240.0) + noise(grain);
    cv::Mat out;
    picture.convertTo(out, CV_8U);
    return out;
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
    const bool keep = args.removeAll(QStringLiteral("--keep-changed")) > 0;
    if (args.isEmpty()) {
        std::fprintf(stderr, "usage: surview_creep OUTDIR [--keep-changed] [scenario]...\n");
        return 2;
    }
    for (const Scenario &s : kScenarios) {
        if (args.size() > 1 && !args.mid(1).contains(QLatin1String(s.name)))
            continue;
        const QDir dir(args.first() + QLatin1Char('/') + QLatin1String(s.name));
        dir.mkpath(QStringLiteral("."));
        QStringList files;
        for (int visit = -1; visit < kVisits; visit++) {
            files << dir.filePath(QStringLiteral("visit_%1.png").arg(visit + 1, 2, 10, QLatin1Char('0')));
            cv::imwrite(files.last().toStdString(), photograph(s, visit));
        }
        CorrelationSettings settings;
        settings.gridStep = 8;
        settings.separateSessions = true;
        settings.leaveOutChanged = !keep;
        RegionOfInterest region;
        const auto box = [&](int l, int t, int r, int b, RegionShape::Role role) {
            RegionShape shape;
            shape.kind = RegionShape::Rectangle;
            shape.role = role;
            shape.points = {QPoint(l, t), QPoint(r, b)};
            region.shapes << shape;
        };
        box(250, 60, 390, 420, RegionShape::Add);
        box(20, 20, 180, 460, RegionShape::Ground);
        box(460, 20, 620, 460, RegionShape::Ground);

        std::printf("\n%s\n day  solved    strain  mean off  points off  stated | moved off  stated | tilt\n", s.name);
        SequenceRunner runner(settings, region, files.first(), files.mid(1));
        QObject::connect(&runner, &SequenceRunner::failed, [](const QString &why) { std::printf("failed: %s\n", qPrintable(why)); });
        QObject::connect(&runner, &SequenceRunner::frameFinished, [&](int visit, const CorrelationResult &r) {
            double sum = 0, squares = 0, off = 0;
            int n = 0, m = 0;
            std::vector<double> statedStrain, statedMove;
            for (const CorrelationPoint &p : r.points) {
                if (!p.converged)
                    continue;
                const cv::Point2d right = moved(p.x, p.y, visit) - cv::Point2d(p.x, p.y);
                off += (std::pow(p.u - right.x, 2) + std::pow(p.v - right.y, 2)) / 2;
                m++;
                if (p.expectedError >= 0)
                    statedMove.push_back(p.expectedError);
                if (!p.strainFitted)
                    continue;
                const double wrong = p.eyy - strain(visit);
                sum += wrong;
                squares += wrong * wrong;
                n++;
                if (p.strainError >= 0)
                    statedStrain.push_back(p.strainError);
            }
            std::printf("%4.0f  %5.1f %%  %7.0f  %+8.1f  %10.1f  %6.1f | %9.4f  %6.4f | %d\n", kDays[visit], 100.0 * r.converged / r.total(),
                        1e6 * strain(visit), 1e6 * sum / n, 1e6 * std::sqrt(squares / n), 1e6 * middle(statedStrain), std::sqrt(off / m),
                        middle(statedMove), int(r.alignment.perspective));
            for (const QString &line : crackReport(r))
                std::printf("      %s\n", qPrintable(line));
            std::fflush(stdout);
        });
        runner.run();
    }
    return 0;
}
