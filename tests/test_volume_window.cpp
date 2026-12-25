// The window for measuring inside a specimen, driven by its own buttons, boxes and
// slices, on two simulated scans saved as slice files.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: the map drawn over the
// second volume; a map kept when another volume is opened; one side of a dragged
// box lost, or a box dragged backward; the average movement not left out; the map in
// one gray; Stop doing nothing.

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
#include <QTemporaryDir>
#include <QtTest>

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
        const Volume v = scan({}, kSize, from);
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
        w.openTarget(m_after);
        QVERIFY(idle(w));
        labelled<QSpinBox>(w, "Subset radius")->setValue(8);
        labelled<QSpinBox>(w, "Grid step")->setValue(7);
    }

private slots:
    void initTestCase()
    {
        m_before = slices("a", [](Place p) { return p; });
        // moved by 3, -1.5 and 2, and stretched by 2 percent along z
        m_after = slices("b", [](Place p) { return Place{p[0] - 3, p[1] + 1.5, 27 + (p[2] - 2 - 27) / 1.02}; });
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
        w.openTarget(m_after);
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
            if (box->text().startsWith(QStringLiteral("Leave out")))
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
            if (box->findText(QStringLiteral("Second volume")) >= 0)
                shown = box;
        shown->setCurrentIndex(1);
        QVERIFY(!flat->pointAt({38, 31, 27}));
        QVERIFY(says(w, "The map belongs to the reference volume"));
        QVERIFY(w.findChild<ColorScale *>()->labels().isEmpty());
        shown->setCurrentIndex(0);
        QVERIFY(flat->pointAt({38, 31, 27}));

        w.openTarget(m_before);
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

    void stop_ends_a_run_and_closing_the_window_does_too()
    {
        VolumeWindow w;
        openBoth(w);
        labelled<QSpinBox>(w, "Grid step")->setValue(2);
        button(w, "Measure")->click();
        QVERIFY(QTest::qWaitFor([&] { return says(w, "measuring: "); }, 20000));
        button(w, "Stop")->click();
        QElapsedTimer clock;
        clock.start();
        QVERIFY(idle(w));
        QVERIFY(clock.elapsed() < 5000);
        QVERIFY(w.result().cancelled);
        QVERIFY(says(w, "Stopped before the end"));
        auto *closing = new VolumeWindow;
        openBoth(*closing);
        button(*closing, "Measure")->click();
        delete closing;
    }
};

QTEST_MAIN(TestVolumeWindow)
#include "test_volume_window.moc"
