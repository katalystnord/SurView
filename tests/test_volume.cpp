// Volumes read, and the movement inside a specimen measured from two of them,
// against movements known exactly.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: slices left in the
// order given; one slice taken for a volume; two components of the whole shift
// swapped; second tries for one round only; a point kept that its neighbors contradict; strain from
// points outside the radius; the linear form for the other; two shears swapped; no
// least correlation; the noise floor from all three gradients; a cell's corners out
// of order; strain arrays in a file of a run without strain; a failed write not
// noticed. For .emd files and voxels that are not cubes (2026-12-25): [n_m] taken for
// nanometers; a tilt series let through; the quantity shown ignored; one plane read for
// all; two axes swapped; places, or movements, left in voxels before strain; two voxel
// sizes not remarked on. For turns (2026-12-25): no search; a neighbor's word without its
// slope; turns made, or measured, in voxels; the cube turned the other way; its score not
// scaled by what lies under it; the window's origin forgotten; a cube believed alone.
// Not caught: following from neighbor to neighbor without slopes, since the second
// tries make it good. Not checked: axes of one file in different units.
// For wrong places at the rim (2026-12-27): one set aside that still has its say; nobody farther off asked.
// 2026-12-27, red: a file of color pages turned gray.
#include "core/TurnSearch.h"
#include "core/VolumeCorrelation.h"
#include "core/VolumeExport.h"
#include "volume_scans.h"

#include <vtkCell.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QCryptographicHash>
#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>

namespace {

cv::Matx33d turned(Place axis, double degrees)
{
    const double t = degrees * M_PI / 180, n = std::hypot(axis[0], axis[1], axis[2]);
    const double x = axis[0] / n, y = axis[1] / n, z = axis[2] / n;
    const cv::Matx33d k(0, -z, y, z, 0, -x, -y, x, 0);
    return cv::Matx33d::eye() + std::sin(t) * k + (1 - std::cos(t)) * (k * k);
}

QString fixture(const char *name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + QString::fromLatin1(name);
}

constexpr std::array<int, 3> kSize{72, 66, 60};    // no two sides alike

// A stretch, a turn and a shift, about the middle: every term lopsided.
struct Motion
{
    double f[3][3] = {{1.012, -0.071, 0.004}, {0.067, 0.994, -0.049}, {-0.006, 0.053, 1.005}};
    Place shift{2.3, -1.4, 0.6};
    Place middle{36, 33, 30};

    Place to(Place p) const
    {
        Place q;
        for (int i = 0; i < 3; i++) {
            q[size_t(i)] = middle[size_t(i)] + shift[size_t(i)];
            for (int j = 0; j < 3; j++)
                q[size_t(i)] += f[i][j] * (p[size_t(j)] - middle[size_t(j)]);
        }
        return q;
    }
    Place from(Place q) const
    {
        const cv::Matx33d inverse = cv::Matx33d(&f[0][0]).inv();
        const cv::Vec3d p = inverse * cv::Vec3d(q[0] - middle[0] - shift[0], q[1] - middle[1] - shift[1],
                                                q[2] - middle[2] - shift[2]);
        return {p[0] + middle[0], p[1] + middle[1], p[2] + middle[2]};
    }
};

VolumeSettings settings()
{
    VolumeSettings s;
    s.subsetRadius = 8;
    s.step = 7;
    s.strainRadius = 22;
    return s;
}

double worst(const VolumeResult &r, const std::function<Place(Place)> &to)
{
    double most = 0;
    for (const VolumePoint &p : r.points) {
        if (!p.solved)
            continue;
        const Place q = to({p.x, p.y, p.z});
        most = std::max({most, std::abs(p.x + p.u - q[0]), std::abs(p.y + p.v - q[1]), std::abs(p.z + p.w - q[2])});
    }
    return most;
}

} // namespace

class TestVolume : public QObject
{
    Q_OBJECT

private slots:
    // The scan published with NIST's printed bars is such a file: its rows are to be shown from the bottom up.
    void a_file_that_asks_to_be_shown_turned_is_read_as_stored_data()
    {
        QTest::addColumn<int>("turned");
        QTest::addColumn<int>("bits");
        for (int turned = 1; turned <= 8; turned++)
            for (int bits : {8, 16, 32})
                QTest::addRow("orientation %d, %d-bit", turned, bits) << turned << bits;
    }
    void a_file_that_asks_to_be_shown_turned_is_read_as_stored()
    {
        QFETCH(int, turned);
        QFETCH(int, bits);
        QByteArray file("II*\0", 4);
        const auto put = [&](quint32 v, int bytes) {
            for (int i = 0; i < bytes; i++)
                file += char(v >> (8 * i));
        };
        const auto value = [](int x, int y, int z) { return 40 * z + 10 * y + x; };
        put(8 + 3 * 45 * quint32(bits / 8) + 1, 4);     // odd sizes want a byte between
        for (int z = 0; z < 3; z++)
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 9; x++) {
                    const float v = float(value(x, y, z));
                    quint32 raw = quint32(value(x, y, z));
                    if (bits == 32)
                        memcpy(&raw, &v, 4);
                    put(raw, bits / 8);
                }
        put(0, 1);
        for (int z = 0; z < 3; z++) {
            const std::vector<std::array<quint32, 3>> tags{{256, 4, 9}, {257, 4, 5}, {258, 3, quint32(bits)}, {259, 3, 1}, {262, 3, 1},
                {273, 4, 8 + quint32(z) * 45 * quint32(bits / 8)}, {274, 3, quint32(turned)}, {277, 3, 1}, {278, 4, 5}, {279, 4, 45 * quint32(bits / 8)}, {339, 3, bits == 32 ? 3u : 1u}};
            put(quint32(tags.size()), 2);
            for (const auto &[tag, kind, v] : tags) {
                put(tag, 2);
                put(kind, 2);
                put(1, 4);
                put(v, 4);
            }
            put(z < 2 ? quint32(file.size()) + 4 : 0, 4);
        }
        QTemporaryDir dir;
        const QString path = dir.filePath("t.tif");
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write(file) == file.size());
        out.close();
        QString why;
        const Volume volume = Volume::read({path}, &why);
        QVERIFY2(volume.isValid(), qPrintable(why));
        QVERIFY2(volume.record().x == 9 && volume.record().y == 5 && volume.record().z == 3, qPrintable(volume.record().describe()));
        for (int z = 0; z < 3; z++)
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 9; x++)
                    QCOMPARE(volume.at(x, y, z), float(value(x, y, z)));
    }

    void a_folder_of_slices_is_one_volume_in_the_order_of_their_numbers()
    {
        QTemporaryDir dir;
        QStringList files;
        for (int z = 0; z < 12; z++) {
            cv::Mat slice(5, 9, CV_16U);
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 9; x++)
                    slice.at<ushort>(y, x) = ushort(1000 * z + 100 * y + x);
            files << dir.filePath(QStringLiteral("s_%1.tif").arg(z + 1));
            QVERIFY(cv::imwrite(files.last().toStdString(), slice));
        }
        std::sort(files.begin(), files.end());      // as a computer sorts: 1, 10, 11, 12, 2
        QString why;
        const Volume volume = Volume::read(files, &why);
        QVERIFY2(volume.isValid(), qPrintable(why));
        QCOMPARE(volume.record().x, 9);
        QCOMPARE(volume.record().y, 5);
        QCOMPARE(volume.record().z, 12);
        QCOMPARE(volume.at(7, 3, 10), 10307.f);
        QCOMPARE(volume.record().valueType, QStringLiteral("16-bit"));
        QCOMPARE(volume.record().most, 11408.0);
        QCOMPARE(volume.record().files.at(1), dir.filePath(QStringLiteral("s_2.tif")));
        QCOMPARE(volume.record().sha256.size(), 64);
        QCOMPARE(volume.record().name, QStringLiteral("s_1.tif to s_12.tif"));
        QCOMPARE(Volume::read({files.at(0), files.at(1)}, nullptr).record().z, 2);     // the fewest there can be
    }

    void one_file_of_many_pages_is_the_same_volume()
    {
        QTemporaryDir dir;
        std::vector<cv::Mat> pages;
        for (int z = 0; z < 3; z++) {
            pages.emplace_back(5, 9, CV_16U);
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 9; x++)
                    pages.back().at<ushort>(y, x) = ushort(1000 * z + 100 * y + x);
        }
        const QString path = dir.filePath("v.tif");
        QVERIFY(cv::imwritemulti(path.toStdString(), pages));
        const Volume volume = Volume::read({path}, nullptr);
        QCOMPARE(volume.record().z, 3);
        QCOMPARE(volume.record().name, QStringLiteral("v.tif"));
        QCOMPARE(volume.at(7, 3, 2), 2307.f);
        QCOMPARE(volume.record().valueType, QStringLiteral("16-bit"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(volume.record().sha256, QString::fromLatin1(
                     QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex()));
    }

    // As a folder of them is, and not turned gray by weights nobody chose.
    void a_file_of_color_pages_is_refused()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("c.tif"));
        QVERIFY(cv::imwritemulti(path.toStdString(), std::vector<cv::Mat>(3, cv::Mat(5, 9, CV_8UC3, cv::Scalar(10, 200, 90)))));
        QString why;
        QVERIFY(!Volume::read({path}, &why).isValid());
        QVERIFY2(why.contains(QStringLiteral("in color")), qPrintable(why));
    }

    void what_is_not_a_volume_is_refused_in_words()
    {
        QTemporaryDir dir;
        const auto write = [&](const char *name, cv::Mat m) {
            const QString path = dir.filePath(QString::fromLatin1(name));
            cv::imwrite(path.toStdString(), m);
            return path;
        };
        const QString a = write("a1.tif", cv::Mat(5, 9, CV_8U, cv::Scalar(3)));
        const QString b = write("a2.tif", cv::Mat(5, 8, CV_8U, cv::Scalar(3)));
        const QString deep = write("a3.tif", cv::Mat(5, 9, CV_16U, cv::Scalar(3)));
        cv::Mat hole(5, 9, CV_32F, cv::Scalar(3));
        const QString whole = write("a5.tif", hole);
        hole.at<float>(4, 8) = std::nanf("");
        const QString holed = write("a6.tif", hole);
        const QString text = dir.filePath("a4.tif");
        QFile file(text);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a picture");
        file.close();
        const std::pair<QStringList, QString> cases[] = {
            {{}, "No file"}, {{a}, "one slice only"}, {{a, b}, "same size"}, {{whole, holed}, "not numbers"}, {{a, deep}, "same size"},
            {{a, text}, "could not be read"}, {{text}, "could not be read"}, {{dir.filePath("gone.tif")}, "not there"}};
        for (const auto &[files, expected] : cases) {
            QString why;
            QVERIFY(!Volume::read(files, &why).isValid());
            QVERIFY2(why.contains(expected), qPrintable(why));
        }
    }

    void a_volume_from_tomviz_keeps_its_axes_and_its_voxel_size()
    {
        QString why;
        const Volume volume = Volume::read({fixture("volume_mm.emd")}, &why);
        QVERIFY2(volume.isValid(), qPrintable(why));
        const VolumeRecord &r = volume.record();
        QCOMPARE(r.x, 4);
        QCOMPARE(r.y, 5);
        QCOMPARE(r.z, 6);
        // the value says where it is: hundreds for x, tens for y, ones for z
        QCOMPARE(volume.at(3, 1, 2), 312.f);
        QCOMPARE(volume.at(0, 4, 5), 45.f);
        QCOMPARE(r.most, 345.0);
        QCOMPARE(r.valueType, QStringLiteral("32-bit float"));
        QVERIFY(std::abs(r.voxelMm - 0.02) < 1e-8);
        QVERIFY(r.cubes());
        QCOMPARE(r.sha256.size(), 64);
        QVERIFY2(r.describe().contains(QStringLiteral("0.02 mm")), qPrintable(r.describe()));
    }

    void voxels_that_are_not_cubes_are_read_as_such()
    {
        const Volume volume = Volume::read({fixture("volume_flat_um.emd")}, nullptr);
        const VolumeRecord &r = volume.record();
        QCOMPARE(volume.at(3, 1, 2), 312.f);
        QCOMPARE(r.valueType, QStringLiteral("16-bit"));
        QVERIFY(std::abs(r.voxelMm - 0.003) < 1e-9);
        QCOMPARE(r.voxelShape[1], 1.0);
        QCOMPARE(r.voxelShape[2], 2.5);
        QVERIFY(!r.cubes());
        QVERIFY2(r.describe().contains(QStringLiteral("0.003 x 0.003 x 0.0075 mm")), qPrintable(r.describe()));
    }

    // ⚑ tomviz writes [n_m] where nobody told it the unit. Taken for nanometers it is
    // a scale that is wrong by any amount and looks like one that was given.
    void a_unit_tomviz_did_not_know_gives_no_size()
    {
        const Volume volume = Volume::read({fixture("volume_no_units.emd")}, nullptr);
        QCOMPARE(volume.at(3, 1, 2), 156.f);      // half, to fit in 8 bits
        QCOMPARE(volume.record().voxelMm, 0.0);
        QVERIFY(volume.record().cubes());
        QVERIFY2(volume.record().describe().contains(QStringLiteral("does not say how large")),
                 qPrintable(volume.record().describe()));
    }

    void of_several_quantities_the_one_tomviz_was_showing_is_read()
    {
        const Volume volume = Volume::read({fixture("volume_two_scalars.emd")}, nullptr);
        QCOMPARE(volume.at(3, 1, 2), 312.f);
        QCOMPARE(volume.record().valueType, QStringLiteral("64-bit float"));
        QVERIFY(volume.record().name.contains(QStringLiteral("Filtered")));
    }

    void a_tilt_series_is_not_taken_for_a_volume()
    {
        QString why;
        QVERIFY(!Volume::read({fixture("volume_tilt_series.emd")}, &why).isValid());
        QVERIFY2(why.contains(QStringLiteral("tilt series")), qPrintable(why));
        QVERIFY(why.contains(QStringLiteral("econstruct")));
    }

    void an_emd_file_that_is_damaged_or_holds_no_volume_is_refused_in_words()
    {
        QTemporaryDir dir;
        QFile whole(fixture("volume_mm.emd"));
        QVERIFY(whole.open(QIODevice::ReadOnly));
        const QByteArray bytes = whole.readAll();
        const auto write = [&](const char *name, const QByteArray &content) {
            const QString path = dir.filePath(QString::fromLatin1(name));
            QFile file(path);
            if (file.open(QIODevice::WriteOnly))
                file.write(content);
            return path;
        };
        QString why;
        for (const QString &path : {write("short.emd", bytes.left(bytes.size() / 2)), write("text.emd", "no such thing")}) {
            why.clear();
            QVERIFY(!Volume::read({path}, &why).isValid());
            QVERIFY2(why.contains(QStringLiteral("could not be read")), qPrintable(why));
        }
        QVERIFY(!Volume::read({fixture("volume_mm.emd"), fixture("volume_no_units.emd")}, &why).isValid());
        QVERIFY2(why.contains(QStringLiteral("one at a time")), qPrintable(why));
    }

    // Turned about y and stretched along z, in a scan whose slices lie twice as far
    // apart as its rows. Counted in voxels, the turn alone reads as strain.
    void strain_in_voxels_that_are_not_cubes_is_the_materials_own()
    {
        const SimulatedMaterial material;
        const double turn = 0.05, stretch = 1.01, flat = 2.0;
        const std::array<int, 3> size{72, 60, 60};
        const auto place = [&](Place p) { return Place{p[0], p[1], p[2] * flat}; };
        // the scan of the unmoved specimen samples it at x, y, 2z
        Volume before = scan(material, size, place);
        Volume after = scan(material, size, [&](Place p) {
            const double x = p[0] - 36, z = p[2] * flat - 60;
            return Place{36 + std::cos(turn) * x - std::sin(turn) * z, p[1],
                         60 + (std::sin(turn) * x + std::cos(turn) * z) / stretch};
        });
        before.setVoxel(0.01, {1, 1, flat});
        after.setVoxel(0.01, {1, 1, flat});
        VolumeSettings s = settings();
        s.strainRadius = 30;
        const VolumeResult r = measureVolume(before, after, s);
        QVERIFY2(r.strainFitted > 50, qPrintable(volumeReport(r)));
        double most = 0;
        for (const VolumePoint &p : r.points) {
            if (!p.strainFitted)
                continue;
            const double stated[6] = {0, 0, 0.5 * (stretch * stretch - 1), 0, 0, 0};
            for (int i = 0; i < 6; i++)
                most = std::max(most, std::abs(p.strain[size_t(i)] - stated[i]));
        }
        QVERIFY2(most < 0.002, qPrintable(QString::number(most)));
        QVERIFY(volumeReport(r).contains(QStringLiteral("not cubes")));
        // a movement of one voxel along z is as far as two along x
        VolumePoint one;
        one.solved = true;
        one.w = 1;
        QCOMPARE(volumeValue(one, VolumeChannel::Movement, {}, {1, 1, flat}), flat);
    }

    // No cube is recognized where it is looked for only as it stood.
    void a_specimen_put_back_far_turned_is_found_and_its_turn_is_said()
    {
        const SimulatedMaterial material(7, 4.5, 7);
        const Place axis{0.26, -0.33, 0.907};       // along no axis of the scan
        const cv::Matx33d turn = turned(axis, 30);
        const Volume before = scan(material, {96, 90, 84}), after = scan(material, {96, 90, 84}, [&](Place p) {
            const cv::Vec3d q = turn.t() * cv::Vec3d(p[0] - 50.5, p[1] - 43, p[2] - 44);
            return Place{q[0] + 48, q[1] + 45, q[2] + 42};
        });
        VolumeSettings s = settings();
        s.subsetRadius = 12;
        s.step = 11;
        s.strainRadius = 30;
        const VolumeResult r = measureVolume(before, after, s);
        int there = 0, right = 0;
        for (const VolumePoint &p : r.points) {
            const cv::Vec3d q = turn * cv::Vec3d(p.x - 48, p.y - 45, p.z - 42) + cv::Vec3d(50.5, 43, 44);
            const double m = s.subsetRadius * 1.4 + 3;
            if (!(q[0] > m && q[1] > m && q[2] > m && q[0] < 95 - m && q[1] < 89 - m && q[2] < 83 - m))
                continue;
            there++;
            right += p.solved && std::hypot(p.x + p.u - q[0], p.y + p.v - q[1], p.z + p.w - q[2]) < 0.05;
        }
        QVERIFY(there > 30);
        QVERIFY2(right > 0.95 * there, qPrintable(QStringLiteral("%1 of %2; %3").arg(right).arg(there).arg(volumeReport(r))));
        QVERIFY2(std::abs(r.turnDegrees - 30) < 0.5, qPrintable(QString::number(r.turnDegrees)));
        QVERIFY2(volumeReport(r).contains(QStringLiteral("turned by about 30")), qPrintable(volumeReport(r)));
        for (const VolumePoint &p : r.points)
            if (p.strainFitted)
                for (float e : p.strain)
                    QVERIFY(std::abs(e) < 0.005);

        s.secondPass = false;
        QVERIFY(measureVolume(before, after, s).solved < 0.2 * there);
    }

    void a_turn_is_told_from_a_stretch_and_on_the_materials_own_scale()
    {
        const cv::Matx33d turn = turned({1, 0, 0}, 20), stretch = cv::Matx33d::diag({1.1, 0.97, 1.02});
        const cv::Matx33d f = turn * stretch;
        const std::array<double, 3> shape{1, 1, 2.5};
        std::array<std::array<double, 3>, 3> slope;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                slope[size_t(i)][size_t(j)] = f(i, j) * shape[size_t(j)] / shape[size_t(i)] - (i == j);
        QVERIFY(std::abs(turnOf(slope, shape) - 20) < 1e-6);
        QVERIFY(turnOf({}, shape) < 1e-6);
    }

    // Far from the volume's corner, and with stronger contrast elsewhere in sight, which
    // an unscaled correlation goes for.
    void a_cube_is_found_turned_in_voxels_that_are_not_cubes()
    {
        const SimulatedMaterial material(7, 10, 16);
        const double flat = 4;
        const cv::Matx33d turn = turned({1, 0.2, 0}, 28);
        const auto make = [&](const std::function<cv::Vec3d(cv::Vec3d)> &from) {
            Volume volume = Volume::of(72, 160, 54, {});
#pragma omp parallel for
            for (int z = 0; z < 54; z++)
                for (int y = 0; y < 160; y++)
                    for (int x = 0; x < 72; x++) {
                        const cv::Vec3d q = from({double(x), double(y), z * flat});
                        const double stronger = 1 + 9 / (1 + std::exp(-(q[1] - 124)));
                        volume.set(x, y, z, float(1000 + stronger * (material.at(q[0], q[1], q[2]) - 1000)));
                    }
            return volume;
        };
        Volume before = make([](cv::Vec3d p) { return p; });
        const Volume after = make([&](cv::Vec3d p) {
            const cv::Vec3d q = turn.t() * (p - cv::Vec3d(39, 98, 28 * flat));
            return cv::Vec3d(q + cv::Vec3d(36, 100, 27 * flat));
        });
        before.setVoxel(0, {1, 1, flat});
        const auto start = findTurned(before, after, {36, 100, 27}, {}, 10, 4);
        QVERIFY(start.has_value());
        QVERIFY(std::abs(start->shift[0] - 3) < 0.05 && std::abs(start->shift[1] + 2) < 0.05
                && std::abs(start->shift[2] - 1) < 0.05);
        QVERIFY(std::abs(turnOf(start->slope, {1, 1, flat}) - 28) < 0.2);
    }

    // One cube that matches perfectly, and nothing around it that does.
    void a_cube_found_turned_is_not_believed_when_its_neighbors_disagree()
    {
        const SimulatedMaterial same(7, 4.5, 7), other(8, 4.5, 7), third(9, 4.5, 7);
        VolumeSettings s = settings();
        s.step = 13;
        const std::array<int, 3> at{36, 33, 30};     // the middle one of 27, looked for first
        s.box = {{23, 20, 17}, {49, 46, 43}};
        QCOMPARE(volumeGrid(kSize[0], kSize[1], kSize[2], s).points(), 27);
        const cv::Vec3d c(at[0], at[1], at[2]);
        const cv::Matx33d turn = turned({0.3, 1, -0.5}, 30);
        const auto make = [&](const SimulatedMaterial &around, const cv::Matx33d &back) {
            Volume volume = Volume::of(kSize[0], kSize[1], kSize[2], {});
#pragma omp parallel for
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++) {
                        const cv::Vec3d d = cv::Vec3d(x, y, z) - c, q = back * d + c;
                        volume.set(x, y, z, float(cv::norm(d) < 14.5 ? same.at(q[0], q[1], q[2]) : around.at(x, y, z)));
                    }
            return volume;
        };
        const Volume before = make(other, cv::Matx33d::eye()), after = make(third, turn.t());
        QVERIFY(findTurned(before, after, at, {}, s.subsetRadius, 4).has_value());
        const VolumeResult r = measureVolume(before, after, s);
        QCOMPARE(r.turnDegrees, 0.0);
        QCOMPARE(r.solved, 0);
    }

    void two_volumes_that_show_different_things_stay_unmeasured_whatever_turns_are_tried()
    {
        const Volume one = scan(SimulatedMaterial(7), kSize), other = scan(SimulatedMaterial(8), kSize);
        const VolumeResult r = measureVolume(one, other, settings());
        QVERIFY2(r.solved < 0.02 * double(r.points.size()), qPrintable(volumeReport(r)));
        QCOMPARE(r.turnDegrees, 0.0);
    }

    // From point to point the movement grows by more than half a radius, and
    // beside the edge the neighbors all lie to one side.
    void a_large_stretch_does_not_set_aside_the_points_at_the_edge()
    {
        const SimulatedMaterial material(7, 7, 16);
        const Volume before = scan(material, {150, 60, 56}), after = scan(material, {150, 60, 56}, [](Place p) {
            return Place{75 + (p[0] - 75) / 1.18, p[1], p[2]};
        });
        VolumeSettings s = settings();
        s.step = 25;
        s.strain = false;
        s.box = {{25, 0, 0}, {125, 59, 55}};
        const VolumeResult r = measureVolume(before, after, s);
        QCOMPARE(r.contradicted, 0);
        QCOMPARE(r.solved, int(r.points.size()));
    }

    void two_scans_whose_files_give_other_voxel_sizes_are_said_to_read_as_strain()
    {
        const SimulatedMaterial material;
        Volume before = scan(material, kSize), after = scan(material, kSize);
        before.setVoxel(0.0100, {1, 1, 1});
        after.setVoxel(0.0101, {1, 1, 1});
        QVERIFY(volumeReport(measureVolume(before, after, settings())).contains(QStringLiteral("other sizes")));
        after.setVoxel(0.0100, {1, 1, 1});
        QVERIFY(!volumeReport(measureVolume(before, after, settings())).contains(QStringLiteral("other sizes")));
    }

    void a_stretch_a_turn_and_a_shift_are_read_back_with_their_strain()
    {
        const SimulatedMaterial material;
        const Motion motion;
        const Volume before = scan(material, kSize);
        const Volume after = scan(material, kSize, [&](Place p) { return motion.from(p); });
        VolumeSettings s = settings();
        const VolumeResult r = measureVolume(before, after, s);
        QVERIFY2(r.failure.isEmpty(), qPrintable(r.failure));
        QCOMPARE(qint64(r.points.size()), r.grid.points());
        // all of them, but for those the movement carried out of the scan
        for (const VolumePoint &p : r.points) {
            const Place q = motion.to({p.x, p.y, p.z});
            if (q[0] > 11 && q[1] > 11 && q[2] > 11 && q[0] < 60 && q[1] < 54 && q[2] < 48)
                QVERIFY2(p.solved, qPrintable(QStringLiteral("%1 %2 %3: %4").arg(p.x).arg(p.y).arg(p.z).arg(p.zncc)));
        }
        QVERIFY2(worst(r, [&](Place p) { return motion.to(p); }) < 0.03,
                 qPrintable(QString::number(worst(r, [&](Place p) { return motion.to(p); }))));

        // Green-Lagrange, from the stretch and turn that were put in
        const cv::Matx33d f(&motion.f[0][0]);
        const cv::Matx33d e = 0.5 * (f.t() * f - cv::Matx33d::eye());
        const double truth[6] = {e(0, 0), e(1, 1), e(2, 2), e(0, 1), e(1, 2), e(2, 0)};
        QVERIFY(r.strainFitted > 0.8 * r.solved);
        for (const VolumePoint &p : r.points)
            for (size_t i = 0; p.strainFitted && i < 6; i++)
                QVERIFY2(std::abs(p.strain[i] - truth[i]) < 5e-4,
                         qPrintable(QStringLiteral("%1: %2, not %3").arg(i).arg(p.strain[i]).arg(truth[i])));

        // and the linear form, which counts the turn as well
        s.strainMeasure = StrainMeasure::Cauchy;
        const VolumeResult linear = measureVolume(before, after, s);
        const VolumePoint &p = linear.points.at(linear.index(3, 3, 2));
        QVERIFY(p.strainFitted);
        QVERIFY(std::abs(p.strain[3] - 0.5 * (motion.f[0][1] + motion.f[1][0])) < 5e-4);
        QVERIFY(std::abs(p.strain[1] - (motion.f[1][1] - 1)) < 5e-4);
    }

    void a_specimen_put_back_somewhere_else_is_still_found()
    {
        // twice as far as a subset reaches, in a volume of another size
        const SimulatedMaterial material;
        const Place shift{17.4, -14.7, 12.2};
        const Volume before = scan(material, kSize);
        const Volume after = scan(material, {90, 80, 84},
                                  [&](Place p) { return Place{p[0] - shift[0], p[1] - shift[1], p[2] - shift[2]}; });
        const VolumeResult r = measureVolume(before, after, settings());
        QCOMPARE(r.shift, (std::array<int, 3>{17, -15, 12}));
        QVERIFY2(r.solved > 0.5 * r.points.size(), qPrintable(volumeReport(r)));
        QVERIFY(worst(r, [&](Place p) { return Place{p[0] + shift[0], p[1] + shift[1], p[2] + shift[2]}; }) < 0.03);
    }

    // Where the turn carried the right place out of the scan, a wrong one is found now and then, and at the rim
    // there are few neighbors to say so, some of them as wrong. Nine such points in twelve materials, 14 to 23
    // voxels off, were given out as measured until 2026-12-27; in these there were two, four and two.
    void at_the_rim_wrong_places_do_not_vouch_for_each_other()
    {
        const std::array<int, 3> size{190, 180, 40};
        const double c = std::cos(0.14), s = std::sin(0.14);
        for (unsigned seed : {3u, 6u, 10u}) {
            const SimulatedMaterial material(seed);
            const Volume before = scan(material, size);
            const Volume after = scan(material, size, [&](Place p) {
                const double x = p[0] - 95, y = p[1] - 90;
                return Place{95 + c * x + s * y, 90 - s * x + c * y, p[2]};
            });
            VolumeSettings set = settings();
            set.strain = false;
            const VolumeResult r = measureVolume(before, after, set);
            const double off = worst(r, [&](Place p) {
                const double x = p[0] - 95, y = p[1] - 90;
                return Place{95 + c * x - s * y, 90 + s * x + c * y, p[2]};
            });
            QVERIFY2(off < 0.05, qPrintable(QStringLiteral("material %1: %2").arg(seed).arg(off)));
            QCOMPARE(r.solved, 1575);       // and no right one was lost
        }
    }

    void ground_the_first_try_cannot_reach_is_measured_from_its_neighbors()
    {
        // turned eight degrees about z: the far corners move more than a subset
        const SimulatedMaterial material;
        const std::array<int, 3> size{190, 180, 40};
        const double c = std::cos(0.14), s = std::sin(0.14);
        const Volume before = scan(material, size);
        const Volume after = scan(material, size, [&](Place p) {
            const double x = p[0] - 95, y = p[1] - 90;
            return Place{95 + c * x + s * y, 90 - s * x + c * y, p[2]};
        });
        VolumeSettings set = settings();
        set.strain = false;
        set.step = 7;
        set.secondPass = false;
        const VolumeResult once = measureVolume(before, after, set);
        set.secondPass = true;
        const VolumeResult again = measureVolume(before, after, set);
        QCOMPARE(once.recovered, 0);
        QVERIFY2(again.solved > once.solved + 20,
                 qPrintable(QStringLiteral("%1 then %2").arg(once.solved).arg(again.solved)));
        QVERIFY(again.recovered >= again.solved - once.solved);
        // Round after round: every point the turn left inside the scan.
        int missed = 0;
        for (const VolumePoint &p : again.points) {
            const double x = p.x - 95, y = p.y - 90;
            const double u = 95 + c * x - s * y, v = 90 + s * x + c * y;
            missed += !p.solved && u > 12 && v > 12 && u < 177 && v < 167;
        }
        QCOMPARE(missed, 0);
        const double off = worst(again, [&](Place p) {
            const double x = p[0] - 95, y = p[1] - 90;
            return Place{95 + c * x - s * y, 90 + s * x + c * y, p[2]};
        });
        QVERIFY2(off < 0.05, qPrintable(QString::number(off)));
        // Two that the turn carried out of the scan were found again elsewhere in it,
        // one of them at a correlation of 0.83. Their neighbors know better.
        QCOMPARE(again.contradicted, 2);
        QVERIFY(volumeReport(again).contains(QStringLiteral("their neighbors went: 2.")));
    }

    void noise_and_air_are_not_taken_for_movement()
    {
        // half the volume is empty but for the scanner's noise
        const SimulatedMaterial material;
        const auto half = [&](unsigned seed) {
            Volume v = scan(material, kSize, [](Place p) { return p; }, 40, seed);
            const Volume air = scan(SimulatedMaterial(1, 1e6, 1e6), kSize, [](Place p) { return p; }, 40, seed + 5);
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < 34; x++)
                        v.set(x, y, z, air.at(x, y, z));
            return v;
        };
        VolumeSettings s = settings();
        const VolumeResult r = measureVolume(half(1), half(2), s);
        int air = 0, inside = 0;
        for (const VolumePoint &p : r.points) {
            if (p.x < 34 - 8) {
                air++;
                QVERIFY2(!p.solved, qPrintable(QStringLiteral("%1 %2 %3: %4").arg(p.x).arg(p.y).arg(p.z).arg(p.zncc)));
                QVERIFY(std::isnan(volumeValue(p, VolumeChannel::Movement)));
                QVERIFY(!p.strainFitted);
            } else if (p.x > 34 + 8) {
                inside++;
                QVERIFY(p.solved);
            }
        }
        QVERIFY(air > 50 && inside > 50);
    }

    void the_noise_floor_is_the_spread_there_is()
    {
        const SimulatedMaterial material;
        VolumeSettings s = settings();
        s.strain = false;
        const VolumeResult r = measureVolume(scan(material, kSize, [](Place p) { return p; }, 60, 1),
                                             scan(material, kSize, [](Place p) { return p; }, 60, 2), s);
        double squares = 0, stated = 0;
        for (const VolumePoint &p : r.points) {
            QVERIFY(p.solved && p.noise > 0);
            squares += (p.u * p.u + p.v * p.v + p.w * p.w) / 3.0;
            stated += p.noise;
        }
        const double spread = std::sqrt(squares / r.points.size());
        stated /= r.points.size();
        qInfo("spread %.4f, stated %.4f", spread, stated);
        QVERIFY(stated > 0.6 * spread && stated < 1.7 * spread);
    }

    // Worked out by hand: a slope of 2, 4 and 6 along the three directions; the
    // weakest one adds 4 at each of the 27 voxels.
    void the_noise_floor_takes_the_weakest_direction_and_stops_at_the_sides()
    {
        Volume v = Volume::of(9, 10, 11, QStringLiteral("slopes"));
        for (int z = 0; z < 11; z++)
            for (int y = 0; y < 10; y++)
                for (int x = 0; x < 9; x++)
                    v.set(x, y, z, float(2 * x + 4 * y + 6 * z));
        // over a cube of 3 a side, each direction's own variance is 2/3 of its slope squared
        const double variance = (4.0 + 16.0 + 36.0) * 2.0 / 3.0;
        const double expected = std::sqrt(2.0 * (1.0 - 0.9) * variance / (27 * 4.0));
        const double got = volumeNoise(v, 4, 5, 5, 1, 0.9);
        QVERIFY2(std::abs(got - expected) < 1e-6, qPrintable(QStringLiteral("%1, not %2").arg(got).arg(expected)));
        // the cube and the one voxel more its gradient takes have to fit
        for (const std::array<int, 3> &in : {std::array<int, 3>{2, 5, 5}, {6, 5, 5}, {4, 2, 5}, {4, 7, 5}, {4, 5, 2}, {4, 5, 8}})
            QVERIFY(volumeNoise(v, in[0], in[1], in[2], 1, 0.9) > 0);
        for (const std::array<int, 3> &out : {std::array<int, 3>{1, 5, 5}, {7, 5, 5}, {4, 1, 5}, {4, 8, 5}, {4, 5, 1}, {4, 5, 9}})
            QCOMPARE(volumeNoise(v, out[0], out[1], out[2], 1, 0.9), -1.0);
        QCOMPARE(volumeNoise(v, 4, 5, 5, 1, 0.0), -1.0);
        // two cubes alike to the last digit a float holds are no perfect measurement
        QVERIFY(volumeNoise(v, 4, 5, 5, 2, 1.0) > 0);
    }

    void the_memory_stated_counts_both_volumes_and_what_is_made_of_them()
    {
        VolumeRecord a, b;
        a.x = 10; a.y = 20; a.z = 30;
        b.x = 7; b.y = 11; b.z = 13;
        // the volumes in the file's own bits, and in floats with a spline of the second
        QCOMPARE(volumeMemory(a, b), qint64(4 * 6000 + 4 * 1001 + 4 * 6000 + 8 * 1001) + 3 * 6000);
        a.bytesEach = 1;
        b.bytesEach = 2;
        QCOMPARE(volumeMemory(a, b), qint64(6000 + 2 * 1001 + 4 * 6000 + 8 * 1001) + 3 * 6000);
        VolumeSettings little;
        little.leaveOutChanged = false;     // the 3 bytes were for that
        little.memory = 5000;
        // what lies on one side of a crack takes two
        QCOMPARE(volumeMemory(a, b, little), qint64(6000 + 2 * 1001 + 5000) + 2 * 6000);
        little.ownSide = false;
        QCOMPARE(volumeMemory(a, b, little), qint64(6000 + 2 * 1001 + 5000));
    }

    void strain_is_fitted_only_where_enough_points_are_near()
    {
        const SimulatedMaterial material;
        const Volume v = scan(material, kSize);
        VolumeSettings s = settings();
        s.strainRadius = 7.5;       // the point and its six neighbors: too few
        const VolumeResult r = measureVolume(v, v, s);
        QVERIFY(r.solved > 0);
        QCOMPARE(r.strainFitted, 0);
        QVERIFY(std::isnan(volumeValue(r.points.at(r.index(2, 2, 2)), VolumeChannel::Exx)));
    }

    void the_box_says_where_and_a_subset_never_leaves_the_volume()
    {
        VolumeSettings s = settings();
        s.box = {{20, 0, 31}, {40, 65, 59}};
        const VolumeGrid grid = volumeGrid(kSize[0], kSize[1], kSize[2], s);
        QVERIFY(grid.isValid());
        QCOMPARE(grid.first, (std::array<int, 3>{20, 10, 31}));
        QCOMPARE(grid.count, (std::array<int, 3>{3, 7, 3}));     // to 40, 55 and 49
        const VolumeResult r = measureVolume(scan(SimulatedMaterial(), kSize), scan(SimulatedMaterial(), kSize), s);
        QCOMPARE(r.solved, 63);
        QCOMPARE(r.points.at(r.index(2, 5, 1)).x, 34.f);
        QCOMPARE(r.points.at(r.index(2, 5, 1)).y, 45.f);
        QCOMPARE(r.points.at(r.index(2, 5, 1)).z, 38.f);

        s.subsetRadius = 29;
        QVERIFY(volumeGrid(kSize[0], kSize[1], kSize[2], s).refusal.contains(QStringLiteral("60 voxels along z")));
        s = settings();
        s.box = {{66, 20, 20}, {70, 40, 40}};
        QVERIFY(volumeGrid(kSize[0], kSize[1], kSize[2], s).refusal.contains(QStringLiteral("along x")));
    }

    void a_stopped_run_says_so_and_claims_nothing_it_did_not_reach()
    {
        const Volume v = scan(SimulatedMaterial(), kSize);
        VolumeSettings s = settings();
        s.step = 3;
        std::atomic<bool> stop{false};
        int pieces = 0;
        const VolumeResult r = measureVolume(v, v, s, [&](qint64, qint64 total, const QString &stage) {
            if (total > 0 && stage == QStringLiteral("measuring") && ++pieces == 2)
                stop = true;
        }, &stop);
        QVERIFY(r.cancelled);
        QVERIFY(r.solved > 0 && r.solved < r.points.size() / 2);
        QCOMPARE(r.strainFitted, 0);
        QVERIFY(volumeReport(r).startsWith(QStringLiteral("Stopped")));
    }

    void the_saved_file_holds_the_field_and_says_how_it_was_made()
    {
        const SimulatedMaterial material;
        const Volume before = scan(material, kSize);
        const Volume after = scan(material, kSize, [](Place p) { return Place{p[0] - 1.25, p[1] + 0.5, p[2] - 2}; });
        VolumeResult r = measureVolume(before, after, settings());
        r.points[r.index(1, 2, 1)].solved = false;      // one that was not found
        QTemporaryDir dir;
        const QString path = dir.filePath("inside.vtu");
        VolumeProvenance provenance{"9.9", "abc123", 0.02};
        provenance.landmarks = {{QStringLiteral("v\u00e4nster pin"), {3.25, 17, 40.5}}, {QStringLiteral("notch"), {61, 5, 2}}};
        QCOMPARE(writeVolumeResult(path, r, provenance), QString());

        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(path.toLocal8Bit().constData());
        reader->Update();
        vtkUnstructuredGrid *grid = reader->GetOutput();
        QCOMPARE(qint64(grid->GetNumberOfPoints()), qint64(r.points.size()));
        const auto &n = r.grid.count;
        QCOMPARE(int(grid->GetNumberOfCells()), (n[0] - 1) * (n[1] - 1) * (n[2] - 1));
        // Every cell a cube of one step, its corners in VTK's order: round the
        // bottom, then round the top.
        const double corner[8][3] = {{0, 0, 0}, {7, 0, 0}, {7, 7, 0}, {0, 7, 0}, {0, 0, 7}, {7, 0, 7}, {7, 7, 7}, {0, 7, 7}};
        for (vtkIdType c = 0; c < grid->GetNumberOfCells(); c++) {
            vtkIdList *ids = grid->GetCell(c)->GetPointIds();
            QCOMPARE(ids->GetNumberOfIds(), vtkIdType(8));
            for (int i = 0; i < 8; i++)
                for (int d = 0; d < 3; d++)
                    QCOMPARE(grid->GetPoint(ids->GetId(i))[d] - grid->GetPoint(ids->GetId(0))[d], corner[i][d]);
        }

        const int at = r.index(2, 1, 3);
        QCOMPARE(grid->GetPoint(at)[0], 24.0);
        QCOMPARE(grid->GetPoint(at)[1], 17.0);
        QCOMPARE(grid->GetPoint(at)[2], 31.0);
        vtkDataArray *moved = grid->GetPointData()->GetArray("displacement");
        QVERIFY(std::abs(moved->GetComponent(at, 0) - 1.25) < 0.02 && std::abs(moved->GetComponent(at, 1) + 0.5) < 0.02
                && std::abs(moved->GetComponent(at, 2) - 2) < 0.02);
        const int lost = r.index(1, 2, 1);
        QVERIFY(std::isnan(moved->GetComponent(lost, 0)));
        QVERIFY(std::isnan(grid->GetPointData()->GetArray("strain_ezx")->GetComponent(lost, 0)));
        QCOMPARE(grid->GetPointData()->GetArray("solved")->GetComponent(lost, 0), 0.0);
        QCOMPARE(grid->GetPointData()->GetArray("solved")->GetComponent(at, 0), 1.0);

        vtkFieldData *said = grid->GetFieldData();
        const auto text = [&](const char *name) {
            auto *a = vtkStringArray::SafeDownCast(said->GetAbstractArray(name));
            return a ? QString::fromStdString(a->GetValue(0)) : QString();
        };
        QVERIFY(text("engine").contains(QStringLiteral("abc123")));
        QCOMPARE(text("coordinates"), QStringLiteral("reference_voxels"));
        QCOMPARE(text("strain_measure"), QStringLiteral("green_lagrange"));
        QCOMPARE(said->GetArray("grid_step_voxels")->GetComponent(0, 0), 7.0);
        QCOMPARE(said->GetArray("subset_radius_voxels")->GetComponent(0, 0), 8.0);
        QCOMPARE(float(said->GetArray("mm_per_voxel")->GetComponent(0, 0)), 0.02f);
        QCOMPARE(text("landmark_names"), QStringLiteral("v\u00e4nster pin"));
        QCOMPARE(QString::fromStdString(vtkStringArray::SafeDownCast(said->GetAbstractArray("landmark_names"))->GetValue(1)),
                 QStringLiteral("notch"));
        vtkDataArray *marked = said->GetArray("landmark_voxels");
        QVERIFY(marked && marked->GetNumberOfTuples() == 2 && marked->GetNumberOfComponents() == 3);
        const double where[2][3] = {{3.25, 17, 40.5}, {61, 5, 2}};
        for (int i = 0; i < 2; i++)
            for (int d = 0; d < 3; d++)
                QCOMPARE(marked->GetComponent(i, d), where[i][d]);

        r.settings.strain = false;
        QCOMPARE(writeVolumeResult(path, r, {}), QString());
        vtkNew<vtkXMLUnstructuredGridReader> plain;
        plain->SetFileName(path.toLocal8Bit().constData());
        plain->Update();
        QVERIFY(!plain->GetOutput()->GetPointData()->GetArray("strain_exx"));
        QVERIFY(!plain->GetOutput()->GetFieldData()->GetArray("mm_per_voxel"));
        QVERIFY(!plain->GetOutput()->GetFieldData()->GetAbstractArray("landmark_names"));
        QVERIFY(!plain->GetOutput()->GetFieldData()->GetArray("landmark_voxels"));
        QVERIFY(!plain->GetOutput()->GetFieldData()->GetArray("voxel_shape"));

        r.reference.voxelShape = {1, 1, 2.5};
        QCOMPARE(writeVolumeResult(path, r, {}), QString());
        vtkNew<vtkXMLUnstructuredGridReader> flat;
        flat->SetFileName(path.toLocal8Bit().constData());
        flat->Update();
        vtkDataArray *shape = flat->GetOutput()->GetFieldData()->GetArray("voxel_shape");
        QVERIFY(shape && shape->GetNumberOfTuples() * shape->GetNumberOfComponents() == 3);
        QCOMPARE(shape->GetVariantValue(2).ToDouble(), 2.5);
        const VolumePoint &p = r.points.at(at);
        QVERIFY(std::abs(flat->GetOutput()->GetPointData()->GetArray("displacement_magnitude")->GetComponent(at, 0)
                         - std::hypot(p.u, p.v, 2.5 * p.w)) < 1e-4);
        QVERIFY(writeVolumeResult(dir.filePath("no/such/folder.vtu"), r, {}).contains(QStringLiteral("Could not write")));
    }

    // A layer of strain 0.03 high across the specimen, and the same specimen stretched alike all over.
    void a_layer_of_strain_the_fit_flattened_is_told_of_and_an_even_strain_is_not()
    {
        const std::array<int, 3> size{84, 80, 150};
        const SimulatedMaterial material(5, 5, 9);
        constexpr double kHigh = 0.03, kMiddle = 75;
        for (double kHalf : {15.0, 9.0}) {
        const auto gone = [&](double z) { return 0.4 + kHigh * kHalf * std::atan((z - kMiddle) / kHalf); };
        const Volume before = scan(material, size, [](Place p) { return p; }, 30, 1);
        const Volume layer = scan(material, size, [&](Place q) -> Place {
            double z = q[2] - gone(q[2]);
            for (int k = 0; k < 20; k++)
                z = q[2] - gone(z);
            return {q[0] + 0.3, q[1] - 0.2, z};
        }, 30, 2);
        const Volume even = scan(material, size, [&](Place q) -> Place { return {q[0] * 0.998, q[1] + 0.3, q[2] * 1.006 - 0.4}; }, 30, 3);
        VolumeSettings s;
        s.subsetRadius = 8;
        s.step = 7;
        s.strainRadius = 24;
        s.strainMeasure = StrainMeasure::Cauchy;
        const VolumeResult r = measureVolume(before, layer, s), flat = measureVolume(before, even, s);
        int in = 0, saidIn = 0, away = 0, saidAway = 0;
        double said = 0, truth = 0;
        const auto whole = [&](const VolumePoint &p) { return p.strainFitted && p.x > 25 && p.x < 58 && p.y > 25 && p.y < 54; };
        for (const VolumePoint &p : r.points) {
            if (!whole(p))
                continue;
            const double from = p.z - kMiddle;
            if (std::abs(from) < 4) {
                in++;
                if (p.strainFlattened > 0) {
                    saidIn++;
                    said += p.strainFlattened;
                    truth += kHigh / (1 + from * from / (kHalf * kHalf)) - p.strain[2];
                }
            } else if (std::abs(from) > 41 && std::abs(from) < 52) {
                away++;
                saidAway += p.strainFlattened > 0;
            }
        }
        int wrongly = 0;
        for (const VolumePoint &p : flat.points)
            wrongly += p.strainFlattened > 0;
        const QByteArray told = QStringLiteral("said at %1 of %2, %3 of %4; at %5 of %6 away, least seen %7; alike all over at %8 of %9")
            .arg(saidIn).arg(in).arg(said / saidIn).arg(truth / saidIn).arg(saidAway).arg(away).arg(r.leastFlatteningSeen).arg(wrongly).arg(flat.strainFitted).toUtf8();
        qInfo() << kHalf << told.constData() << r.seconds << flat.seconds;
        QVERIFY2(in > 10 && saidIn > 0.8 * in, told);
        // ⚑ the narrower against the radius, the less of it is seen: 0.4 of what a layer of 9 voxels lost
        QVERIFY2(said / truth > (kHalf > 10 ? 0.5 : 0.3) && said / truth < 1.2, told);
        // the wider one still changes there
        QVERIFY2(away > 10 && (kHalf > 10 || saidAway == 0), told);
        QVERIFY2(flat.strainFitted > 500 && wrongly < 0.01 * flat.strainFitted, told);
        QVERIFY2(volumeReport(r).contains("the fit flattened it"), qPrintable(volumeReport(r)));
        QVERIFY2(volumeReport(flat).contains("No sign of strain that changes"), qPrintable(volumeReport(flat)));
        }
    }

    void every_map_says_what_it_shows()
    {
        VolumePoint p;
        p.solved = p.strainFitted = true;
        p.u = 1; p.v = 2; p.w = -2; p.zncc = 0.9f; p.noise = 0.01f; p.error = 0.02f; p.strainError = 0.03f; p.strainFlattened = 0.f;
        p.strain = {1, 2, 3, 4, 5, 6};
        VolumeResult r;
        QCOMPARE(volumeChannels(r).size(), 16);
        for (const VolumeChannelInfo &c : volumeChannels(r))
            QVERIFY(!c.name.isEmpty() && !c.note.isEmpty() && std::isfinite(volumeValue(p, c.channel)));
        QCOMPARE(volumeValue(p, VolumeChannel::Movement), 3.0);
        QCOMPARE(volumeValue(p, VolumeChannel::Ezx), 6.0);
        QCOMPARE(volumeValue(p, VolumeChannel::W, {0, 0, 1}), -3.0);
        QCOMPARE(volumeValue(p, VolumeChannel::V, {0, 5, 0}), double(p.v) - 5.0);
        QCOMPARE(volumeValue(p, VolumeChannel::U, {4, 0, 0}), double(p.u) - 4.0);
        // colors centered on zero for the strains, and for nothing else
        for (const VolumeChannelInfo &c : volumeChannels(r))
            QCOMPARE(c.diverging, c.name.contains(QStringLiteral("train")) && !c.name.contains(QStringLiteral("rror")) && !c.name.contains(QStringLiteral("lost")));
        r.settings.strain = false;
        QCOMPARE(volumeChannels(r).size(), 8);
        p.strainFitted = false;
        QVERIFY(std::isnan(volumeValue(p, VolumeChannel::Eyy)));
        QVERIFY(std::isnan(volumeValue(p, VolumeChannel::StrainError)));
    }
};

QTEST_GUILESS_MAIN(TestVolume)
#include "test_volume.moc"
