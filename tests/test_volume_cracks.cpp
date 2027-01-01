// Cracks looked for inside scans (core/VolumeCracks.h), in simulated ones whose movement is known exactly.
//
// Shown to fail (2026-12-30) with: strain that bends not allowed for, nothing asked of the scans, every hint taken and not
// the most of those across, the sides mixed up, the gap's air counted in full, a step taken at the window's edge, and the
// shape of the voxels forgotten. ⚑ Not caught: a narrow step that fits badly let through, and one place enough for a crack.
// Each side by itself (2027-01-01), red with: sides whose normals do not agree, each normal taken as found, voxels right up
// to the surface, the other side kept, strain across it, the surface gone on past its end, errors and noise of whole cubes.
// Both kept steep strain from being taken for a crack before what bends was allowed for; they stay for what is not tried here.
#include "core/VolumeCorrelation.h"
#include "core/VolumeCracks.h"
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

    // Where matter at a voxel of the first scan went.
    static Place went(const Way &way, Place p)
    {
        const double open = way.opened * std::sqrt(std::clamp((way.endsAt - p[0]) / 30, 0.0, 1.0));
        const Place from = p;
        if (above(p) > 0)
            for (size_t a = 0; a < 3; a++)
                p[a] += open * kNormal[a];
        return {1.004 * p[0] + 0.7 - from[0], p[1] - 0.4 - from[1], 0.997 * p[2] + 0.3 - from[2]};
    }
    struct Off { double near = 0, far = 0, farNoise = 0, strain = 0, worst = 0, said = 0, noise = 0; int points = 0, lost = 0, unsaid = 0; };
    static Off off(const VolumeResult &r, const Way &way)
    {
        Off o;
        int far = 0, strains = 0;
        for (const VolumePoint &p : r.points) {
            const double d = std::abs(above({double(p.x), double(p.y), double(p.z)}));
            if (d > 1 && d < 9 && !p.solved)
                o.lost++;
            if (!p.solved)
                continue;
            const Place by = went(way, {double(p.x), double(p.y), double(p.z)});
            const double e = std::sqrt((std::pow(p.u - by[0], 2) + std::pow(p.v - by[1], 2) + std::pow(p.w - by[2], 2)) / 3);
            if (d > 1 && d < 9) {
                o.near += e;
                o.worst = std::max(o.worst, e);
                o.said += double(p.error);
                o.unsaid += p.error < 0;
                o.noise += double(p.noise);
                o.points++;
            } else if (d > 20) {
                o.far += e;
                o.farNoise += double(p.noise);
                far++;
            }
            // along z, where the surface opens; what the specimen itself does there is -0.003
            if (p.strainFitted && d < 20) {
                o.strain += std::abs(double(p.strain[2]) + 0.003);
                strains++;
            }
        }
        o.near /= std::max(1, o.points), o.said /= std::max(1, o.points), o.noise /= std::max(1, o.points);
        o.far /= std::max(1, far), o.farNoise /= std::max(1, far), o.strain /= std::max(1, strains);
        return o;
    }

private slots:
    void beside_a_crack_a_point_goes_by_its_own_side_data()
    {
        QTest::addColumn<double>("opened");
        for (double opened : {0.25, 0.5, 1.0, 2.0})
            QTest::addRow("%g", opened) << opened;
    }
    void beside_a_crack_a_point_goes_by_its_own_side()
    {
        QFETCH(double, opened);
        Way way;
        way.opened = opened;
        const Volume first = before(7), second = later(way);
        VolumeSettings s = settings();
        s.strain = true;
        s.strainRadius = 21;
        s.ownSide = false;
        const VolumeResult across = measureVolume(first, second, s);
        s.ownSide = true;
        const VolumeResult own = measureVolume(first, second, s);
        const Off was = off(across, way), is = off(own, way);
        qInfo("open %.2f: off by %.4f (worst %.3f) and now %.4f (%.3f), said %.4f, noise %.4f, unsaid %d of %d, far %.4f; lost %d, %d; strain off by %.5f and now %.5f; %d by their side; %.1f s, %.1f s",
              opened, was.near, was.worst, is.near, is.worst, is.said, is.noise, is.unsaid, is.points, is.far, was.lost, is.lost, was.strain, is.strain, own.byOwnSide, across.seconds, own.seconds);
        QCOMPARE(across.byOwnSide, 0);
        QVERIFY(own.byOwnSide > 300);
        QVERIFY(is.near < 0.008 && was.near > 3 * is.near);
        // half a cube knows less than a whole one, and says so
        QVERIFY2(is.noise > 1.2 * is.farNoise, qPrintable(QStringLiteral("%1, %2").arg(is.noise).arg(is.farNoise)));
        QVERIFY(is.strain < 0.0012 && was.strain > 5 * is.strain);
        QCOMPARE(is.lost, 0);
        QCOMPARE(is.unsaid, 0);
        // stated no smaller than it is, and no more than three times as large
        const double stated = is.said / is.near;
        QVERIFY2(stated > 0.8 && stated < 3, qPrintable(QString::number(stated)));
        // and what no cube reaches is as it was, to the last digit
        int same = 0;
        for (qsizetype i = 0; i < own.points.size(); i++) {
            const VolumePoint &a = own.points.at(i), &b = across.points.at(i);
            if (a.ownSide || std::abs(above({double(a.x), double(a.y), double(a.z)})) < 16)
                continue;
            QCOMPARE(a.u, b.u);
            QCOMPARE(a.w, b.w);
            same++;
        }
        QVERIFY2(same > 400, qPrintable(QString::number(same)));
        QVERIFY(volumeReport(own).contains(QStringLiteral("were measured by what lies on their own side")));
        QVERIFY(volumeReport(across).contains(QStringLiteral("Points whose cube reaches one are off")));
    }

    // ⚑ Each place is found by itself, and which side it calls the front is chance.
    void the_places_of_one_surface_agree_on_which_side_is_which()
    {
        VolumeCracksFound found;
        found.cracks.resize(1);
        VolumeGrid grid;
        grid.step = 8;
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 5; j++) {
                VolumeCrackPlace one;
                one.at = {10. + 8 * i, 10. + 8 * j, 50.};
                one.normal = {0, 0, 1};
                one.ahead.setZero();
                one.behind.setZero();
                one.ahead(0, 2) = 2;            // what lies at the higher z went up
                one.ahead(1, 2) = 0.01;         // and more so along x
                if ((i + j) % 2) {
                    one.normal = -one.normal;
                    std::swap(one.ahead, one.behind);
                }
                found.places.push_back(one);
            }
        const CrackSides sides(found, grid);
        const auto up = sides.of({28, 22, 55}, 12), down = sides.of({20, 14, 45}, 12);
        QCOMPARE(up.size(), size_t(1));
        QVERIFY(up[0] != 0 && down[0] == -up[0] && CrackSides::apart(up, down) && !CrackSides::apart(up, up));
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 5; j++) {
                QCOMPARE(sides.of({10. + 8 * i, 10. + 8 * j, 53.}, 12), up);
                QCOMPARE(sides.of({10. + 8 * i, 10. + 8 * j, 47.}, 12), down);
            }
        QVERIFY(std::abs(sides.movement({28, 22, 55}, up)(0, 2) - 2.02) < 1e-9 || std::abs(sides.movement({28, 22, 55}, up)(0, 2) - 1.98) < 1e-9);
        QCOMPARE(sides.movement({28, 22, 45}, down)(0, 2), 0.);
        // not past its edge, nor farther off than asked
        QCOMPARE(int(sides.of({80, 22, 53}, 12)[0]), 0);
        QCOMPARE(int(sides.of({28, 22, 63}, 12)[0]), 0);
        // and what lies across is taken out, with two voxels beside it
        std::vector<uint8_t> inside(60 * 50 * 100, 1);
        sides.keepOnly(up, 20, inside, {60, 50, 100}, 2);
        const auto at = [&](int x, int y, int z) { return int(inside[size_t((z * 50 + y) * 60 + x)]); };
        QCOMPARE(at(28, 22, 52), 1);
        QCOMPARE(at(28, 22, 51), 0);
        QCOMPARE(at(28, 22, 31), 0);
        QCOMPARE(at(28, 22, 29), 1);        // beyond what was asked
        CrackSides().keepOnly({}, 20, inside, {60, 50, 100}, 2);
    }
    // ⚑ Round its end the two sides are one piece. What is taken for two there has to come out no worse.
    void where_a_crack_ends_nothing_is_lost()
    {
        Way way;
        way.opened = 2;
        way.endsAt = 60;
        const Volume first = before(7), second = later(way);
        VolumeSettings s = settings();
        s.ownSide = false;
        const VolumeResult across = measureVolume(first, second, s);
        s.ownSide = true;
        const VolumeResult own = measureVolume(first, second, s);
        double was = 0, is = 0;
        int ahead = 0;
        for (qsizetype i = 0; i < own.points.size(); i++) {
            const VolumePoint &a = own.points.at(i), &b = across.points.at(i);
            if (a.x < 60 || a.x > 80 || std::abs(above({double(a.x), double(a.y), double(a.z)})) > 9)
                continue;
            QVERIFY(a.solved);
            const double w = went(way, {double(a.x), double(a.y), double(a.z)})[2];
            was += std::abs(double(b.w) - w), is += std::abs(double(a.w) - w);
            ahead++;
        }
        qInfo("%d points past the end: off by %.4f and now %.4f; %d by their side", ahead, was / ahead, is / ahead, own.byOwnSide);
        QVERIFY(ahead > 50);
        QVERIFY(is < 1.1 * was);
        QVERIFY(own.byOwnSide > 100 && own.byOwnSide < 300);
    }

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
