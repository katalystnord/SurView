// Code markers read from a photograph, and used as ground (core/CodeMarkers.h).
//
// The fixtures are tools/make-marker-fixture.py's: the scene and cameras of the
// session fixtures, over a plain bench with four markers of known number and
// place. The run on them is in test_separate_sessions.
//
// NEGATIVE CHECKS (2026-12-24), each red here or, for the run, there: a marker's
// frame not checked; a number seen twice used, or not said; a dark 16-bit file
// not stretched; the white border left off the ground, on one side of each
// corner too (caught only once the corners themselves were compared, since their
// box was the same); a marker off the ground used, or one half on it; two
// families mixed; a subset that fits only an upright marker; one marker taken as
// enough; a marker out of the picture, or one of the ground's, taken for another
// specimen; the markers never tried, their disagreement ignored, or one knocked
// marker believed; the run's own subset kept on them; no tilt looked for; the
// report silent about them. For the scale: corners left as the detector reads
// them; no limit on blur; the wrong pair of edges crossed; a marker on ground, or
// half on it, used; the uncertainty twice too large.
//
// Built against OpenCV 5.1 as well (2026-12-27), as Windows and macOS have it. There four cases here and two in
// test_separate_sessions were red until markers near the picture's edge were asked for; with 4.10 none is.
// ⚑ Its validBitIdThreshold stays as it is: at 0.5, which is how 4.10 decides, it misread up to 39 markers in 500.

#include "core/CodeMarkers.h"
#include "core/MarkerScale.h"

#include <QTemporaryDir>
#include <QTest>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect/aruco_detector.hpp>

#include <cmath>

namespace {

QString fixture(const char *name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + QString::fromLatin1(name);
}

CodeMarker square(int number, double x, double y, double side)
{
    CodeMarker m;
    m.number = number;
    m.corner[0] = {x, y};
    m.corner[1] = {x + side, y};
    m.corner[2] = {x + side, y + side};
    m.corner[3] = {x, y + side};
    return m;
}

CodeMarkers these(const QVector<CodeMarker> &found)
{
    CodeMarkers m;
    m.family = QStringLiteral("ArUco 4 x 4");
    m.found = found;
    return m;
}

RegionOfInterest covering(int x0, int y0, int x1, int y1)
{
    RegionShape shape;
    shape.kind = RegionShape::Rectangle;
    shape.points = {QPoint(x0, y0), QPoint(x1, y1)};
    RegionOfInterest roi;
    roi.shapes = {shape};
    return roi;
}

// Markers of one size in a row, each turned its own way, photographed with this
// much blur: drawn at eight times the size, so that their edges lie between pixels.
QString photographed(const QTemporaryDir &dir, double side, double blur)
{
    constexpr int kFine = 8;
    const int room = int(std::ceil(side * 2.2));
    cv::Mat picture(room, room * 3, CV_32F);
    const auto dictionary = cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_250);
    for (int i = 0; i < 3; i++) {
        cv::Mat cells;
        cv::aruco::generateImageMarker(dictionary, 40 + i, 6, cells);
        cv::copyMakeBorder(cells, cells, 1, 1, 1, 1, cv::BORDER_CONSTANT, 255);
        const double turn = (11.0 + 100.0 * i) * CV_PI / 180.0;
        cv::Mat fine(room * kFine, room * kFine, CV_32F);
        for (int y = 0; y < fine.rows; y++) {
            for (int x = 0; x < fine.cols; x++) {
                const double px = (x + 0.5) / kFine - room / 2.0 - 0.3;
                const double py = (y + 0.5) / kFine - room / 2.0 + 0.2;
                const int cx = int(std::floor((px * std::cos(turn) + py * std::sin(turn)) * 6 / side + 4));
                const int cy = int(std::floor((py * std::cos(turn) - px * std::sin(turn)) * 6 / side + 4));
                const bool black = cx >= 0 && cy >= 0 && cx < 8 && cy < 8 && cells.at<uchar>(cy, cx) == 0;
                fine.at<float>(y, x) = black ? 40.0f : 210.0f;
            }
        }
        cv::Mat part;
        cv::resize(fine, part, cv::Size(room, room), 0, 0, cv::INTER_AREA);
        part.copyTo(picture(cv::Rect(i * room, 0, room, room)));
    }
    cv::GaussianBlur(picture, picture, cv::Size(), blur);
    picture.convertTo(picture, CV_8U);
    const QString path = dir.filePath(QStringLiteral("%1_%2.png").arg(side).arg(blur));
    return cv::imwrite(path.toStdString(), picture) ? path : QString();
}

} // namespace

class TestCodeMarkers : public QObject
{
    Q_OBJECT

private slots:
    void each_marker_is_read_by_number_where_it_lies();
    void a_dark_sixteen_bit_photograph_is_read_the_same();
    void a_marker_is_read_though_its_paper_ends_at_the_edge_of_the_picture();
    void a_picture_without_markers_gives_none();
    void a_number_seen_twice_is_not_used();
    void a_corner_of_a_marker_is_not_read_as_another();
    void the_ground_of_a_marker_takes_in_its_white_border();
    void only_markers_on_ground_and_in_both_pictures_align();
    void a_subset_fits_on_a_marker_however_it_is_turned();
    void another_marker_on_the_specimen_is_said();
    void the_scale_is_the_printed_side_over_the_mean_side_read();
    void a_marker_on_ground_gives_no_scale();
    void a_scale_from_markers_says_how_sure_it_is();
    void markers_in_a_photograph_give_the_scale_it_was_made_with();
    void blur_does_not_make_a_marker_smaller();
    void a_marker_too_soft_to_measure_gives_no_scale();
};

void TestCodeMarkers::the_scale_is_the_printed_side_over_the_mean_side_read()
{
    // Lopsided in every way: two sizes, and one marker's sides not equal.
    CodeMarker oblong = square(5, 100, 100, 40);
    oblong.corner[2] = {140, 130};
    oblong.corner[3] = {100, 130};
    const CodeMarkers read = these({oblong, square(2, 10, 10, 20)});
    const MarkerScale scale = markerScale(read, RegionOfInterest(), 5.5);
    // the unequal one alone: its own shortest and longest
    QCOMPARE(markerScale(these({oblong}), RegionOfInterest(), 5.5).leastSide, 30.0);
    QCOMPARE(markerScale(these({oblong}), RegionOfInterest(), 5.5).mostSide, 40.0);
    QCOMPARE(scale.used.size(), 2);
    QCOMPARE(scale.meanSide, 27.5);   // 4 x 20, 2 x 40, 2 x 30
    QCOMPARE(scale.leastSide, 20.0);
    QCOMPARE(scale.mostSide, 40.0);
    QCOMPARE(mmPerPixel(scale), 0.2);
    for (const double none : {0.0, -3.0, std::nan(""), HUGE_VAL}) {
        QVERIFY(!markerScale(read, RegionOfInterest(), none).isValid());
        QCOMPARE(mmPerPixel(markerScale(read, RegionOfInterest(), none)), 0.0);
        QVERIFY(scaleStatement(markerScale(read, RegionOfInterest(), none)).isEmpty());
    }
    QVERIFY(!markerScale(CodeMarkers(), RegionOfInterest(), 5.0).isValid());
}

void TestCodeMarkers::a_marker_on_ground_gives_no_scale()
{
    const CodeMarkers read = these({square(2, 10, 10, 20), square(5, 100, 100, 40)});
    RegionOfInterest roi = covering(90, 90, 160, 160);
    // In the region measured is where one belongs; on ground is the bench.
    QCOMPARE(markerScale(read, roi, 5.0).used.size(), 2);
    roi.shapes[0].role = RegionShape::Ground;
    const MarkerScale scale = markerScale(read, roi, 5.0);
    QCOMPARE(scale.used.size(), 1);
    QCOMPARE(scale.used.first().number, 2);
    QCOMPARE(mmPerPixel(scale), 0.25);
    // Half on it counts as on it.
    roi.shapes[0].points = {QPoint(0, 0), QPoint(200, 20)};
    QCOMPARE(markerScale(read, roi, 5.0).used.size(), 1);
    QCOMPARE(markerScale(read, roi, 5.0).used.first().number, 5);
    roi.shapes[0].points = {QPoint(0, 0), QPoint(200, 200)};
    QVERIFY(!markerScale(read, roi, 5.0).isValid());
    QVERIFY(noMarkerScaleNote(read).contains(QStringLiteral("on ground")));
    QVERIFY(noMarkerScaleNote(CodeMarkers()).contains(QStringLiteral("No code marker was read")));
}

void TestCodeMarkers::a_scale_from_markers_says_how_sure_it_is()
{
    const MarkerScale scale =
        markerScale(these({square(2, 10, 10, 99), square(5, 200, 100, 101)}), RegionOfInterest(), 12.5);
    QCOMPARE(scaleUncertainty(scale), 0.01);
    for (const QString &said : {scaleStatement(scale), scaleNote(scale)})
        for (const char *part : {"99.00 to 101.00 px", "about 1%", "code markers 2 and 5"})
            QVERIFY2(said.contains(QLatin1String(part)), qPrintable(said));
    for (const char *part : {"12.5 mm", "ArUco 4 x 4", "all 8 sides", "only in the plane"})
        QVERIFY2(scaleStatement(scale).contains(QLatin1String(part)), qPrintable(scaleStatement(scale)));
    QVERIFY(scaleNote(scale).contains(QStringLiteral("measure one")));
}

void TestCodeMarkers::blur_does_not_make_a_marker_smaller()
{
    // Read at their corners instead, these are 0.4 to 1.2 per cent too small.
    QTemporaryDir dir;
    for (const auto &[side, blur] : {std::pair(60.0, 0.6), std::pair(61.7, 1.5), std::pair(130.0, 3.0)}) {
        const CodeMarkers read = readCodeMarkers(photographed(dir, side, blur));
        QCOMPARE(markerNumbers(read.found), QStringLiteral("40, 41 and 42"));
        const MarkerScale scale = markerScale(read, RegionOfInterest(), side);
        QCOMPARE(scale.used.size(), 3);
        QVERIFY2(std::abs(mmPerPixel(scale) - 1.0) < 0.001,
                 qPrintable(QStringLiteral("%1 px, blur %2: %3").arg(side).arg(blur).arg(mmPerPixel(scale), 0, 'f', 5)));
    }
}

void TestCodeMarkers::a_marker_too_soft_to_measure_gives_no_scale()
{
    QTemporaryDir dir;
    const CodeMarkers read = readCodeMarkers(photographed(dir, 48, 2.2));
    QVERIFY(!read.found.isEmpty());
    for (const CodeMarker &marker : read.found)
        QVERIFY(!marker.sharp);
    QVERIFY(!markerScale(read, RegionOfInterest(), 5.0).isValid());
    QVERIFY(noMarkerScaleNote(read).contains(QStringLiteral("too blurred")));
}

void TestCodeMarkers::markers_in_a_photograph_give_the_scale_it_was_made_with()
{
    // The fixture's markers are 30 px a side, four of them, each turned its own way.
    const MarkerScale scale =
        markerScale(readCodeMarkers(fixture("marker_reference.tif")), RegionOfInterest(), 6.0);
    QCOMPARE(scale.used.size(), 4);
    QVERIFY2(std::abs(mmPerPixel(scale) / 0.2 - 1.0) < 0.01, qPrintable(scaleStatement(scale)));
}

void TestCodeMarkers::each_marker_is_read_by_number_where_it_lies()
{
    const CodeMarkers read = readCodeMarkers(fixture("marker_reference.tif"));
    QCOMPARE(read.family, QStringLiteral("ArUco 4 x 4"));
    QCOMPARE(markerNumbers(read.found), QStringLiteral("3, 7, 11 and 19"));
    // number 7's centre, and its own top left corner, a quarter turn round
    const CodeMarker &seven = read.found.at(1);
    QVERIFY(std::hypot(seven.center().x() - 212, seven.center().y() - 30) < 0.5);
    QVERIFY2(std::hypot(seven.corner[0].x() - 227, seven.corner[0].y() - 15) < 1.0,
             qPrintable(QStringLiteral("%1, %2").arg(seven.corner[0].x()).arg(seven.corner[0].y())));
    QVERIFY(std::abs(seven.side() - 30) < 1.0);
}

void TestCodeMarkers::a_dark_sixteen_bit_photograph_is_read_the_same()
{
    // 12-bit data in the bottom of a 16-bit file, as cameras write it
    QTemporaryDir dir;
    cv::Mat image = cv::imread(fixture("marker_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    image.convertTo(image, CV_16U, 4.0);
    const QString path = dir.filePath(QStringLiteral("dark.tif"));
    QVERIFY(cv::imwrite(path.toStdString(), image));
    QCOMPARE(readCodeMarkers(path).found.size(), 4);
}

void TestCodeMarkers::a_marker_is_read_though_its_paper_ends_at_the_edge_of_the_picture()
{
    // Number 3's paper begins 5 px from the left here, and 1 px from it in the part cut out.
    QTemporaryDir dir;
    const cv::Mat image = cv::imread(fixture("marker_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    const QString path = dir.filePath(QStringLiteral("edge.png"));
    QVERIFY(cv::imwrite(path.toStdString(), image(cv::Rect(4, 3, 110, 90))));
    QCOMPARE(markerNumbers(readCodeMarkers(path).found), QStringLiteral("3"));
}

void TestCodeMarkers::a_picture_without_markers_gives_none()
{
    QVERIFY(readCodeMarkers(fixture("session_reference.tif")).found.isEmpty());
    QVERIFY(readCodeMarkers(QStringLiteral("/no/such/file.tif")).found.isEmpty());
}

void TestCodeMarkers::a_number_seen_twice_is_not_used()
{
    QTemporaryDir dir;
    const cv::Mat image = cv::imread(fixture("marker_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    cv::Mat twice = image.clone();
    // number 3 again, over number 19
    image(cv::Rect(5, 4, 46, 46)).copyTo(twice(cv::Rect(188, 147, 46, 46)));
    const QString path = dir.filePath(QStringLiteral("twice.png"));
    QVERIFY(cv::imwrite(path.toStdString(), twice));
    const CodeMarkers read = readCodeMarkers(path);
    QCOMPARE(read.repeated, QVector<int>{3});
    QCOMPARE(markerNumbers(read.found), QStringLiteral("7 and 11"));
}

void TestCodeMarkers::a_corner_of_a_marker_is_not_read_as_another()
{
    // Number 118 off a sheet PatternFab printed at 200 dpi, 157 px wide. No
    // reading at all is an absence; 190 would be somewhere else on the bench.
    const QString path = fixture("marker_118_close.png");
    std::vector<std::vector<cv::Point2f>> corners;
    std::vector<int> numbers;
    cv::aruco::ArucoDetector(cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_250))
        .detectMarkers(cv::imread(path.toStdString(), cv::IMREAD_GRAYSCALE), corners, numbers);
#if CV_VERSION_MAJOR < 5      // 5.1 reads it right
    QVERIFY2(numbers == std::vector<int>{190},
             "the detector no longer misreads it, and this case shows nothing");
#endif
    for (const CodeMarker &m : readCodeMarkers(path).found)
        QCOMPARE(m.number, 118);
}

void TestCodeMarkers::the_ground_of_a_marker_takes_in_its_white_border()
{
    const RegionShape shape = groundOfMarker(square(5, 100, 60, 60), QSize(400, 300));
    QVERIFY(shape.isGround());
    QCOMPARE(shape.points, (QVector<QPoint>{{90, 50}, {170, 50}, {170, 130}, {90, 130}}));
    // and stays on the picture
    QCOMPARE(groundOfMarker(square(5, 4, 60, 60), QSize(400, 125)).bounds(),
             QRect(QPoint(0, 50), QPoint(74, 124)));
}

void TestCodeMarkers::only_markers_on_ground_and_in_both_pictures_align()
{
    const RegionOfInterest ground = covering(0, 0, 99, 299);
    const CodeMarkers reference =
        these({square(1, 10, 10, 40), square(2, 10, 100, 40), square(3, 200, 100, 40),
               square(4, 80, 200, 40)});   // 4 hangs over the edge of the ground
    const CodeMarkers target =
        these({square(1, 15, 12, 40), square(3, 205, 102, 40), square(4, 85, 202, 40)});
    const SharedMarkers shared = markersOnGround(reference, target, ground);
    QCOMPARE(markerNumbers(shared.reference), QStringLiteral("1"));
    QCOMPARE(shared.target.at(0).corner[0], QPointF(15, 12));

    CodeMarkers others = target;
    others.family = QStringLiteral("AprilTag 36h11");
    QVERIFY(markersOnGround(reference, others, ground).reference.isEmpty());
}

void TestCodeMarkers::a_subset_fits_on_a_marker_however_it_is_turned()
{
    const QVector<CodeMarker> markers = {square(1, 0, 0, 60), square(2, 0, 0, 30)};
    const int r = markerSubsetRadius(markers, 16);
    // 30 px and its border is 40 px across; the square subset turned by 45
    // degrees in it is sqrt(2) times as wide
    QVERIFY((2 * r + 1) * std::sqrt(2.0) <= 40.0);
    QVERIFY((2 * (r + 1) + 1) * std::sqrt(2.0) > 40.0);
    QCOMPARE(markerSubsetRadius({square(1, 0, 0, 200)}, 16), 16);

    QVERIFY(markersCanAlign(markers));
    QVERIFY(!markersCanAlign({square(1, 0, 0, 60)}));                          // one says no turn
    QVERIFY(!markersCanAlign({square(1, 0, 0, 60), square(2, 90, 0, 10)}));    // too small to correlate
}

void TestCodeMarkers::another_marker_on_the_specimen_is_said()
{
    const RegionOfInterest ground = covering(0, 0, 99, 299);
    const CodeMarkers reference = these({square(1, 10, 10, 40), square(8, 200, 100, 40)});
    const CodeMarkers same = these({square(1, 15, 12, 40), square(8, 205, 102, 40)});
    const CodeMarkers other = these({square(1, 15, 12, 40), square(9, 205, 102, 40)});
    QVERIFY(differentMarkersNote(reference, same, ground).isEmpty());
    const QString note = differentMarkersNote(reference, other, ground);
    QVERIFY2(note.contains(QStringLiteral("code marker 8")) && note.contains(QStringLiteral("shows 9")),
             qPrintable(note));
    // one gone from view, or one put up since, is no other specimen
    QVERIFY(differentMarkersNote(reference, these({square(1, 15, 12, 40)}), ground).isEmpty());
    QVERIFY(differentMarkersNote(these({square(1, 10, 10, 40)}), other, ground).isEmpty());
    // and a marker lost from the ground says nothing about the specimen
    QVERIFY(differentMarkersNote(these({square(1, 10, 10, 40)}), these({square(9, 15, 12, 40)}), ground)
                .isEmpty());
}

QTEST_APPLESS_MAIN(TestCodeMarkers)
#include "test_code_markers.moc"
