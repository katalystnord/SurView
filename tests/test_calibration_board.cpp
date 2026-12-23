// A board from PatternFab, through its file and its drawing, to a calibrated
// pair of cameras.
//
// The fixtures are PatternFab's own output, `patternfab-cli board 12 9 10 . 600`,
// and not something written here to suit the reader: the drawing in
// board-CFAEF2C3.png is what a printer would be sent. It is photographed by two
// simulated cameras whose every number is known, with lens distortion, a board
// tilted up to 35 degrees, blur and noise, and what the engine then says about
// the cameras is held against the truth.
//
// NEGATIVE CHECKS (2026-12-23), each of which turned a case here red: the id not
// compared; the two directions of the board swapped; the spacing off by one part
// in a thousand, which moves the cameras apart by as much.

#include "core/CalibrationBoard.h"

#include "opencorr.h"

#include <opencv2/calib3d.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <random>

namespace {

const QString kBoard = QStringLiteral(SURVIEW_TEST_FIXTURES "/board-CFAEF2C3");
constexpr double kPxPerMm = 600.0 / 25.4; // of the drawing
const cv::Size kPhoto(1224, 1024);
constexpr int kFine = 2;                  // samples along each side of a pixel

struct Camera
{
    cv::Mat matrix, lens;
    cv::Mat rays; // where each sample of the picture looks, lens undone

    Camera(double f, double cx, double cy, const std::vector<double> &distortion)
        : matrix((cv::Mat_<double>(3, 3) << f, 0, cx, 0, f, cy, 0, 0, 1)),
          lens(cv::Mat(distortion, true).reshape(1, 1))
    {
        std::vector<cv::Point2f> samples;
        for (int y = 0; y < kPhoto.height * kFine; y++)
            for (int x = 0; x < kPhoto.width * kFine; x++)
                samples.push_back({(x + 0.5f) / kFine - 0.5f, (y + 0.5f) / kFine - 0.5f});
        cv::Mat undone;
        cv::undistortPoints(samples, undone, matrix, lens);
        rays = undone.reshape(2, kPhoto.height * kFine).clone();
    }

    cv::Mat photograph(const cv::Mat &drawing, const cv::Mat &turn, const cv::Mat &shift, int seed) const
    {
        cv::Mat plane(3, 3, CV_64F);
        turn.col(0).copyTo(plane.col(0));
        turn.col(1).copyTo(plane.col(1));
        shift.copyTo(plane.col(2));
        const cv::Matx33d back = cv::Mat(plane.inv());
        cv::Mat where(rays.size(), CV_32FC2);
        for (int y = 0; y < rays.rows; y++) {
            for (int x = 0; x < rays.cols; x++) {
                const cv::Point2f ray = rays.at<cv::Point2f>(y, x);
                const cv::Vec3d mm = back * cv::Vec3d(ray.x, ray.y, 1.0);
                where.at<cv::Point2f>(y, x) = {float(mm[0] / mm[2] * kPxPerMm - 0.5),
                                               float(mm[1] / mm[2] * kPxPerMm - 0.5)};
            }
        }
        cv::Mat fine, photo;
        cv::remap(drawing, fine, where, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, 90);
        fine.convertTo(fine, CV_32F, 170.0 / 255.0, 35.0);
        cv::resize(fine, photo, kPhoto, 0, 0, cv::INTER_AREA);
        cv::GaussianBlur(photo, photo, cv::Size(), 0.7);
        cv::Mat noise(photo.size(), CV_32F);
        cv::RNG random(seed);
        random.fill(noise, cv::RNG::NORMAL, 0.0, 1.5);
        photo += noise;
        photo.convertTo(photo, CV_8U);
        return photo;
    }
};

} // namespace

class TestCalibrationBoard : public QObject
{
    Q_OBJECT

private slots:
    void a_board_file_says_where_every_dot_is()
    {
        CalibrationBoard board;
        QCOMPARE(readCalibrationBoard(kBoard + QStringLiteral(".json"), board), QString());
        QCOMPARE(board.id, QStringLiteral("CFAEF2C3"));
        QCOMPARE(board.columns, 12);
        QCOMPARE(board.rows, 9);
        QCOMPARE(board.spacing, 10.0);
        QCOMPARE(board.originRing, QPoint(1, 1));
        QCOMPARE(board.xRing, QPoint(10, 1));
        QCOMPARE(board.yRing, QPoint(1, 7));
        QCOMPARE(board.firstDot, QPointF(10.0, 10.0));
        QCOMPARE(board.size, QSizeF(137.0, 112.0));
        QCOMPARE(board.checkLengthX, 110.0);
        QCOMPARE(board.checkLengthY, 80.0);
    }

    void a_board_file_that_was_changed_or_is_not_one_is_refused_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("says");
        QTest::newRow("a spacing typed in later") << "spacing_mm" << QJsonValue(10.2) << "changed after";
        QTest::newRow("another board's id") << "id" << QJsonValue("00000000") << "changed after";
        QTest::newRow("a later version") << "format_version" << QJsonValue(2) << "version 2";
        QTest::newRow("some other file") << "format" << QJsonValue("speckle") << "not a calibration board";
        QTest::newRow("a number left out") << "rows" << QJsonValue() << "does not say: rows";
        QTest::newRow("half a position") << "x_ring" << QJsonValue(3) << "does not say: x_ring";
    }

    void a_board_file_that_was_changed_or_is_not_one_is_refused()
    {
        QFETCH(QString, name);
        QFETCH(QJsonValue, value);
        QFETCH(QString, says);
        QFile original(kBoard + QStringLiteral(".json"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QJsonObject o = QJsonDocument::fromJson(original.readAll()).object();
        o.insert(name, value);
        QTemporaryDir dir;
        QFile changed(dir.filePath(QStringLiteral("board.json")));
        QVERIFY(changed.open(QIODevice::WriteOnly));
        changed.write(QJsonDocument(o).toJson());
        changed.close();
        CalibrationBoard board;
        const QString reason = readCalibrationBoard(changed.fileName(), board);
        QVERIFY2(reason.contains(says), qPrintable(reason));
        QVERIFY(!board.isOpen());
    }

    void two_cameras_are_found_from_photographs_of_the_board()
    {
        CalibrationBoard board;
        QCOMPARE(readCalibrationBoard(kBoard + QStringLiteral(".json"), board), QString());
        const cv::Mat drawing = cv::imread((kBoard + QStringLiteral(".png")).toStdString(), cv::IMREAD_GRAYSCALE);
        QVERIFY(!drawing.empty());

        const Camera left(2400, 618.3, 505.1, {-0.12, 0.08, 0.0004, -0.0003, 0.0});
        const Camera right(2430, 607.7, 520.4, {-0.10, 0.05, -0.0002, 0.0005, 0.0});
        const cv::Mat angles = (cv::Mat_<double>(3, 1) << 0.004, 0.29, -0.006);
        const cv::Mat apart = (cv::Mat_<double>(3, 1) << -118.0, 1.5, 14.0);
        cv::Mat turned;
        cv::Rodrigues(angles, turned);

        opencorr::CameraCalibrator calibrator(
            board.columns, board.rows, float(board.spacing), board.originRing.x(), board.originRing.y(),
            board.xRing.x() - board.originRing.x() + 1, board.yRing.y() - board.originRing.y() + 1);
        QTemporaryDir dir;
        std::mt19937 generator(5);
        std::uniform_real_distribution<double> any(-1.0, 1.0);
        constexpr int kPairs = 8;
        for (int i = 0; i < kPairs; i++) {
            const cv::Mat tilt = (cv::Mat_<double>(3, 1) << 0.6 * any(generator), 0.6 * any(generator), 0.35 * any(generator));
            cv::Mat turn;
            cv::Rodrigues(tilt, turn);
            const cv::Mat middle = (cv::Mat_<double>(3, 1) << 65.0, 52.0, 0.0);
            const cv::Mat place = (cv::Mat_<double>(3, 1) << 25.0 * any(generator), 20.0 * any(generator),
                                   400.0 + 40.0 * any(generator));
            const cv::Mat shift = place - turn * middle;
            const std::string l = dir.filePath(QStringLiteral("l%1.png").arg(i)).toStdString();
            const std::string r = dir.filePath(QStringLiteral("r%1.png").arg(i)).toStdString();
            cv::imwrite(l, left.photograph(drawing, turn, shift, 100 + i));
            cv::imwrite(r, right.photograph(drawing, turned * turn, turned * shift + apart, 200 + i));
            QVERIFY2(calibrator.addImagePair(l, r), qPrintable(QStringLiteral("pair %1").arg(i)));
        }

        opencorr::Calibration l, r;
        opencorr::CameraExtrinsics between;
        const float residual = calibrator.calibrateStereo(l, r, between);
        const auto near = [](const char *what, double got, double truth, double within) {
            QVERIFY2(std::fabs(got - truth) < within,
                     qPrintable(QStringLiteral("%1: %2, truth %3").arg(QLatin1String(what)).arg(got, 0, 'g', 8).arg(truth)));
        };
        near("dots off by, px", residual, 0.0, 0.015);
        near("left focal length", l.intrinsics.fx, 2400.0, 1.0);
        near("right focal length", r.intrinsics.fx, 2430.0, 1.0);
        near("left lens", l.intrinsics.k1, -0.12, 0.005);
        near("right camera along x, mm", between.tx, -118.0, 0.03);
        near("right camera along y, mm", between.ty, 1.5, 0.03);
        near("right camera along z, mm", between.tz, 14.0, 0.1);
        near("turned about x", between.rx, 0.004, 0.0003);
        near("turned about y", between.ry, 0.29, 0.0003);
        near("turned about z", between.rz, -0.006, 0.0003);
    }
};

QTEST_GUILESS_MAIN(TestCalibrationBoard)
#include "test_calibration_board.moc"
