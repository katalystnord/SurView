// What in a scan is the specimen, and what a run does with the rest.
//
// NEGATIVE CHECKS (2026-12-26), each turned a case here red: small pieces kept, or only the
// largest; pieces not joined along z; gaps left open; hollows left out; all the rest filled;
// a marking file of another size, or changed since, taken all the same; the upper gray value
// not heeded; the range not narrowed for a few bright voxels; no pull-back; the solver not
// told; points outside tried; the whole shift taken from the holder; noise floor, expected
// error, mean or share over the whole cube; the specimen not carried on to a later scan,
// left where it was, turned the wrong way, or carried from lost points.
// Several marks and the account of what was not measured (2026-12-27), each red as well: the mark
// not heeded, said, or written; a file that is 0 nowhere taken; voxels miscounted; gray values or
// fractions offered as marks; the usable part counted without the pull-back; each kind of
// point that was not measured left out of the account, or taken for another.
// Not caught: the search for a start not told, which the solver and the second pass make
// good; an expected error asked of too few parts, which comes out as none anyway; a voxel
// carried by another point than the nearest, since the movement here is alike everywhere.
#include "core/Project.h"
#include "core/VolumeError.h"
#include "core/VolumeExport.h"
#include "core/VolumePair.h"
#include "core/VolumeSeries.h"
#include "volume_scans.h"

#include "opencorr.h"

#include <opencv2/core.hpp>

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr std::array<int, 3> kSize{84, 62, 58};

// A column standing a little askew, with air around it and a holder, brighter, on its right.
enum Part { Air, Specimen, Holder };
Part partAt(Place p)
{
    const double face = 58 + 0.15 * (p[1] - 30) - 0.1 * (p[2] - 28);
    if (p[0] > face)
        return Holder;
    return p[0] > 14 + 0.1 * (p[1] - 30) && p[1] > 7 ? Specimen : Air;
}
const Place kWent{2.4, -1.6, 1.3}, kHolderWent{-1.7, 1.9, -2.2};
Place less(Place p, Place d) { return {p[0] - d[0], p[1] - d[1], p[2] - d[2]}; }

Volume made(bool moved, bool holder, double noise, unsigned seed)
{
    const SimulatedMaterial one(7, 6, 12), other(8, 6, 12);
    Volume v = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("made"));
    std::mt19937 random(seed);
    std::normal_distribution<double> spread(0, noise > 0 ? noise : 1);
    for (int z = 0; z < kSize[2]; z++)
        for (int y = 0; y < kSize[1]; y++)
            for (int x = 0; x < kSize[0]; x++) {
                const Place p{double(x), double(y), double(z)};
                const Place mine = moved ? less(p, kWent) : p, its = moved ? less(p, kHolderWent) : p;
                double g = 0;
                if (partAt(mine) == Specimen)
                    g = one.at(mine[0], mine[1], mine[2]) + 2000;
                else if (holder && partAt(its) == Holder)
                    g = 3 * other.at(its[0], its[1], its[2]) + 9000;
                v.set(x, y, z, float(g + (noise > 0 ? spread(random) : 0)));
            }
    return v;
}
VolumeSettings settings()
{
    VolumeSettings s;
    s.subsetRadius = 9;
    s.step = 6;
    s.strainRadius = 19;
    return s;
}
VolumeMaterial gray(double least = 1200, double most = 5500)
{
    VolumeMaterial m;
    m.rule = VolumeMaterial::Rule::GrayValues;
    m.least = least;
    m.most = most;
    return m;
}
double offBy(const VolumePoint &p, Place went = kWent)
{
    return std::max({std::abs(p.u - went[0]), std::abs(p.v - went[1]), std::abs(p.w - went[2])});
}

} // namespace

class TestVolumeMaterial : public QObject
{
    Q_OBJECT
private slots:
    void the_specimen_is_the_pieces_of_its_gray_with_their_gaps_and_what_they_enclose()
    {
        // a lopsided block of 20 x 14 x 11 with a slot 3 wide through it, a hollow of 7 across
        // that nothing leads to, a smaller piece beside it and specks of noise
        Volume v = Volume::of(44, 30, 26, QStringLiteral("block"));
        const auto block = [](int x, int y, int z) { return x >= 5 && x < 25 && y >= 6 && y < 20 && z >= 7 && z < 18; };
        // and a stick, held together along z alone
        const auto beside = [](int x, int y, int z) { return (x == 40 && y == 24 && z >= 4 && z < 22) || (x >= 33 && x < 37 && y >= 8 && y < 12 && z >= 9 && z < 17); };
        for (int z = 0; z < 26; z++)
            for (int y = 0; y < 30; y++)
                for (int x = 0; x < 44; x++) {
                    const bool slot = x >= 9 && x < 12, hollow = std::abs(x - 18) <= 3 && std::abs(y - 13) <= 3 && std::abs(z - 12) <= 3;
                    float g = (block(x, y, z) && !slot && !hollow) || beside(x, y, z) ? 100.f : 5.f;
                    if (x % 9 == 0 && y % 7 == 0 && z % 24 == 0 && g < 50)
                        g = 100.f;
                    v.set(x, y, z, x == 1 && y == 1 ? 400.f : g);
                }
        VolumeMaterial m = gray(50, 200);
        m.pores = 4;
        const MaterialMask mask = findMaterial(v, m);
        QVERIFY2(mask.isValid(), qPrintable(mask.trouble));
        int wrong = 0;
        for (int z = 0; z < 26; z++)
            for (int y = 0; y < 30; y++)
                for (int x = 0; x < 44; x++)
                    wrong += mask.at(x, y, z) != (block(x, y, z) || beside(x, y, z));
        QCOMPARE(wrong, 0);
        QCOMPARE(mask.count, qint64(20 * 14 * 11 + 4 * 4 * 8 + 18));
        QVERIFY(std::abs(mask.share() - double(mask.count) / (44 * 30 * 26)) < 1e-12);
        QVERIFY(!mask.valid->isValid(5, 12, 12) && !mask.valid->isValid(6, 12, 12) && mask.valid->isValid(7, 12, 12));

        m.pores = 1;            // the slot is now a way through, and stays out
        QVERIFY(!findMaterial(v, m).at(10, 13, 9));
        m.least = 500;
        m.most = 600;
        const MaterialMask nothing = findMaterial(v, m);
        QVERIFY(!nothing.isValid());
        QVERIFY(nothing.trouble.contains(QStringLiteral("gray values from 500 to 600")));
        QVERIFY(!findMaterial(v, {}).isValid() && findMaterial(v, {}).trouble.isEmpty());
    }

    void the_gray_value_suggested_lies_between_the_two_kinds_of_voxel()
    {
        const double limit = suggestedGrayLimit(made(false, false, 80, 1));
        QVERIFY2(limit > 400 && limit < 2300, qPrintable(QString::number(limit)));
        // a few voxels of metal, ten thousand times as bright
        Volume bright = made(false, false, 80, 1);
        for (int i = 0; i < 12; i++)
            bright.set(3 + i, 2, 2, 3e7f);
        const double still = suggestedGrayLimit(bright);
        QVERIFY2(still > 400 && still < 2300, qPrintable(QString::number(still)));
    }

    void beside_air_and_a_holder_the_specimen_is_measured_and_nothing_else_is()
    {
        const Volume a = made(false, true, 80, 1), b = made(true, true, 80, 2);
        VolumeSettings s = settings();
        const auto worst = [](const VolumeResult &r) {
            double most = 0;
            for (const VolumePoint &p : r.points)
                if (partAt({p.x, p.y, p.z}) == Specimen)
                    most = std::max(most, p.solved ? offBy(p) : 99.);
            return most;
        };
        const VolumeResult plain = measureVolume(a, b, s);
        QVERIFY(worst(plain) > 1);      // or there is nothing to put right
        QCOMPARE(plain.outside, 0);
        QCOMPARE(plain.points.first().share, 1.f);
        QVERIFY(volumeReport(plain).contains(QStringLiteral("say what the specimen is")));

        s.material = gray();
        const VolumeResult r = measureVolume(a, b, s);
        QVERIFY2(worst(r) < 0.2, qPrintable(QString::number(worst(r))));
        int outside = 0;
        double sum = 0, stated = 0;
        for (const VolumePoint &p : r.points) {
            const bool in = partAt({p.x, p.y, p.z}) == Specimen;
            outside += p.outside;
            if (!in)
                QVERIFY(p.outside == !p.solved);
            // the noise lets the found surface lie a voxel off the true one
            if (in)
                QVERIFY(!p.outside && p.solved);
            if (p.outside) {
                QVERIFY(std::isnan(volumeValue(p, VolumeChannel::Movement)) && !p.strainFitted);
                continue;
            }
            QVERIFY(p.share > 0.25f && p.share <= 1.f && p.noise > 0);
            if (p.error > 0) {
                sum += offBy(p) * offBy(p);
                stated += double(p.error) * double(p.error);
            }
        }
        QCOMPARE(r.outside, outside);
        QCOMPARE(r.tried(), r.points.size() - outside);
        QVERIFY(r.solved > 300 && r.solved == r.tried());
        // each of one point beside the holder, over its part of the cube alone
        const MaterialMask mask = findMaterial(a, s.material);
        int thin = 0, checked = 0;
        for (const VolumePoint &p : r.points) {
            thin += !p.outside && p.share < 0.27f;
            QVERIFY(p.outside || p.error > 0);      // however little of its cube is left
            if (p.outside || p.share > 0.7f || checked > 5)
                continue;
            checked++;
            int count = 0;
            for (int z = int(p.z) - 9; z <= int(p.z) + 9; z++)
                for (int y = int(p.y) - 9; y <= int(p.y) + 9; y++)
                    for (int x = int(p.x) - 9; x <= int(p.x) + 9; x++)
                        count += mask.valid->isValid(x, y, z);
            QCOMPARE(p.share, float(count / 6859.));
            const auto noise = [&](const opencorr::ValidVoxelMask3D *valid) {
                return float(volumeNoise(a, int(p.x), int(p.y), int(p.z), 9, double(p.zncc), valid));
            };
            QCOMPARE(p.noise, noise(mask.valid.get()));
            QVERIFY(p.noise != noise(nullptr));
        }
        QVERIFY(checked > 5 && thin > 0);
        // stated against found, over cubes cut down by the mask as well
        QVERIFY2(stated > 0.7 * sum && stated < 9 * sum, qPrintable(QStringLiteral("%1 %2").arg(stated).arg(sum)));
        QVERIFY(std::abs(r.materialShare - 0.46) < 0.03);
        QVERIFY(volumeReport(r).contains(QStringLiteral("%1 of the %1 points in the specimen").arg(r.solved)));
        QVERIFY(volumeReport(r).contains(QStringLiteral("gray values from 1200 to 5500")));
    }

    void a_specimen_that_went_further_than_its_holder_is_looked_for_where_it_went()
    {
        // by more than a cube reaches, while the brighter holder went the other way
        const SimulatedMaterial one(7, 6, 12), other(8, 6, 12);
        const auto at = [&](double t) {
            Volume v = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("made"));
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++) {
                        const Place mine{double(x), y - 1.6 * t, z - 12.3 * t}, its{double(x), double(y), z + 4 * t};
                        v.set(x, y, z, float(partAt(mine) == Specimen ? one.at(mine[0], mine[1], mine[2]) + 2000
                                             : partAt(its) == Holder  ? 3 * other.at(its[0], its[1], its[2]) + 9000 : 0));
                    }
            return v;
        };
        VolumeSettings s = settings();
        s.material = gray();
        s.secondPass = false;
        const VolumeResult r = measureVolume(at(0), at(1), s);
        QVERIFY2(std::abs(r.shift[2] - 12) <= 1, qPrintable(QString::number(r.shift[2])));
        int right = 0, could = 0;
        for (const VolumePoint &p : r.points) {
            if (p.outside || p.z + 12.3 + 9 + 3 > kSize[2])
                continue;
            could++;
            right += p.solved && offBy(p, {0, 1.6, 12.3}) < 0.05;
        }
        QVERIFY2(could > 100 && 10 * right > 9 * could, qPrintable(QStringLiteral("%1 of %2").arg(right).arg(could)));
    }

    void the_specimen_is_carried_to_a_later_scan_turned_as_it_is()
    {
        // known at points 12 apart, turned by a fifth of a right angle and stretched
        const cv::Matx33d f = cv::Matx33d(0.95, -0.31, 0, 0.31, 0.95, 0, 0, 0, 1) * cv::Matx33d(1.08, 0.02, 0, 0, 0.95, 0, 0.03, 0, 1);
        const cv::Vec3d middle(40, 30, 28), shift(3.1, -2.2, 1.4);
        std::vector<uint8_t> inside;
        for (int z = 0; z < kSize[2]; z++)
            for (int y = 0; y < kSize[1]; y++)
                for (int x = 0; x < kSize[0]; x++)
                    inside.push_back(partAt({double(x), double(y), double(z)}) == Specimen);
        const MaterialMask first = materialMask(inside, kSize[0], kSize[1], kSize[2]);
        std::vector<opencorr::POI3D> places, pois;
        std::vector<char> found;
        for (int z = 4; z < kSize[2]; z += 12)
            for (int y = 4; y < kSize[1]; y += 12)
                for (int x = 4; x < kSize[0]; x += 12) {
                    const cv::Vec3d p(x, y, z), to = f * (p - middle) + middle + shift;
                    opencorr::POI3D poi(x, y, z);
                    auto &d = poi.deformation;
                    d.u = float(to[0] - x); d.v = float(to[1] - y); d.w = float(to[2] - z);
                    d.ux = float(f(0, 0) - 1); d.uy = float(f(0, 1)); d.uz = float(f(0, 2));
                    d.vx = float(f(1, 0)); d.vy = float(f(1, 1) - 1); d.vz = float(f(1, 2));
                    d.wx = float(f(2, 0)); d.wy = float(f(2, 1)); d.wz = float(f(2, 2) - 1);
                    places.emplace_back(x, y, z);
                    pois.push_back(poi);
                    found.push_back(first.at(x, y, z));
                }
        VolumeSettings s = settings();
        s.step = 12;
        const VolumeRecord size = Volume::of(90, 70, 58, {}).record();
        const MaterialMask then = carriedMaterial(size, first, places, pois, found, s);
        QVERIFY(then.x == 90 && then.y == 70 && then.z == 58);
        int wrong = 0, specimen = 0;
        for (int z = 0; z < 58; z++)
            for (int y = 0; y < 70; y++)
                for (int x = 0; x < 90; x++) {
                    const cv::Vec3d p = f.inv() * (cv::Vec3d(x, y, z) - middle - shift) + middle;
                    bool in = true;     // what the first scan did not show is not asked about
                    for (int d = 0; d < 3; d++)
                        in = in && p[d] >= 0 && p[d] <= kSize[size_t(d)] - 1;
                    if (!in)
                        continue;
                    const bool is = partAt({p[0], p[1], p[2]}) == Specimen;
                    specimen += is;
                    wrong += is != then.at(x, y, z);
                }
        // to the nearest voxel, so a surface is off by half of one
        QVERIFY2(specimen > 80000 && wrong < 0.03 * specimen, qPrintable(QStringLiteral("%1 of %2").arg(wrong).arg(specimen)));
        // and with nothing found anywhere near, nothing is known to be the specimen
        QCOMPARE(carriedMaterial(size, first, places, pois, std::vector<char>(places.size(), 0), s).count, qint64(0));
        QVERIFY(!carriedMaterial(size, {}, places, pois, found, s).isValid());
    }

    void a_volume_from_another_program_can_say_what_the_specimen_is()
    {
        QTemporaryDir dir;
        const auto written = [&](const QString &name, std::array<int, 3> size, bool any) {
            const QString path = dir.filePath(name);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                return VolumeRecord();
            const int sides[3] = {size[0], size[1], size[2]};
            file.write(reinterpret_cast<const char *>(sides), sizeof sides);
            for (int z = 0; z < size[2]; z++)
                for (int y = 0; y < size[1]; y++)
                    for (int x = 0; x < size[0]; x++) {
                        const float label = any && partAt({double(x), double(y), double(z)}) == Specimen ? 3.f : 0.f;
                        file.write(reinterpret_cast<const char *>(&label), sizeof label);
                    }
            file.close();
            return Volume::read({path}, nullptr).record();
        };
        const Volume a = made(false, true, 80, 1), b = made(true, true, 80, 2);
        VolumeSettings s = settings();
        s.material.rule = VolumeMaterial::Rule::File;
        s.material.file = written(QStringLiteral("labels.bin"), kSize, true);
        const VolumeResult r = measureVolume(a, b, s);
        QVERIFY2(r.failure.isEmpty(), qPrintable(r.failure));
        for (const VolumePoint &p : r.points)
            QCOMPARE(p.outside, partAt({p.x, p.y, p.z}) != Specimen);
        QVERIFY(r.solved > 300);
        QVERIFY(volumeReport(r).contains(QStringLiteral("what labels.bin marks")));

        s.material.file = written(QStringLiteral("small.bin"), {40, 62, 58}, true);
        QVERIFY(measureVolume(a, b, s).failure.contains(QStringLiteral("small.bin is 40 x 62 x 58 voxels and the first scan 84 x 62 x 58")));
        s.material.file = written(QStringLiteral("empty.bin"), kSize, false);
        QVERIFY(measureVolume(a, b, s).failure.contains(QStringLiteral("marks nothing")));
        s.material.file.sha256[0] = s.material.file.sha256[0] == QLatin1Char('0') ? QLatin1Char('1') : QLatin1Char('0');
        QVERIFY(measureVolume(a, b, s).failure.contains(QStringLiteral("not the file it was")));
        const auto series = measureVolumeSeries(a, 1, [&](int, QString *) { return b; }, s);
        QVERIFY(series.size() == 1 && series.first().failure.contains(QStringLiteral("not the file it was")));
    }

    void of_several_marks_the_specimens_own_is_chosen()
    {
        // as programs that part a scan leave it: air 0, specimen 1, holder 2
        QTemporaryDir dir;
        const auto written = [&](const QString &name, const auto &label) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly))
                return VolumeRecord();
            const int sides[3] = {kSize[0], kSize[1], kSize[2]};
            file.write(reinterpret_cast<const char *>(sides), sizeof sides);
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++) {
                        const float v = label(x, y, z);
                        file.write(reinterpret_cast<const char *>(&v), sizeof v);
                    }
            file.close();
            return Volume::read({file.fileName()}, nullptr).record();
        };
        const auto part = [](int x, int y, int z) { return float(partAt({double(x), double(y), double(z)})); };
        const Volume a = made(false, true, 80, 1), b = made(true, true, 80, 2);
        VolumeSettings s = settings();
        s.material.rule = VolumeMaterial::Rule::File;
        s.material.file = written(QStringLiteral("parts.bin"), part);
        const MaterialMask all = findMaterial(a, s.material);
        QCOMPARE(all.marks.size(), size_t(2));
        qint64 of[3] = {};
        for (int z = 0; z < kSize[2]; z++)
            for (int y = 0; y < kSize[1]; y++)
                for (int x = 0; x < kSize[0]; x++)
                    of[int(part(x, y, z))]++;
        for (int i : {0, 1}) {
            QCOMPARE(all.marks[size_t(i)].value, i + 1);
            QCOMPARE(all.marks[size_t(i)].count, of[i + 1]);
        }
        QCOMPARE(all.count, of[1] + of[2]);
        s.material.mark = 1;
        const MaterialMask own = findMaterial(a, s.material);
        QCOMPARE(own.count, of[1]);
        QCOMPARE(own.marks.size(), size_t(2));
        qint64 clear = 0;
        for (int z = 0; z < kSize[2]; z++)
            for (int y = 0; y < kSize[1]; y++)
                for (int x = 0; x < kSize[0]; x++)
                    clear += own.valid->isValid(x, y, z);
        QCOMPARE(own.usable(), double(clear) / double(of[1]));
        QVERIFY(own.usable() > 0.7 && own.usable() < 1);

        const VolumeResult r = measureVolume(a, b, s);
        for (const VolumePoint &p : r.points) {
            QCOMPARE(p.outside, partAt({p.x, p.y, p.z}) != Specimen);
            QVERIFY(p.outside || (p.solved && offBy(p) < 0.2));
        }
        QVERIFY(volumeReport(r).contains(QStringLiteral("what parts.bin marks with 1.")));
        const QString path = dir.filePath(QStringLiteral("r.vtu"));
        QVERIFY(writeVolumeResult(path, r, {}).isEmpty());
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(qPrintable(path));
        reader->Update();
        auto *mark = reader->GetOutput()->GetFieldData()->GetArray("specimen_mark");
        QVERIFY(mark && mark->GetTuple1(0) == 1);

        s.material.mark = 7;
        QVERIFY(findMaterial(a, s.material).trouble.contains(QStringLiteral("parts.bin marks nothing with 7")));
        QCOMPARE(findMaterial(a, s.material).marks.size(), size_t(2));
        // a scan whose air was made 0 marks its specimen as well, and its gray values are no marks
        s.material.mark = 0;
        s.material.file = written(QStringLiteral("cleaned.bin"), [&](int x, int y, int z) { return part(x, y, z) == 1 ? std::round(a.at(x, y, z)) : 0.f; });
        const MaterialMask cleaned = findMaterial(a, s.material);
        QVERIFY(cleaned.count == of[1] && cleaned.marks.empty());
        s.material.file = written(QStringLiteral("shares.bin"), [&](int x, int y, int z) { return part(x, y, z) / 4; });
        QVERIFY(findMaterial(a, s.material).count == of[1] + of[2] && findMaterial(a, s.material).marks.empty());
        // the scan itself does not
        s.material.file = written(QStringLiteral("scan.bin"), [&](int x, int y, int z) { return a.at(x, y, z) + 5000; });
        QVERIFY(!findMaterial(a, s.material).isValid());
        QVERIFY(measureVolume(a, b, s).failure.contains(QStringLiteral("scan.bin is 0 nowhere, so it marks everything")));
    }

    void every_point_not_measured_is_accounted_for()
    {
        const Volume a = made(false, true, 90, 1), b = made(true, true, 90, 2);
        VolumeSettings s = settings();
        s.leaveOutChanged = false;      // or the holder's edge would do well
        s.leastCorrelation = 0.9;       // so that air, the holder's edge and the specimen's all fall short
        const auto poor = [](const VolumeResult &r) {
            int count = 0;
            for (const VolumePoint &p : r.points)
                count += !p.solved && !p.contradicted && p.zncc >= 0 && p.zncc < float(r.settings.leastCorrelation);
            return count;
        };
        const VolumeResult r = measureVolume(a, b, s);
        // each kind is there, and in another number, or one could stand for another
        const int lost = int(std::count_if(r.points.begin(), r.points.end(), [](const VolumePoint &p) { return p.zncc < 0; }));
        QVERIFY2(poor(r) > 3 && lost > 20, qPrintable(QStringLiteral("%1, %2").arg(poor(r)).arg(lost)));
        QCOMPARE(r.tooPoor, poor(r));
        QCOMPARE(r.lost(), lost);
        QCOMPARE(r.solved + r.contradicted + r.tooPoor + r.lost(), r.tried());
        QVERIFY(volumeReport(r).contains(QStringLiteral("Found nowhere: %1.").arg(lost)));
        QVERIFY(volumeReport(r).contains(QStringLiteral("correlates worse than 0.9: %1.").arg(poor(r))));
        s.material = gray();
        s.leastCorrelation = 0.5;
        const VolumeResult own = measureVolume(a, b, s);
        QCOMPARE(own.tooPoor, 0);
        QCOMPARE(own.lost(), 0);
        // a thin plate of it: near its rim little of a cube is left
        VolumeMaterial plate = gray();
        Volume thin = a;
        for (int z = 0; z < kSize[2]; z++)
            for (int y = 0; y < kSize[1]; y++)
                for (int x = 0; x < kSize[0]; x++)
                    if (z < 24 || z > 32)
                        thin.set(x, y, z, 0);
        s.material = plate;
        s.step = 4;
        const VolumeResult slim = measureVolume(thin, b, s);
        const auto under = std::count_if(slim.points.begin(), slim.points.end(), [](const VolumePoint &p) { return !p.outside && !p.solved && p.share < 0.25f; });
        QVERIFY(under > 5);
        QCOMPARE(slim.tooThin, int(under));
        QVERIFY(slim.lost() == 0 && volumeReport(slim).contains(QStringLiteral("too little of their cubes is the specimen: %1.").arg(under)));
        QVERIFY(!volumeReport(own).contains(QStringLiteral("correlates worse")) && !volumeReport(own).contains(QStringLiteral("nowhere")));
    }

    void a_grid_that_misses_the_specimen_is_said()
    {
        const Volume a = made(false, true, 0, 1);
        VolumeSettings s = settings();
        s.material = gray();
        s.box = {{10, 10, 10}, {12, 40, 40}};
        QVERIFY(measureVolume(a, a, s).failure.contains(QStringLiteral("No point of the grid lies in the specimen")));
    }

    void followed_through_a_scan_between_the_holder_is_still_left_out()
    {
        // The material turns into another, a good part of it from scan to scan, so the last scan
        // is reached through the one between, where the specimen has moved.
        const SimulatedMaterial one(7, 6, 12), then(9, 6, 12), other(8, 6, 12);
        const auto at = [&](double t) {
            Volume v = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("made"));
            std::mt19937 random(unsigned(10 + t));
            std::normal_distribution<double> spread(0, 40);
            const double turn = t * 36 * M_PI / 180;
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++) {
                        const Place mine{x - 5.4 * t, y - 1.6 * t, z + 1.3 * t}, its{x + 1.7 * t, y - 1.9 * t, z + 2.2 * t};
                        double g = 0;
                        if (partAt(mine) == Specimen)
                            g = 3000 + std::cos(turn) * (one.at(mine[0], mine[1], mine[2]) - 1000)
                                + std::sin(turn) * (then.at(mine[0], mine[1], mine[2]) - 1000);
                        else if (partAt(its) == Holder)
                            g = 3 * other.at(its[0], its[1], its[2]) + 9000;
                        v.set(x, y, z, float(g + spread(random)));
                    }
            return v;
        };
        const Volume scans[3] = {at(0), at(1), at(2)};
        VolumeSettings s = settings();
        s.material = gray();
        const auto r = measureVolumeSeries(scans[0], 2, [&](int i, QString *) { return scans[i + 1]; }, s);
        QCOMPARE(r.size(), 2);
        QVERIFY2(r.last().failure.isEmpty(), qPrintable(r.last().failure));
        int stepped = 0;
        double sum = 0, stated = 0;
        for (const VolumePoint &p : r.last().points) {
            if (p.steps != 1 || p.x < 58 - 9)       // those beside the holder
                continue;
            stepped++;
            stated += std::pow(double(p.error), 2);
            sum += std::pow(offBy(p, {10.8, 3.2, -2.6}), 2);
        }
        QVERIFY2(stepped > 20, qPrintable(QString::number(stepped)));
// The material changed, so they are off by more than noise; by what is stated, though,
        // which is along one direction and this the worst of three.
        QVERIFY2(sum / stepped < 1 && sum < 2.2 * stated, qPrintable(QStringLiteral("%1, stated %2")
                                                                         .arg(std::sqrt(sum / stepped)).arg(std::sqrt(stated / stepped))));
    }

    void the_file_and_the_project_say_what_the_specimen_was()
    {
        QTemporaryDir dir;
        const Volume a = made(false, true, 80, 1);
        VolumeSettings s = settings();
        s.step = 9;
        s.material = gray();
        const VolumeResult r = measureVolume(a, a, s);
        const auto read = [&](const VolumeResult &result) {
            const QString path = dir.filePath(QStringLiteral("r.vtu"));
            VolumeProvenance none;
            if (!writeVolumeResult(path, result, none).isEmpty())
                return vtkSmartPointer<vtkUnstructuredGrid>();
            vtkNew<vtkXMLUnstructuredGridReader> reader;
            reader->SetFileName(qPrintable(path));
            reader->Update();
            return vtkSmartPointer<vtkUnstructuredGrid>(reader->GetOutput());
        };
        auto grid = read(r);
        QVERIFY(grid);
        auto *in = grid->GetPointData()->GetArray("in_specimen"), *share = grid->GetPointData()->GetArray("cube_share");
        QVERIFY(in && share);
        for (int i = 0; i < r.points.size(); i++) {
            QCOMPARE(in->GetTuple1(i) != 0, !r.points.at(i).outside);
            QCOMPARE(float(share->GetTuple1(i)), r.points.at(i).share);
        }
        QCOMPARE(QString::fromStdString(grid->GetFieldData()->GetAbstractArray("specimen_rule")->GetVariantValue(0).ToString()),
                 QStringLiteral("gray_values"));
        QCOMPARE(grid->GetFieldData()->GetArray("specimen_gray_values")->GetVariantValue(1).ToDouble(), 5500.);
        QCOMPARE(grid->GetFieldData()->GetArray("specimen_gaps_voxels")->GetTuple1(0), 6.);
        s.material = {};
        grid = read(measureVolume(a, a, s));
        QVERIFY(!grid->GetPointData()->GetArray("in_specimen"));

        Project project;
        project.volumes.reference.record.files = QStringList{dir.filePath(QStringLiteral("a.tif"))};
        project.volumes.reference.record.x = project.volumes.reference.record.y = project.volumes.reference.record.z = 5;
        project.volumes.settings.leaveOutChanged = false;
        project.volumes.settings.ownSide = false;
        VolumeMaterial &m = project.volumes.settings.material;
        const QString path = dir.filePath(QStringLiteral("p.surview"));
        const auto version = [&] {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll())[QStringLiteral("version")].toInt() : 0;
        };
        QVERIFY(saveProject(path, project).isEmpty());
        const int before = version();
        m = gray(11.5, 47);
        m.pores = 9;
        QVERIFY(saveProject(path, project).isEmpty());
        // ⚑ An older SurView would open it and measure everything.
        QVERIFY(version() == 8 && before < 8);
        VolumeMaterial back = loadProject(path).project.volumes.settings.material;
        QVERIFY(back.rule == VolumeMaterial::Rule::GrayValues && back.least == 11.5 && back.most == 47 && back.pores == 9);
        m.rule = VolumeMaterial::Rule::File;
        m.file.files = QStringList{dir.filePath(QStringLiteral("labels.tif"))};
        m.file.sha256 = QStringLiteral("abc");
        m.file.name = QStringLiteral("labels.tif");
        QVERIFY(saveProject(path, project).isEmpty());
        const auto loaded = loadProject(path);
        back = loaded.project.volumes.settings.material;
        QVERIFY(back.rule == VolumeMaterial::Rule::File && back.file.files == m.file.files && back.file.sha256 == m.file.sha256
                && back.file.name == m.file.name);
        QCOMPARE(loaded.volumesAway.size(), 2);
        QCOMPARE(back.mark, 0);
        QCOMPARE(version(), 8);
        m.mark = 2;
        QVERIFY(saveProject(path, project).isEmpty());
        QCOMPARE(version(), 11);        // an older SurView would take every mark
        QCOMPARE(loadProject(path).project.volumes.settings.material.mark, 2);
    }

    void the_memory_stated_counts_what_marks_the_specimen()
    {
        VolumeRecord r;
        r.x = 100;
        r.y = 90;
        r.z = 80;
        VolumeSettings s;
        const qint64 plain = volumeMemory(r, r, s), series = volumeSeriesMemory(r, s);
        s.material = gray();
        QCOMPARE(volumeMemory(r, r, s) - plain, qint64(2 * 720000));
        QCOMPARE(volumeSeriesMemory(r, s) - series, qint64(4 * 720000));
    }
};

QTEST_GUILESS_MAIN(TestVolumeMaterial)
#include "test_volume_material.moc"
