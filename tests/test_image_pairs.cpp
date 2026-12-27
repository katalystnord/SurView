// Which left photograph belongs with which right one.
//
// NEGATIVE CHECKS (2026-12-24): paired by place in the list, the missing-partner
// case went red; the last number always taken, the camera-number case; two of
// one number let through, the same-number case.

#include "core/ImagePairs.h"

#include <QtTest>

class TestImagePairs : public QObject
{
    Q_OBJECT

private slots:
    void photographs_are_paired_by_number_and_not_by_place()
    {
        const ImagePairing p = pairByNumber({"/a/left_10.tif", "/a/left_2.tif", "/a/left_1.tif"},
                                            {"/b/r_0001.png", "/b/r_0002.png", "/b/r_0010.png"});
        QVERIFY2(p.problem.isEmpty(), qPrintable(p.problem));
        QCOMPARE(p.pairs.size(), 3);
        QCOMPARE(p.pairs.at(0), qMakePair(QString("/a/left_1.tif"), QString("/b/r_0001.png")));
        QCOMPARE(p.pairs.at(1), qMakePair(QString("/a/left_2.tif"), QString("/b/r_0002.png")));
        QCOMPARE(p.pairs.at(2), qMakePair(QString("/a/left_10.tif"), QString("/b/r_0010.png")));
    }

    void a_photograph_without_a_partner_is_named_and_the_rest_keep_theirs()
    {
        const ImagePairing p = pairByNumber({"l1.png", "l2.png", "l3.png"}, {"r1.png", "r3.png", "r4.png"});
        QCOMPARE(p.pairs.size(), 2);
        QCOMPARE(p.pairs.at(1), qMakePair(QString("l3.png"), QString("r3.png")));
        QCOMPARE(p.leftAlone, QStringList{"l2.png"});
        QCOMPARE(p.rightAlone, QStringList{"r4.png"});
    }

    void a_camera_number_in_the_name_is_not_the_photographs_number()
    {
        const ImagePairing p = pairByNumber({"001_cam0.png", "002_cam0.png"}, {"001_cam1.png", "002_cam1.png"});
        QVERIFY2(p.problem.isEmpty(), qPrintable(p.problem));
        QCOMPARE(p.pairs.size(), 2);
        QCOMPARE(p.pairs.at(1).second, QString("002_cam1.png"));
    }

    // Red until 2026-12-28: the times of day alone told the photographs of each camera
    // apart, and paired one of the first of October with one of the second.
    void photographs_of_different_days_are_not_paired_by_the_time_of_day()
    {
        const ImagePairing p = pairByNumber({"L_20261001_120000.png", "L_20261002_120001.png"},
                                            {"R_20261001_120001.png", "R_20261002_120000.png"});
        QVERIFY(p.pairs.isEmpty());
        QVERIFY2(p.problem.contains("L_20261001_120000.png") && p.problem.contains("R_20261002_120000.png"), qPrintable(p.problem));
        // nor by a counter that began again
        QVERIFY(pairByNumber({"a1_7.png", "a2_8.png"}, {"b1_8.png", "b2_7.png"}).pairs.isEmpty());
    }

    // A counter at the end, and a clock that is a little off between the cameras.
    void clocks_that_differ_a_little_do_not_stand_in_the_way_of_a_counter()
    {
        const ImagePairing p = pairByNumber({"L_120000_1.png", "L_120010_2.png", "L_120010_3.png"},
                                            {"R_120001_1.png", "R_120009_2.png", "R_120011_3.png"});
        QVERIFY2(p.problem.isEmpty(), qPrintable(p.problem));
        QCOMPARE(p.pairs.size(), 3);
    }

    void what_cannot_be_paired_is_said()
    {
        QVERIFY(pairByNumber({"one.png"}, {"r1.png"}).problem.contains("one.png"));
        QVERIFY(pairByNumber({"a/l1.png", "b/l1.png"}, {"r1.png", "r2.png"}).problem.contains("same number"));
        QVERIFY(pairByNumber({"l1.png"}, {"r7.png"}).problem.contains("No photograph"));
        QVERIFY(pairByNumber({"l1.png"}, {}).pairs.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestImagePairs)
#include "test_image_pairs.moc"
