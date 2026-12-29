// What ties a field to the part: the scale and the named places.
//
// WHY THESE CASES. Neither is checked by anything downstream. A field scaled by
// the wrong length, or laid on a part by two landmarks of the same name, looks
// exactly like a right one, so what is pinned is mostly what is refused and what
// is admitted.

#include "core/Landmark.h"

#include <QTest>

#include <cmath>

namespace {

KnownLength marked(QPoint a, QPoint b, double millimeters)
{
    KnownLength known;
    known.marked = true;
    known.a = a;
    known.b = b;
    known.millimeters = millimeters;
    return known;
}

const QSize kImage(240, 160);

}  // namespace

class TestLandmark : public QObject
{
    Q_OBJECT

private slots:
    void the_scale_is_the_real_length_over_the_length_marked()
    {
        // 30 across and 40 down, so 50 long: neither side alone, nor their sum.
        QCOMPARE(mmPerPixel(marked(QPoint(43, 57), QPoint(13, 17), 12.5)), 0.25);
    }
    void no_real_length_or_no_mark_is_no_scale()
    {
        QCOMPARE(mmPerPixel(marked(QPoint(1, 1), QPoint(9, 1), 0.0)), 0.0);
        QCOMPARE(mmPerPixel(marked(QPoint(1, 1), QPoint(9, 1), -2.0)), 0.0);
        QCOMPARE(mmPerPixel(marked(QPoint(1, 1), QPoint(9, 1), std::nan(""))), 0.0);
        QCOMPARE(mmPerPixel(marked(QPoint(5, 5), QPoint(5, 5), 3.0)), 0.0);
        KnownLength taken = marked(QPoint(1, 1), QPoint(9, 1), 3.0);
        taken.marked = false;
        QCOMPARE(mmPerPixel(taken), 0.0);
        QVERIFY(scaleStatement(taken).isEmpty());
    }
    void the_scale_says_where_it_was_marked_how_fine_it_is_and_where_it_holds()
    {
        const QString said = scaleStatement(marked(QPoint(13, 17), QPoint(43, 57), 12.5));
        for (const char *part : {"12.5 mm", "(13, 17) to (43, 57)", "50.00 px", "about 2%",
                                 "only in the plane"})
            QVERIFY2(said.contains(QLatin1String(part)), qPrintable(said));
    }
    void the_known_length_lists_its_real_length_only_when_given()
    {
        QCOMPARE(marked(QPoint(13, 17), QPoint(43, 57), 12.5).describe(),
                 QStringLiteral("known length 50.0 px = 12.5 mm, (13, 17) to (43, 57)"));
        QCOMPARE(marked(QPoint(13, 17), QPoint(43, 57), 0.0).describe(),
                 QStringLiteral("known length 50.0 px, (13, 17) to (43, 57)"));
    }
    void a_new_landmark_takes_the_first_free_name()
    {
        QCOMPARE(nextLandmarkName(QVector<Landmark>{}), QStringLiteral("L1"));
        // L2 taken off and L1 renamed: the count would say L2 twice over.
        QCOMPARE(nextLandmarkName(QVector<Landmark>{{QStringLiteral("l1"), 1, 1}, {QStringLiteral("L3"), 2, 2}}),
                 QStringLiteral("L2"));
    }
    void a_place_inside_a_scan_has_to_be_in_it_and_has_a_name_of_its_own()
    {
        const std::array<int, 3> size{40, 50, 60};
        const QVector<VolumeLandmark> list{{QStringLiteral("left pin"), {1, 2, 3}}, {QStringLiteral("L1"), {4, 5, 6}}};
        QCOMPARE(nextLandmarkName(list), QStringLiteral("L2"));
        QVERIFY(landmarkProblem(list, -1, {QStringLiteral("top"), {39, 49, 59}}, size).isEmpty());
        QVERIFY(landmarkProblem(list, -1, {QStringLiteral("top"), {0, 0, 0}}, size).isEmpty());
        // one side too far in each direction, where another side would still have room
        const std::array<std::array<double, 3>, 7> off{{{39.5, 1, 1}, {1, 49.5, 1}, {1, 1, 59.5}, {-0.1, 1, 1}, {1, -0.1, 1},
                                                        {1, 1, -0.1}, {1, std::nan(""), 1}}};
        for (const auto &at : off) {
            const QString why = landmarkProblem(list, -1, {QStringLiteral("top"), at}, size);
            QVERIFY2(why.contains(QStringLiteral("x from 0 to 39, y from 0 to 49, z from 0 to 59")), qPrintable(why));
        }
        QVERIFY(landmarkProblem(list, -1, {QStringLiteral("Left  Pin"), {1, 1, 1}}, size).contains(QStringLiteral("already")));
        QVERIFY(landmarkProblem(list, 0, {QStringLiteral("Left Pin"), {1, 1, 1}}, size).isEmpty());
        QVERIFY(landmarkProblem(list, 0, {QStringLiteral(" "), {1, 1, 1}}, size).contains(QStringLiteral("needs a name")));
    }
    void two_landmarks_cannot_share_a_name()
    {
        const QVector<Landmark> list{{QStringLiteral("left hole"), 1, 1},
                                     {QStringLiteral("corner"), 2, 2}};
        QVERIFY(landmarkProblem(list, 1, {QStringLiteral(" Left  Hole "), 5, 5}, kImage)
                    .contains(QStringLiteral("already")));
        QVERIFY(!landmarkProblem(list, -1, list.at(0), kImage).isEmpty());
        // A landmark does not clash with itself.
        QVERIFY(landmarkProblem(list, 0, {QStringLiteral("left hole"), 9, 9}, kImage).isEmpty());
        QVERIFY(!landmarkProblem(list, 0, {QStringLiteral("  "), 9, 9}, kImage).isEmpty());
    }
    void a_landmark_has_to_be_on_the_image()
    {
        const QString n = QStringLiteral("a");
        QVERIFY(landmarkProblem({}, -1, {n, 0, 0}, kImage).isEmpty());
        QVERIFY(landmarkProblem({}, -1, {n, 239, 159}, kImage).isEmpty());
        // Past the height but not the width, and the other way.
        QVERIFY(!landmarkProblem({}, -1, {n, 100, 200}, kImage).isEmpty());
        QVERIFY(!landmarkProblem({}, -1, {n, 100, 159.5}, kImage).isEmpty());
        QVERIFY(!landmarkProblem({}, -1, {n, 239.5, 10}, kImage).isEmpty());
        QVERIFY(!landmarkProblem({}, -1, {n, -1, 10}, kImage).isEmpty());
        QVERIFY(!landmarkProblem({}, -1, {n, 10, -1}, kImage).isEmpty());
        QVERIFY(!landmarkProblem({}, -1, {n, std::nan(""), 10}, kImage).isEmpty());
    }
    void one_landmark_is_said_to_be_too_few()
    {
        QVERIFY(landmarksNote(1).contains(QStringLiteral("at least two")));
        QVERIFY(!landmarksNote(2).contains(QStringLiteral("at least two")));
    }
};

QTEST_GUILESS_MAIN(TestLandmark)
#include "test_landmark.moc"
