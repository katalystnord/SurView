// Scans measured with the graphics card, held to the same run on the processor.
//
// Runs on Mesa's software driver and never on a card; skipped where wgpu-native or that driver is missing.
//
// NEGATIVE CHECKS (2026-12-29), each turned a case here red: the card used unasked, or asked for and not used; the mask,
// or a later one, not handed to the card; the processor not made ready, or a piece passed over, when
// the card gives up; points left out between two pieces; the card, or why it stopped, not told.
// Not caught here, since it changes the processor's run as well: a block without its mask (test_volume_blocks.cpp catches it).

#include "core/GraphicsCard.h"
#include "core/VolumeBlocks.h"
#include "core/VolumeExport.h"

#include "volume_scans.h"

#include <QTemporaryDir>
#include <QtTest>

#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

namespace {
constexpr std::array<int, 3> kSize{80, 62, 54};
}

class TestGraphicsCard : public QObject
{
    Q_OBJECT

    Volume m_a, m_b;
    Volume m_held[2];       // the same with a brighter holder beside it, that stays where it is

    static VolumeSettings settings()
    {
        VolumeSettings s;
        s.subsetRadius = 6;
        s.step = 8;
        s.strainRadius = 20;
        return s;
    }

    static void same(const Volume &a, const Volume &b, const VolumeSettings &of, bool blocks)
    {
        VolumeSettings s = of;
        const VolumeResult one = measureVolume(a, b, s);
        s.card = true;
        const VolumeResult two = measureVolume(a, b, s);
        QVERIFY2(one.failure.isEmpty() && two.failure.isEmpty(), qPrintable(one.failure + two.failure));
        QVERIFY(one.card.isEmpty() && one.cardTrouble.isEmpty() && one.inBlocks == blocks && two.inBlocks == blocks);
        QVERIFY2(two.card.contains("llvmpipe") && two.cardTrouble.isEmpty(), qPrintable(two.card + two.cardTrouble));
        compare(one, two);
    }

    static void compare(const VolumeResult &one, const VolumeResult &two)
    {
        double most = 0;
        int solved = 0, other = 0;
        for (int i = 0; i < one.points.size(); i++) {
            const VolumePoint &p = one.points.at(i), &q = two.points.at(i);
            other += p.solved != q.solved || p.outside != q.outside || p.recovered != q.recovered;
            if (!p.solved || !q.solved)
                continue;
            solved++;
            for (const auto &[a, b] : {std::pair{p.u, q.u}, {p.v, q.v}, {p.w, q.w}, {p.zncc, q.zncc}, {p.error, q.error}, {p.strain[0], q.strain[0]}})
                most = std::max(most, std::abs(double(a) - double(b)));
        }
        const QString said = QStringLiteral("%1 points, %2 found otherwise, %3 apart at most").arg(solved).arg(other).arg(most);
        qInfo() << said;
        QVERIFY2(solved > 60 && other <= solved / 100 && most < 2e-3, qPrintable(said));
    }

private slots:
    void initTestCase()
    {
        setGraphicsCardForTesting(QStringLiteral("software"));
        QString why;
        if (!openGraphicsCard(&why))
            QSKIP(qPrintable(why));
        const SimulatedMaterial material;
        m_a = scan(material, kSize, [](Place p) { return p; }, 5, 1);
        m_b = scan(material, kSize, [](Place p) { return Place{(p[0] - 8.3) / 1.02, p[1] + 5.4 - 0.03 * p[0], p[2] - 3.7}; }, 5, 2);
        for (int which : {0, 1}) {
            m_held[which] = scan(material, kSize, [](Place p) { return p; }, 5, 3 + unsigned(which));
            const Volume &from = which ? m_b : m_a;
            for (int z = 0; z < kSize[2]; z++)
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++)
                        m_held[which].set(x, y, z, x < 58 ? from.at(x, y, z) : 5000 + 2 * m_held[which].at(x, y, z));
        }
    }

    // More points than are handed over at once, and then by other voxels.
    void each_point_is_matched_once_and_by_the_voxels_last_given()
    {
        std::vector<uint8_t> half(size_t(kSize[0] * kSize[1] * kSize[2]));
        for (size_t i = 0; i < half.size(); i++)
            half[i] = i % size_t(kSize[0]) < 34;
        const opencorr::ValidVoxelMask3D mask(half, kSize[0], kSize[1], kSize[2], 0);
        std::vector<opencorr::POI3D> start;
        for (int z = 14; z < 36; z += 3)
            for (int y = 12; y < 44; y += 2)
                for (int x = 12; x < 56; x += 3) {
                    start.emplace_back(x, y, z);
                    start.back().deformation.u = std::round(8.3f + 0.02f * float(x));
                    start.back().deformation.v = -std::round(5.4f - 0.03f * float(x));
                    start.back().deformation.w = 4;
                }
        QVERIFY(start.size() > 1600);
        std::vector<opencorr::POI3D> found[2][2];
        for (int card : {0, 1}) {
            VolumeSolver solver(m_a, m_b, nullptr, 5, 8, 1ll << 40, card);
            for (int masked : {0, 1}) {
                if (masked)
                    solver.setValid(&mask);
                found[card][masked] = start;
                solver.compute(found[card][masked], false, {}, {}, nullptr);
            }
            QVERIFY(solver.card().isEmpty() != bool(card) && solver.cardTrouble().isEmpty());
        }
        for (int masked : {0, 1}) {
            int matched = 0, thin = 0, other = 0;
            for (size_t i = 0; i < start.size(); i++) {
                const auto &p = found[0][masked][i], &q = found[1][masked][i];
                matched += p.result.zncc > 0.9f;
                thin += p.result.zncc < 0;
                other += p.result.iteration != q.result.iteration || std::abs(p.deformation.u - q.deformation.u) > 1e-4f
                         || std::abs(p.result.zncc - q.result.zncc) > 1e-4f;
            }
            const QString said = QStringLiteral("%1 matched, %2 refused, %3 otherwise").arg(matched).arg(thin).arg(other);
            qInfo() << said;
            QVERIFY2(matched > 500 && (thin > 200) == bool(masked) && other <= matched / 100, qPrintable(said));
        }
    }

    void the_answers_are_the_processors()
    {
        same(m_a, m_b, settings(), false);
    }

    void also_of_a_marked_specimen_in_blocks()
    {
        VolumeSettings s = settings();
        s.memory = volumeWhole(m_a.record(), m_b.record()) / 3;
        s.material.rule = VolumeMaterial::Rule::GrayValues;
        s.material.least = -1e6;
        s.material.most = 4000;
        same(m_held[0], m_held[1], s, true);
    }

    void a_card_that_gives_up_halfway_leaves_the_rest_to_the_processor_and_it_is_said()
    {
        const VolumeResult one = measureVolume(m_a, m_b, settings());
        VolumeSettings s = settings();
        s.card = true;
        for (int pieces : {0, 1}) {
            setGraphicsCardForTesting(QStringLiteral("software"), pieces);
            const VolumeResult two = measureVolume(m_a, m_b, s);
            setGraphicsCardForTesting(QStringLiteral("software"));
            QVERIFY(two.failure.isEmpty() && two.card.isEmpty() == (pieces == 0) && two.cardTrouble.contains("told to fail"));
            QVERIFY(volumeReport(two).contains(pieces ? "could not finish, so the processor did the rest: It was told to fail."
                                                      : "could not be used, so the processor did the work: It was told to fail."));
            compare(one, two);
        }
    }

    void without_one_the_processor_does_it_and_the_report_says_why()
    {
        setGraphicsCardForTesting(QStringLiteral("no such card"));
        VolumeSettings s = settings();
        s.card = true;
        const VolumeResult r = measureVolume(m_a, m_b, s);
        setGraphicsCardForTesting(QStringLiteral("software"));
        QVERIFY(r.failure.isEmpty() && r.solved > 60 && r.card.isEmpty());
        QVERIFY2(volumeReport(r).contains("The graphics card could not be used, so the processor did the work: No graphics device matches"),
                 qPrintable(volumeReport(r)));
    }

    void the_file_names_the_card_and_only_where_it_worked()
    {
        QTemporaryDir dir;
        VolumeSettings s = settings();
        for (bool card : {false, true}) {
            s.card = card;
            const QString path = dir.filePath(QStringLiteral("r.vtu"));
            QCOMPARE(writeVolumeResult(path, measureVolume(m_a, m_b, s), {}), QString());
            vtkNew<vtkXMLUnstructuredGridReader> reader;
            reader->SetFileName(path.toUtf8().constData());
            reader->Update();
            auto *named = vtkStringArray::SafeDownCast(reader->GetOutput()->GetFieldData()->GetAbstractArray("graphics_card"));
            QCOMPARE(named != nullptr, card);
            QVERIFY(!card || named->GetValue(0).find("llvmpipe") != std::string::npos);
        }
    }
};

QTEST_GUILESS_MAIN(TestGraphicsCard)
#include "test_graphics_card.moc"
