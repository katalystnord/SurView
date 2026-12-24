// Photographs laid over one another to be looked at (core/PhotoLook.h).
//
// NEGATIVE CHECKS (2026-12-24), each red here: the move applied the wrong way
// round, the tilt left out, the turn reversed, the edge of the target smeared
// into where it did not reach, a dark file shown by its type.
//
// The camera moves are tools/make-session-fixture.py's, stated here as numbers.

#include "core/PhotoLook.h"

#include <QTemporaryDir>
#include <QTest>

#include <opencv2/imgcodecs.hpp>

#include <cmath>

namespace {

QString fixture(const char *name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + QString::fromLatin1(name);
}

// The mean difference over the rig left of the specimen, which stood still.
double apart(const QImage &a, const QImage &b)
{
    double sum = 0;
    int n = 0;
    for (int y = 20; y < 180; y++)
        for (int x = 20; x < 45; x++, n++)
            sum += std::abs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y)));
    return sum / n;
}

SessionAlignmentRecord level()
{
    SessionAlignmentRecord a;
    a.fittedOn = SessionAlignmentRecord::Ground;
    a.scale = 1.07;
    a.angleDegrees = 3.5;
    const double c = std::cos(3.5 * M_PI / 180), s = std::sin(3.5 * M_PI / 180);
    a.shiftX = 140 - 1.07 * (c * 120 - s * 100);
    a.shiftY = 120 - 1.07 * (s * 120 + c * 100);
    return a;
}

SessionAlignmentRecord tilted()
{
    SessionAlignmentRecord a = level();
    a.perspective = true;
    const double c = 1.07 * std::cos(3.5 * M_PI / 180), s = 1.07 * std::sin(3.5 * M_PI / 180);
    const double p = 2.0e-4, q = -1.5e-4, w = p * 120 + q * 100 + 1;
    const double h[9] = {c, -s, 140 * w - (c * 120 - s * 100), s, c, 120 * w - (s * 120 + c * 100), p, q, 1};
    std::copy(h, h + 9, a.homography);
    return a;
}

} // namespace

class TestPhotoLook : public QObject
{
    Q_OBJECT

private slots:
    void what_stood_still_lies_on_itself_whatever_the_camera_did();
    void where_the_target_did_not_reach_there_is_nothing();
    void photographs_from_one_camera_are_left_as_they_are();
    void a_dark_photograph_is_brightened_to_be_seen();
    void a_file_that_is_gone_gives_no_picture();
    void the_screen_says_it_is_for_looking_only();
};

void TestPhotoLook::what_stood_still_lies_on_itself_whatever_the_camera_did()
{
    const QImage reference = photoToLookAt(fixture("session_reference.tif"));
    const QImage plain = photoToLookAt(fixture("session_target.tif"));
    const QImage tilt = photoToLookAt(fixture("session_tilted_target.tif"));
    const double unmoved = apart(reference, plain);
    const double one = apart(reference, laidOverReference(plain, level(), reference.size()));
    const double two = apart(reference, laidOverReference(tilt, tilted(), reference.size()));
    qInfo("mean difference of gray: as taken %.1f, laid over %.1f, tilted %.1f", unmoved, one, two);
    QVERIFY(unmoved > 40);
    QVERIFY(one < 8 && two < 8);
    QCOMPARE(laidOverReference(plain, level(), reference.size()).size(), reference.size());
}

void TestPhotoLook::where_the_target_did_not_reach_there_is_nothing()
{
    SessionAlignmentRecord a = level();
    a.shiftX -= 60;   // the target begins some 50 px into the reference
    const QImage out = laidOverReference(photoToLookAt(fixture("session_target.tif")), a, QSize(240, 200));
    QCOMPARE(qAlpha(out.pixel(5, 100)), 0);
    QCOMPARE(qAlpha(out.pixel(120, 100)), 255);
}

void TestPhotoLook::photographs_from_one_camera_are_left_as_they_are()
{
    const QImage target = photoToLookAt(fixture("session_reference.tif"));
    const QImage out = laidOverReference(target, SessionAlignmentRecord(), target.size());
    for (int y = 0; y < target.height(); y += 7)
        for (int x = 0; x < target.width(); x += 7)
            QCOMPARE(qGray(out.pixel(x, y)), qGray(target.pixel(x, y)));
}

void TestPhotoLook::a_dark_photograph_is_brightened_to_be_seen()
{
    // 12 bits in a 16-bit file: shown by its type it would be all but black
    QTemporaryDir dir;
    cv::Mat image = cv::imread(fixture("session_reference.tif").toStdString(), cv::IMREAD_GRAYSCALE);
    image.convertTo(image, CV_16U, 3.0, 200.0);
    const QString path = dir.filePath(QStringLiteral("dark.tif"));
    QVERIFY(cv::imwrite(path.toStdString(), image));
    QVERIFY(apart(photoToLookAt(path), photoToLookAt(fixture("session_reference.tif"))) < 1.0);
    int lightest = 0;
    const QImage seen = photoToLookAt(path);
    for (int x = 0; x < seen.width(); x++)
        lightest = std::max(lightest, qGray(seen.pixel(x, 5)));
    QVERIFY(lightest > 200);
}

void TestPhotoLook::a_file_that_is_gone_gives_no_picture()
{
    QVERIFY(photoToLookAt(QStringLiteral("/no/such.tif")).isNull());
    QVERIFY(laidOverReference(QImage(), level(), QSize(10, 10)).isNull());
}

void TestPhotoLook::the_screen_says_it_is_for_looking_only()
{
    QVERIFY(laidOverNote(level()).contains(QStringLiteral("For looking only")));
    // and does not claim to have redrawn what it did not
    QVERIFY(!laidOverNote(SessionAlignmentRecord()).contains(QStringLiteral("redrawn")));
}

QTEST_GUILESS_MAIN(TestPhotoLook)
#include "test_photo_look.moc"
