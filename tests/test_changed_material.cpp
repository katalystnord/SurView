// Scans in which the material itself changed in places, measured without those places
// (core/ChangedMaterial.h), against a movement that is known exactly.
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: one round only; a point much of whose
// cube changed asked itself; its own idea of what is usual; voxels near a point without an answer
// judged by none; light not evened out; a limit of 1.5 times the usual; no share of the contrast
// asked for; the voxels next to a changed one kept; slopes forgotten; a series without it.
// 2026-12-30, rows read whole: a row that runs out of the scan left empty, and voxels outside the specimen counted, both only by
// the case that counts them; the slope along a row forgotten; the first voxel of a line smoothed without the next.
// Not caught: single voxels judged without those around them; a point solved again from its own
// place and not its neighbor's, which the retry of lost points makes good.
#include "core/ChangedMaterial.h"
#include "core/VolumeCorrelation.h"
#include "core/VolumeExport.h"
#include "core/VolumeSeries.h"

#include "volume_scans.h"

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include "opencorr.h"

#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr std::array<int, 3> kSize{78, 74, 70};

// No two terms alike; every point stays well inside.
Place to(Place p, double t = 1) { return {p[0] + t * (0.7 + 0.010 * (p[0] - 39)), p[1] + t * (-0.4 - 0.006 * (p[1] - 37) + 0.004 * (p[0] - 39)), p[2] + t * (0.3 + 0.005 * (p[2] - 35))}; }
Place back(Place q, double t = 1)
{
    const double x = 39 + (q[0] - 39 - 0.7 * t) / (1 + 0.010 * t);
    return {x, 37 + (q[1] - 37 + 0.4 * t - 0.004 * t * (x - 39)) / (1 - 0.006 * t), 35 + (q[2] - 35 - 0.3 * t) / (1 + 0.005 * t)};
}

struct Ball { double x, y, z, r; };
// Pores that grew, scattered; one large one; a crack that opened.
QVector<Ball> pores(int count)
{
    Dice dice(3);
    QVector<Ball> all;
    for (int i = 0; i < count; i++)
        all.append({dice.between(0, kSize[0]), dice.between(0, kSize[1]), dice.between(0, kSize[2]), dice.between(2.5, 5.5)});
    return all;
}
bool in(const QVector<Ball> &balls, const Place &p)
{
    return std::any_of(balls.begin(), balls.end(), [&](const Ball &b) { return std::hypot(p[0] - b.x, p[1] - b.y, p[2] - b.z) < b.r; });
}

// `air` where it changed; else other material. `light`: another brightness and contrast.
Volume later(const QVector<Ball> &balls, bool air = true, double t = 1, double light = 1, double noise = 20)
{
    static const SimulatedMaterial one(7, 6, 13), other(8, 6, 13);
    Volume v = Volume::of(kSize[0], kSize[1], kSize[2], QStringLiteral("later"));
#pragma omp parallel for
    for (int z = 0; z < kSize[2]; z++) {
        Dice dice(unsigned(100 * t) + unsigned(z));
        for (int y = 0; y < kSize[1]; y++)
            for (int x = 0; x < kSize[0]; x++) {
                const Place p = back({double(x), double(y), double(z)}, t);
                const double value = !in(balls, p) ? one.at(p[0], p[1], p[2]) : air ? 0.0 : other.at(p[0], p[1], p[2]);
                v.set(x, y, z, float(light * value + (light - 1) * 500 + noise * dice.normal()));
            }
    }
    return v;
}
Volume before(double noise = 20) { return later({}, true, 0, 1, noise); }

VolumeSettings settings(bool without)
{
    VolumeSettings s;
    s.subsetRadius = 10;
    s.step = 8;
    s.strainRadius = 20;
    s.leaveOutChanged = without;
    return s;
}

double off(const VolumeResult &r, double t = 1)
{
    double sum = 0;
    int n = 0;
    for (const VolumePoint &p : r.points) {
        if (!p.solved)
            continue;
        const Place q = to({p.x, p.y, p.z}, t);
        sum += std::pow(p.x + p.u - q[0], 2) + std::pow(p.y + p.v - q[1], 2) + std::pow(p.z + p.w - q[2], 2);
        n++;
    }
    return std::sqrt(sum / 3 / std::max(1, n));
}

class TestChangedMaterial : public QObject
{
    Q_OBJECT

    Volume m_before = before();

private slots:
    void pores_that_grew_no_longer_pull_at_the_points_around_them()
    {
        const QVector<Ball> grown = pores(60);
        const VolumeResult clean = measureVolume(m_before, later({}), settings(true));
        for (bool air : {true, false}) {
            const Volume after = later(grown, air, 1, air ? 1 : 1.5);    // and in other light
            const VolumeResult in = measureVolume(m_before, after, settings(false)), out = measureVolume(m_before, after, settings(true));
            const QByteArray said = QStringLiteral("%1 off with them, %2 without, %3 where nothing changed; %4 %5 and %6 points found; %7 % changed, "
                                                   "%8 points without, %9 with too much; %10 s and %11 s")
                                        .arg(off(in)).arg(off(out)).arg(off(clean)).arg(in.solved).arg(out.solved).arg(clean.solved)
                                        .arg(100 * out.changedShare).arg(out.withoutChanged).arg(out.changedTooMuch).arg(in.seconds).arg(out.seconds).toUtf8();
            qInfo() << said.constData();
            QVERIFY2(off(in) > 0.03, said);
            QVERIFY2(off(out) < 0.15 * off(in) && off(out) < 4 * off(clean), said);
            QVERIFY2(out.solved >= in.solved, said);
            QVERIFY(volumeReport(out).contains(QStringLiteral("no longer what it was")));
            QVERIFY(!volumeReport(in).contains(QStringLiteral("no longer what it was")));

            QTemporaryDir dir;
            const QString path = dir.filePath(QStringLiteral("a.vtu"));
            QVERIFY(writeVolumeResult(path, out, {}).isEmpty());
            vtkNew<vtkXMLUnstructuredGridReader> file;
            file->SetFileName(path.toUtf8().constData());
            file->Update();
            QCOMPARE(file->GetOutput()->GetFieldData()->GetArray("changed_material")->GetComponent(0, 0), out.changedShare);
            vtkDataArray *share = file->GetOutput()->GetPointData()->GetArray("changed_share");
            QCOMPARE(share->GetNumberOfTuples(), vtkIdType(out.points.size()));
            for (qsizetype i = 0; i < out.points.size(); i++)
                QCOMPARE(share->GetComponent(i, 0), double(out.points.at(i).without));
        }
    }

    // ⚑ Another brightness, contrast and noise are not another material.
    // One cube of 17 voxels, moved 4 toward the scan's end: six of its columns come from beyond where a value can be read.
    void what_lies_in_both_scans_and_in_the_specimen_is_looked_at_and_nothing_else()
    {
        const int n = 40, radius = 8;
        const auto gray = [](int x, int y, int z) { return float(100 + 40 * std::sin(0.9 * x + 0.3 * y) + 30 * std::cos(0.7 * y - 0.8 * z)); };
        Volume first = Volume::of(n, n, n, {});
        opencorr::Image3D second(n, n, n);
        std::vector<uint8_t> in(size_t(n) * n * n);
        for (int z = 0; z < n; z++)
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    first.set(x, y, z, gray(x, y, z));
                    second.vol_mat[z][y][x] = gray(x - 4, y, z);
                    in[(size_t(z) * n + size_t(y)) * n + size_t(x)] = x < 28;
                }
        opencorr::TricubicBspline moved(second);
        moved.prepare();
        std::vector<opencorr::POI3D> points{opencorr::POI3D(31, 20, 20)};
        points[0].deformation.u = 4;
        points[0].result.zncc = 0.99f;
        VolumeGrid grid;
        grid.first = {31, 20, 20};
        grid.count = {1, 1, 1};
        grid.step = 20;
        const opencorr::ValidVoxelMask3D specimen(in, n, n, n, 0);
        const std::vector<char> measured{1};
        for (const opencorr::ValidVoxelMask3D *mask : {static_cast<const opencorr::ValidVoxelMask3D *>(nullptr), &specimen}) {
            ChangedMaterial look(first, points, measured, grid, radius, mask, nullptr);
            look.learn({0}, moved, {0, 0, 0}, 2);
            QCOMPARE(look.judged(), qint64((mask ? 5 : 11) * 17 * 17));     // from 23 to 27, and to 33
            QCOMPARE(look.changed(), qint64(0));
        }
    }

    void where_nothing_changed_the_answer_is_the_same_to_the_last_digit()
    {
        const Volume after = later({}, true, 1, 1.4);
        const VolumeResult in = measureVolume(m_before, after, settings(false)), out = measureVolume(m_before, after, settings(true));
        QVERIFY2(out.changedShare == 0 && out.withoutChanged == 0, qPrintable(QString::number(out.changedShare)));
        for (qsizetype i = 0; i < in.points.size(); i++)
            QVERIFY(in.points.at(i).u == out.points.at(i).u && in.points.at(i).zncc == out.points.at(i).zncc);
        QVERIFY(!volumeReport(out).contains(QStringLiteral("no longer what it was")));
    }

    void coarse_noise_and_a_large_stretch_are_not_taken_for_a_change()
    {
        const VolumeResult noisy = measureVolume(before(110), later({}, true, 1, 1, 110), settings(true));
        const VolumeResult stretched = measureVolume(before(0), later({}, true, 5, 1, 0), settings(true));
        const QByteArray said = QStringLiteral("%1 and %2 changed, %3 and %4 off").arg(noisy.changedShare).arg(stretched.changedShare)
                                    .arg(off(noisy)).arg(off(stretched, 5)).toUtf8();
        qInfo() << said.constData();
        QVERIFY2(noisy.changedShare < 1e-5 && stretched.changedShare < 1e-5 && off(stretched, 5) < 0.01, said);
    }

    void block_by_block_the_same_is_left_out()
    {
        const Volume after = later(pores(40));
        VolumeSettings s = settings(true);
        const VolumeResult whole = measureVolume(m_before, after, s);
        s.memory = 4000000;
        const VolumeResult blocks = measureVolume(m_before, after, s);
        QVERIFY(blocks.inBlocks && !whole.inBlocks && whole.changedShare > 0.01);
        QVERIFY2(std::abs(blocks.changedShare - whole.changedShare) < 1e-4, qPrintable(QStringLiteral("%1 %2").arg(blocks.changedShare).arg(whole.changedShare)));
        QCOMPARE(blocks.solved, whole.solved);
        QVERIFY(off(blocks) < 1.05 * off(whole));
    }

    void in_a_series_the_pores_of_each_scan_are_its_own()
    {
        const QVector<Volume> scans{later(pores(15), true, 0.5), later(pores(60), true, 1)};
        const auto load = [&](int i, QString *) { return scans.at(i); };
        const auto in = measureVolumeSeries(m_before, 2, load, settings(false)), out = measureVolumeSeries(m_before, 2, load, settings(true));
        for (int i = 0; i < 2; i++) {
            const double t = 0.5 * (i + 1), with = off(in.at(i), t), without = off(out.at(i), t);
            QVERIFY2(without < 0.3 * with, qPrintable(QStringLiteral("%1: %2 %3").arg(i).arg(with).arg(without)));
        }
        QVERIFY(out.at(0).changedShare > 0 && out.at(1).changedShare > 2 * out.at(0).changedShare);
    }

    // A hole half a cube wide: the points at its rim bend to it, and asked themselves they would not say so.
    void around_one_large_hole_the_points_at_its_rim_are_put_right_data()
    {
        QTest::addColumn<bool>("air");
        QTest::addColumn<double>("radius");
        for (bool air : {true, false})
            for (double radius : {10., 13., 17., 20.})
                QTest::addRow("%s %.0f", air ? "air" : "other", radius) << air << radius;
    }
    void around_one_large_hole_the_points_at_its_rim_are_put_right()
    {
        QFETCH(bool, air);
        QFETCH(double, radius);
        const Volume after = later({{39, 37, 35, radius}}, air);
        const VolumeResult in = measureVolume(m_before, after, settings(false)), out = measureVolume(m_before, after, settings(true));
        const auto rim = [&](const VolumeResult &r) {
            double sum = 0;
            int n = 0;
            for (const VolumePoint &p : r.points) {
                const double away = std::hypot(p.x - 39, p.y - 37, p.z - 35);
                if (!p.solved || away < radius || away > radius + 9)
                    continue;
                const Place q = to({p.x, p.y, p.z});
                sum += std::pow(p.x + p.u - q[0], 2) + std::pow(p.y + p.v - q[1], 2) + std::pow(p.z + p.w - q[2], 2);
                n++;
            }
            return std::pair<double, int>(std::sqrt(sum / 3 / std::max(1, n)), n);
        };
        const QByteArray said = QStringLiteral("%1 off at %2 points with it, %3 at %4 without; %5 with too much")
                                    .arg(rim(in).first).arg(rim(in).second).arg(rim(out).first).arg(rim(out).second).arg(out.changedTooMuch).toUtf8();
        qInfo() << said.constData();
        QVERIFY2(rim(out).second >= rim(in).second && rim(out).second > 20 && rim(out).first < 0.1 * rim(in).first, said);
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestChangedMaterial)
#include "test_changed_material.moc"
