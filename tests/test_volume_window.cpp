// The window for measuring inside a specimen, driven by its own buttons, boxes and
// slices, on two simulated scans saved as slice files.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: the map drawn over the
// second volume; a map kept when another volume is opened; one side of a dragged
// box lost, or a box dragged backward; the average movement not left out; the map in
// one gray; Stop doing nothing. For a series (2026-12-25): a file changed since it was added
// measured all the same; a color scale for each scan; the result of another scan than the
// chosen; times taken as seconds; results kept when a scan is taken out; a run stopped at
// once that says nothing; whole volumes and slices mixed, or all taken for one scan.
// Its marks (2026-12-27): the last file's mark kept for a new one; no choice shown, or not
// followed; several marks, or walls too thin to use, not remarked on.
// The specimen (2026-12-26): no gray value suggested; a marking file that will not do let
// through; what was chosen kept for another volume, lost with a session or not given to a run;
// points outside it called lost, or counted; no line in the slices, or another slice's; air
// between the specimen and the end of the scan taken for a gap.
// Landmarks (2026-12-29): drawn on or marked in a later scan; the cross in every slice, or its two directions
// exchanged; kept for another volume; lost by a run or from the file; a refused edit left standing; a bad one
// from a project kept.
// Still ground (2026-12-28), red before the fix: a box drawn while a later scan is shown, where none is seen.

#include "core/GraphicsCard.h"
#include "gui/NoteLabel.h"
#include "gui/SliceView.h"
#include "gui/VolumeWindow.h"

#include "volume_scans.h"

#include <opencv2/imgcodecs.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

namespace {
constexpr std::array<int, 3> kSize{72, 60, 54};
}

class TestVolumeWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QStringList m_before, m_after;

    QStringList slices(const QString &name, const std::function<Place(Place)> &from)
    {
        const Volume v = scan(SimulatedMaterial(), kSize, from);
        QStringList files;
        for (int z = 0; z < kSize[2]; z++) {
            cv::Mat slice(kSize[1], kSize[0], CV_16U);
            for (int y = 0; y < kSize[1]; y++)
                for (int x = 0; x < kSize[0]; x++)
                    slice.at<ushort>(y, x) = ushort(std::clamp(10.0 * v.at(x, y, z), 0.0, 65535.0));
            files << m_dir.filePath(QStringLiteral("%1_%2.tif").arg(name).arg(z + 1));
            cv::imwrite(files.last().toStdString(), slice);
        }
        return files;
    }

    static QPushButton *button(QWidget &w, const QString &text)
    {
        for (auto *b : w.findChildren<QPushButton *>())
            if (b->text().startsWith(text))
                return b;
        return nullptr;
    }
    // The control in the row a visible label opens.
    template <typename Control>
    static Control *labelled(QWidget &w, const QString &text)
    {
        for (auto *label : w.findChildren<QLabel *>())
            if (label->text() == text && label->buddy())
                return qobject_cast<Control *>(label->buddy());
        return nullptr;
    }
    static bool says(QWidget &w, const QString &text)
    {
        for (auto *label : w.findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(text))
                return true;
        return false;
    }
    static SliceView *slice(QWidget &w, const QString &caption)
    {
        for (auto *view : w.findChildren<SliceView *>())
            if (view->caption().startsWith(caption))
                return view;
        return nullptr;
    }
    static bool idle(VolumeWindow &w) { return QTest::qWaitFor([&] { return !w.isBusy(); }, 60000); }

    void openBoth(VolumeWindow &w)
    {
        w.show();
        w.openReference(m_before);
        QVERIFY(idle(w));
        w.addScans(m_after);
        QVERIFY(idle(w));
        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        labelled<QSpinBox>(w, "Grid step")->setValue(7);
    }

private slots:
    void initTestCase()
    {
        setGraphicsCardForTesting(QStringLiteral("software"));     // never the real one
        m_before = slices("a", [](Place p) { return p; });
        // moved by 3, -1.5 and 2, and stretched by 2 percent along z
        m_after = slices("b", [](Place p) { return Place{p[0] - 3, p[1] + 1.5, 27 + (p[2] - 2 - 27) / 1.02}; });
    }

    void the_graphics_card_is_taken_only_when_ticked_and_not_by_a_project()
    {
        VolumeWindow w;
        openBoth(w);
        QCheckBox *card = nullptr;
        for (auto *box : w.findChildren<QCheckBox *>())
            if (box->text() == QLatin1String("Use the graphics card"))
                card = box;
        QVERIFY(card && !card->isChecked() && card->isVisibleTo(&w));
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QVERIFY(says(w, "points measured") && !says(w, "graphics card"));

        card->click();
        QVERIFY(says(w, "matched on the graphics card"));
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        // on the software driver, or why not where there is no library for it
        QVERIFY(says(w, "were matched on the graphics card, llvmpipe") || says(w, "The graphics card could not be used"));

        VolumeWindow other;
        other.setSession(w.session());
        for (auto *box : other.findChildren<QCheckBox *>())
            QVERIFY(box->text() != QLatin1String("Use the graphics card") || !box->isChecked());
    }

    void each_step_is_offered_when_the_one_before_it_is_done()
    {
        VolumeWindow w;
        w.show();
        QVERIFY(!button(w, "Measure")->isEnabled());
        QVERIFY(!button(w, "Save")->isEnabled());
        QVERIFY(says(w, "Open a reference volume first"));
        w.openReference(m_before);
        QVERIFY(!button(w, "Open Reference")->isEnabled());
        QVERIFY(idle(w));
        QVERIFY(says(w, "72 x 60 x 54 voxels: x along a row, y down the rows, z from slice to slice"));
        QVERIFY(!button(w, "Measure")->isEnabled());
        w.addScans(m_after);
        QVERIFY(idle(w));
        QVERIFY(button(w, "Measure")->isEnabled());
        QVERIFY(says(w, "of memory"));
    }

    void a_file_that_is_no_volume_is_refused_and_the_open_one_stays()
    {
        VolumeWindow w;
        w.show();
        w.openReference(m_before);
        QVERIFY(idle(w));
        QSignalSpy said(&w, &VolumeWindow::said);
        w.openReference({m_before.first()});
        QVERIFY(idle(w));
        QVERIFY(says(w, "one slice only"));
        QVERIFY(said.last().first().toString().contains(QStringLiteral("one slice only")));
        QVERIFY(slice(w, "x to the right, y down")->caption().endsWith(QStringLiteral("of 53")));
    }

    void settings_that_can_place_no_point_say_so_and_cannot_be_run()
    {
        VolumeWindow w;
        openBoth(w);
        QVERIFY(says(w, "points, "));
        labelled<QSpinBox>(w, "Subset radius")->setValue(30);
        QVERIFY(says(w, "Choose a smaller subset"));
        QVERIFY(!button(w, "Measure")->isEnabled());
        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        QVERIFY(button(w, "Measure")->isEnabled());
        labelled<QSpinBox>(w, "Strain radius")->setValue(8);
        QVERIFY(says(w, "too few neighbors"));
    }

    void a_measurement_is_shown_read_out_and_saved()
    {
        VolumeWindow w;
        openBoth(w);
        labelled<QDoubleSpinBox>(w, "Voxel side")->setValue(0.01);
        button(w, "Measure")->click();
        QVERIFY(w.isBusy());
        QVERIFY(idle(w));
        QVERIFY(says(w, "points measured"));
        QVERIFY(w.result().solved > 0.7 * w.result().points.size());

        SliceView *flat = slice(w, "x to the right, y down");
        QTest::mouseClick(flat, Qt::LeftButton, {}, flat->toWidget(38, 31).toPoint());
        QVERIFY(says(w, "Voxel 38, 31, 27"));
        QVERIFY(says(w, "Nearest point: 38, 31, 24"));
        const VolumePoint *p = flat->pointAt({38, 31, 27});
        QVERIFY(p && p->solved);
        QVERIFY(std::abs(p->u - 3) < 0.03 && std::abs(p->v + 1.5) < 0.03);
        QVERIFY(says(w, QStringLiteral("Moved %1, %2, %3 voxels").arg(p->u, 0, 'f', 3).arg(p->v, 0, 'f', 3).arg(p->w, 0, 'f', 3)));
        QVERIFY(says(w, QStringLiteral("which is %1").arg(p->u * 0.01, 0, 'g', 4)));

        // the map: what is measured is colored, and in that color
        QComboBox *map = nullptr;
        for (auto *box : w.findChildren<QComboBox *>())
            if (box->findText(QStringLiteral("Strain zz")) >= 0)
                map = box;
        QVERIFY(map && map->isEnabled());
        map->setCurrentText(QStringLiteral("Strain zz"));
        auto *scale = w.findChild<ColorScale *>();
        QCOMPARE(scale->labels().size(), 5);
        QCOMPARE(scale->labels().at(2), QStringLiteral("0"));
        QVERIFY(std::abs(p->strain[2] - 0.0202) < 1e-3);
        const QPoint beside = flat->toWidget(40, 33).toPoint();
        const QColor stretched = flat->grab().toImage().pixelColor(beside);
        QVERIFY2(stretched.red() > stretched.blue() + 20, qPrintable(stretched.name()));

        // left out, the average movement leaves nearly nothing of u
        map->setCurrentText(QStringLiteral("Movement along x"));
        const double before = scale->labels().first().toDouble();
        QCheckBox *leave = nullptr;
        for (auto *box : w.findChildren<QCheckBox *>())
            if (box->text().startsWith(QStringLiteral("Leave out the average")))
                leave = box;
        QVERIFY(leave && leave->isEnabled());
        leave->click();
        QVERIFY(before > 2.9 && std::abs(scale->labels().first().toDouble()) < 0.1);
        QVERIFY(says(w, "The average movement, 3.00, -1.50"));

        const QString path = m_dir.filePath("r.vtu");
        w.save(path);
        QVERIFY(QFileInfo(path).size() > 1000);
        QVERIFY(says(w, "Saved r.vtu"));
        w.save(m_dir.filePath("none/r.vtu"));
        QVERIFY(says(w, "Could not write"));
    }

    void a_volume_from_tomviz_brings_its_voxel_size_and_keeps_its_proportions()
    {
        VolumeWindow w;
        w.resize(1100, 800);
        w.show();
        labelled<QDoubleSpinBox>(w, "Voxel side")->setValue(0.5);
        w.openReference({QStringLiteral(SURVIEW_TEST_FIXTURES "/volume_flat_um.emd")});
        QVERIFY(idle(w));
        QCOMPARE(labelled<QDoubleSpinBox>(w, "Voxel side")->value(), 0.003);
        QVERIFY(says(w, "volume_flat_um.emd (Density)"));
        QVERIFY(says(w, "0.003 x 0.003 x 0.0075 mm"));
        QVERIFY(says(w, "along x"));
        // 6 slices 2.5 times as thick as the 5 rows are high: 15 to 5
        SliceView *side = slice(w, "z to the right, y down");
        const QPointF across = side->toWidget(5, 4) - side->toWidget(0, 0);
        QVERIFY2(std::abs(across.x() / across.y() - 5 * 2.5 / 4) < 1e-6,
                 qPrintable(QString::number(across.x() / across.y())));
        // that size was the file's, so it goes with the file; one typed by hand stays
        w.openReference(m_before);
        QVERIFY(idle(w));
        QCOMPARE(labelled<QDoubleSpinBox>(w, "Voxel side")->value(), 0.0);
        labelled<QDoubleSpinBox>(w, "Voxel side")->setValue(0.5);
        w.openReference(m_before);
        QVERIFY(idle(w));
        QCOMPARE(labelled<QDoubleSpinBox>(w, "Voxel side")->value(), 0.5);
    }

    void the_map_lies_on_the_reference_only_and_goes_with_its_volumes()
    {
        VolumeWindow w;
        openBoth(w);
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        SliceView *flat = slice(w, "x to the right, y down");
        QVERIFY(flat->pointAt({38, 31, 27}));
        QComboBox *shown = nullptr;
        for (auto *box : w.findChildren<QComboBox *>())
            if (box->findText(QStringLiteral("Scan chosen in the list")) >= 0)
                shown = box;
        shown->setCurrentIndex(1);
        QVERIFY(!flat->pointAt({38, 31, 27}));
        QVERIFY(says(w, "The map belongs to the reference volume"));
        QVERIFY(w.findChild<ColorScale *>()->labels().isEmpty());
        shown->setCurrentIndex(0);
        QVERIFY(flat->pointAt({38, 31, 27}));

        w.addScans(m_before);
        QVERIFY(idle(w));
        shown->setCurrentIndex(0);
        QVERIFY(!flat->pointAt({38, 31, 27}));
        QVERIFY(!button(w, "Save")->isEnabled());
        QVERIFY(!says(w, "points measured"));
    }

    void the_three_slices_and_their_sliders_move_together()
    {
        VolumeWindow w;
        w.show();
        w.openReference(m_before);
        QVERIFY(idle(w));
        SliceView *flat = slice(w, "x to the right, y down"), *side = slice(w, "z to the right, y down"),
                  *below = slice(w, "x to the right, z down");
        QVERIFY(flat && side && below);
        QTest::mouseClick(side, Qt::LeftButton, {}, side->toWidget(40, 13).toPoint());    // z 40, y 13
        QVERIFY(flat->caption().endsWith(QStringLiteral("z = 40 of 53")));
        QVERIFY(below->caption().endsWith(QStringLiteral("y = 13 of 59")));
        QVERIFY(side->caption().endsWith(QStringLiteral("x = 36 of 71")));
        for (auto *slider : w.findChildren<QSlider *>())
            if (slider->maximum() == 71)
                slider->setValue(9);
        QVERIFY(side->caption().endsWith(QStringLiteral("x = 9 of 71")));
        QVERIFY(says(w, "Voxel 9, 13, 40"));
        // the gray under the crosshair is the file's own
        const cv::Mat file = cv::imread(m_before.at(40).toStdString(), cv::IMREAD_UNCHANGED);
        QVERIFY(says(w, QStringLiteral("gray value %1").arg(file.at<ushort>(13, 9))));
    }

    void a_box_dragged_on_two_slices_is_the_box_measured()
    {
        VolumeWindow w;
        openBoth(w);
        button(w, "Draw the Box")->click();
        QVERIFY(says(w, "Drag over a slice"));
        QCOMPARE(labelled<QComboBox>(w, "Show") ? labelled<QComboBox>(w, "Show")->currentIndex() : -1, 0);
        const auto drag = [](SliceView *view, QPointF from, QPointF to) {
            QTest::mousePress(view, Qt::LeftButton, {}, from.toPoint());
            QMouseEvent move(QEvent::MouseMove, to, view->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(view, &move);
            QTest::mouseRelease(view, Qt::LeftButton, {}, to.toPoint());
        };
        SliceView *flat = slice(w, "x to the right, y down"), *side = slice(w, "z to the right, y down");
        drag(flat, flat->toWidget(50, 40), flat->toWidget(20, 15));         // from the far corner
        VolumeBox box = w.settings().box;
        QCOMPARE(box, (VolumeBox{{20, 15, 0}, {50, 40, 53}}));
        drag(side, side->toWidget(12, 16), side->toWidget(41, 44));
        QCOMPARE(w.settings().box, (VolumeBox{{20, 16, 12}, {50, 44, 41}}));
        button(w, "Draw the Box")->click();
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        for (const VolumePoint &p : w.result().points)
            QVERIFY(p.x >= 20 && p.x <= 50 && p.y >= 16 && p.y <= 44 && p.z >= 12 && p.z <= 41);
        button(w, "Whole Volume")->click();
        QCOMPARE(w.settings().box, (VolumeBox{{0, 0, 0}, {71, 59, 53}}));
    }

    void a_box_kept_as_still_ground_takes_the_scanners_change_out()
    {
        VolumeWindow w;
        openBoth(w);
        QVERIFY(says(w, "press Box Is Still Ground"));
        QVERIFY(!button(w, "Box Is Still Ground")->isEnabled());     // the whole scan is no ground
        QVERIFY(!button(w, "No Still Ground")->isEnabled());
        labelled<QSpinBox>(w, "Box, z from")->setValue(40);          // 14 deep, and a cube is 17
        QVERIFY(!button(w, "Box Is Still Ground")->isEnabled());
        labelled<QSpinBox>(w, "Box, z from")->setValue(26);
        button(w, "Box Is Still Ground")->click();
        const VolumeBox ground{{0, 0, 26}, {71, 59, 53}};
        QCOMPARE(w.settings().ground, QVector<VolumeBox>{ground});
        QCOMPARE(w.settings().box, (VolumeBox{{0, 0, 0}, {71, 59, 53}}));
        QVERIFY(says(w, "drawn in blue"));
        SliceView *side = slice(w, "x to the right, z down");
        if (!side)
            side = slice(w, "z to the right, y down");
        const QImage seen = side->grab().toImage();
        int blue = 0;
        for (int y = 0; y < seen.height(); y++)
            for (int x = 0; x < seen.width(); x++)
                blue += seen.pixelColor(x, y) == QColor(0x4d, 0xd0, 0xe1);
        QVERIFY2(blue > 100, qPrintable(QString::number(blue)));

        labelled<QSpinBox>(w, "Subset radius")->setValue(14);        // too large for it now
        QVERIFY(says(w, "The still ground is"));
        QVERIFY(!button(w, "Measure")->isEnabled());
        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QVERIFY2(w.result().drift.isValid(), qPrintable(w.result().failure));
        QVERIFY(says(w, "The scanner's own change was taken out"));
        QCOMPARE(w.session().settings.ground, QVector<VolumeBox>{ground});

        button(w, "No Still Ground")->click();
        QVERIFY(w.settings().ground.isEmpty());
        // another volume, and a box on the last one means nothing there
        labelled<QSpinBox>(w, "Box, z from")->setValue(26);
        button(w, "Box Is Still Ground")->click();
        w.openReference(m_after);
        QVERIFY(idle(w));
        QVERIFY(w.settings().ground.isEmpty());
    }

    void a_series_is_listed_measured_and_looked_at_scan_by_scan()
    {
        // whole volumes in one file each, given out of order, stretched further each time
        QStringList files;
        for (int i : {10, 2, 1}) {
            const double t = i == 10 ? 3 : i;
            const Volume v = scan(SimulatedMaterial(), kSize, [t](Place p) { return Place{p[0] - 0.8 * t, p[1], 27 + (p[2] - 27) / (1 + 0.01 * t)}; });
            std::vector<cv::Mat> pages;
            for (int z = 0; z < kSize[2]; z++) {
                pages.emplace_back(kSize[1], kSize[0], CV_16U);
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++)
                        pages.back().at<ushort>(y, x) = ushort(std::clamp(10.0 * v.at(x, y, z), 0.0, 65535.0));
            }
            files << m_dir.filePath(QStringLiteral("day_%1.tif").arg(i));
            QVERIFY(cv::imwritemulti(files.last().toStdString(), pages));
        }
        VolumeWindow w;
        w.show();
        w.openReference(m_before);
        QVERIFY(idle(w));
        w.addScans({files.first(), m_after.first()});
        QVERIFY(idle(w));
        QVERIFY(says(w, "Choose files of one kind at a time"));
        w.addScans(files);
        QVERIFY(idle(w));
        auto *list = w.findChild<QTableWidget *>();
        QCOMPARE(list->rowCount(), 4);
        QVERIFY(list->item(0, 0)->text().startsWith(QStringLiteral("Reference: ")));
        QCOMPARE(list->item(1, 0)->text(), QStringLiteral("day_1.tif"));
        QCOMPARE(list->item(3, 0)->text(), QStringLiteral("day_10.tif"));

        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        labelled<QSpinBox>(w, "Grid step")->setValue(9);
        labelled<QSpinBox>(w, "Strain radius")->setValue(28);
        QStringList log;
        connect(&w, &VolumeWindow::said, this, [&](const QString &s) { log << s; });
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QCOMPARE(w.results().size(), 3);
        QCOMPARE(log.size(), 3);
        QVERIFY(log.first().startsWith(QStringLiteral("day_1.tif: ")));
        QVERIFY(list->item(1, 3)->text().contains(QStringLiteral(" of ")));

        // the scan chosen is the one looked at, on one scale for all of them
        QComboBox *map = nullptr;
        for (auto *box : w.findChildren<QComboBox *>())
            if (box->findText(QStringLiteral("Strain zz")) >= 0)
                map = box;
        QVERIFY(map);
        map->setCurrentText(QStringLiteral("Strain zz"));
        auto *scale = w.findChild<ColorScale *>();
        const QStringList labels = scale->labels();
        list->setCurrentCell(2, 0);
        QVERIFY(idle(w));
        QCOMPARE(map->currentText(), QStringLiteral("Strain zz"));
        QCOMPARE(scale->labels(), labels);
        QVERIFY(std::abs(labels.first().toDouble()) > 0.028);
        QVERIFY(says(w, "day_2.tif: "));
        QVERIFY(w.result().target.name == QStringLiteral("day_2.tif"));
        const VolumePoint &p = w.result().points.at(w.result().points.size() / 2);
        QVERIFY(std::abs(p.u - 1.6f) < 0.03f);

        // times and forces are typed, in hours, and change no measurement
        QSignalSpy curves(&w, &VolumeWindow::curvesChanged);
        list->item(1, 1)->setText(QStringLiteral("24"));
        list->item(2, 1)->setText(QStringLiteral("48"));
        list->item(3, 1)->setText(QStringLiteral("240"));
        list->item(3, 2)->setText(QStringLiteral("19.6"));
        list->item(2, 2)->setText(QStringLiteral("many"));
        QCOMPARE(curves.size(), 4);
        QCOMPARE(list->item(2, 2)->text(), QString());
        QCOMPARE(w.scans().at(2).seconds, std::optional(240 * 3600.0));
        QCOMPARE(w.scans().at(2).newtons, std::optional(19.6));
        labelled<QComboBox>(w, "Times in")->setCurrentText(QStringLiteral("days"));
        QCOMPARE(list->item(3, 1)->text(), QStringLiteral("10"));
        QCOMPARE(w.scans().at(2).seconds, std::optional(240 * 3600.0));
        QCOMPARE(w.results().size(), 3);
        bool found = false;
        for (const Series &s : w.curves()) {
            if (s.name != QStringLiteral("Strain zz, average"))
                continue;
            found = true;
            for (int i = 0; i < 3; i++)
                QVERIFY(std::abs(s.points.at(i).value - 0.01 * (i + 1)) < 0.002);
        }
        QVERIFY(found);
        QCOMPARE(w.times().frames.at(1).seconds, 48 * 3600.0);

        w.save(m_dir.filePath("creep.pvd"));
        QVERIFY(QFileInfo::exists(m_dir.filePath("creep_03.vtu")));
        QVERIFY(says(w, "Its time axis is in seconds"));

        // a file that is not what it was when it was added
        QVERIFY(QFile::remove(files.at(1)));
        QVERIFY(QFile::copy(files.at(0), files.at(1)));
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QVERIFY(w.results().at(1).failure.contains(QStringLiteral("not the file it was")));
        QVERIFY(w.results().at(2).solved > 0);

        // one taken out takes the results with it
        list->setCurrentCell(2, 0);
        QVERIFY(idle(w));
        button(w, "Remove")->click();
        QCOMPARE(w.scans().size(), 2);
        QCOMPARE(list->rowCount(), 3);
        QCOMPARE(list->item(2, 1)->text(), QStringLiteral("10"));
        QVERIFY(w.results().isEmpty() && w.curves().isEmpty());
        QVERIFY(!button(w, "Save")->isEnabled());
    }

    void stop_ends_a_run_and_closing_the_window_does_too()
    {
        VolumeWindow w;
        openBoth(w);
        labelled<QSpinBox>(w, "Grid step")->setValue(2);
        button(w, "Measure")->click();
        QVERIFY(QTest::qWaitFor([&] { return says(w, "measuring: "); }, 20000));
        button(w, "Stop")->click();
        QVERIFY(idle(w));
        QVERIFY(w.result().cancelled);
        // in points, not seconds: the memory-checked build is ten times slower
        QVERIFY2(4 * w.result().solved < w.result().points.size(),
                 qPrintable(QStringLiteral("%1 of %2").arg(w.result().solved).arg(w.result().points.size())));
        QVERIFY(says(w, "Stopped before the end"));
        button(w, "Measure")->click();
        button(w, "Stop")->click();         // before it has begun
        QVERIFY(idle(w));
        QVERIFY(says(w, "Stopped before"));
        auto *closing = new VolumeWindow;
        openBoth(*closing);
        button(*closing, "Measure")->click();
        delete closing;
    }

    void the_color_scale_tells_its_own_ends_apart()
    {
        // a specimen carried two voxels along, to a ten thousandth: it said 2 five times
        ColorScale scale;
        scale.resize(scale.sizeHint());
        scale.show(1.99985, 2.0001, QStringLiteral("voxels"), false, [](double) { return qRgb(9, 9, 9); });
        const QStringList labels = scale.labels();
        QVERIFY(labels.size() >= 4);
        QCOMPARE(QSet<QString>(labels.begin(), labels.end()).size(), labels.size());
        QVERIFY(std::abs(labels.first().toDouble() - 2.0001) < 1e-5 && std::abs(labels.last().toDouble() - 1.99985) < 1e-5);
        // and there is room for them beside the bar
        for (const QString &one : labels)
            QVERIFY(scale.minimumWidth() >= 30 + scale.fontMetrics().horizontalAdvance(one));
        scale.show(-1, 1, QStringLiteral("voxels"), false, [](double) { return qRgb(9, 9, 9); });
        QCOMPARE(scale.labels().at(1), QStringLiteral("0.5"));
    }

    void what_is_not_the_specimen_is_shown_and_left_out()
    {
        // the same material as a column, 15 to 56 along x, with nothing around or below it
        const auto column = [](Place p) { return p[0] >= 15 && p[0] <= 56 && p[2] <= kSize[2] - 4; };
        const auto made = [&](const QString &name, double by) {
            const Volume v = scan(SimulatedMaterial(), kSize, [&](Place p) { return Place{p[0] - by, p[1], p[2]}; });
            QStringList files;
            for (int z = 0; z < kSize[2]; z++) {
                cv::Mat slice(kSize[1], kSize[0], CV_16U, cv::Scalar(0));
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++)
                        if (column({x - by, double(y), double(z)}))
                            slice.at<ushort>(y, x) = ushort(20000 + std::clamp(10.0 * v.at(x, y, z), 0.0, 40000.0));
                files << m_dir.filePath(QStringLiteral("%1_%2.tif").arg(name).arg(z + 1));
                cv::imwrite(files.last().toStdString(), slice);
            }
            return files;
        };
        VolumeWindow w;
        const auto found = [&] { return QTest::qWaitFor([&] { return !w.isFinding(); }, 60000); };
        w.show();
        w.openReference(made("c", 0));
        QVERIFY(idle(w));
        w.addScans(made("d", 2));
        QVERIFY(idle(w));
        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        labelled<QSpinBox>(w, "Grid step")->setValue(7);
        QVERIFY(says(w, "Say what the specimen is, and they are left out"));
        QVERIFY(!button(w, "Open Marking Volume")->isVisible());

        auto *is = labelled<QComboBox>(w, "Specimen is");
        const auto pixel = [&](int x) {
            SliceView *view = slice(w, "x to the right, y down");
            const QPointF at = view->toWidget(x, 9);
            return view->grab().toImage().pixelColor(at.toPoint());
        };
        for (auto *box : w.findChildren<QComboBox *>())
            if (box->currentText() == QStringLiteral("Reference volume") || box->currentText() == QStringLiteral("Scan chosen in the list"))
                box->setCurrentIndex(0);
        is->setCurrentIndex(1);
        QVERIFY(says(w, "Finding the specimen") && !button(w, "Measure")->isEnabled());
        QVERIFY(found());
        QVERIFY(says(w, "55.1 % of the volume, inside the line in the slices"));
        QVERIFY(says(w, "points in the specimen, each followed"));
        QVERIFY(button(w, "Measure")->isEnabled());
        // the line stands on the column's first voxel, and nowhere else
        const QColor line = pixel(15);
        QVERIFY2(line.green() > line.red() + 80, qPrintable(line.name()));
        QVERIFY(std::abs(pixel(25).green() - pixel(25).red()) < 20);
        w.goTo({30, 30, kSize[2] - 1});
        QVERIFY(pixel(15).green() < 20);
        is->setCurrentIndex(0);
        w.goTo({30, 30, 20});
        QVERIFY(pixel(15).green() - pixel(15).red() < 20);
        is->setCurrentIndex(1);
        QVERIFY(found());

        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QVERIFY(w.result().outside > 0 && w.result().solved == w.result().tried());
        QVERIFY(says(w, "points in the specimen measured"));
        QCOMPARE(w.findChild<QTableWidget *>()->item(1, 3)->text(),
                 QStringLiteral("%1 of %2").arg(w.result().solved).arg(w.result().tried()));
        w.goTo({9, 30, 27});
        QVERIFY(says(w, "Not in the specimen, so nothing was measured"));
        w.goTo({18, 30, 27});
        QVERIFY(says(w, "% of its cube is the specimen"));

        // kept with a project, and gone with the volume it belongs to
        const VolumeSession kept = w.session();
        QVERIFY(kept.settings.material.rule == VolumeMaterial::Rule::GrayValues && kept.settings.material.most > kept.settings.material.least);
        VolumeWindow again;
        again.show();
        again.setSession(kept);
        QVERIFY(idle(again));
        QVERIFY(QTest::qWaitFor([&] { return !again.isFinding(); }, 60000));
        QVERIFY(says(again, "55.1 % of the volume"));
        QCOMPARE(again.settings().material.least, kept.settings.material.least);

        // another program's volume of another size says why it will not do
        w.setMaterialFile({m_before.first()});
        QVERIFY(found());
        QVERIFY(says(w, "one slice only") && !button(w, "Measure")->isEnabled());
        w.setMaterialFile(m_before);
        QVERIFY(found());
        QVERIFY(says(w, "99.9 % of the volume") && button(w, "Measure")->isEnabled());

        // one that numbers the parts: the column 1, what is beside it 2, below it nothing, and
        // one of thin walls, hardly a voxel of which is clear of an edge
        const auto marking = [&](const QString &name, const auto &label) {
            QStringList files;
            for (int z = 0; z < kSize[2]; z++) {
                cv::Mat slice(kSize[1], kSize[0], CV_8U, cv::Scalar(0));
                for (int y = 0; y < kSize[1]; y++)
                    for (int x = 0; x < kSize[0]; x++)
                        slice.at<uchar>(y, x) = uchar(label(x, y, z));
                files << m_dir.filePath(QStringLiteral("%1_%2.png").arg(name).arg(z + 1));
                cv::imwrite(files.last().toStdString(), slice);
            }
            return files;
        };
        auto *mark = labelled<QComboBox>(w, "Its mark is");
        QVERIFY(!mark->isVisible());
        w.setMaterialFile(marking("parts", [&](int x, int y, int z) { return column({double(x), double(y), double(z)}) ? 1 : x > 56 ? 2 : 0; }));
        QVERIFY(found());
        QVERIFY(says(w, "The file has 2 marks, and all of them count"));
        QVERIFY(mark->isVisible() && mark->count() == 3);
        QVERIFY(mark->itemText(1).startsWith(QStringLiteral("1 (55.1 %")));
        mark->setCurrentIndex(1);
        QVERIFY(says(w, "Finding the specimen") && found());
        QVERIFY(says(w, "55.1 % of the volume, inside") && !says(w, "all of them count") && !says(w, "clear of an edge"));
        QVERIFY(mark->isVisible() && mark->count() == 3 && mark->currentIndex() == 1);
        QCOMPARE(w.settings().material.mark, 1);
        again.setSession(w.session());
        QVERIFY(idle(again) && QTest::qWaitFor([&] { return !again.isFinding(); }, 60000));
        QCOMPARE(again.settings().material.mark, 1);
        QVERIFY(labelled<QComboBox>(again, "Its mark is")->isVisible());
        w.setMaterialFile(marking("walls", [](int x, int, int) { return x % 9 < 5; }));
        QVERIFY(found());
        QCOMPARE(w.settings().material.mark, 0);        // the last file's says nothing of this one's
        QVERIFY(!mark->isVisible());
        QVERIFY(says(w, "of it lies clear of an edge") && says(w, "fill them in the marking volume"));

        QSignalSpy said(&w, &VolumeWindow::said);
        w.openReference(m_before);
        QVERIFY(idle(w));
        QVERIFY(!w.settings().material.isChosen());
        bool told = false;
        for (const auto &call : said)
            told = told || call.first().toString().contains(QStringLiteral("Everything counts as the specimen again"));
        QVERIFY(told);
    }

    static QTableWidget *landmarks(QWidget &w)
    {
        for (auto *table : w.findChildren<QTableWidget *>())
            if (table->columnCount() == 4 && table->horizontalHeaderItem(0)->text() == QStringLiteral("Landmark"))
                return table;
        return nullptr;
    }
    // Pixels of a landmark's color within 12 of where a voxel is drawn.
    static int drawnAt(SliceView *view, double right, double down)
    {
        const QImage shown = view->grab().toImage();
        const QPointF at = view->toWidget(right, down) * shown.devicePixelRatio();
        int found = 0;
        for (int y = int(at.y()) - 12; y <= int(at.y()) + 12; y++)
            for (int x = int(at.x()) - 12; x <= int(at.x()) + 12; x++)
                if (shown.rect().contains(x, y)) {
                    const QColor c = shown.pixelColor(x, y);
                    found += c.red() > 200 && c.green() < 130 && c.blue() > 200;
                }
        return found;
    }
    static bool wasTold(const QSignalSpy &said, const QString &text)
    {
        return std::any_of(said.begin(), said.end(), [&](const auto &call) { return call.first().toString().contains(text); });
    }

private slots:
    void a_landmark_is_marked_where_the_slices_meet_named_and_typed_finer()
    {
        VolumeWindow w;
        w.show();
        QVERIFY(!button(w, "Mark Landmark")->isEnabled());
        w.openReference(m_before);
        QVERIFY(idle(w));
        QSignalSpy said(&w, &VolumeWindow::said);
        w.goTo({20, 31, 12});
        button(w, "Mark Landmark")->click();
        w.goTo({50, 10, 40});
        button(w, "Mark Landmark")->click();
        QTableWidget *table = landmarks(w);
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 0)->text(), QStringLiteral("L1"));
        table->item(0, 0)->setText(QStringLiteral(" left  pin "));
        table->item(0, 3)->setText(QStringLiteral("12.5"));
        const QVector<VolumeLandmark> kept = w.session().landmarks;
        QCOMPARE(kept.at(0).name, QStringLiteral("left pin"));
        QCOMPARE(kept.at(0).at, (std::array<double, 3>{20, 31, 12.5}));
        QCOMPARE(kept.at(1).at, (std::array<double, 3>{50, 10, 40}));

        // refused, said, and what was there put back
        table->item(1, 0)->setText(QStringLiteral("Left Pin"));
        QCOMPARE(table->item(1, 0)->text(), QStringLiteral("L2"));
        QVERIFY(wasTold(said, QStringLiteral("already a landmark named left pin")));
        table->item(1, 2)->setText(QStringLiteral("60"));
        QCOMPARE(table->item(1, 2)->text(), QStringLiteral("10"));
        table->item(1, 1)->setText(QStringLiteral("here"));
        QCOMPARE(table->item(1, 1)->text(), QStringLiteral("50"));
        QCOMPARE(w.session().landmarks.at(1).at, (std::array<double, 3>{50, 10, 40}));

        // choosing one in the list goes there; removing takes that one
        table->setCurrentCell(1, 0);
        table->setCurrentCell(0, 0);
        QVERIFY(slice(w, "x to the right, y down")->caption().contains(QStringLiteral("z = 13 of")));
        button(w, "Remove Landmark")->click();
        QCOMPARE(w.session().landmarks.size(), 1);
        QCOMPARE(w.session().landmarks.at(0).name, QStringLiteral("L2"));
    }

    void a_landmark_is_drawn_in_the_slices_through_it_and_on_the_reference_only()
    {
        VolumeWindow w;
        openBoth(w);
        QVERIFY(!button(w, "Mark Landmark")->isEnabled());      // the scan just added is shown
        QVERIFY(says(w, "Show the reference volume to mark one"));
        labelled<QComboBox>(w, "Show")->setCurrentIndex(0);
        w.goTo({20, 31, 12});
        button(w, "Mark Landmark")->click();
        w.goTo({60, 50, 45});       // the lines of the slices out of the way
        SliceView *xy = slice(w, "x to the right, y down");
        const int beside = drawnAt(xy, 20, 31);
        w.goTo({60, 50, 12});
        QVERIFY2(drawnAt(xy, 20, 31) > 20, qPrintable(QString::number(drawnAt(xy, 20, 31))));
        QVERIFY2(beside < drawnAt(xy, 20, 31) / 2, qPrintable(QString::number(beside)));
        QCOMPARE(drawnAt(xy, 31, 20), 0);
        w.grab().save(qEnvironmentVariable("SURVIEW_TEST_PICTURE", m_dir.filePath("window.png")));
        w.goTo({20, 50, 45});
        QVERIFY(drawnAt(slice(w, "z to the right, y down"), 12, 31) > 20);

        // the later scan shows the specimen where it moved to
        labelled<QComboBox>(w, "Show")->setCurrentIndex(1);
        QVERIFY(idle(w));
        w.goTo({60, 50, 12});
        QCOMPARE(drawnAt(xy, 20, 31), 0);
        QVERIFY(!button(w, "Mark Landmark")->isEnabled());
        QVERIFY(says(w, "Show the reference volume to mark one"));
        landmarks(w)->setCurrentCell(-1, -1);
        landmarks(w)->setCurrentCell(0, 0);
        QVERIFY(idle(w));
        QCOMPARE(labelled<QComboBox>(w, "Show")->currentIndex(), 0);
    }

    void landmarks_go_into_the_saved_file_even_when_marked_after_the_run()
    {
        VolumeWindow w;
        openBoth(w);
        labelled<QComboBox>(w, "Show")->setCurrentIndex(0);
        w.goTo({8, 9, 10});
        button(w, "Mark Landmark")->click();
        button(w, "Measure")->click();
        QVERIFY(idle(w));
        QVERIFY(w.result().solved > 0);
        w.goTo({20, 31, 12});
        button(w, "Mark Landmark")->click();
        QVERIFY(w.result().solved > 0);
        const QString path = m_dir.filePath("marked.vtu");
        w.save(path);
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(path.toLocal8Bit().constData());
        reader->Update();
        vtkDataArray *marked = reader->GetOutput()->GetFieldData()->GetArray("landmark_voxels");
        QVERIFY(marked && marked->GetNumberOfTuples() == 2);
        QCOMPARE(marked->GetComponent(0, 1), 9.0);
        QCOMPARE(marked->GetComponent(1, 1), 31.0);
    }

    void landmarks_stay_with_their_volume_and_their_project()
    {
        VolumeWindow w;
        w.show();
        w.openReference(m_before);
        QVERIFY(idle(w));
        w.goTo({20, 31, 12});
        button(w, "Mark Landmark")->click();
        VolumeSession kept = w.session();
        kept.landmarks << VolumeLandmark{QStringLiteral("outside"), {20, 31, 54}};

        VolumeWindow again;
        again.show();
        QSignalSpy told(&again, &VolumeWindow::said);
        again.setSession(kept);
        QVERIFY(idle(again));
        QCOMPARE(again.session().landmarks.size(), 1);
        QCOMPARE(landmarks(again)->rowCount(), 1);
        QVERIFY(wasTold(told, QStringLiteral("left out")));

        QSignalSpy said(&w, &VolumeWindow::said);
        w.openReference(m_after);
        QVERIFY(idle(w));
        QVERIFY(w.session().landmarks.isEmpty());
        QCOMPARE(landmarks(w)->rowCount(), 0);
        QVERIFY(wasTold(said, QStringLiteral("landmarks were taken off")));
        w.setSession(kept);
        QVERIFY(idle(w));
        w.setSession({});
        QCOMPARE(landmarks(w)->rowCount(), 0);
    }
};

QTEST_MAIN(TestVolumeWindow)
#include "test_volume_window.moc"
