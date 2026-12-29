#pragma once

// Files as a Zeiss scanner writes them, of the made-up specimen in shadow_photos.h, and the scan of it. For tests.

#include "compound_writer.h"
#include "core/Volume.h"
#include "shadow_photos.h"

#include <cmath>
#include <random>

namespace radiograph_files {

using namespace shadow_photos;

constexpr double kVoxelUm = 4;
constexpr float kEmpty = 40000;
constexpr int kBefore[2] = {23, 31};        // air round the material in the scan

struct Shot { double angle; Moved moved = still; QString taken; };       // "08/02/2022 18:11:05.299"

struct Kind { bool empty = true; double source = kSource; double odd = 0; bool difference = false; };

inline QByteArray file(const std::vector<Blob> &blobs, const std::vector<Shot> &shots, const Kind &kind)
{
    using namespace compound_writer;
    Contents c;
    const auto each = [&](const std::function<float(size_t)> &f) {
        QByteArray raw(qsizetype(shots.size()) * 4, 0);
        for (size_t i = 0; i < shots.size(); i++)
            put(raw, qint64(i) * 4, f(i));
        return raw;
    };
    // a detector is not even: each pixel has its own share, the same in the picture without a specimen
    const auto share = [](int i) { return 1.f + 0.2f * float((i * 7919) % 101) / 101.f; };
    c["ImageInfo/ImageWidth"] = whole(kWidth);
    c["ImageInfo/ImageHeight"] = whole(kHeight);
    c["ImageInfo/NoOfImages"] = c["ImageInfo/ImagesTaken"] = whole(int(shots.size()));
    c["ImageInfo/DataType"] = whole(10);
    c["ImageInfo/Angles"] = each([&](size_t i) { return float(shots[i].angle); });
    c["ImageInfo/StoRADistance"] = each([&](size_t) { return float(-kind.source * kVoxelUm / 1000); });
    c["ImageInfo/DtoRADistance"] = each([](size_t) { return 9.f; });
    c["ImageInfo/PixelSize"] = numbers({float(kPixel * kVoxelUm)});
    c["Alignment/X-Shifts"] = each([](size_t i) { return 0.5f * float(i % 7); });
    c["Alignment/Y-Shifts"] = each([](size_t i) { return -0.75f * float(i % 5); });
    QByteArray dates;
    for (const Shot &shot : shots)
        dates += shot.taken.toLatin1().leftJustified(40, '\0');
    c["ImageInfo/Date"] = dates;
    QByteArray empty(kWidth * kHeight * 4, 0);
    for (int i = 0; i < kWidth * kHeight; i++)
        put(empty, 4 * i, kEmpty * share(i));
    for (size_t s = 0; s < shots.size(); s++) {
        const ShotPlace place{double(float(shots[s].angle)) * M_PI / 180, 0.5 * double(s % 7), -0.75 * double(s % 5)};
        const std::vector<float> deep = radiograph(blobs, shots[s].moved, place, unsigned(100 * shots[s].angle + 9000 + kind.odd));
        QByteArray raw(kWidth * kHeight * 4, 0);
        for (int i = 0; i < kWidth * kHeight; i++)
            put(raw, 4 * i, kEmpty * share(i) * std::exp(-deep[size_t(i)] / 1500) - (kind.difference ? 20000.f : 0.f));
        c[QStringLiteral("ImageData1/Image%1").arg(s + 1)] = raw;
    }
    if (kind.empty) {
        c["ReferenceData/Image"] = empty;
        c["ReferenceData/DataType"] = whole(10);
    }
    return compound(c, 4096);
}

inline Moved stretched(double by)
{
    return [by](const cv::Vec3d &p) { return cv::Vec3d(p[0] * (1 - by / 3) + 2.5, p[1] * (1 - by / 3) - 1.5, p[2] * (1 + by) + 3); };
}

// The scan, with air round the material.
inline Volume scanInAir(const std::vector<Blob> &blobs)
{
    const Matter m = scanOf(blobs);
    Volume scan = Volume::of(kX + kBefore[0] + 14, kY + kBefore[1] + 9, kZ, {});
    std::mt19937 dice(2);
    const VolumeRecord &r = scan.record();
    for (int z = 0; z < r.z; z++)
        for (int y = 0; y < r.y; y++)
            for (int x = 0; x < r.x; x++) {
                const int i = x - kBefore[0], j = y - kBefore[1];
                const bool in = i >= 0 && j >= 0 && i < kX && j < kY;
                scan.set(x, y, z, 500 + float(dice() % 9) + (in ? 20 * m.much[(size_t(z) * kY + size_t(j)) * kX + size_t(i)] : 0.f));
            }
    return scan;
}

// What it was made from: all round, and more where the visits look from.
inline std::vector<Shot> ownShots(const QString &taken = {})
{
    std::vector<Shot> shots;
    for (double angle = -30; angle < 150; angle += 13)
        shots.push_back({angle});
    for (double angle : {18.5, 19.25, 21., 21.5, 110., 111.25, 112.5, 113.})
        shots.push_back({angle});
    for (Shot &shot : shots)
        shot.taken = taken;
    return shots;
}

} // namespace radiograph_files
