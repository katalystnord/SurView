// What a scanner itself changed between two scans, told by something in them that stood still
// (core/ScannerDrift.h), against a shift, turn and scale that are known exactly.
//
// NEGATIVE CHECKS (2026-12-28), each turned a case here red: no search for the points that go
// together; no scale; the voxel's shape forgotten; slopes left as they were; lost points used;
// ground that deformed, ground along a line, or too few points let through; the error of the
// scale too small; nothing taken out, for a pair or for a series; too thin a ground let through.
// Not caught: cubes reaching off the ground, whose points the fit leaves out by itself.
#include "core/ScannerDrift.h"
#include "core/VolumeCorrelation.h"
#include "core/VolumeExport.h"
#include "core/VolumeSeries.h"

#include "volume_scans.h"

#include "opencorr.h"

#include <opencv2/calib3d.hpp>
#include <opencv2/core.hpp>

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QTemporaryDir>
#include <QtTest>

using namespace opencorr;

namespace {

constexpr std::array<int, 3> kSize{84, 78, 132};
constexpr int kTop = 34, kBottom = 98;     // the specimen lies between two platens

cv::Matx33d turned(double degrees)
{
    cv::Matx33d r;
    cv::Rodrigues(cv::Vec3d(0.5, -0.3, 0.81) * (degrees * M_PI / 180 / std::sqrt(0.5 * 0.5 + 0.3 * 0.3 + 0.81 * 0.81)), r);
    return r;
}

struct Scanner
{
    cv::Matx33d by = cv::Matx33d::eye();
    cv::Vec3d shift;
    cv::Vec3d to(const cv::Vec3d &p) const { return by * p + shift; }
    cv::Vec3d from(const cv::Vec3d &q) const { return by.inv() * (q - shift); }
};
Scanner scanner(double t) { return {turned(0.4 * t) * (1 + 0.004 * t), cv::Vec3d(0.8 * t, -0.5 * t, 0.3 * t)}; }

// Pressed: shorter along z, wider across. No two terms alike.
cv::Vec3d pressed(const cv::Vec3d &p, double t, bool back = false)
{
    const cv::Vec3d middle(42, 39, 66), d = p - middle;
    const cv::Matx33d f(1 + 0.003 * t, 0, 0, 0, 1 + 0.002 * t, 0, 0.001 * t, 0, 1 - 0.008 * t);
    return (back ? f.inv() : f) * d + middle;
}

Volume pressedScan(double t, bool groundMoves = false)
{
    static const SimulatedMaterial material(5, 5, 9);
    const Scanner s = scanner(t);
    return scan(material, kSize, [&](Place q) -> Place {
        const cv::Vec3d p = s.from({q[0], q[1], q[2]});
        const bool specimen = p[2] > kTop && p[2] < kBottom;
        const cv::Vec3d was = specimen ? pressed(p, t, true)
                              : groundMoves ? p + cv::Vec3d(0.05 * p[0], -0.03 * p[1] * (p[2] > 60 ? 1 : -1), 0) : p;
        return {was[0], was[1], was[2]};
    }, 4, 1 + unsigned(10 * t));
}

VolumeSettings settings(bool ground)
{
    VolumeSettings s;
    s.subsetRadius = 9;
    s.step = 9;
    s.strainRadius = 24;
    s.strainMeasure = StrainMeasure::Cauchy;
    s.box = {{0, 0, kTop + 12}, {kSize[0] - 1, kSize[1] - 1, kBottom - 12}};
    if (ground)
        s.ground = {{{0, 0, 0}, {kSize[0] - 1, kSize[1] - 1, kTop - 2}}, {{0, 0, kBottom + 2}, {kSize[0] - 1, kSize[1] - 1, kSize[2] - 1}}};
    return s;
}

struct Off { double movement = 0, exx = 0, ezz = 0, ezx = 0; int n = 0; };
Off off(const VolumeResult &r, double t)
{
    Off o;
    for (const VolumePoint &p : r.points) {
        if (!p.solved || !p.strainFitted)
            continue;
        const cv::Vec3d at(p.x, p.y, p.z), by = pressed(at, t) - at;
        o.movement += (std::pow(p.u - by[0], 2) + std::pow(p.v - by[1], 2) + std::pow(p.w - by[2], 2)) / 3;
        o.exx += p.strain[0] - 0.003 * t;
        o.ezz += p.strain[2] + 0.008 * t;
        o.ezx += p.strain[5] - 0.0005 * t;
        o.n++;
    }
    o.movement = std::sqrt(o.movement / o.n);
    o.exx /= o.n; o.ezz /= o.n; o.ezx /= o.n;
    return o;
}

class TestScannerDrift : public QObject
{
    Q_OBJECT

private slots:
    void a_shift_a_turn_and_a_scale_come_back_exactly_also_where_part_of_the_ground_moved()
    {
        const std::array<double, 3> side{1, 1.5, 0.7};
        const cv::Matx33d by = turned(3) * 1.02, s = cv::Matx33d::diag({side[0], side[1], side[2]});
        const cv::Matx33d voxels = s.inv() * by * s;
        const cv::Vec3d shift(4, -3, 2);
        std::vector<POI3D> ground;
        for (int i = 0; i < 90; i++) {
            const cv::Vec3d at(10 + 7 * (i % 5), 20 + 11 * (i / 5 % 6), 5 + 60 * (i / 30));
            cv::Vec3d u = voxels * at + shift - at;
            if (i % 4 == 1)
                u += cv::Vec3d(1.5, 0.4, -2);      // a loose corner
            POI3D p{float(at[0]), float(at[1]), float(at[2])};
            p.deformation.u = float(u[0]);
            p.deformation.v = float(u[1]);
            p.deformation.w = float(u[2]);
            p.result.zncc = i == 0 ? -1.f : 0.9f;
            ground.push_back(p);
        }
        const ScannerDrift drift = findDrift(ground, side, 1);
        QVERIFY2(drift.isValid(), qPrintable(drift.trouble));
        QVERIFY2(std::abs(drift.scale - 1.02) < 1e-5 && std::abs(drift.turnDegrees - 3) < 1e-3, qPrintable(drift.describe()));
        QCOMPARE(drift.tried, 90);
        QCOMPARE(drift.used, 66);
        QVERIFY(drift.off < 1e-4 && drift.scaleError < 1e-5);

        // What went along with the scanner has not moved, and what moved besides has.
        POI3D p{30, 40, 50};
        const cv::Matx33d own(1.01, 0.02, 0, 0, 0.99, -0.03, 0.005, 0, 1.03);
        const cv::Matx33d all = voxels * own;
        const cv::Vec3d at(30, 40, 50), gone(0.3, 0.7, -0.4), u = voxels * (at + gone) + shift - at;
        auto &d = p.deformation;
        d.u = float(u[0]); d.v = float(u[1]); d.w = float(u[2]);
        d.ux = float(all(0, 0) - 1); d.uy = float(all(0, 1)); d.uz = float(all(0, 2));
        d.vx = float(all(1, 0)); d.vy = float(all(1, 1) - 1); d.vz = float(all(1, 2));
        d.wx = float(all(2, 0)); d.wy = float(all(2, 1)); d.wz = float(all(2, 2) - 1);
        drift.takeOut(p);
        for (const auto &[got, wanted] : {std::pair<float, double>{d.u, 0.3}, {d.v, 0.7}, {d.w, -0.4}, {d.ux, 0.01}, {d.uy, 0.02}, {d.uz, 0},
                                          {d.vx, 0}, {d.vy, -0.01}, {d.vz, -0.03}, {d.wx, 0.005}, {d.wy, 0}, {d.wz, 0.03}})
            QVERIFY2(std::abs(double(got) - wanted) < 2e-4, qPrintable(QStringLiteral("%1 %2").arg(got).arg(wanted)));
    }

    void ground_that_cannot_tell_says_why()
    {
        std::vector<POI3D> line;
        for (int i = 0; i < 40; i++) {
            POI3D p{float(5 + 3 * i), 20.f, 30.f};
            p.result.zncc = 0.9f;
            line.push_back(p);
        }
        QVERIFY(findDrift(line, {1, 1, 1}, 1).trouble.contains(QStringLiteral("one line")));
        line.erase(line.begin() + 7, line.end());
        QVERIFY(findDrift(line, {1, 1, 1}, 1).trouble.contains(QStringLiteral("Only 7 of the 7")));
        // half of it one way and half another
        std::vector<POI3D> two;
        for (int i = 0; i < 80; i++) {
            POI3D p{float(5 + 9 * (i % 4)), float(8 + 9 * (i / 4 % 4)), float(6 + 9 * (i / 16))};
            p.result.zncc = 0.9f;
            p.deformation.u = float(std::sin(i * 2.4) * 3);
            p.deformation.v = float(std::cos(i * 1.7) * 3);
            two.push_back(p);
        }
        const ScannerDrift none = findDrift(two, {1, 1, 1}, 1);
        QVERIFY(!none.isValid());

        VolumeRecord size;
        size.x = size.y = size.z = 60;
        const VolumeSettings s = settings(false);
        QVERIFY(groundRefusal({{0, 0, 0}, {59, 59, 25}}, size, s).isEmpty());
        QVERIFY(groundRefusal({{0, 0, 0}, {59, 59, 12}}, size, s).contains(QStringLiteral("along z")));
    }

    void what_the_scanner_did_is_not_in_the_specimens_strain()
    {
        const Volume before = pressedScan(0), after = pressedScan(1);
        const VolumeResult with = measureVolume(before, after, settings(true)), without = measureVolume(before, after, settings(false));
        QVERIFY2(with.failure.isEmpty(), qPrintable(with.failure));
        const Off a = off(without, 1), b = off(with, 1);
        const QByteArray said = QStringLiteral("without: %1 voxels, exx %2, ezz %3; with: %4, %5, %6, ezx %7; %8 of %9 points on the ground, scale %10, "
                                               "turned %11, %12 off, %13 of strain may be left")
                                    .arg(a.movement).arg(a.exx).arg(a.ezz).arg(b.movement).arg(b.exx).arg(b.ezz).arg(b.ezx)
                                    .arg(with.drift.used).arg(with.drift.tried).arg(with.drift.scale, 0, 'f', 6).arg(with.drift.turnDegrees)
                                    .arg(with.drift.off).arg(with.drift.scaleError).toUtf8();
        qInfo() << said.constData();
        QVERIFY(!without.drift.isValid() && with.drift.isValid());
        QVERIFY2(a.n > 100 && a.exx > 0.003 && a.ezz > 0.003, said);
        QCOMPARE(b.n, a.n);
        QVERIFY2(b.movement < 0.02 && std::abs(b.exx) < 1.5e-4 && std::abs(b.ezz) < 1.5e-4 && std::abs(b.ezx) < 1.5e-4, said);
        QVERIFY2(std::abs(with.drift.scale - 1.004) < 4 * with.drift.scaleError && with.drift.scaleError < 2e-4, said);
        QVERIFY(volumeReport(with).contains(with.drift.describe()));
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.vtu"));
        QVERIFY(writeVolumeResult(path, with, {}).isEmpty());
        vtkNew<vtkXMLUnstructuredGridReader> file;
        file->SetFileName(path.toUtf8().constData());
        file->Update();
        const auto number = [&](const char *name, int i) { return file->GetOutput()->GetFieldData()->GetArray(name)->GetComponent(i, 0); };
        QCOMPARE(number("scanner_scale", 0), with.drift.scale);
        QCOMPARE(number("scanner_movement", 6), with.drift.by[1][2]);
        QCOMPARE(number("scanner_movement", 11), with.drift.shift[2]);
        QCOMPARE(int(number("still_ground_voxels", 11)), kSize[2] - 1);
        QVERIFY(!volumeReport(with).contains(QStringLiteral("of the unloaded specimen")));
        QVERIFY(volumeReport(without).contains(QStringLiteral("of the unloaded specimen")));
    }

    void in_a_series_every_scan_has_its_own()
    {
        const QVector<Volume> scans{pressedScan(1), pressedScan(2)};
        const QVector<VolumeResult> all = measureVolumeSeries(pressedScan(0), 2, [&](int i, QString *) { return scans.at(i); }, settings(true));
        QCOMPARE(all.size(), 2);
        for (int i = 0; i < 2; i++) {
            const Off o = off(all.at(i), i + 1);
            const QByteArray said = QStringLiteral("%1: %2 voxels, %3 %4, scale %5").arg(all.at(i).failure).arg(o.movement).arg(o.exx).arg(o.ezz)
                                        .arg(all.at(i).drift.scale, 0, 'f', 6).toUtf8();
            qInfo() << said.constData();
            QVERIFY2(o.n > 100 && o.movement < 0.03 && std::abs(o.exx) < 2e-4 && std::abs(o.ezz) < 2e-4, said);
        }
    }

    void ground_that_deformed_ends_the_run_and_says_so()
    {
        const VolumeResult r = measureVolume(pressedScan(0), pressedScan(1, true), settings(true));
        QVERIFY2(r.failure.contains(QStringLiteral("did not move as one")), qPrintable(r.failure + r.drift.describe()));
        QCOMPARE(r.solved, 0);
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestScannerDrift)
#include "test_scanner_drift.moc"
