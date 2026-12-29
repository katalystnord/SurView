// The window for strain from two radiographs, driven by its own buttons and lists on files written as a scanner writes them.
//
// Negative checks, 2026-12-30: thirteen faults put into the window one at a time (visits in the order chosen, no time from the
// scanner, a scale for each visit, a result left standing or taken wrongly, another scan taken, Stop without effect, times in
// seconds, the report in the window's own column, old forces in the table, any piece measured, the heights not kept), each
// caught. Two were not at first: the report was only looked for, and the force typed before measuring.

#include "gui/NoteLabel.h"
#include "gui/RadiographWindow.h"
#include "radiograph_files.h"

#include <opencv2/imgcodecs.hpp>

#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace radiograph_files;

class TestRadiographWindow : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    const std::vector<Blob> m_blobs = specimen(4);
    QStringList m_scan;
    QString m_own, m_early, m_late, m_one, m_other;

    QString write(const QString &name, const std::vector<Shot> &shots, const Kind &kind = {})
    {
        const QString path = m_dir.filePath(name);
        const QByteArray bytes = file(m_blobs, shots, kind);
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
            qFatal("cannot write");
        return path;
    }
    static QPushButton *button(QWidget &w, const QString &text)
    {
        for (auto *b : w.findChildren<QPushButton *>())
            if (b->text().startsWith(text))
                return b;
        qFatal("no button %s", qPrintable(text));
    }
    template <typename Control>
    static Control *labelled(QWidget &w, const QString &text)
    {
        for (auto *label : w.findChildren<QLabel *>())
            if (label->text() == text && label->buddy())
                return qobject_cast<Control *>(label->buddy());
        qFatal("no control %s", qPrintable(text));
    }
    static bool says(QWidget &w, const QString &text)
    {
        for (auto *label : w.findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(text))
                return true;
        return false;
    }
    static bool idle(RadiographWindow &w) { return QTest::qWaitFor([&] { return !w.isBusy(); }, 120000); }
    static QTableWidget *list(QWidget &w)
    {
        for (auto *t : w.findChildren<QTableWidget *>())
            if (t->horizontalHeaderItem(0)->text() == "Visit")
                return t;
        qFatal("no list");
    }
    void openAll(RadiographWindow &w)
    {
        w.show();
        w.openScan(m_scan);
        QVERIFY(idle(w));
        w.openOwn(m_own);
        labelled<QDoubleSpinBox>(w, "Voxel size")->setValue(kVoxelUm);
    }

private slots:
    void initTestCase()
    {
        const Volume scan = scanInAir(m_blobs);
        const VolumeRecord &r = scan.record();
        std::vector<cv::Mat> pages;
        for (int z = 0; z < r.z; z++) {
            pages.emplace_back(r.y, r.x, CV_16U);
            for (int y = 0; y < r.y; y++)
                for (int x = 0; x < r.x; x++)
                    pages.back().at<ushort>(y, x) = cv::saturate_cast<ushort>(scan.at(x, y, z));
        }
        m_scan = {m_dir.filePath("scan.tif")};
        QVERIFY(cv::imwritemulti(m_scan.first().toStdString(), pages));
        m_own = write("own.txrm", ownShots("08/02/2022 18:00:00.000"));
        const auto both = [](double by, const QString &day) { return std::vector<Shot>{{20, stretched(by), day}, {112, stretched(by), day}}; };
        m_late = write("late.txrm", both(0.012, "09/01/2022 18:00:00.000"));
        m_early = write("early.txrm", both(0.004, "08/12/2022 06:00:00.000"));
        m_one = write("one.xrm", {{20, stretched(0.02), "10/01/2022 18:00:00.000"}});
        m_other = write("other.xrm", {{112, stretched(0.02), "10/01/2022 18:05:00.000"}});
    }

    void from_a_scan_and_its_visits_to_a_curve()
    {
        RadiographWindow w;
        QStringList log;
        connect(&w, &RadiographWindow::said, &w, [&](const QString &s) { log << s; });
        w.show();
        QVERIFY(!button(w, "Measure")->isEnabled() && says(w, "Open the scan first."));
        w.openScan(m_scan);
        QVERIFY(idle(w));
        QVERIFY(says(w, "The scan's own radiographs are needed.") && says(w, "x 260 voxels"));
        w.openOwn(m_own);
        QVERIFY(says(w, "Add at least one visit.") && says(w, "pixels of 3.6 µm"));
        labelled<QDoubleSpinBox>(w, "Voxel size")->setValue(kVoxelUm);
        // three files chosen in any order: two visits, by the scanner's clock
        w.addVisits({m_late, m_early});
        w.addVisits({m_one, m_other});
        QTableWidget *visits = list(w);
        QCOMPARE(visits->rowCount(), 3);
        QCOMPARE(visits->item(0, 0)->text(), QStringLiteral("early.txrm"));
        QCOMPARE(visits->item(2, 0)->text(), QStringLiteral("one.xrm, other.xrm"));
        QCOMPARE(visits->item(0, 1)->text(), QLocale().toString(9.5));
        QCOMPARE(visits->item(1, 1)->text(), QStringLiteral("30"));
        QCOMPARE(visits->item(2, 1)->text(), QStringLiteral("60"));
        visits->item(2, 2)->setText("12.5");
        QVERIFY(w.curves().isEmpty() && !button(w, "Save Table")->isEnabled());

        const int tall = w.minimumSizeHint().height();
        button(w, "Measure")->click();
        QVERIFY(w.isBusy() && !button(w, "Measure")->isEnabled() && button(w, "Stop")->isEnabled() && !button(w, "Add Visits")->isEnabled());
        QVERIFY(idle(w));
        QVERIFY2(w.result().trouble.isEmpty(), qPrintable(w.result().trouble));
        const double right[] = {0.4, 1.2, 2.0};
        for (int row = 0; row < 3; row++) {
            bool number = false;
            const double read = QLocale().toDouble(visits->item(row, 3)->text(), &number);
            QVERIFY2(number && std::abs(read - right[row]) < 0.02, qPrintable(visits->item(row, 3)->text()));
        }
        QVERIFY(says(w, "Visit 3: strain") && log.filter("scatter by").size() == 1);
        const QVector<Series> curves = w.curves();
        QVERIFY(curves.size() == 1 && curves[0].points.size() == 3 && curves[0].visits);
        QVERIFY(w.times().frames[1].known && w.times().frames[1].seconds == 30 * 86400.0 && w.forces().frames[2].known && w.forces().frames[2].newtons == 12.5);

        // the picture: the third visit's bars reach two per cent, the first's a fifth as far on the same scale
        auto *view = w.findChild<StretchView *>();
        const auto reaches = [&](int row) {
            visits->setCurrentCell(row, 0);
            const QImage seen = view->grab().toImage().scaled(view->size());
            const QRgb bar = view->palette().color(QPalette::Highlight).rgb();
            int last = 0;
            for (int x = 0; x < seen.width(); x++)
                for (int y = int(view->rowOf(100)); y < int(view->rowOf(160)); y++)
                    if (seen.pixel(x, y) == bar)
                        last = std::max(last, x);
            return double(last);
        };
        const double third = reaches(2);
        // the report can be read, and does not make the window taller
        QTest::qWait(50);
        QCOMPARE(w.minimumSizeHint().height(), tall);
        const NoteLabel *report = nullptr;
        for (const auto *note : w.findChildren<NoteLabel *>())
            if (note->text().contains("scatter by"))
                report = note;
        QVERIFY(report && report->height() >= report->heightForWidth(report->width()));
        QVERIFY2(report->visibleRegion().boundingRect().height() > 100, qPrintable(QString::number(report->visibleRegion().boundingRect().height())));
        if (qEnvironmentVariableIsSet("SURVIEW_SHOT"))
            w.grab().save(qEnvironmentVariable("SURVIEW_SHOT"));
        const auto longest = [&](int row) {
            double most = 0;
            for (const StretchPiece &piece : stretchAlong(w.result().visits[row]))
                if (piece.to > 100 && piece.from < 160)
                    most = std::max(most, piece.strain);
            return most;
        };
        QVERIFY2(std::abs(longest(2) - 0.02) < 0.0015 && std::abs(third - view->columnOf(longest(2))) < 2, qPrintable(QString::number(third)));
        const double first = reaches(0);
        QVERIFY2(std::abs(longest(0) - 0.004) < 0.0015 && std::abs(first - view->columnOf(longest(0))) < 2 && first < 0.4 * third, qPrintable(QString::number(first)));

        const QString path = m_dir.filePath("table.csv");
        visits->item(2, 2)->setText("13.5");          // typed after measuring
        w.save(path);
        QFile table(path);
        QVERIFY(table.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(table.readAll());
        QVERIFY(all.contains("3,\"one.xrm, other.xrm\"," + QString::number(60 * 86400) + ",13.5,0.0"));
    }

    void whatever_is_measured_with_takes_the_strain_away_when_it_changes_and_times_do_not()
    {
        RadiographWindow w;
        openAll(w);
        w.addVisits({m_early});
        const auto measured = [&] {
            button(w, "Measure")->click();
            return idle(w) && !w.curves().isEmpty();
        };
        QVERIFY(measured());
        QSignalSpy changed(&w, &RadiographWindow::curvesChanged);
        list(w)->item(0, 1)->setText("11");
        QVERIFY(!w.curves().isEmpty() && changed.size() == 1 && w.visits()[0].seconds == 11 * 86400.0);
        QStringList log;
        connect(&w, &RadiographWindow::said, &w, [&](const QString &s) { log << s; });
        list(w)->item(0, 2)->setText("heavy");
        QVERIFY(log.last().contains("heavy is not a number") && list(w)->item(0, 2)->text().isEmpty());
        labelled<QSpinBox>(w, "Heights")->setValue(7);
        QVERIFY(w.curves().isEmpty() && list(w)->item(0, 3)->text().isEmpty() && !button(w, "Save Table")->isEnabled());
        QVERIFY(measured());
        QCOMPARE(w.result().visits[0].heights.size(), size_t(7));
        w.addVisits({m_late});
        QVERIFY(w.curves().isEmpty());
        w.removeVisit();
        QCOMPARE(w.visits().size(), 1);
        // a piece the wrong way round, or beyond the scan
        labelled<QSpinBox>(w, "Strain from slice")->setValue(150);
        labelled<QSpinBox>(w, "to slice")->setValue(100);
        QVERIFY(!button(w, "Measure")->isEnabled() && says(w, "begin before it ends"));
        labelled<QSpinBox>(w, "to slice")->setValue(260);
        QVERIFY(!button(w, "Measure")->isEnabled());
        labelled<QSpinBox>(w, "to slice")->setValue(230);
        QVERIFY(button(w, "Measure")->isEnabled());
    }

    void a_file_that_will_not_do_is_said_where_it_was_asked_for()
    {
        RadiographWindow w;
        openAll(w);
        w.addVisits({m_one});
        QVERIFY(w.visits().isEmpty() && says(w, "two at a time"));
        w.openOwn(m_early);
        QVERIFY(says(w, "from all round") && !button(w, "Measure")->isEnabled());
        w.openOwn(m_scan.first());
        QVERIFY(says(w, "not a compound file"));
        w.openScan({m_own});
        QVERIFY(idle(w));
        QVERIFY(says(w, "own.txrm could not be read"));
    }

    void a_run_can_be_stopped()
    {
        RadiographWindow w;
        openAll(w);
        w.addVisits({m_early, m_late});
        button(w, "Measure")->click();
        button(w, "Stop")->click();
        QVERIFY(idle(w));
        QVERIFY(w.curves().isEmpty() && says(w, "Stopped.") && button(w, "Measure")->isEnabled());
    }

    void a_session_comes_back_as_it_was_and_not_with_another_scan()
    {
        RadiographSession kept;
        {
            RadiographWindow w;
            openAll(w);
            w.addVisits({m_early, m_late});
            list(w)->item(1, 2)->setText("40");
            labelled<QSpinBox>(w, "Heights")->setValue(11);
            kept = w.session();
        }
        RadiographWindow w;
        w.show();
        w.setSession(kept);
        QVERIFY(idle(w));
        QVERIFY(button(w, "Measure")->isEnabled() && w.visits().size() == 2 && w.visits()[1].newtons == 40);
        QVERIFY(labelled<QSpinBox>(w, "Heights")->value() == 11 && labelled<QDoubleSpinBox>(w, "Voxel size")->value() == kVoxelUm);
        kept.scan.sha256[0] = kept.scan.sha256[0] == QLatin1Char('0') ? QLatin1Char('1') : QLatin1Char('0');
        w.setSession(kept);
        QVERIFY(idle(w));
        QVERIFY(says(w, "is not the file it was") && !button(w, "Measure")->isEnabled());
        w.setSession({});
        QVERIFY(w.visits().isEmpty() && w.session().isEmpty() && says(w, "Open the scan first."));
    }
};

QTEST_MAIN(TestRadiographWindow)
#include "test_radiograph_window.moc"
