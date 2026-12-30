// How strain from two radiographs does on plastic and wood, which nobody has given us radiographs of: made-up specimens,
// stretched by a known amount and photographed by formula, never through the program's own shadows.
//
// Every part is a cloud whose thickness along a ray is known exactly, before and after an even stretch, in a body with an
// oval cross-section that runs out of the picture at both ends. Thinner across by 0.35 of the stretch.
//
// Usage: surview_radiograph_materials [first specimen, 1] [material]...

#include "core/RadiographStrain.h"

#include <QCoreApplication>
#include <QStringList>

#include <opencv2/core.hpp>

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {

constexpr int kX = 61, kY = 47, kZ = 260, kWidth = 131, kHeight = 301;
constexpr double kSource = 700, kPixel = 0.9, kBody = 25, kWideX = 21, kWideY = 15;
const cv::Vec3d kAside{3.4, -2.6, 4.5};     // of the scan's middle, from the axis

struct Cloud { cv::Vec3d at, size; double much; };

struct Material
{
    const char *name, *what;
    int grains; double grain;               // fillers or pores: how many, and how much of the body's density
    int fibers; double fiberLength;         // along the specimen, hollow
    bool rings;
    int powder;                             // metal, on the surface
    double noise;                           // of a radiograph, where the shadow is some 1000 deep
};

constexpr Material kMaterials[] = {
    {"plain", "plastic with nothing in it", 0, 0, 0, 0, false, 0, 6},
    {"filled1", "plastic, fillers 1 % denser", 600, .01, 0, 0, false, 0, 6},
    {"filled3", "plastic, fillers 3 % denser", 600, .03, 0, 0, false, 0, 6},
    {"filled10", "plastic, fillers 10 % denser", 600, .10, 0, 0, false, 0, 6},
    {"filled30", "plastic, fillers 30 % denser", 600, .30, 0, 0, false, 0, 6},
    {"filled5", "plastic, fillers 5 % denser", 600, .05, 0, 0, false, 0, 6},
    {"filled7", "plastic, fillers 7 % denser", 600, .07, 0, 0, false, 0, 6},
    {"fewfillers", "plastic, a few fillers 30 % denser", 40, .30, 0, 0, false, 0, 6},
    {"noisy", "fillers 10 % denser, three times the noise", 600, .10, 0, 0, false, 0, 18},
    {"knots", "wood, fibers 40 voxels long", 0, 0, 200, 10, true, 0, 6},
    {"powder", "plain plastic with metal powder", 0, 0, 0, 0, false, 80, 6},
    {"endless", "wood, grain without an end", 0, 0, 200, 1e5, true, 0, 6},
    {"long", "wood, fibers 400 voxels long", 0, 0, 200, 100, true, 0, 6},
    {"short", "wood, fibers 100 voxels long", 0, 0, 200, 25, true, 0, 6},
    {"woodpowder", "endless grain with metal powder", 0, 0, 200, 1e5, true, 80, 6},
};

std::vector<Cloud> cloudsOf(const Material &m, unsigned seed)
{
    std::mt19937 dice(seed);
    const auto any = [&](double from, double to) { return from + (to - from) * (dice() / 4294967296.0); };
    const auto inside = [&](double share) {
        const double turn = any(0, 2 * M_PI), out = share * std::sqrt(any(0, 1));
        return cv::Vec2d(kWideX * out * std::cos(turn), kWideY * out * std::sin(turn));
    };
    std::vector<Cloud> all;
    for (int i = 0; i < m.grains; i++) {
        const cv::Vec2d p = inside(.85);
        const double s = any(1.5, 3);
        all.push_back({{p[0], p[1], any(-190, 190)}, {s, s, s}, kBody * m.grain});
    }
    for (int i = 0; i < m.fibers; i++) {
        const cv::Vec2d p = inside(.85);
        const double s = any(.9, 1.6);
        all.push_back({{p[0], p[1], any(-190, 190)}, {s, s, m.fiberLength * any(.7, 1.3)}, -kBody * .3});
    }
    if (m.rings)
        for (double y = -11; y <= 11; y += any(3.5, 5.5))
            all.push_back({{0, y, 0}, {kWideX * .45 * std::sqrt(1 - y * y / (kWideY * kWideY)), .9, 1e5}, kBody * .4});
    for (int i = 0; i < m.powder; i++) {
        const double turn = any(0, 2 * M_PI);
        all.push_back({{kWideX * std::cos(turn), kWideY * std::sin(turn), any(-190, 190)}, {1, 1, 1}, kBody * 8});
    }
    return all;
}

Matter scanOf(const std::vector<Cloud> &clouds, unsigned seed)
{
    Matter m{kX, kY, kZ, std::vector<float>(size_t(kX) * kY * kZ)};
#pragma omp parallel for num_threads(8)
    for (int z = 0; z < kZ; z++) {
        std::mt19937 dice(seed * 1000 + unsigned(z));
        std::normal_distribution<double> some(0, kBody * .05);
        float *slice = &m.much[size_t(z) * kY * kX];
        for (int y = 0; y < kY; y++)
            for (int x = 0; x < kX; x++) {
                int in = 0;
                for (int i = 0; i < 25; i++)
                    in += std::hypot((x - 30 + (i % 5 - 2) * .2) / kWideX, (y - 23 + (i / 5 - 2) * .2) / kWideY) < 1;
                slice[y * kX + x] = float(kBody * in / 25. + (in ? some(dice) : 0));
            }
        for (const Cloud &c : clouds) {
            const double dz = (z - (kZ - 1) / 2. - c.at[2]) / c.size[2];
            if (std::abs(dz) > 5)
                continue;
            for (int y = 0; y < kY; y++)
                for (int x = 0; x < kX; x++) {
                    const double dx = (x - 30 - c.at[0]) / c.size[0], dy = (y - 23 - c.at[1]) / c.size[1];
                    slice[y * kX + x] += float(c.much * std::exp(-(dx * dx + dy * dy + dz * dz) / 2));
                }
        }
    }
    for (float &v : m.much)
        v = v < kBody / 4 ? 0 : v;      // as matterOf() does
    return m;
}

std::vector<float> radiograph(const std::vector<Cloud> &clouds, double strain, const ShotPlace &place, double noise, unsigned seed)
{
    const cv::Vec3d f(1 - .35 * strain, 1 - .35 * strain, 1 + strain);
    const double thinner = 1 / (f[0] * f[1] * f[2]);    // the same matter in more room
    // put back a little elsewhere, as by hand
    const cv::Vec3d back = strain > 0 ? kAside + cv::Vec3d(1.3, -.8, 2.1) : kAside;
    std::vector<float> all(size_t(kWidth) * kHeight);
#pragma omp parallel for num_threads(8) schedule(dynamic, 8)
    for (int r = 0; r < kHeight; r++)
        for (int c = 0; c < kWidth; c++) {
            const cv::Vec3d pixelAt((c - (kWidth - 1) / 2. + place.shiftX) * kPixel, kSource, (r - (kHeight - 1) / 2. + place.shiftY) * kPixel);
            const cv::Vec3d d = pixelAt / cv::norm(pixelAt);
            const double co = std::cos(place.angle), si = std::sin(place.angle);
            // the ray, in the specimen's own directions; from the source
            const cv::Vec3d ray(co * d[0] - si * d[1], si * d[0] + co * d[1], d[2]);
            const cv::Vec3d from = cv::Vec3d(si * kSource, -co * kSource, 0) - back;
            const double ax = kWideX * f[0], ay = kWideY * f[1];
            const double qa = ray[0] * ray[0] / (ax * ax) + ray[1] * ray[1] / (ay * ay);
            const double qb = ray[0] * from[0] / (ax * ax) + ray[1] * from[1] / (ay * ay);
            const double qc = from[0] * from[0] / (ax * ax) + from[1] * from[1] / (ay * ay) - 1;
            double sum = kBody * 2 * std::sqrt(std::max(0., qb * qb - qa * qc)) / qa;
            for (const Cloud &k : clouds) {
                double dd = 0, od = 0, oo = 0;
                for (int i = 0; i < 3; i++) {
                    const double s = k.size[i] * f[i], o = (from[i] - k.at[i] * f[i]) / s, e = ray[i] / s;
                    dd += e * e, od += o * e, oo += o * o;
                }
                const double away = oo - od * od / dd;
                if (away < 25)
                    sum += k.much * std::sqrt(2 * M_PI / dd) * std::exp(-away / 2);
            }
            all[size_t(r) * kWidth + size_t(c)] = float(sum * thinner);
        }
    std::mt19937 dice(seed);
    std::normal_distribution<float> some(0, float(noise));
    for (float &v : all)
        v += some(dice);
    return all;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList asked = app.arguments().mid(1);
    const unsigned first = asked.isEmpty() ? 1 : std::max(1u, asked.first().toUInt());     // of three specimens
    if (!asked.isEmpty() && asked.first().toUInt() > 0)
        asked.removeFirst();
    ScannerAxis axis;
    axis.x = 30 - kAside[0], axis.y = 23 - kAside[1], axis.z = (kZ - 1) / 2. - kAside[2];
    for (const Material &m : kMaterials) {
        if (!asked.isEmpty() && !asked.contains(m.name))
            continue;
        std::printf("%s: %s\n", m.name, m.what);
        for (double strain : {0., .001, .03, .10}) {
            std::printf("  %5.1f %%:", 100 * strain);
            for (unsigned seed = first; seed < first + 3; seed++) {
                const std::vector<Cloud> clouds = cloudsOf(m, seed);
                RadiographVisit v;
                v.view = {kSource, kPixel, kWidth, kHeight};
                v.places = {ShotPlace{.35, 1.5, -2}, ShotPlace{1.95, -2.25, 3}};
                for (size_t j = 0; j < 2; j++)
                    v.pictures[j] = radiograph(clouds, strain, v.places[j], m.noise, seed * 100 + unsigned(j) + unsigned(strain * 1e5));
                const RadiographReading r = measureRadiographs(scanOf(clouds, seed), v.view, axis, v, {}, 8);
                if (r.trouble.isEmpty())
                    std::printf("  %7.3f (%.2f)", 100 * r.strain, r.lengthwise);
                else
                    std::printf("  refused (%.12s %.2f)", qPrintable(r.trouble), r.lengthwise);
            }
            std::printf("\n");
            std::fflush(stdout);
        }
    }
}
