// Radiographs read from compound files, written here with their parts scattered.
//
// What is written here agrees with what is read by the same person's understanding of the format, so
// the reader was also held to olefile (Python) on real files; see the end of docs/specs/radiograph-strain-design.md.
//
// NEGATIVE CHECKS (2026-12-29), each turned a case here red: sectors taken as lying in a row; the table's second part
// not read; the older version's sizes with their upper half; circles not noticed; one side of the entries lost; small streams a
// sector off; the second folder not found; the distance left negative; the two shifts exchanged; a scan taken for
// radiographs; pictures never taken counted; the year of the last century; thousandths of a second lost; a short
// picture taken all the same; the empty picture read as the others are; a value of 1e-43 believed.

#include "compound_writer.h"
#include "core/RadiographFile.h"

#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>


namespace {

using namespace compound_writer;

constexpr int kWide = 60, kHigh = 47;
quint16 gray(int picture, int i) { return quint16(300 * picture + 7 * i); }

// 103 pictures, so the last three are in a second folder.
Contents taken(int count = 103)
{
    Contents c;
    const auto each = [&](const std::function<float(int)> &f) {
        QByteArray raw(count * 4, 0);
        for (int i = 0; i < count; i++)
            put(raw, 4 * i, f(i));
        return raw;
    };
    c["ImageInfo/ImageWidth"] = whole(kWide);
    c["ImageInfo/ImageHeight"] = whole(kHigh);
    c["ImageInfo/NoOfImages"] = whole(count);
    c["ImageInfo/ImagesTaken"] = whole(count);
    c["ImageInfo/DataType"] = whole(5);
    c["ImageInfo/Angles"] = each([](int i) { return -97.f + 1.5f * float(i); });
    c["ImageInfo/StoRADistance"] = each([](int i) { return -23.f - 0.01f * float(i); });
    c["ImageInfo/DtoRADistance"] = each([](int) { return 18.5f; });
    c["Alignment/X-Shifts"] = each([](int i) { return 0.25f * float(i); });
    c["Alignment/Y-Shifts"] = each([](int i) { return -0.5f * float(i); });
    c["ImageInfo/PixelSize"] = numbers({3.7179f});
    c["ImageInfo/OpticalMagnification"] = numbers({4.0248f});
    c["ImageInfo/Voltage"] = numbers({160.f});
    QByteArray dates(count * 40, char(0x7F));
    for (int i = 0; i < count; i++) {
        const QByteArray text = "08/02/2022 18:" + QByteArray::number(10 + i % 50) + ":05.299";
        dates.replace(i * 40, text.size() + 1, QByteArray(text.constData(), text.size() + 1));
    }
    c["ImageInfo/Date"] = dates;
    for (int p = 0; p < count; p++) {
        QByteArray raw(kWide * kHigh * 2, 0);
        for (int i = 0; i < kWide * kHigh; i++)
            put(raw, 2 * i, gray(p, i));
        c[QStringLiteral("ImageData%1/Image%2").arg(p / 100 + 1).arg(p + 1)] = raw;
    }
    QByteArray empty(kWide * kHigh * 4, 0);
    for (int i = 0; i < kWide * kHigh; i++)
        put(empty, 4 * i, 50000.5f + float(i));
    c["ReferenceData/Image"] = empty;
    c["ReferenceData/DataType"] = whole(10);
    return c;
}

} // namespace

class TestRadiographFile : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString write(const QByteArray &bytes)
    {
        const QString path = m_dir.filePath(QStringLiteral("r.txrm"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            qFatal("cannot write");
        return path;
    }
    QString refusal(const Contents &c)
    {
        RadiographFile file;
        return file.open(write(compound(c, 4096)));
    }

private slots:
    void pictures_and_where_the_scanner_stood_are_read_data()
    {
        QTest::addColumn<int>("sector");
        QTest::newRow("sectors of 4096") << 4096;
        QTest::newRow("sectors of 512, the older version") << 512;
    }
    void pictures_and_where_the_scanner_stood_are_read()
    {
        QFETCH(int, sector);
        RadiographFile file;
        QCOMPARE(file.open(write(compound(taken(), sector))), QString());
        QCOMPARE(file.width(), kWide);
        QCOMPARE(file.height(), kHigh);
        QCOMPARE(file.count(), 103);
        QCOMPARE(float(file.pixelUm()), 3.7179f);
        QCOMPARE(float(file.magnification()), 4.0248f);
        QCOMPARE(file.voltage(), 160.0);
        const Radiograph &r = file.at(101);
        QCOMPARE(r.angle, -97 + 1.5 * 101);
        QCOMPARE(float(r.sourceMm), 24.01f);        // the file has it negative
        QCOMPARE(r.detectorMm, 18.5);
        QCOMPARE(r.shiftX, 25.25);
        QCOMPARE(r.shiftY, -50.5);
        QCOMPARE(r.taken, QDateTime(QDate(2022, 8, 2), QTime(18, 11, 5, 299)));
        for (int p : {0, 99, 100, 102}) {
            QString why;
            const std::vector<float> picture = file.picture(p, &why);
            QVERIFY2(picture.size() == size_t(kWide * kHigh), qPrintable(why));
            for (int i = 0; i < kWide * kHigh; i++)
                QCOMPARE(picture[size_t(i)], float(gray(p, i)));
        }
        QString why;
        QVERIFY(file.hasEmpty());
        const std::vector<float> empty = file.empty(&why);
        QVERIFY(empty.size() == size_t(kWide * kHigh) && empty[0] == 50000.5f && empty[100] == 50100.5f);
    }

    // The table of sectors no longer fits where the head says it lies.
    void a_large_file_is_read_to_its_end()
    {
        Contents c = taken(3);
        QByteArray much(9 * 1024 * 1024, 0);
        for (qsizetype i = 0; i + 4 <= much.size(); i += 4)
            put(much, i, quint32(i * 2654435761u));
        c["Zeta/Much"] = much;
        const QString path = write(compound(c, 512));
        CompoundFile file;
        QCOMPARE(file.open(path), QString());
        QVERIFY(file.read("Zeta/Much") == much);
        QVERIFY(file.read("ImageInfo/Voltage") == numbers({160.f}));
        QCOMPARE(file.names().size(), qsizetype(c.size()));
    }

    void years_may_have_two_figures_and_what_was_never_entered_is_not_known()
    {
        Contents c = taken(1);
        QByteArray date("03/20/14 14:05:09\0junk", 22);
        c["ImageInfo/Date"] = date.leftJustified(40, 'x');
        RadiographFile file;
        QCOMPARE(file.open(write(compound(c, 4096))), QString());
        QCOMPARE(file.at(0).taken, QDateTime(QDate(2014, 3, 20), QTime(14, 5, 9)));
        c["ImageInfo/Date"] = QByteArray(40, 'x');
        c["ImageInfo/Voltage"] = numbers({1.1e-43f});
        RadiographFile other;
        QCOMPARE(other.open(write(compound(c, 4096))), QString());
        QVERIFY(!other.at(0).taken.isValid());
        QVERIFY(other.voltage() == 0.0);    // QCOMPARE takes 1e-43 for 0
    }

    void a_run_that_was_stopped_has_only_what_was_taken()
    {
        Contents c = taken(9);
        c["ImageInfo/ImagesTaken"] = whole(4);
        RadiographFile file;
        QCOMPARE(file.open(write(compound(c, 4096))), QString());
        QCOMPARE(file.count(), 4);
    }

    void what_cannot_be_used_is_refused_by_name()
    {
        Contents c = taken(3);
        c["ImageInfo/StoRADistance"] = numbers({22999.7f, 22999.7f, 22999.7f});
        c["ImageInfo/DtoRADistance"] = numbers({18499.6f, 18499.6f, 18499.6f});
        QVERIFY(refusal(c).contains("a scan worked out from radiographs"));
        c = taken(3);
        c["ImageInfo/StoRADistance"] = numbers({-23.f, 0.f, -23.f});
        QVERIFY(refusal(c).contains("cannot be right"));
        c = taken(3);
        c["ImageInfo/DataType"] = whole(7);
        QVERIFY(refusal(c).contains("number 7"));
        c = taken(3);
        c["ImageInfo/Angles"] = numbers({1.f, 2.f});
        QVERIFY(refusal(c).contains("which direction"));
        c = taken(3);
        c.erase("ImageInfo/DtoRADistance");
        QVERIFY(refusal(c).contains("how far the source"));
        c = taken(3);
        c.erase("ImageInfo/ImageWidth");
        QVERIFY(refusal(c).contains("how large"));
        RadiographFile file;
        QVERIFY(file.open(write(QByteArray(5000, 'x'))).contains("not a compound file"));
    }

    void a_picture_that_is_missing_or_of_another_size_is_said_and_not_made_up()
    {
        Contents c = taken(3);
        c["ImageData1/Image2"].chop(2);
        c.erase("ImageData1/Image3");
        c.erase("ReferenceData/Image");
        RadiographFile file;
        QCOMPARE(file.open(write(compound(c, 4096))), QString());
        QVERIFY(!file.hasEmpty());
        QString why;
        QVERIFY(!file.picture(0, &why).empty() && why.isEmpty());
        for (int p : {1, 2}) {
            why.clear();
            QVERIFY(file.picture(p, &why).empty() && why.contains("missing, cut short"));
        }
    }

    void what_stood_in_the_way_is_told_against_the_empty_picture()
    {
        QString why;
        const std::vector<float> a = attenuation({1000, 500, 0, 700}, {1000, 2000, 1000, 0}, &why);
        QVERIFY(why.isEmpty() && a.size() == 4);
        QVERIFY(a[0] == 0.f && std::abs(a[1] - std::log(4.f)) < 1e-6f);
        QVERIFY(std::isfinite(a[2]) && a[2] > 10 && a[3] == 0.f);
        QVERIFY(attenuation({1, 2}, {1}, &why).empty() && why.contains("another size"));
    }

    // A file from somewhere else can hold anything.
    void a_damaged_file_ends_in_a_refusal_and_never_in_a_crash_or_a_circle()
    {
        const QByteArray good = compound(taken(3), 512);
        int refused = 0;
        quint32 dice = 7;
        const auto next = [&] { return dice = dice * 1664525u + 1013904223u, dice >> 8; };
        for (int round = 0; round < 600; round++) {
            QByteArray bad = good;
            if (round % 5 == 0)
                bad.truncate(next() % quint32(good.size()));
            // mostly where the file's own order is kept: its head and its last part
            for (int k = 0; k < 4 && !bad.isEmpty(); k++) {
                const quint32 at = round % 2 ? next() % 512u : quint32(bad.size()) - 1 - next() % std::min<quint32>(6000, quint32(bad.size()));
                bad[qsizetype(at % quint32(bad.size()))] = char(next());
            }
            RadiographFile file;
            if (!file.open(write(bad)).isEmpty()) {
                refused++;
                continue;
            }
            QString why;
            for (int p = 0; p < std::min(3, file.count()); p++)
                (void)file.picture(p, &why);
            (void)file.empty(&why);
        }
        QVERIFY(refused > 100 && refused < 600);
    }
};

QTEST_GUILESS_MAIN(TestRadiographFile)
#include "test_radiograph_file.moc"
