// The creep test of surview_creep.cpp, never held either, inside a CT scanner: a specimen pressed by a constant
// weight between two platens that do not deform, scanned on ten days of half a year. Every scan is computed from a
// formula, so the movement and strain of every day are known.
//
// Usage: surview_creep_scan [--keep-changed] [--no-ground] [scenario]...

#include "core/VolumeSeries.h"

#include "../../tests/volume_scans.h"

#include <QCoreApplication>
#include <QElapsedTimer>

#include <opencv2/calib3d.hpp>

#include <cstdio>

namespace {

constexpr double kDays[] = {1, 3, 7, 14, 30, 60, 90, 120, 150, 180};
constexpr int kVisits = int(std::size(kDays));
constexpr std::array<int, 3> kSize{96, 90, 150};
constexpr int kTop = 38, kBottom = 112;     // the specimen lies between
const cv::Vec3d kMiddle(48, 45, 75);

struct Scenario { const char *name; bool scanner, gray, soft, noise, rings, pores; };
constexpr Scenario kScenarios[] = {
    {"nothing", false, false, false, false, false, false}, {"scanner", true, false, false, false, false, false},
    {"gray", false, true, false, false, false, false},     {"soft", false, false, true, false, false, false},
    {"noise", false, false, false, true, false, false},    {"rings", false, false, false, false, true, false},
    {"pores", false, false, false, false, false, true},    {"all", true, true, true, true, true, true},
};

double strain(int visit) { return visit < 0 ? 0 : 0.002 + 0.0060 * std::cbrt(kDays[visit] / 180.0); }

// Reproducible and different on every visit, from -1 to 1.
double any(int visit, int which)
{
    std::mt19937 random(1000u * unsigned(which) + unsigned(visit) + 17u);
    random.discard(5);
    return 2.0 * (random() / 4294967295.0) - 1.0;
}

// Shorter along z and a little wider; no two terms alike.
cv::Matx33d pressed(int visit)
{
    const double e = strain(visit);
    return {1 + 0.35 * e, 0, 0, 0, 1 + 0.30 * e, 0, 0.1 * e, 0, 1 - e};
}

struct Scanner { cv::Matx33d by = cv::Matx33d::eye(); cv::Vec3d shift; };
Scanner scannerOf(const Scenario &s, int visit)
{
    Scanner now;
    if (visit < 0 || !s.scanner)
        return now;
    cv::Rodrigues(cv::Vec3d(any(visit, 1), any(visit, 2), any(visit, 3)) * 0.006, now.by);
    now.by *= 1 + 0.003 * any(visit, 4);
    now.shift = kMiddle - now.by * kMiddle + 1.5 * cv::Vec3d(any(visit, 5), any(visit, 6), any(visit, 7));
    return now;
}

struct Pore { cv::Vec3d at; double most; };
const std::vector<Pore> &pores()
{
    static const std::vector<Pore> all = [] {
        Dice dice(3);
        std::vector<Pore> made;
        for (int i = 0; i < 110; i++)
            made.push_back({{dice.between(0, kSize[0]), dice.between(0, kSize[1]), dice.between(kTop, kBottom)}, dice.between(2.0, 5.5)});
        return made;
    }();
    return all;
}

Volume scanned(const Scenario &s, int visit)
{
    static const SimulatedMaterial material(5, 5, 9);
    const Scanner now = scannerOf(s, visit);
    const cv::Matx33d back = now.by.inv(), undone = pressed(visit).inv();
    // Softer: every wave of the material weaker by how short it is.
    const double soft = s.soft && visit >= 0 ? 0.5 * (1 + any(visit, 8)) : 0;
    std::vector<double> weight;
    for (const SimulatedMaterial::Wave &w : material.waves)
        weight.push_back(100 * std::exp(-0.5 * soft * soft * (w.x * w.x + w.y * w.y + w.z * w.z)));
    const double grown = s.pores && visit >= 0 ? std::cbrt(kDays[visit] / 180.0) : 0;
    const double gain = s.gray && visit >= 0 ? 1 + 0.2 * any(visit, 9) : 1, cup = s.gray && visit >= 0 ? 0.25 * any(visit, 10) : 0;
    const double grain = s.noise && visit >= 0 ? 90 + 60 * any(visit, 11) : 30;
    // Rings stand still in the scanner, whatever the specimen does.
    std::vector<double> rings(200, 0.0);
    if (s.rings) {
        Dice dice(77);
        for (double &r : rings)
            r = 60 * dice.normal();
    }
    Volume volume = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("visit %1").arg(visit + 1));
#pragma omp parallel for schedule(dynamic, 2)
    for (int z = 0; z < kSize[2]; z++) {
        Dice dice(1000u * unsigned(visit + 2) + unsigned(z));
        for (int y = 0; y < kSize[1]; y++)
            for (int x = 0; x < kSize[0]; x++) {
                const cv::Vec3d p = back * (cv::Vec3d(x, y, z) - now.shift);
                const bool specimen = p[2] > kTop && p[2] < kBottom;
                const cv::Vec3d was = specimen ? undone * (p - kMiddle) + kMiddle : p;
                double value = 1000;
                for (size_t i = 0; i < weight.size(); i++) {
                    const SimulatedMaterial::Wave &w = material.waves[i];
                    value += weight[i] * std::cos(w.x * was[0] + w.y * was[1] + w.z * was[2] + w.phase);
                }
                if (specimen && grown > 0)
                    for (const Pore &pore : pores()) {
                        const cv::Vec3d d = was - pore.at;
                        const double r = grown * pore.most;
                        if (d.dot(d) < r * r) {
                            value = 0;
                            break;
                        }
                    }
                const double out = std::hypot(x - kMiddle[0], y - kMiddle[1]);
                value = gain * value * (1 + cup * (out / 60 * out / 60 - 0.3)) + rings[size_t(out)] + grain * dice.normal();
                volume.set(x, y, z, float(value));
            }
    }
    return volume;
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
    const bool keep = args.removeAll(QStringLiteral("--keep-changed")) > 0, bare = args.removeAll(QStringLiteral("--no-ground")) > 0;
    for (const Scenario &s : kScenarios) {
        if (!args.isEmpty() && !args.contains(QLatin1String(s.name)))
            continue;
        VolumeSettings settings;
        settings.subsetRadius = 9;
        settings.step = 8;
        settings.strainRadius = 24;
        settings.strainMeasure = StrainMeasure::Cauchy;
        settings.leaveOutChanged = !keep;
        settings.box = {{0, 0, kTop + 12}, {kSize[0] - 1, kSize[1] - 1, kBottom - 12}};
        if (!bare)
            settings.ground = {{{0, 0, 0}, {kSize[0] - 1, kSize[1] - 1, kTop - 3}}, {{0, 0, kBottom + 3}, {kSize[0] - 1, kSize[1] - 1, kSize[2] - 1}}};
        std::printf("\n%s\n day  solved    strain  mean off  points off  stated | moved off  stated | scale left | changed\n", s.name);
        measureVolumeSeries(scanned(s, -1), kVisits, [&](int visit, QString *) { return scanned(s, visit); }, settings, {}, nullptr,
                            [&](int visit, const VolumeResult &r) {
            if (!r.failure.isEmpty())
                std::printf("%4.0f  %s\n", kDays[visit], qPrintable(r.failure));
            double sum = 0, squares = 0, off = 0;
            int n = 0, m = 0;
            std::vector<double> statedStrain, statedMove;
            for (const VolumePoint &p : r.points) {
                if (!p.solved)
                    continue;
                const cv::Vec3d at(p.x, p.y, p.z), gone = pressed(visit) * (at - kMiddle) + kMiddle - at;
                off += (std::pow(p.u - gone[0], 2) + std::pow(p.v - gone[1], 2) + std::pow(p.w - gone[2], 2)) / 3;
                m++;
                if (p.error >= 0)
                    statedMove.push_back(p.error);
                if (!p.strainFitted)
                    continue;
                const double wrong = p.strain[2] + strain(visit);
                sum += wrong;
                squares += wrong * wrong;
                n++;
                if (p.strainError >= 0)
                    statedStrain.push_back(p.strainError);
            }
            if (m > 0)
                std::printf("%4.0f  %5.1f %%  %7.0f  %+8.1f  %10.1f  %6.1f | %9.4f  %6.4f | %6.1f | %.3f\n", kDays[visit], 100.0 * m / std::max(1, r.tried()),
                            -1e6 * strain(visit), 1e6 * sum / n, 1e6 * std::sqrt(squares / n), 1e6 * middle(statedStrain), std::sqrt(off / m),
                            middle(statedMove), 1e6 * r.drift.scaleError, r.changedShare);
            std::fflush(stdout);
        });
    }
    return 0;
}
