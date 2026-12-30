// Cracks looked for inside scans (core/VolumeCracks.h), in simulated ones whose movement is known exactly.
//
// Shown to fail (2026-12-30) with: strain that bends not allowed for, nothing asked of the scans, every hint taken and not
// the most of those across, the sides mixed up, the gap's air counted in full, a step taken at the window's edge, and the
// shape of the voxels forgotten. ⚑ Not caught: a narrow step that fits badly let through, and one place enough for a crack.
// Both kept steep strain from being taken for a crack before what bends was allowed for; they stay for what is not tried here.
#include "core/VolumeCorrelation.h"
#include "core/VolumeExport.h"

#include "volume_scans.h"

#include <QTemporaryDir>
#include <QtTest>

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

namespace {

constexpr std::array<int, 3> kSize{110, 104, 96};
// The surface of every crack here, tilted against the grid.
const Place kNormal = [] { const double n = std::sqrt(0.25 * 0.25 + 0.15 * 0.15 + 1); return Place{0.25 / n, -0.15 / n, 1 / n}; }();
double above(const Place &p) { return (p[0] - 55) * kNormal[0] + (p[1] - 52) * kNormal[1] + (p[2] - 47) * kNormal[2]; }

// How far matter above and below moves apart, by where it lies along the surface; and strain that rises steeply there.
struct Way
{
    double opened = 0;          // voxels
    double endsAt = 1e9;        // x, beyond which it is closed
    double steep = 0, over = 8; // voxels, across so many
    double noise = 20;
    unsigned seed = 7;
};

Volume later(const Way &way)
{
    const SimulatedMaterial material(way.seed, 6, 13);
    Volume v = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("later"));
#pragma omp parallel for
    for (int z = 0; z < kSize[2]; z++) {
        Dice dice(way.seed * 100 + unsigned(z));
        for (int y = 0; y < kSize[1]; y++)
            for (int x = 0; x < kSize[0]; x++) {
                Place p{(x - 0.7) / 1.004, y + 0.4, (z - 0.3) / 0.997};
                const double open = way.opened * std::sqrt(std::clamp((way.endsAt - p[0]) / 30, 0.0, 1.0));
                const double s = above(p);
                const bool air = s > 0 && s < open;
                double by = s > 0 ? open : 0;
                if (way.steep != 0) {
                    double from = s;
                    for (int k = 0; k < 30; k++)
                        from = s - way.steep * std::tanh(from / way.over);
                    by = s - from;
                }
                for (size_t a = 0; a < 3; a++)
                    p[a] -= by * kNormal[a];
                v.set(x, y, z, float((air ? 0.0 : material.at(p[0], p[1], p[2])) + way.noise * dice.normal()));
            }
    }
    return v;
}
Volume before(unsigned seed)
{
    return scan(SimulatedMaterial(seed, 6, 13), kSize, [](Place p) { return p; }, 20, seed + 40);
}
VolumeSettings settings()
{
    VolumeSettings s;
    s.subsetRadius = 8;
    s.step = 7;
    s.strain = false;
    s.threads = 6;
    return s;
}

} // namespace

class TestVolumeCracks : public QObject
{
    Q_OBJECT

private slots:
    void a_crack_is_found_with_how_far_it_opened_and_where_it_ends()
    {
        struct { Way way; int least; } all[] = {{{2.0}, 130}, {{1.0}, 130}, {{0.5}, 130}, {{0.25}, 50}, {{2.0, 60}, 60}};
        const Volume first = before(7);
        for (const auto &[way, least] : all) {
            const VolumeResult r = measureVolume(first, later(way), settings());
            QVERIFY(r.cracksLookedFor);
            QVERIFY(!r.cracks.isEmpty());
            const VolumeCrack &crack = r.cracks.first();
            qInfo("open %.2f to x %.0f: %d surfaces, %d points, jump %.3f, x %.0f to %.0f, %.1f s", way.opened, way.endsAt, int(r.cracks.size()), crack.points,
                  crack.largestJump, crack.from[0], crack.to[0], r.seconds);
            QVERIFY(crack.points > least);
            QVERIFY(std::abs(crack.largestJump - way.opened) < 0.06);
            // where it is, one point thick, and nowhere else
            int marked = 0;
            for (const VolumePoint &p : r.points) {
                marked += p.crackJump > 0;
                // where the crack ends the movement made up here itself rises endlessly steeply, along x
                if (p.crackJump > 0 && std::abs(p.x - way.endsAt) > 8) {
                    const double off = above({double(p.x), double(p.y), double(p.z)});
                    QVERIFY2(std::abs(off) < 7, qPrintable(QStringLiteral("%1 off at %2, %3, %4, jump %5").arg(off).arg(p.x).arg(p.y).arg(p.z).arg(p.crackJump)));
                }
            }
            QVERIFY(marked >= crack.points && marked < 200);
            if (way.endsAt < 1000)      // to within a cube of its tip
                QVERIFY(crack.to[0] > way.endsAt - 12 && crack.to[0] < way.endsAt + 8);
            else
                QVERIFY(crack.from[0] < 18 && crack.to[0] > 90);
            QVERIFY(volumeReport(r).contains(QStringLiteral("a crack, or the boundary between two things")));
        }
    }

    // Two, since one took longer than Qt lets a case run, under the sanitizers.
    void neither_strain_that_rises_steeply_nor_an_even_movement_is_one() { noneIsMadeUp(7); }
    void nor_is_it_in_another_material() { noneIsMadeUp(21); }

private:
    void noneIsMadeUp(unsigned seed)
    {
        const Volume first = before(seed);
        for (const auto &[steep, over] : {std::pair(0.0, 8.0), {1.5, 8.0}, {0.5, 8.0}, {3.0, 14.0}, {2.0, 20.0}}) {
            Way way;
            way.steep = steep, way.over = over, way.seed = seed;
            const VolumeResult r = measureVolume(first, later(way), settings());
            QVERIFY(r.cracksLookedFor);
            QVERIFY2(r.cracks.isEmpty(), qPrintable(QStringLiteral("%1 over %2, seed %3: %4").arg(steep).arg(over).arg(seed).arg(volumeReport(r))));
            QVERIFY(!volumeReport(r).contains(QStringLiteral("jumps")));
        }
    }

private slots:
    void where_voxels_are_not_cubes_it_is_told_on_the_same_scale_as_the_movement()
    {
        Way way;
        way.opened = 1;
        Volume first = before(7), second = later(way);
        first.setVoxel(0, {1, 1, 2.5});
        second.setVoxel(0, {1, 1, 2.5});
        const VolumeResult r = measureVolume(first, second, settings());
        QCOMPARE(r.cracks.size(), 1);
        const double is = std::hypot(kNormal[0], kNormal[1], 2.5 * kNormal[2]);
        QVERIFY2(std::abs(r.cracks.first().largestJump - is) < 0.06, qPrintable(QStringLiteral("%1, is %2").arg(r.cracks.first().largestJump).arg(is)));
    }

    void its_map_and_its_file_say_where_it_is()
    {
        Way way;
        way.opened = 1;
        const VolumeResult r = measureVolume(before(7), later(way), settings());
        const auto channels = volumeChannels(r);
        QVERIFY(std::any_of(channels.begin(), channels.end(), [](const VolumeChannelInfo &c) { return c.channel == VolumeChannel::CrackJump; }));
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("crack.vtu"));
        QCOMPARE(writeVolumeResult(path, r, {}), QString());
        vtkNew<vtkXMLUnstructuredGridReader> file;
        file->SetFileName(path.toUtf8().constData());
        file->Update();
        auto *jump = file->GetOutput()->GetPointData()->GetArray("crack_jump");
        QVERIFY(jump);
        int marked = 0;
        for (int i = 0; i < jump->GetNumberOfTuples(); i++)
            marked += jump->GetTuple1(i) > 0.9;
        QVERIFY(marked > 130 && marked < 200);
        QCOMPARE(int(file->GetOutput()->GetFieldData()->GetArray("crack_count")->GetTuple1(0)), 1);
    }
};

QTEST_GUILESS_MAIN(TestVolumeCracks)
#include "test_volume_cracks.moc"
