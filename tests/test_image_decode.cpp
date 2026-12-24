// ⚑ The row-order regression.
//
// WHY THIS EXISTS. VTK's image readers disagree about which way up they hand
// the rows over: vtkTIFFReader emits the file's rows in file order, while the
// PNG, JPEG and BMP readers emit them bottom-up. Nothing said so, so TIFFs --
// the usual speckle format -- were displayed vertically mirrored, and a
// measured field drawn in engine coordinates lined up with a PNG and not with a
// TIFF. Neither is visible on a speckle pattern, which is exactly why it
// survived: it was found by reading a known image through each reader, not by
// looking at the screen.
//
// The fixtures are committed rather than generated, because generating them
// needs a writer whose own row convention would then be the thing under test.
// tests/fixtures/row_order_marker.{tif,png} are 8x8, bright 3x3 block at the
// picture's TOP-LEFT and a single mid-grey pixel at the TOP-RIGHT -- asymmetric
// in both axes, so a flip in either direction, or a 180-degree rotation, is
// distinguishable.

// ⚑ FOUR SURVIVORS ARE UNREACHABLE WITH A REAL FILE (2026-09-10). The guard
// refusing an image of no width or height sits AFTER the reader has produced a
// non-null output, and every VTK reader here either fails before that or hands
// back real dimensions - so all three of its mutants survive, and a case for
// them would need a reader that lies. The fourth is the depth term
// `dims[2] > 0 ? dims[2] : 1`, which differs only for an image of ZERO depth: a
// 2D reader always reports one. They stay because the pixel count they feed is
// what every clipping share is measured against, and a count of zero there
// would divide a warning by nothing.

#include "core/ImageDecode.h"
#include "core/ImageRecord.h"

#include <QTest>

#include <vtkImageData.h>
#include <vtkSmartPointer.h>

#include "oc_image.h"

#include <cmath>

namespace {

constexpr int kMarker = 255;   // top-left 3x3
constexpr int kTell   = 128;   // single pixel, top-right

int sampleAt(vtkImageData *image, int x, int y)
{
    return int(image->GetScalarComponentAsFloat(x, y, 0, 0));
}

QString fixture(const QString &name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + name;
}

}  // namespace

class TestImageDecode : public QObject
{
    Q_OBJECT

private slots:
    void a_tiff_arrives_with_the_pictures_top_row_first();
    void a_png_arrives_with_the_pictures_top_row_first();
    void both_formats_agree_pixel_for_pixel();
    void the_record_says_whether_the_decoder_had_to_be_corrected();
    void the_origin_is_reset_after_a_flip();
    void an_unreadable_file_still_leaves_provenance();
    void the_pixels_sitting_at_each_extreme_are_counted();
    void a_picture_with_nothing_at_an_extreme_counts_none();
    void a_file_that_asks_to_be_turned_is_shown_and_measured_as_stored();
};

// Shown to fail without the fix, which is the only thing that makes the green
// mean anything: with the normalisation removed, both_formats_agree_pixel_for_
// pixel, a_png_arrives_with_the_pictures_top_row_first and
// the_record_says_whether_the_decoder_had_to_be_corrected all fail.
//
// Honest limit of this fixture: a_tiff_arrives_... still PASSES without the fix,
// because this TIFF carries a TOPLEFT orientation tag and vtkTIFFReader's
// default already honours it. The explicit pin guards against a TIFF that
// declares something else; no such fixture exists here yet, so that specific
// guard is asserted by construction rather than by a red-to-green test.
void TestImageDecode::a_tiff_arrives_with_the_pictures_top_row_first()
{
    ImageRecord record;
    auto image = decodeImage(fixture(QStringLiteral("row_order_marker.tif")), record);

    QVERIFY(image);
    QCOMPARE(record.width, 8);
    QCOMPARE(record.height, 8);

    // Index (x=1, y=1) must be INSIDE the bright block, i.e. row 0 of the file
    // is row 0 of the decoded image.
    QCOMPARE(sampleAt(image, 1, 1), kMarker);
    QCOMPARE(sampleAt(image, 1, 6), 0);
    QCOMPARE(sampleAt(image, 7, 0), kTell);
}

void TestImageDecode::a_png_arrives_with_the_pictures_top_row_first()
{
    ImageRecord record;
    auto image = decodeImage(fixture(QStringLiteral("row_order_marker.png")), record);

    QVERIFY(image);
    QCOMPARE(sampleAt(image, 1, 1), kMarker);
    QCOMPARE(sampleAt(image, 1, 6), 0);
    QCOMPARE(sampleAt(image, 7, 0), kTell);
}

void TestImageDecode::both_formats_agree_pixel_for_pixel()
{
    // The point of the normalisation: the same picture in two formats must be
    // the same array afterwards. This is the assertion that fails outright
    // against the old behaviour, where the two came out mirrored relative to
    // each other.
    ImageRecord tiffRecord;
    ImageRecord pngRecord;
    auto tiff = decodeImage(fixture(QStringLiteral("row_order_marker.tif")), tiffRecord);
    auto png  = decodeImage(fixture(QStringLiteral("row_order_marker.png")), pngRecord);

    QVERIFY(tiff);
    QVERIFY(png);
    QCOMPARE(tiffRecord.width, pngRecord.width);
    QCOMPARE(tiffRecord.height, pngRecord.height);

    for (int y = 0; y < tiffRecord.height; y++) {
        for (int x = 0; x < tiffRecord.width; x++) {
            QCOMPARE(sampleAt(tiff, x, y), sampleAt(png, x, y));
        }
    }
}

void TestImageDecode::the_record_says_whether_the_decoder_had_to_be_corrected()
{
    // A reordering is not a conversion, but it IS a change to what the decoder
    // produced, so the record states it rather than leaving it implicit.
    ImageRecord tiffRecord;
    decodeImage(fixture(QStringLiteral("row_order_marker.tif")), tiffRecord);
    QVERIFY(!tiffRecord.rowsReversedByDecoder);
    QCOMPARE(tiffRecord.decoderClass, QStringLiteral("vtkTIFFReader"));

    ImageRecord pngRecord;
    decodeImage(fixture(QStringLiteral("row_order_marker.png")), pngRecord);
    QVERIFY(pngRecord.rowsReversedByDecoder);
    QCOMPARE(pngRecord.decoderClass, QStringLiteral("vtkPNGReader"));
}

void TestImageDecode::the_origin_is_reset_after_a_flip()
{
    // vtkImageFlip mirrors about the input's centre and leaves the origin at
    // -(height-1). Carried forward, every later coordinate -- a region's
    // corners, a measured point -- would inherit that offset.
    ImageRecord record;
    auto png = decodeImage(fixture(QStringLiteral("row_order_marker.png")), record);

    QVERIFY(png);
    double origin[3] = {-1.0, -1.0, -1.0};
    png->GetOrigin(origin);
    QCOMPARE(origin[0], 0.0);
    QCOMPARE(origin[1], 0.0);
}

void TestImageDecode::an_unreadable_file_still_leaves_provenance()
{
    // A file we could not decode was still named and looked for; saying so
    // beats reporting nothing at all.
    ImageRecord record;
    auto image = decodeImage(fixture(QStringLiteral("no_such_file.tif")), record);

    QVERIFY(!image);
    QVERIFY(!record.isValid());
    QCOMPARE(record.fileName, QStringLiteral("no_such_file.tif"));
}


void TestImageDecode::the_pixels_sitting_at_each_extreme_are_counted()
{
    // ⚑ A pixel that ran out of range is a WARNING, not a value: every pixel
    // that clipped holds the same number, so a subset over them has no
    // gradient and the correlation has nothing to lock onto. The Record panel
    // says how much of the picture is in that state, and until the mutation
    // sweep nothing checked the counting at all -- twelve mutants lived in
    // that loop, including both comparisons that decide what "at an extreme"
    // means and the flags that carry the answer out of it.
    //
    // The expectation comes from the FIXTURE's stated property rather than
    // from the code: 8 by 8, a 3 by 3 block at the top-left and one mid-grey
    // pixel at the top-right. So 9 pixels sit at the maximum, one sits
    // between, and the remaining 54 sit at the minimum.
    ImageRecord record;
    vtkSmartPointer<vtkImageData> image =
        decodeImage(fixture(QStringLiteral("row_order_marker.png")), record);
    QVERIFY(image);

    QVERIFY2(record.extremesCounted, "a picture in a type we can read has its extremes counted");
    QCOMPARE(record.pixelCount, qint64(64));
    QCOMPARE(record.dataMin, 0.0);
    QCOMPARE(record.dataMax, double(kMarker));
    QCOMPARE(record.pixelsAtDataMax, qint64(9));
    QCOMPARE(record.pixelsAtDataMin, qint64(54));

    // The mid-grey pixel is at neither extreme, which is what makes the two
    // counts add up to less than the picture: 9 + 54 is 63 of 64.
    QVERIFY2(record.pixelsAtDataMin + record.pixelsAtDataMax < record.pixelCount,
             "a pixel between the extremes is counted at neither of them");
}

void TestImageDecode::a_picture_with_nothing_at_an_extreme_counts_none()
{
    // ⚑ The other half, and what stops "count every pixel" from passing. This
    // fixture is a noise field around mid-grey: its own minimum and maximum
    // are held by a handful of pixels out of 52000, which is what an image
    // that has NOT clipped looks like. A counter that marked everything, or
    // one that marked nothing, is visible here and not in the marker fixture.
    ImageRecord record;
    vtkSmartPointer<vtkImageData> image =
        decodeImage(fixture(QStringLiteral("blank_frame.tif")), record);
    QVERIFY(image);

    QVERIFY(record.extremesCounted);
    QCOMPARE(record.pixelCount, qint64(260) * 200);
    QVERIFY2(record.dataMin < record.dataMax, "a noise field spans a range");

    // Both extremes are held by a few pixels each: real, and nothing like the
    // share a clipped exposure would show.
    QVERIFY(record.pixelsAtDataMin > 0);
    QVERIFY(record.pixelsAtDataMax > 0);
    QVERIFY2(record.pixelsAtDataMin + record.pixelsAtDataMax < record.pixelCount / 100,
             "an unclipped picture has almost nothing sitting at either extreme");
}

// ⚑ The other way the picture and the measurement can part. A camera writes how
// it thinks it was held; the engine obeyed that and the screen did not, so a
// region drawn on such a photograph was measured somewhere else on it, and with
// a half turn even the size agreed. Fixtures: tools/make-turned-fixtures.py, one
// 60 x 40 picture saved by Pillow asking for three different turns.
// NEGATIVE CHECK (2026-12-24): the reader put back as it was, red here.
void TestImageDecode::a_file_that_asks_to_be_turned_is_shown_and_measured_as_stored()
{
    const opencorr::Image2D upright(fixture(QStringLiteral("turned_not.png")).toStdString());
    const std::pair<const char *, int> files[] = {
        {"turned_not.png", 1}, {"turned_6.jpg", 6}, {"turned_3.tif", 3}, {"turned_8.png", 8}};
    for (const auto &[name, orientation] : files) {
        ImageRecord record;
        const auto shown = decodeImage(fixture(QString::fromLatin1(name)), record);
        const opencorr::Image2D measured(fixture(QString::fromLatin1(name)).toStdString());
        QVERIFY(shown);
        QCOMPARE(record.captured.orientation, orientation);
        QCOMPARE(QSize(record.width, record.height), QSize(60, 40));
        QCOMPARE(QSize(measured.width, measured.height), QSize(60, 40));
        for (int y = 0; y < 40; y++) {
            for (int x = 0; x < 60; x++) {
                // JPEG is rounded, and by two decoders
                QVERIFY2(std::abs(sampleAt(shown, x, y) - int(measured.eg_mat(y, x))) <= 2
                             && std::abs(int(measured.eg_mat(y, x)) - int(upright.eg_mat(y, x))) <= 4,
                         name);
            }
        }
    }
}

QTEST_MAIN(TestImageDecode)
#include "test_image_decode.moc"
