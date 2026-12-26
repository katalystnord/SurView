// CT volumes in DICOM, NIfTI and NRRD, as other programs write them.
//
// NEGATIVE CHECKS (2026-12-26), nineteen, each red. NRRD: an axis as long as its first number;
// a unit not known, or not named, taken for mm. NIfTI: the same; a fourth axis passed over; the
// scale not said. DICOM: the two distances in a slice changed about; slices in the order given,
// or of their numbers; a gap let through; the bits above those in use kept, or a sign not carried; one
// scale for slices that differ; two series as one; a nested Rows taken; packed pixels read.
// All: the byte order ignored; a file cut short taken, packed or not.
// Not checked: NIfTI version 2, values of 32 and 64 bits, files of many slices in DICOM.
//
// scan_files/ is written by pydicom, nibabel and pynrrd (fixtures/make_scan_files.py).
#include "core/Volume.h"

#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

namespace {

QString file(const QString &name) { return QStringLiteral(SURVIEW_TEST_FIXTURES "/scan_files/") + name; }

QStringList folder(const QString &name)
{
    QStringList all;
    for (const QFileInfo &f : QDir(file(name)).entryInfoList(QDir::Files, QDir::Name))
        all << f.filePath();
    return all;
}

// The value says where it is: 100 x + 10 y + z.
void compare(const Volume &v, double times = 1, double plus = 0)
{
    QCOMPARE(v.record().x, 4);
    QCOMPARE(v.record().y, 5);
    QCOMPARE(v.record().z, 6);
    for (int z = 0; z < 6; z++)
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 4; x++)
                QCOMPARE(double(v.at(x, y, z)), (100 * x + 10 * y + z) * times + plus);
}

Volume read(const QStringList &paths)
{
    QString why;
    const Volume v = Volume::read(paths, &why);
    if (!v.isValid())
        qWarning() << why;
    return v;
}

QString refusal(const QStringList &paths)
{
    QString why;
    return Volume::read(paths, &why).isValid() ? QString() : why;
}

} // namespace

class TestScanFiles : public QObject
{
    Q_OBJECT

private slots:
    void a_packed_nrrd_is_read_with_the_length_of_its_turned_axes()
    {
        const Volume v = read({file("turned_um.nrrd")});
        compare(v, 1, -300);
        QCOMPARE(v.record().bytesEach, 2);
        QVERIFY(std::abs(v.record().voxelMm - 0.003) < 1e-9);
        QVERIFY(std::abs(v.record().voxelShape[1] - 1) < 1e-6);
        QVERIFY(std::abs(v.record().voxelShape[2] - 2.5) < 1e-6);
    }

    void an_nrrd_header_with_its_voxels_beside_it_is_read_and_no_unit_is_invented()
    {
        const Volume v = read({file("detached.nhdr")});
        compare(v);
        QCOMPARE(v.record().voxelMm, 0.0);
        QVERIFY(std::abs(v.record().voxelShape[2] - 2.5) < 1e-6);
        QVERIFY(v.record().describe().contains("does not say how large"));
    }

    void a_unit_that_is_not_known_gives_no_size()
    {
        QTemporaryDir dir;
        QFile from(file("turned_um.nrrd"));
        QVERIFY(from.open(QIODevice::ReadOnly));
        QFile to(dir.filePath("a.nrrd"));
        QVERIFY(to.open(QIODevice::WriteOnly));
        to.write(from.readAll().replace("\"um\"", "\"xx\""));
        to.close();
        const Volume v = read({to.fileName()});
        compare(v, 1, -300);
        QCOMPARE(v.record().voxelMm, 0.0);
    }

    void an_nrrd_whose_voxels_are_missing_names_the_file()
    {
        QTemporaryDir dir;
        QVERIFY(QFile::copy(file("detached.nhdr"), dir.filePath("a.nhdr")));
        QVERIFY(refusal({dir.filePath("a.nhdr")}).contains("detached.raw"));
    }

    void a_file_cut_short_is_refused()
    {
        QTemporaryDir dir;
        for (const char *name : {"turned_um.nrrd", "scaled.nii.gz", "big_endian.nii", "slices/IM1"}) {
            QFile from(file(name));
            QVERIFY(from.open(QIODevice::ReadOnly));
            const QByteArray all = from.readAll();
            QFile to(dir.filePath(QFileInfo(name).fileName()));
            QVERIFY(to.open(QIODevice::WriteOnly));
            to.write(all.left(all.size() - 12));
            to.close();
            QStringList files{to.fileName()};
            if (QByteArray(name).startsWith("slices"))
                files << file("slices/IM2");
            QVERIFY2(!refusal(files).isEmpty(), name);
        }
    }

    void a_nifti_keeps_its_stored_values_and_says_its_scale()
    {
        const Volume v = read({file("scaled.nii.gz")});
        compare(v);
        QCOMPARE(v.record().bytesEach, 2);
        QVERIFY(std::abs(v.record().voxelMm - 0.02) < 1e-7);
        QVERIFY(std::abs(v.record().voxelShape[2] - 2.5) < 1e-5);
        QVERIFY2(v.record().valueType.contains("times 2, less 1000"), qPrintable(v.record().valueType));
    }

    void a_nifti_from_a_computer_with_the_other_byte_order_is_read()
    {
        const Volume v = read({file("big_endian.nii")});
        compare(v);
        QCOMPARE(v.record().voxelMm, 0.0);
        QVERIFY(!v.record().valueType.contains("times"));
    }

    void a_nifti_of_several_moments_is_refused()
    {
        QVERIFY(refusal({file("moving.nii")}).contains("2 volumes"));
    }

    void dicom_slices_are_ordered_by_their_places_and_not_their_names()
    {
        const Volume v = read(folder("slices"));
        compare(v);
        QCOMPARE(v.record().bytesEach, 2);
        // PixelSpacing gives the distance between rows first, which is along y
        QVERIFY(std::abs(v.record().voxelMm - 0.02) < 1e-9);
        QVERIFY(std::abs(v.record().voxelShape[1] - 1.5) < 1e-6);
        QVERIFY(std::abs(v.record().voxelShape[2] - 2.5) < 1e-6);
        QVERIFY(v.record().valueType.contains("less 1024"));
    }

    void what_lies_above_the_bits_in_use_is_not_part_of_the_value()
    {
        compare(read(folder("twelve_bits")), 1, -200);
    }

    void slices_that_each_have_a_scale_of_their_own_are_put_on_one()
    {
        const Volume v = read(folder("each_its_scale"));
        for (int z = 0; z < 6; z++)
            QCOMPARE(v.at(3, 4, z), float((340 + z) * (1 + z) - 1024));
    }

    void a_missing_dicom_slice_is_named_as_a_gap()
    {
        QStringList files = folder("slices");
        files.removeAll(file("slices/IM1"));        // the fourth of six
        const QString why = refusal(files);
        QVERIFY2(why.contains("missing") && why.contains("IM5") && why.contains("IM4"), qPrintable(why));
    }

    void the_same_dicom_slice_twice_is_refused()
    {
        QTemporaryDir dir;
        QVERIFY(QFile::copy(file("slices/IM1"), dir.filePath("again")));
        QVERIFY(refusal(folder("slices") << dir.filePath("again")).contains("same place"));
    }

    void packed_dicom_pixels_are_refused_by_name()
    {
        const QString why = refusal(folder("packed"));
        QVERIFY2(why.contains("RLE"), qPrintable(why));
    }

    void slices_of_two_dicom_series_are_two_scans_and_never_one_volume()
    {
        const QStringList files = folder("slices") + folder("each_its_scale");
        QVERIFY(refusal(files).contains("two series"));
        QString why;
        const auto scans = Volume::intoScans(files, &why);
        QCOMPARE(scans.size(), 2);
        for (const QStringList &scan : scans) {
            QCOMPARE(scan.size(), 6);
            QVERIFY(read(scan).isValid());
        }
    }

    void files_that_hold_a_volume_each_are_a_scan_each()
    {
        QString why;
        const auto scans = Volume::intoScans({file("turned_um.nrrd"), file("scaled.nii.gz"), file("detached.nhdr")}, &why);
        QCOMPARE(scans.size(), 3);
        QVERIFY(refusal({file("turned_um.nrrd"), file("scaled.nii.gz")}).contains("one at a time"));
    }
};

QTEST_GUILESS_MAIN(TestScanFiles)
#include "test_scan_files.moc"
