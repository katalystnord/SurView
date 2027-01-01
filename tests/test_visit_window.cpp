// A test that is visited, with several photographs each time: what the window measures, shows and
// writes. The photographs are the shipped pair, 3 px apart, each with noise of its own.

#include "core/Defaults.h"
#include "core/Visits.h"
#include "gui/MainWindow.h"

#include <opencv2/imgcodecs.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest>

#include <cmath>

class TestVisitWindow : public QObject
{
    Q_OBJECT

    static constexpr int kEach = 4;
    QTemporaryDir m_dir;
    QStringList m_photos;       // the reference visit's, then two later ones'
    QStringList m_messages;

    static QAction *action(QWidget *root, const QString &text)
    {
        for (QAction *one : root->findChildren<QAction *>())
            if (one->text().remove('&').startsWith(text))
                return one;
        return nullptr;
    }

    static QSpinBox *perVisit(QWidget *root)
    {
        for (QLabel *label : root->findChildren<QLabel *>())
            if (label->text().remove('&') == photographsPerVisitLabel())
                return qobject_cast<QSpinBox *>(label->buddy());
        return nullptr;
    }

    static QString logText(QWidget *root)
    {
        QString all;
        for (auto *view : root->findChildren<QPlainTextEdit *>())
            all += view->toPlainText();
        return all;
    }

    static QStringList rows(QWidget *root)
    {
        QStringList all;
        for (auto *tree : root->findChildren<QTreeWidget *>())
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                all << (*it)->text(0);
        return all;
    }

    // One standard deviation of the movement over the field, and its middle.
    static double scatter(const CorrelationResult &result, double *middle = nullptr)
    {
        double sum = 0, squares = 0;
        int n = 0;
        for (const CorrelationPoint &p : result.points)
            if (p.converged) {
                sum += p.u;
                squares += p.u * p.u;
                n++;
            }
        if (middle)
            *middle = sum / n;
        return std::sqrt(squares / n - std::pow(sum / n, 2));
    }

    bool measure(MainWindow &window, int frames)
    {
        QAction *run = action(&window, "Run Correlation");
        run->trigger();
        return QTest::qWaitFor([&] { return run->isEnabled(); }, 180000) && window.measuredFrames() == frames;
    }

private slots:
    void cleanup() { QCOMPARE(m_messages.join('\n'), QString()); m_messages.clear(); }

    void initTestCase()
    {
        auto *reader = new QTimer(this);
        connect(reader, &QTimer::timeout, this, [this] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                m_messages << box->text();
                box->accept();
            }
        });
        reader->start(50);
        setDefaultsPathForTesting(m_dir.filePath("defaults.json"));
        cv::RNG any(3);
        for (int visit = 0; visit < 3; visit++) {
            const cv::Mat from = cv::imread(visit == 0 ? SURVIEW_TEST_FIXTURES "/shift_reference.tif"
                                                       : SURVIEW_TEST_FIXTURES "/shift_target.tif", cv::IMREAD_GRAYSCALE);
            for (int i = 0; i < kEach; i++) {
                cv::Mat photo, noise(from.size(), CV_32F);
                any.fill(noise, cv::RNG::NORMAL, 0, 6);
                from.convertTo(photo, CV_32F, 0.7, 30);
                photo += noise;
                photo.convertTo(photo, CV_8U);
                m_photos << m_dir.filePath(QStringLiteral("visit%1_%2.png").arg(visit).arg(i));
                cv::imwrite(m_photos.last().toStdString(), photo);
            }
        }
    }

    void photographs_of_a_visit_become_one_frame_with_less_noise()
    {
        MainWindow window;
        window.resize(1400, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.openReferenceImage(m_photos.first());
        window.addTargetImages(m_photos.mid(1));
        QSpinBox *each = perVisit(&window);
        QVERIFY(each);

        // each by itself, as ever
        QVERIFY(measure(window, 3 * kEach - 1));
        const double one = scatter(window.lastResult());

        each->setValue(kEach);
        QVERIFY(measure(window, 2));
        double middle = 0;
        const CorrelationResult &both = window.lastResult();
        const double combined = scatter(both, &middle);
        qInfo("one photograph %.4f px, combined %.4f; moved %.4f; %s", one, combined, middle, qPrintable(visitReport(both).join(' ')));
        QVERIFY(std::fabs(middle - 3) < 0.005);
        QVERIFY(std::fabs(combined / one - 0.5) < 0.1);     // of four photographs each
        QCOMPARE(both.visit.photographs, kEach);
        QCOMPARE(both.visit.ofReference, kEach);
        // as many frames as later visits, named by the first photograph of each
        QCOMPARE(rows(&window).filter(QRegularExpression("^Frame \\d")).size(), 2);
        QVERIFY(!rows(&window).filter("Frame 2: visit2_0.png").isEmpty());
        QVERIFY(logText(&window).contains("Combined from 4 photographs of this visit and 4 of the reference visit"));

        // and strain that was flattened is looked for in them, as in a single one
        QVERIFY(both.leastFlatteningSeen > 0);
        QVERIFY(logText(&window).contains("was flattened by it"));

        // the map of how far they differ, which a run of single photographs has nothing for
        QComboBox *maps = nullptr;
        for (QComboBox *box : window.findChildren<QComboBox *>())
            if (box->findText("Scatter between photographs") >= 0 && box->findText("Noise floor, sigma") >= 0)
                maps = box;
        QVERIFY(maps);
        const auto offered = [&] {
            return bool(maps->model()->flags(maps->model()->index(maps->findText("Scatter between photographs"), 0)) & Qt::ItemIsEnabled);
        };
        QVERIFY(offered());
        maps->setCurrentIndex(maps->findText("Scatter between photographs"));
        QTest::qWait(50);
        const auto says = [&](const QString &what) {
            for (const QLabel *label : window.findChildren<QLabel *>())
                if (label->isVisible() && label->text().contains(what))
                    return true;
            return false;
        };
        QVERIFY(says("photographs of the same visit differ here"));
        window.grab().save(m_dir.filePath("map.png"));

        const QString table = m_dir.filePath("out.csv");
        QVERIFY(window.exportFieldCsvTo(table));
        QFile file(m_dir.filePath("out_0002.csv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains("repeat_scatter"));
        QCOMPARE(text.count("photograph of this visit: "), kEach);
        QCOMPARE(text.count("photograph of the reference visit: "), kEach);
        QVERIFY(text.contains("photograph of this visit: " + m_photos.at(2 * kEach + 3)));
    }

    void a_photograph_that_is_missing_is_noticed_and_no_later_visit_measures_nothing()
    {
        MainWindow window;
        window.openReferenceImage(m_photos.first());
        window.addTargetImages(m_photos.mid(1, 2 * kEach - 2));
        perVisit(&window)->setValue(kEach);
        const auto says = [&](const QString &text) {
            for (QLabel *label : window.findChildren<QLabel *>())
                if (label->text().contains(text))
                    return true;
            return false;
        };
        QVERIFY(says("the last visit has only 3"));
        perVisit(&window)->setValue(20);
        QVERIFY(says("no later visit yet"));
        action(&window, "Run Correlation")->trigger();
        QCOMPARE(window.measuredFrames(), 0);
        QCOMPARE(m_messages.size(), 1);
        m_messages.clear();
    }
};

QTEST_MAIN(TestVisitWindow)
#include "test_visit_window.moc"
