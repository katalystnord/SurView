// Scans that are kept in the file's own bits, on disk where they are large, and measured
// block by block where memory is short. Whatever is done to save memory, the answer is the
// one the whole volumes give.
//
// NEGATIVE CHECKS (2026-12-26), each turned a case here red: no room around a block for the
// spline, for what is searched, or for where the points went; answers or places left in the
// block's own voxels; the mask left out or taken from another place; the expected error looked
// up in another place; never in blocks; the second lot of a file's pages written over the first;
// 16 bits kept in 8; nothing ever on disk; a part cut from the corner whatever was asked.
// Not caught: the room for a cube that is stretched or turned, which the room for the search
// covers here; a stop looked at only between blocks.

#include "core/VolumeBlocks.h"
#include "core/VolumePair.h"

#include "volume_scans.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr std::array<int, 3> kSize{96, 70, 62};

VolumeSettings settings()
{
    VolumeSettings s;
    s.subsetRadius = 7;
    s.step = 8;
    s.strainRadius = 20;
    return s;
}

// Turned about z by `degrees`, stretched a little along x, and moved.
std::function<Place(Place)> back(double degrees, Place shift)
{
    const double a = degrees * M_PI / 180;
    const cv::Matx33d f = cv::Matx33d(std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1)
                          * cv::Matx33d(1.02, 0.01, 0, 0, 1, 0, 0, 0, 0.99);
    const cv::Matx33d inverse = f.inv();
    return [inverse, shift](Place q) {
        const cv::Vec3d middle(48, 35, 31);
        const cv::Vec3d p = inverse * (cv::Vec3d(q[0] - shift[0], q[1] - shift[1], q[2] - shift[2]) - middle) + middle;
        return Place{p[0], p[1], p[2]};
    };
}

struct Off { double most = 0; int points = 0, other = 0; };
// How far the two fields are apart, in every number a point carries.
Off apart(const VolumeResult &a, const VolumeResult &b)
{
    Off off;
    for (int i = 0; i < a.points.size(); i++) {
        const VolumePoint &p = a.points.at(i), &q = b.points.at(i);
        if (p.solved != q.solved || p.outside != q.outside || p.strainFitted != q.strainFitted || p.x != q.x) {
            off.other++;
            continue;
        }
        if (!p.solved)
            continue;
        off.points++;
        for (const auto &[one, two] : {std::pair{p.u, q.u}, {p.v, q.v}, {p.w, q.w}, {p.zncc, q.zncc}, {p.noise, q.noise},
                                       {p.error, q.error}, {p.share, q.share}, {p.strain[0], q.strain[0]}, {p.strain[3], q.strain[3]}})
            off.most = std::max(off.most, std::abs(double(one) - double(two)));
    }
    return off;
}

} // namespace

class TestVolumeBlocks : public QObject
{
    Q_OBJECT
private slots:
    void block_by_block_gives_the_answer_of_the_whole()
    {
        const SimulatedMaterial material;
        const Volume a = scan(material, kSize, back(0, {0, 0, 0}), 5, 1);
        // moved further than a cube reaches, and turned
        const Volume b = scan(material, kSize, back(4, {11.3, -6.4, 3.7}), 5, 2);
        VolumeSettings s = settings();
        s.memory = 1ll << 40;
        const VolumeResult whole = measureVolume(a, b, s);
        QVERIFY(!whole.inBlocks && !volumeReport(whole).contains("block by block"));
        for (qint64 part : {2, 5, 1000000}) {       // the last takes one cube at a time
            s.memory = std::max<qint64>(1, volumeWhole(a.record(), b.record()) / part);
            s.step = part > 100 ? 16 : 8;
            VolumeResult compared = whole;
            if (part > 100) {
                VolumeSettings t = s;
                t.memory = 0;
                compared = measureVolume(a, b, t);
            }
            const VolumeResult r = measureVolume(a, b, s);
            QVERIFY(r.inBlocks && volumeReport(r).contains("block by block"));
            const Off off = apart(compared, r);
            const QString said = QStringLiteral("a part in %1: %2 points, %3 found otherwise, %4 apart at most")
                                     .arg(part).arg(off.points).arg(off.other).arg(off.most);
            qInfo() << said;
            QVERIFY2(off.other == 0 && off.points > (part > 100 ? 20 : 200) && off.most < 2e-3, qPrintable(said));
        }
    }

    void a_block_holds_all_that_a_cube_can_reach_from_where_it_starts()
    {
        // moved by 45, looked for from up to 7 beside that, which is as far as is searched
        const SimulatedMaterial material;
        const std::array<int, 3> size{150, 60, 60};
        const Volume a = scan(material, size), b = scan(material, size, [](Place p) { return Place{p[0] - 45, p[1], p[2]}; });
        for (const auto &[off, across] : {std::pair{7.f, 0.f}, {-7.f, 0.f}, {0.f, 7.f}, {0.f, -7.f}}) {
            std::vector<opencorr::POI3D> whole;
            for (int x : {40, 60})
                whole.emplace_back(x, 30, 30);
            for (opencorr::POI3D &p : whole) {
                p.clear();
                p.deformation.u = 45 + off;
                p.deformation.v = across;
            }
            std::vector<opencorr::POI3D> parts = whole;
            VolumeSolver one(a, b, nullptr, 8, 4, 1ll << 40), other(a, b, nullptr, 8, 4, 1);
            QVERIFY(!one.inBlocks() && other.inBlocks());
            one.compute(whole, true, {}, {}, nullptr);
            other.compute(parts, true, {}, {}, nullptr);
            for (size_t i = 0; i < whole.size(); i++) {
                QVERIFY(std::abs(whole[i].deformation.u - 45) < 1e-3 && whole[i].result.zncc > 0.999f);
                QCOMPARE(parts[i].x, whole[i].x);
                QVERIFY2(std::abs(parts[i].deformation.u - whole[i].deformation.u) < 1e-5
                         && std::abs(parts[i].deformation.v - whole[i].deformation.v) < 1e-5,
                         qPrintable(QStringLiteral("%1, %2: %3").arg(off).arg(across).arg(parts[i].deformation.u)));
            }
        }
    }

    void a_specimen_turned_far_and_one_marked_out_are_measured_in_blocks_too()
    {
        const SimulatedMaterial material(7, 5, 9);
        const std::array<int, 3> size{96, 90, 80};
        const Volume a = scan(material, size), b = scan(material, size, back(30, {2, 1, 0}));
        VolumeSettings s = settings();
        s.subsetRadius = 12;
        s.step = 12;
        s.strainRadius = 30;
        s.memory = 1ll << 40;
        const VolumeResult whole = measureVolume(a, b, s);
        QVERIFY2(whole.turnDegrees > 25, qPrintable(volumeReport(whole)));
        s.memory = volumeWhole(a.record(), b.record()) / 2;
        const VolumeResult r = measureVolume(a, b, s);
        const Off off = apart(whole, r);
        QVERIFY2(r.inBlocks && off.other <= 2 && off.points > 60 && off.most < 5e-3,
                 qPrintable(QStringLiteral("%1 points, %2 otherwise, %3").arg(off.points).arg(off.other).arg(off.most)));

        s = settings();
        s.memory = volumeWhole(a.record(), b.record()) / 6;
        // air to one side, left out of the cubes
        const auto cut = [](Volume v, double end) {
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++)
                        v.set(x, y, z, x > end ? 0.f : v.at(x, y, z) + 3000.f);
            return v;
        };
        const Volume c = cut(scan(material, kSize), 60), d = cut(scan(material, kSize, back(0, {3, 0, 0})), 63);
        s.material.rule = VolumeMaterial::Rule::GrayValues;
        s.material.least = 1500;
        s.material.most = 1e6;
        const VolumeResult part = measureVolume(c, d, s);
        s.memory = 1ll << 40;
        const Off masked = apart(measureVolume(c, d, s), part);
        QVERIFY(part.inBlocks && part.outside > 0);
        QVERIFY2(masked.other == 0 && masked.points > 100 && masked.most < 2e-3,
                 qPrintable(QStringLiteral("%1 points, %2 otherwise, %3").arg(masked.points).arg(masked.other).arg(masked.most)));
    }

    void a_volume_is_kept_in_the_files_own_bits_and_reads_the_same()
    {
        QTemporaryDir dir;
        const auto check = [&](int type, int bytes, double low, double high) {
            const QString path = dir.filePath(QStringLiteral("v%1.tif").arg(type));
            std::vector<cv::Mat> pages;     // more than are read at a time
            for (int z = 0; z < 70; z++) {
                cv::Mat page(11, 13, type);
                for (int y = 0; y < 11; y++)
                    for (int x = 0; x < 13; x++) {
                        const double v = (x + y + z) % 7 == 0 ? low : (x + y + z) % 7 == 1 ? high : (x * 3 + y * 5 + z) % 100;
                        type == CV_8U ? void(page.at<uchar>(y, x) = uchar(v)) : type == CV_16U ? void(page.at<ushort>(y, x) = ushort(v))
                                                                                             : void(page.at<float>(y, x) = float(v));
                    }
                pages.push_back(page);
            }
            QVERIFY(cv::imwritemulti(path.toStdString(), pages));
            QString why;
            const Volume v = Volume::read({path}, &why);
            QVERIFY2(v.isValid(), qPrintable(why));
            QCOMPARE(v.record().bytesEach, bytes);
            QCOMPARE(v.record().z, 70);
            QCOMPARE(v.record().least, low);
            QCOMPARE(v.record().most, high);
            const auto part = v.floats({2, 3, 30}, {5, 4, 6});
            for (int z = 0; z < 70; z++)
                for (int y = 0; y < 11; y++)
                    for (int x = 0; x < 13; x++) {
                        const double g = (x + y + z) % 7 == 0 ? low : (x + y + z) % 7 == 1 ? high : (x * 3 + y * 5 + z) % 100;
                        QCOMPARE(v.at(x, y, z), float(g));
                        if (x >= 2 && x < 7 && y >= 3 && y < 7 && z >= 30 && z < 36)
                            QCOMPARE(part->vol_mat[z - 30][y - 3][x - 2], float(g));
                    }
        };
        check(CV_8U, 1, 0, 255);
        check(CV_16U, 2, 0, 65535);
        check(CV_32F, 4, -1.5, 1e6);
        QVERIFY(memoryLeft() > 0);

        // little memory left: on disk, and just the same
        const QString path = dir.filePath("v0.tif");
        QString why;
        const Volume plain = Volume::read({path}, &why);
        QVERIFY(!plain.onDisk());
        setMemoryLeftForTesting(4 * 13 * 11 * 70 - 1);
        Volume kept = Volume::read({path}, &why), made = Volume::of(5, 6, 700, {});
        setMemoryLeftForTesting(4 * 13 * 11 * 70);
        QVERIFY(!Volume::read({path}, &why).onDisk());
        setMemoryLeftForTesting(0);
        QVERIFY(kept.onDisk() && made.onDisk());
        QCOMPARE(made.at(4, 5, 699), 0.f);
        made.set(4, 5, 699, 2.5f);
        QCOMPARE(made.at(4, 5, 699), 2.5f);
        QCOMPARE(kept.record().sha256, plain.record().sha256);
        for (int z = 0; z < 70; z++)
            for (int y = 0; y < 11; y++)
                for (int x = 0; x < 13; x++)
                    QCOMPARE(kept.at(x, y, z), plain.at(x, y, z));
    }

    void initTestCase()
    {
        // what is kept on disk goes in the folder for caches
        QStandardPaths::setTestModeEnabled(true);
        // many small blocks: more threads would mostly wait for each other
        omp_set_num_threads(4);
    }

    void a_run_in_blocks_can_be_stopped()
    {
        const SimulatedMaterial material;
        const Volume a = scan(material, kSize);
        VolumeSettings s = settings();
        s.memory = 1;
        std::atomic<bool> stop{false};
        const VolumeResult r = measureVolume(a, a, s, [&](qint64 done, qint64, const QString &) { stop = stop || done > 40; }, &stop);
        QVERIFY(r.cancelled && r.solved < r.points.size() / 2);
    }
};

QTEST_MAIN(TestVolumeBlocks)
#include "test_volume_blocks.moc"
