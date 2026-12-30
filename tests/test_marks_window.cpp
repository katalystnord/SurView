// The window for following separate marks, driven by its own buttons, list and
// picture, on simulated photographs.
//
// NEGATIVE CHECKS (2026-12-24), nine, each red: the result kept when a mark is said
// to stand still or is removed; lengths left pointing at other marks, or at none; the
// marks kept on another reference; two marks of one name; every photograph showing
// the first one's numbers; marks drawn where they were; a run of photographs that
// have since changed (not caught until the case looked for its report).
// With two cameras (2026-12-26), six more, each red: the result kept with other cameras; a
// photograph without a partner; the right picture's marks from the left one; a mark hidden
// on the left because the right lost it; Follow with no calibration; lengths left in px.

#include "core/Correlation.h"
#include "core/ImageRecord.h"
#include "gui/MarkView.h"
#include "gui/MarksWindow.h"

#include "mark_photos.h"
#include "stereo_mark_photos.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QScrollArea>
#include <QtTest>

class TestMarksWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    MarkScene m_scene;
    QStringList m_files;    // the reference first

    static ImageRecord record(const QString &path)
    {
        ImageRecord r;
        r.filePath = path;
        r.sha256 = path;    // any that differs from file to file
        return r;
    }
    static QPushButton *button(QWidget &w, const QString &text)
    {
        for (auto *b : w.findChildren<QPushButton *>())
            if (b->text().startsWith(text))
                return b;
        return nullptr;
    }
    static bool says(QWidget &w, const QString &text)
    {
        for (auto *label : w.findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(text))
                return true;
        return false;
    }
    static void press(QWidget &w, const QString &text)
    {
        QPushButton *b = button(w, text);
        QVERIFY2(b && b->isEnabled(), qPrintable(text));
        QTest::mouseClick(b, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!static_cast<MarksWindow &>(w).isBusy(), 30000);
    }
    static void clickPicture(MarksWindow &w, QPointF pixel, Qt::KeyboardModifiers keys = {})
    {
        auto *view = w.findChild<MarkView *>();
        QTest::mouseClick(view, Qt::LeftButton, keys, view->toWidget(pixel).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 30000);
    }
    static int row(MarksWindow &w, cv::Point2d at)
    {
        for (int i = 0; i < w.marks().size(); i++)
            if (std::hypot(w.marks()[i].at.x() - at.x, w.marks()[i].at.y() - at.y) < 1.5)
                return i;
        return -1;
    }
    void open(MarksWindow &w)
    {
        w.setPhotographs(record(m_files.first()), m_files.mid(1));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
    }

private slots:
    void initTestCase()
    {
        for (cv::Point2d at : {cv::Point2d(60, 60), {350, 70}, {90, 260}, {330, 250}, {140, 150}}) {
            DrawnMark m;
            m.at = at;
            m_scene.marks.push_back(m);
        }
        DrawnMark island;
        island.kind = DrawnMark::Island;
        island.at = {240, 150};
        island.size = 26;
        m_scene.marks.push_back(island);
        m_files << saveScene(m_scene, m_dir.filePath(QStringLiteral("f0.png")));
        for (int f = 1; f <= 3; f++) {
            MarkScene now = m_scene;
            now.marks[5].moved = {1.0 * f, 0};     // the length grows by a hundredth a frame
            now.camera(0, 2) = 7 * f;
            now.camera(1, 2) = -4 * f;
            now.marks[4].gone = f == 2;
            now.seed = unsigned(f);
            m_files << saveScene(now, m_dir.filePath(QStringLiteral("f%1.png").arg(f)));
        }
    }

    // Four marks on a sheet that is stretched, 2 per cent more along y in each photograph.
    void the_strain_between_the_marks_is_shown_on_the_photograph()
    {
        QStringList files;
        for (int f = 0; f < 3; f++) {
            MarkScene scene;
            for (cv::Point2d at : {cv::Point2d(80, 60), {330, 75}, {95, 250}, {310, 235}, {200, 150}}) {
                DrawnMark m;
                m.at = at;
                m.moved = {-0.005 * f * (at.x - 200), 0.02 * f * (at.y - 150)};
                scene.marks.push_back(m);
            }
            scene.seed = unsigned(40 + f);
            files << saveScene(scene, m_dir.filePath(QStringLiteral("s%1.png").arg(f)));
        }
        MarksWindow w;
        w.setPhotographs(record(files.first()), files.mid(1));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        press(w, QStringLiteral("Find"));
        QCOMPARE(w.marks().size(), 5);
        QComboBox *map = nullptr;
        for (auto *box : w.findChildren<QComboBox *>())
            if (box->findText(QStringLiteral("Strain along y")) >= 0)
                map = box;
        QVERIFY(map && !map->isEnabled() && !button(w, QStringLiteral("Save Strain"))->isEnabled());
        press(w, QStringLiteral("Follow"));
        QVERIFY(map->isEnabled());
        QVERIFY(says(w, QStringLiteral("Strain between the marks, in 4 of 4 triangles")));
        for (const MarkStrain &strain : w.strains().last())
            QVERIFY2(std::abs(strain.eyy - 0.04) < 0.001 && std::abs(strain.exx + 0.01) < 0.001, qPrintable(QString::number(strain.eyy)));

        auto *view = w.findChild<MarkView *>();
        const auto pixel = [&](QPointF at) { return QColor(view->grab().toImage().pixel(view->toWidget(at).toPoint())); };
        const QColor bare = pixel({200, 105});
        map->setCurrentIndex(map->findText(QStringLiteral("Strain along y")));
        const QColor most = pixel({200, 105});
        map->setCurrentIndex(map->findText(QStringLiteral("Strain along x")));
        const QColor least = pixel({200, 105});
        QVERIFY(std::abs(bare.red() - bare.blue()) < 12);
        QVERIFY2(most.red() > most.blue() + 60, qPrintable(most.name()));
        QVERIFY2(least.blue() > least.red() + 60, qPrintable(least.name()));
        const QColor outside = pixel({30, 150});
        QVERIFY(std::abs(outside.red() - outside.blue()) < 12);
        // on the reference there is none
        for (auto *box : w.findChildren<QComboBox *>())
            if (box != map)
                box->setCurrentIndex(0);
        const QColor none = pixel({200, 105});
        QVERIFY(std::abs(none.red() - none.blue()) < 12);

        const QString table = m_dir.filePath(QStringLiteral("strain.csv"));
        w.saveStrain(table);
        QFile file(table);
        QVERIFY(file.open(QIODevice::ReadOnly) && file.readAll().count('\n') == 4 + 2 * 4);
        file.close();       // Windows does not replace a file that is held open
        // held against the full map of the same photograph, which here has y 1 per cent more
        QCheckBox *less = nullptr;
        for (auto *box : w.findChildren<QCheckBox *>())
            if (box->text() == QStringLiteral("Less the full map's"))
                less = box;
        QVERIFY(less && !less->isEnabled());
        CorrelationResult full;
        full.step = 10, full.gridColumns = 43, full.gridRows = 33;
        for (int i = 0; i < 43 * 33; i++) {
            CorrelationPoint p;
            p.gridIndex = i, p.x = float(10 * (i % 43)), p.y = float(10 * (i / 43));
            p.u = -0.01f * (p.x - 200), p.v = 0.05f * (p.y - 150);
            p.converged = true, p.expectedError = 0.01f;
            full.points.append(p);
        }
        w.setMaps({{files.last(), full}});
        QVERIFY(less->isEnabled() && says(w, QStringLiteral("Held against the full map, in 4 triangles of photograph 2")));
        QVERIFY(says(w, QStringLiteral("In 4 of them")));
        for (auto *box : w.findChildren<QComboBox *>())
            if (box != map)
                box->setCurrentIndex(2);
        less->setChecked(true);
        map->setCurrentIndex(map->findText(QStringLiteral("Strain along y")));
        const QColor fewer = pixel({200, 105});       // red by itself
        QVERIFY2(fewer.blue() > fewer.red() + 60, qPrintable(fewer.name()));
        w.saveStrain(table);
        QFile again(table);
        QVERIFY(again.open(QIODevice::ReadOnly));
        const QByteArray held = again.readAll();
        QVERIFY(held.contains("noise,map_exx,") && held.split('\n').at(5).endsWith(",,,,,") && !held.split('\n').at(9).endsWith(","));
        // without the map again, all of that goes
        w.setMaps({});
        QVERIFY(!less->isEnabled() && !says(w, QStringLiteral("Held against")) && says(w, QStringLiteral("Strain between the marks")));
        // and a change to the marks takes it off
        w.setMarks(w.marks().mid(0, 4), {});
        QVERIFY(!map->isEnabled() && w.strains().isEmpty());
    }

    void without_photographs_it_says_where_they_come_from()
    {
        MarksWindow w;
        w.show();
        QVERIFY(says(w, QStringLiteral("in the main window")));
        QVERIFY(!button(w, QStringLiteral("Find"))->isEnabled());
        QVERIFY(!button(w, QStringLiteral("Follow"))->isEnabled());
    }

    void marks_are_found_followed_and_measured_between_from_the_screen()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        const int dot = row(w, {140, 150});
        QVERIFY(dot >= 0);
        QVERIFY(says(w, QStringLiteral("Found")));

        // the island, by clicking its middle
        w.findChild<QSpinBox *>()->setValue(18);
        QTest::mouseClick(button(w, QStringLiteral("Add")), Qt::LeftButton);
        // speckles of the island may have been found as dots; those go first
        const int before = int(w.marks().size());
        clickPicture(w, {243, 153});
        const int island = row(w, {243, 153});
        QVERIFY(island >= 0);
        QVERIFY(w.marks().size() >= before);

        // the four at the corners stand still
        auto *table = w.findChild<QTableWidget *>();
        for (cv::Point2d at : {cv::Point2d(60, 60), {350, 70}, {90, 260}, {330, 250}})
            table->item(row(w, at), 2)->setCheckState(Qt::Checked);
        QVERIFY(says(w, QStringLiteral("4 marks stand still")));
        QTest::mouseClick(button(w, QStringLiteral("Add")), Qt::LeftButton);

        clickPicture(w, {140, 150});
        clickPicture(w, {243, 153}, Qt::ControlModifier);
        press(w, QStringLiteral("Measure Between Two"));
        QCOMPARE(w.gauges().size(), qsizetype(1));

        press(w, QStringLiteral("Follow"));
        QCOMPARE(w.frames().size(), qsizetype(3));
        const QVector<Series> curves = w.curves();
        QCOMPARE(curves.size(), 3 + w.marks().size());
        QVERIFY(curves[0].points[0].measured && !curves[0].points[1].measured && curves[0].points[2].measured);
        const double was = std::hypot(103.0, 3.0);
        QVERIFY2(std::abs(curves[0].points[2].value - 3.0 * 103 / (was * was)) < 1e-3, qPrintable(QString::number(curves[0].points[2].value)));
        // how far the island moved, with the camera's movement out
        QVERIFY(std::abs(curves[3 + island].points[2].value - 3.0) < 0.05);
        QVERIFY(says(w, QStringLiteral("not found")));

        // each photograph tells its own
        auto *shown = w.findChild<QComboBox *>();
        QCOMPARE(shown->currentIndex(), 3);
        QVERIFY(table->item(dot, 3)->text().contains(QStringLiteral("0.0")));
        shown->setCurrentIndex(2);
        QVERIFY(table->item(dot, 3)->text().startsWith(QStringLiteral("not found")));
        // drawn where it is in the photograph on screen, not where it was
        shown->setCurrentIndex(3);
        auto *view = w.findChild<MarkView *>();
        QCOMPARE(view->markNear(view->toWidget({140 + 21, 150 - 12})), dot);

        const QString table_path = m_dir.filePath(QStringLiteral("marks.csv"));
        w.save(table_path);
        QFile file(table_path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count('\n'), 3 + 3 * w.marks().size());
    }

    void marks_that_changed_take_the_result_off()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        press(w, QStringLiteral("Follow"));
        QVERIFY(!w.frames().isEmpty());
        QSignalSpy changed(&w, &MarksWindow::curvesChanged);
        auto *table = w.findChild<QTableWidget *>();
        table->item(0, 2)->setCheckState(Qt::Checked);
        QVERIFY(w.frames().isEmpty());
        QVERIFY(w.curves().isEmpty());
        QVERIFY(changed.count() > 0);
        QVERIFY(!button(w, QStringLiteral("Save"))->isEnabled());

        press(w, QStringLiteral("Follow"));
        QVERIFY(!w.frames().isEmpty());
        // a name is only a name
        table->item(0, 0)->setText(QStringLiteral("left hole"));
        QCOMPARE(w.marks()[0].name, QStringLiteral("left hole"));
        QVERIFY(!w.frames().isEmpty());
        table->item(1, 0)->setText(QStringLiteral("Left Hole"));
        QVERIFY(w.marks()[1].name != QStringLiteral("Left Hole"));
        QVERIFY(says(w, QStringLiteral("another mark called")));

        table->selectRow(1);
        press(w, QStringLiteral("Remove"));
        QVERIFY(w.frames().isEmpty());
    }

    void removing_a_mark_keeps_the_other_lengths_on_their_own_marks()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        QVERIFY(w.marks().size() >= 5);
        const QString a = w.marks()[2].name, b = w.marks()[4].name;
        w.setMarks(w.marks(), {{0, 1}, {2, 4}, {9999, 0}});
        QCOMPARE(w.gauges().size(), qsizetype(2));
        w.findChild<QTableWidget *>()->selectRow(1);
        press(w, QStringLiteral("Remove"));
        QCOMPARE(w.gauges().size(), qsizetype(1));
        QCOMPARE(w.marks()[w.gauges()[0].a].name, a);
        QCOMPARE(w.marks()[w.gauges()[0].b].name, b);
    }

    void another_reference_takes_the_marks_off_and_another_target_only_the_result()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        press(w, QStringLiteral("Follow"));
        const auto marks = w.marks().size();
        w.setPhotographs(record(m_files.first()), m_files.mid(1, 2));
        QCOMPARE(w.marks().size(), marks);
        QVERIFY(w.frames().isEmpty());
        w.setPhotographs(record(m_files.at(1)), m_files.mid(2));
        QVERIFY(w.marks().isEmpty());
    }

    // Red until 2026-12-28: a Stop while the reference was being read was forgotten when
    // the following itself began.
    void stop_is_heard_while_the_reference_is_still_being_read()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        const QVector<Mark> marks = w.marks();
        w.setPhotographs(record(m_files.at(1)), m_files.mid(2));    // whose reference is not read yet
        w.setMarks(marks, {});
        QTest::mouseClick(button(w, QStringLiteral("Follow")), Qt::LeftButton);
        QVERIFY(w.isBusy() && says(w, QStringLiteral("Reading")));
        QTest::mouseClick(button(w, QStringLiteral("Stop")), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 30000);
        QVERIFY(w.frames().isEmpty());
        QVERIFY(says(w, QStringLiteral("Stopped")));
    }

    void photographs_that_change_during_a_run_leave_nothing_of_it()
    {
        MarksWindow w;
        open(w);
        press(w, QStringLiteral("Find"));
        QTest::mouseClick(button(w, QStringLiteral("Follow")), Qt::LeftButton);
        QVERIFY(w.isBusy());
        w.setPhotographs(record(m_files.first()), m_files.mid(1, 2));
        QTRY_VERIFY_WITH_TIMEOUT(!w.isBusy(), 30000);
        QVERIFY(w.frames().isEmpty());
        QVERIFY(!says(w, QStringLiteral("Stopped")));   // which would be of the run before
    }

    void with_two_cameras_the_marks_are_measured_in_millimeters()
    {
        using Drawn = StereoMarkScene::Drawn;
        const stereo_photos::Rig rig;
        StereoMarkScene scene;
        for (double y : {-24.0, -8.0, 8.0, 24.0})
            for (double x : {-13.0, 9.0})
                scene.onSpecimen.push_back({Drawn::Dot, {x, y}});
        scene.photograph(rig, m_dir.filePath("s0"));
        scene.specimen.stretchY = 0.01;
        scene.specimen.middle[2] -= 0.5;
        scene.onSpecimen[7].goneRight = true;
        scene.photograph(rig, m_dir.filePath("s1"));
        const auto file = [&](const char *name) { return m_dir.filePath(QString::fromLatin1(name)); };

        MarksWindow w;
        MarkCameras cameras;
        cameras.on = true;
        cameras.problem = "no calibration";
        w.setCameras(cameras);
        w.setPhotographs(record(file("s0_l.png")), {file("s1_l.png"), file("s1_l.png")});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        press(w, "Find Dots");
        QCOMPARE(w.marks().size(), 8);
        QVERIFY(says(w, "cannot measure yet: no calibration"));
        QVERIFY(!button(w, "Follow")->isEnabled());

        cameras.problem.clear();
        cameras.calibration = rig.c;
        cameras.reference = record(file("s0_r.png"));
        cameras.targets = QStringList{file("s1_r.png"), QString()};     // the second has no partner
        w.setCameras(cameras);
        QVERIFY(says(w, "millimeters"));
        auto *table = w.findChild<QTableWidget *>();
        auto *view = w.findChild<MarkView *>();
        table->clearSelection();
        clickPicture(w, w.marks()[0].at);
        clickPicture(w, w.marks()[6].at, Qt::ControlModifier);
        press(w, "Measure Between Two");
        auto *lengths = w.findChild<QListWidget *>();
        QVERIFY(lengths->item(0)->text().endsWith("px"));
        press(w, "Follow");
        QTRY_COMPARE_WITH_TIMEOUT(w.frames().size(), 2, 30000);
        QCOMPARE(w.frames()[0].found(), 7);
        QCOMPARE(w.frames()[1].found(), 0);
        QVERIFY(w.frames()[1].problem.contains("no photograph of the right camera"));
        QVERIFY(says(w, "mm from the left camera"));
        // what a run found is on the screen when it ends, all of it, and not below what is seen of the column
        for (auto *label : w.findChildren<QLabel *>())
            if (label->text().contains("mm from the left camera")) {
                const auto *seen = w.findChild<QScrollArea *>()->viewport();
                const auto top = [&] { return label->mapTo(seen, QPoint(0, 0)).y(); };
                const auto now = [&] {
                    return qPrintable(QStringLiteral("%1 high, needs %2, from %3 of %4").arg(label->height())
                                          .arg(label->heightForWidth(label->width())).arg(top()).arg(seen->height()));
                };
                QTRY_VERIFY2_WITH_TIMEOUT(label->height() >= label->heightForWidth(label->width()), now(), 2000);
                QTRY_VERIFY2_WITH_TIMEOUT(top() >= 0 && (top() + label->height() <= seen->height() || top() < 20), now(), 2000);
            }
        auto *shown = w.findChild<QComboBox *>();
        shown->setCurrentIndex(1);
        QVERIFY(table->horizontalHeaderItem(3)->text().contains("mm"));
        const QStringList moved = table->item(3, 3)->text().split(", ");
        QCOMPARE(moved.size(), 3);
        QVERIFY2(std::abs(moved[2].toDouble() - 0.5) < 0.03, qPrintable(table->item(3, 3)->text()));
        QVERIFY2(lengths->item(0)->text().contains("48.0") && lengths->item(0)->text().contains("mm, strain here 0.0"), qPrintable(lengths->item(0)->text()));

        // the same marks on the right camera's photographs, where it has them
        auto *right = [&]() -> QCheckBox * {
            for (auto *box : w.findChildren<QCheckBox *>())
                if (box->text() == "Right camera")
                    return box;
            return nullptr;
        }();
        QVERIFY(right && right->isVisible());
        const int last = 7;
        QCOMPARE(view->markNear(view->toWidget(w.frames()[0].readings[last].at)), last);
        QTest::mouseClick(right, Qt::LeftButton, {}, {8, right->height() / 2});
        QVERIFY(right->isChecked());
        for (int i = 0; i < last; i++)
            QCOMPARE(view->markNear(view->toWidget(w.frames()[0].readings[i].right)), i);
        QCOMPARE(view->property("path").toString(), file("s1_r.png"));
        shown->setCurrentIndex(0);
        QCOMPARE(view->markNear(view->toWidget(w.pairs()->right[last].at)), last);

        const QVector<Series> curves = w.curves();
        QCOMPARE(curves.size(), 3 + 2 * 8);
        QCOMPARE(curves[1].unit, QStringLiteral("mm"));
        w.save(file("both.csv"));
        QFile table2(file("both.csv"));
        QVERIFY(table2.open(QIODevice::ReadOnly) && table2.readAll().contains("dz_mm"));

        // one camera again: the millimeters go
        w.setCameras({});
        QVERIFY(w.frames().isEmpty() && !w.pairs() && !right->isVisible() && !right->isChecked());
        QVERIFY(table->horizontalHeaderItem(3)->text().contains("px"));
    }

    void a_click_on_a_plain_place_says_why_nothing_was_added()
    {
        MarksWindow w;
        open(w);
        QTest::mouseClick(button(w, QStringLiteral("Add")), Qt::LeftButton);
        clickPicture(w, {200, 40});
        QVERIFY(w.marks().isEmpty());
        QVERIFY(says(w, QStringLiteral("no pattern")));
    }
};

QTEST_MAIN(TestMarksWindow)
#include "test_marks_window.moc"
