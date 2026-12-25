// A calibration saved and opened again.
//
// NEGATIVE CHECKS (2026-12-24), each turned a case here red: the two cameras
// swapped on reading; an undetermined number read as zero; "use" forgotten; the
// dots not counted against their places; one length read for both.

#include "core/CalibrationFile.h"

#include "stereo_dots.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

#include <limits>

class TestCalibrationFile : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_path;
    StereoCalibration m_made;

    // The file with one change made to it, and what reading it says.
    QString readingWith(const std::function<void(QJsonObject &)> &change)
    {
        QFile file(m_path);
        if (!file.open(QIODevice::ReadOnly))
            return QStringLiteral("cannot open");
        QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        change(o);
        const QString path = m_dir.filePath("changed.json");
        QFile changed(path);
        if (!changed.open(QIODevice::WriteOnly))
            return QStringLiteral("cannot write");
        changed.write(QJsonDocument(o).toJson());
        changed.close();
        StereoCalibration c;
        const QString why = readCalibration(path, c);
        return !why.isEmpty() && c.isValid() ? QStringLiteral("refused and changed all the same") : why;
    }

private slots:
    void initTestCase()
    {
        CalibrationBoard board;
        QCOMPARE(readCalibrationBoard(QStringLiteral(SURVIEW_TEST_FIXTURES "/board-CFAEF2C3.json"), board), QString());
        stereo_dots::How how;
        how.photos = 5;
        StereoCalibrator calibrator(board);
        calibrator.setLengths(110.1, 80.2);
        auto photos = stereo_dots::of(board, how);
        photos[1].leftSha256 = "abc";
        photos[1].rightSha256 = "def";
        // Lopsided on purpose: one that misses some dots, not the first ones.
        photos[2].dots.remove(3, 5);
        photos[2].leftDots.remove(3, 5);
        photos[2].rightDots.remove(3, 5);
        for (const StereoPhoto &photo : photos)
            calibrator.addFound(photo, stereo_dots::kSize, stereo_dots::kSize);
        calibrator.addPhoto("/no/such/l.png", "/no/such/r.png");
        calibrator.setUse(4, false);
        m_made = calibrator.solve();
        QVERIFY2(m_made.isValid(), qPrintable(m_made.problem));
        m_made.rightUncertainty.k3 = std::numeric_limits<double>::infinity();
        m_made.shiftUncertainty[1] = std::numeric_limits<double>::infinity();
        m_path = m_dir.filePath("rig.calibration.json");
        QCOMPARE(writeCalibration(m_path, m_made, "0123abc"), QString());
    }

    void what_was_saved_is_what_is_opened()
    {
        StereoCalibration c;
        QCOMPARE(readCalibration(m_path, c), QString());
        QVERIFY(c.isValid());
        QCOMPARE(c.board.id, m_made.board.id);
        QCOMPARE(c.board.yRing, m_made.board.yRing);
        QCOMPARE(c.lengthX, 110.1);
        QCOMPARE(c.lengthY, 80.2);
        QCOMPARE(c.leftSize, m_made.leftSize);
        QCOMPARE(c.error, m_made.error);
        QCOMPARE(c.left.fx, m_made.left.fx);
        QCOMPARE(c.left.p2, m_made.left.p2);
        QCOMPARE(c.right.fy, m_made.right.fy);
        QCOMPARE(c.right.k2, m_made.right.k2);
        QCOMPARE(c.leftUncertainty.cx, m_made.leftUncertainty.cx);
        QVERIFY(std::isinf(c.rightUncertainty.k3));
        for (int i = 0; i < 3; i++) {
            QCOMPARE(c.turn[i], m_made.turn[i]);
            QCOMPARE(c.shift[i], m_made.shift[i]);
            QCOMPARE(c.turnUncertainty[i], m_made.turnUncertainty[i]);
            QCOMPARE(c.shiftUncertainty[i], m_made.shiftUncertainty[i]);
        }
        QCOMPARE(c.photos.size(), 6);
        QCOMPARE(c.photos.at(1).leftSha256, QString("abc"));
        QCOMPARE(c.photos.at(1).rightSha256, QString("def"));
        QCOMPARE(c.photos.at(2).dots, m_made.photos.at(2).dots);
        QCOMPARE(c.photos.at(2).rightDots, m_made.photos.at(2).rightDots);
        QCOMPARE(c.photos.at(3).left, QString("l4.png"));
        QVERIFY(!c.photos.at(4).use);
        QVERIFY(!c.photos.at(5).found());
        QCOMPARE(c.photos.at(5).problem, m_made.photos.at(5).problem);
    }

    void an_opened_calibration_calculated_again_gives_the_same_cameras()
    {
        StereoCalibration c;
        QCOMPARE(readCalibration(m_path, c), QString());
        StereoCalibrator again(c.board);
        again.setLengths(c.lengthX, c.lengthY);
        for (const StereoPhoto &photo : c.photos)
            again.addFound(photo, c.leftSize, c.rightSize);
        const StereoCalibration second = again.solve();
        QVERIFY(std::fabs(second.left.fx - c.left.fx) < 0.05 * c.leftUncertainty.fx);
        QVERIFY(std::fabs(second.shift[2] - c.shift[2]) < 0.05 * c.shiftUncertainty[2]);
        QCOMPARE(second.used(), 4);
    }

    void a_file_that_is_not_one_or_lacks_something_is_refused_with_the_reason()
    {
        const auto says = [&](const char *what, const std::function<void(QJsonObject &)> &change) {
            const QString why = readingWith(change);
            QVERIFY2(why.contains(QLatin1String(what)), qPrintable(why));
        };
        says("not a camera calibration", [](QJsonObject &o) { o["format"] = "speckle"; });
        says("version 2", [](QJsonObject &o) { o["format_version"] = 2; });
        says("changed after", [](QJsonObject &o) {
            QJsonObject b = o["board"].toObject();
            b["spacing_mm"] = 11.0;
            o["board"] = b;
        });
        says("3 cameras", [](QJsonObject &o) {
            QJsonArray c = o["cameras"].toArray();
            c.append(c.at(1));
            o["cameras"] = c;
        });
        says("shift_mm", [](QJsonObject &o) {
            QJsonArray c = o["cameras"].toArray();
            QJsonObject right = c.at(1).toObject();
            right["shift_mm"] = QJsonArray{1.0, 2.0};
            c[1] = right;
            o["cameras"] = c;
        });
        says("every dot", [](QJsonObject &o) {
            QJsonArray p = o["photos"].toArray();
            QJsonObject first = p.at(0).toObject();
            QJsonArray dots = first["dots"].toArray();
            dots.removeLast();
            first["dots"] = dots;
            p[0] = first;
            o["photos"] = p;
        });
        // the right photograph's places alone one short
        says("every dot", [](QJsonObject &o) {
            QJsonArray p = o["photos"].toArray();
            QJsonObject first = p.at(0).toObject();
            QJsonArray places = first["places_px"].toArray();
            QJsonArray right = places.at(1).toArray();
            right.removeLast();
            places[1] = right;
            first["places_px"] = places;
            p[0] = first;
            o["photos"] = p;
        });
        // a dot the board does not have
        for (const QJsonValue &number : {QJsonValue(-1), QJsonValue(1000000), QJsonValue("four"), QJsonValue(2.5)}) {
            says("not on the board", [&number](QJsonObject &o) {
                QJsonArray p = o["photos"].toArray();
                QJsonObject first = p.at(0).toObject();
                QJsonArray dots = first["dots"].toArray();
                dots[1] = number;
                first["dots"] = dots;
                p[0] = first;
                o["photos"] = p;
            });
        }
        QVERIFY(!writeCalibration("/no/such/folder/x.json", m_made, "x").isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCalibrationFile)
#include "test_calibration_file.moc"
