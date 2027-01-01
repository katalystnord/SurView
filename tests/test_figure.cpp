// A map as a picture for an article, read back from its own dots.
//
// NEGATIVE CHECKS (2027-01-01), twenty changes to Figure.cpp, 18 red: the map half a cell off, holes filled or
// counted as nought, smoothing always or never, the bar upside down, its numbers without their power of ten, letters
// sized in dots, a length drawn in pixels, a page or a resolution of its own. Two change nothing that is drawn: two
// states smoothed (they part at the same middle), and a length without a scale (its place is then not a number).

#include "gui/Figure.h"

#include <QFile>
#include <QImageReader>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>
#include <limits>

namespace {

constexpr float kNothing = std::numeric_limits<float>::quiet_NaN();
constexpr QRgb kLow = qRgb(0, 0, 200), kHigh = qRgb(200, 0, 0);

// A photograph 200 by 100, gray, and a map of 6 by 3 points, 20 px apart, its first at 30, 25. Values grow by
// one a column, from 0; the point in the second row, fourth column was not measured.
FigureContent sample()
{
    FigureContent content;
    content.photograph = QImage(200, 100, QImage::Format_RGB32);
    content.photograph.fill(qRgb(90, 90, 90));
    content.columns = 6;
    content.rows = 3;
    content.originX = 30;
    content.originY = 25;
    content.step = 20;
    for (int row = 0; row < 3; row++)
        for (int column = 0; column < 6; column++)
            content.values << float(column);
    content.values[1 * 6 + 3] = kNothing;
    for (int i = 0; i < 256; i++)
        content.colors << qRgb(200 * i / 255, 0, 200 * (255 - i) / 255);
    content.lowest = 0;
    content.highest = 5;
    content.quantity = QStringLiteral("Displacement in x");
    content.unit = QStringLiteral("px");
    return content;
}

FigureLook bare()
{
    FigureLook look;
    look.bar = FigureLook::NoBar;
    look.widthMm = 50.8;        // 2 inches: 200 dots at 100 to the inch, one to a pixel
    look.smooth = false;
    return look;
}

bool near(QRgb a, QRgb b, int by = 4)
{
    return std::abs(qRed(a) - qRed(b)) <= by && std::abs(qGreen(a) - qGreen(b)) <= by && std::abs(qBlue(a) - qBlue(b)) <= by;
}

// How many dots of it are dark, as letters are.
int inked(const QImage &image, QRect where)
{
    int count = 0;
    for (int y = where.top(); y <= where.bottom(); y++)
        for (int x = where.left(); x <= where.right(); x++)
            count += qGray(image.pixel(x, y)) < 60;   // the photograph is 90
    return count;
}

} // namespace

class TestFigure : public QObject
{
    Q_OBJECT

private slots:
    void it_is_as_wide_as_asked_and_has_the_dots_asked()
    {
        FigureLook look;
        look.widthMm = 85;
        for (auto bar : {FigureLook::BarRight, FigureLook::BarBelow, FigureLook::NoBar}) {
            look.bar = bar;
            QVERIFY(std::abs(figureSizeMm(sample(), look).width() - 85) < 1e-6);
            const QImage image = figureImage(sample(), look, 300);
            QCOMPARE(image.width(), 1004);
            QCOMPARE(image.dotsPerMeterX(), 11811);
        }
        // twice as wide as high, and nothing beside it
        QVERIFY(std::abs(figureSizeMm(sample(), look).height() - 42.5) < 1e-6);
    }

    void each_point_has_its_color_where_it_was_measured()
    {
        const FigureContent content = sample();
        const QImage image = figureImage(content, bare(), 100);
        QCOMPARE(image.size(), QSize(200, 100));
        for (int column = 0; column < 6; column++) {
            const QRgb color = content.colors.at(int(std::lround(column / 5.0 * 255)));
            QVERIFY(near(image.pixel(30 + 20 * column, 25), color));
            QVERIFY(near(image.pixel(30 + 20 * column, 65), color));
        }
        // its cell and no more: half a step to either side
        QVERIFY(near(image.pixel(22, 17), kLow));
        QVERIFY(near(image.pixel(18, 25), qRgb(90, 90, 90)));
        QVERIFY(near(image.pixel(30, 13), qRgb(90, 90, 90)));
        QVERIFY(near(image.pixel(142, 25), qRgb(90, 90, 90)));
        // and not smoothed, its one color all over
        QVERIFY(near(image.pixel(39, 34), kLow));
    }

    void where_nothing_was_measured_the_photograph_is_seen()
    {
        for (bool smooth : {false, true}) {
            FigureLook look = bare();
            look.smooth = smooth;
            const QImage image = figureImage(sample(), look, 100);
            for (QPoint at : {QPoint(90, 45), QPoint(83, 38), QPoint(97, 52)})
                QVERIFY(near(image.pixel(at), qRgb(90, 90, 90)));
        }
        FigureLook look = bare();
        look.photograph = false;
        QVERIFY(near(figureImage(sample(), look, 100).pixel(90, 45), qRgb(255, 255, 255)));
        QVERIFY(near(figureImage(sample(), look, 100).pixel(5, 5), qRgb(255, 255, 255)));
    }

    void smoothing_goes_between_measured_points_and_is_made_up_nowhere()
    {
        const FigureContent content = sample();
        FigureLook look = bare();
        look.smooth = true;
        const QImage image = figureImage(content, look, 100);
        // between the first and second point of a row with its neighbors below measured
        const int middle = qRed(image.pixel(40, 30));
        QVERIFY2(std::abs(middle - 20) <= 3, qPrintable(QString::number(middle)));
        // and along the edge of the map no less
        QVERIFY(std::abs(qRed(image.pixel(40, 17)) - 20) <= 3);
        // beside the hole a point has its own value, up to the edge of its cell
        QVERIFY(near(image.pixel(78, 45), content.colors.at(int(std::lround(2 / 5.0 * 255)))));
    }

    void a_channel_of_two_states_has_two_colors_and_nothing_between()
    {
        FigureContent content = sample();
        content.twoStates = true;
        content.colors = {kLow, kHigh};
        content.highest = 1;
        for (float &value : content.values)
            value = value > 2 ? 1.f : 0.f;
        FigureLook look = bare();
        look.smooth = true;
        const QImage image = figureImage(content, look, 100);
        for (int x = 22; x < 138; x++)
            QVERIFY2(near(image.pixel(x, 25), x <= 80 ? kLow : kHigh), qPrintable(QString::number(x)));
        QCOMPARE(figureBarNumbers(content), (QStringList{QStringLiteral("0"), QStringLiteral("1")}));
    }

    void the_bar_runs_from_low_to_high()
    {
        FigureLook look;
        const QImage beside = figureImage(sample(), look, 300);
        // straight down through the middle of the bar, which is the first colored column right of the photograph
        const auto colored = [](QRgb dot) { return std::abs(qRed(dot) - qBlue(dot)) > 60 || (qGreen(dot) < 20 && qRed(dot) > 60); };
        int column = beside.width() - 1;
        while (column > 0 && !colored(beside.pixel(column, beside.height() / 4)))
            column--;
        QVERIFY(column > beside.width() * 3 / 4);
        column -= 5;
        QVERIFY(qRed(beside.pixel(column, beside.height() / 4)) > qBlue(beside.pixel(column, beside.height() / 4)) + 60);
        QVERIFY(qBlue(beside.pixel(column, beside.height() * 3 / 4)) > qRed(beside.pixel(column, beside.height() * 3 / 4)) + 60);

        look.bar = FigureLook::BarBelow;
        const QImage below = figureImage(sample(), look, 300);
        int row = below.height() - 1;
        while (row > 0 && !colored(below.pixel(below.width() / 4, row)))
            row--;
        QVERIFY(row > below.height() * 3 / 4);
        row -= 5;
        QVERIFY(qBlue(below.pixel(below.width() / 4, row)) > qRed(below.pixel(below.width() / 4, row)) + 60);
        QVERIFY(qRed(below.pixel(below.width() * 3 / 4, row)) > qBlue(below.pixel(below.width() * 3 / 4, row)) + 60);
    }

    void the_map_lets_the_photograph_through_as_asked()
    {
        FigureLook look = bare();
        look.cover = 0.5;
        QVERIFY(near(figureImage(sample(), look, 100).pixel(30, 25), qRgb(45, 45, 145)));
    }

    void what_lies_beyond_the_scale_has_its_own_color_and_a_corner_on_the_bar()
    {
        FigureContent content = sample();
        content.highest = 4;
        content.above = qRgb(255, 255, 0);
        QVERIFY(near(figureImage(content, bare(), 100).pixel(130, 25), content.above));
        QVERIFY(near(figureImage(content, bare(), 100).pixel(110, 25), kHigh));
        FigureLook look;
        const auto yellow = [&](const FigureContent &of) {
            const QImage image = figureImage(of, look, 200);
            int count = 0;
            for (int y = 0; y < image.height(); y++)
                for (int x = int(image.width() * 0.75); x < image.width(); x++)
                    count += near(image.pixel(x, y), qRgb(255, 255, 0));
            return count;
        };
        look.part = FigureLook::WholePhotograph;
        QVERIFY(yellow(content) > 20);
        content.above = 0;
        QCOMPARE(yellow(content), 0);
    }

    void around_the_map_cuts_to_what_was_measured()
    {
        FigureContent content = sample();
        // the first column measured nothing
        for (int row = 0; row < 3; row++)
            content.values[row * 6] = kNothing;
        FigureLook look;
        look.part = FigureLook::AroundTheMap;
        const QRectF part = figurePart(content, look);
        QCOMPARE(part, QRectF(40.5 - 4, 15.5 - 4, 108, 68));
        look.part = FigureLook::AsZoomed;
        QCOMPARE(figurePart(content, look), QRectF(0, 0, 200, 100));
        content.zoomed = QRectF(150, 10, 80, 40);
        QCOMPARE(figurePart(content, look), QRectF(150, 10, 50, 40));
    }

    void numbers_and_title_stand_beside_or_below_the_bar_and_inside_the_picture()
    {
        FigureLook look;
        const QImage beside = figureImage(sample(), look, 300);
        QVERIFY(inked(beside, QRect(beside.width() * 88 / 100, 0, beside.width() * 12 / 100, beside.height())) > 300);
        look.bar = FigureLook::BarBelow;
        const QImage below = figureImage(sample(), look, 300);
        QCOMPARE(below.width(), beside.width());
        QVERIFY(inked(below, QRect(0, below.height() * 85 / 100, below.width(), below.height() * 15 / 100)) > 300);
        // nothing runs off an edge
        for (const QImage &image : {beside, below}) {
            QCOMPARE(inked(image, QRect(image.width() - 1, 0, 1, image.height())), 0);
            QCOMPARE(inked(image, QRect(0, image.height() - 1, image.width(), 1)), 0);
        }
        // and letters twice as large take room from the picture, not from the width
        look.letters = 16;
        QVERIFY(std::abs(figureSizeMm(sample(), look).width() - 85) < 1e-6);
    }

    void the_same_picture_comes_out_at_every_resolution()
    {
        FigureLook look;
        const QImage coarse = figureImage(sample(), look, 150);
        const QImage fine = figureImage(sample(), look, 600).scaled(coarse.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        int apart = 0;
        for (int y = 0; y < coarse.height(); y++)
            for (int x = 0; x < coarse.width(); x++)
                apart += std::abs(qGray(coarse.pixel(x, y)) - qGray(fine.pixel(x, y))) > 128;
        QVERIFY2(apart < coarse.width() * coarse.height() / 200, qPrintable(QString::number(apart)));
    }

    void small_numbers_share_a_power_of_ten()
    {
        QCOMPARE(figurePowerOfTen(-0.0004, 0.0012), -3);
        QCOMPARE(figurePowerOfTen(-0.0004, 0.0001), -6);
        QCOMPARE(figurePowerOfTen(0.0, 0.02), 0);
        QCOMPARE(figurePowerOfTen(-250.0, 3.0), 0);
        QCOMPARE(figurePowerOfTen(0.0, 0.0), 0);
        FigureContent content = sample();
        QCOMPARE(figureBarTitle(content), QStringLiteral("Displacement in x, in px"));
        content.lowest = -0.0004;
        content.highest = 0.0012;
        QCOMPARE(figureBarTitle(content), QString::fromUtf8("Displacement in x, in 10⁻³ px"));
        QCOMPARE(figureBarNumbers(content).first(), QChar(0x2212) + QStringLiteral("0.4"));
        QCOMPARE(figureBarNumbers(content).last(), QStringLiteral("1.2"));
        content.unit.clear();
        QCOMPARE(figureBarTitle(content), QString::fromUtf8("Displacement in x, in 10⁻³"));
    }

    void a_length_is_drawn_to_scale_and_only_where_there_is_one()
    {
        QCOMPARE(figureLengthBar(31.0), 10.0);
        QCOMPARE(figureLengthBar(29.0), 5.0);
        QCOMPARE(figureLengthBar(6.5), 2.0);
        QCOMPARE(figureLengthBar(0.061), 0.02);

        FigureContent content = sample();
        content.values.fill(kNothing);
        const QRect corner(0, 50, 120, 50);
        const int without = inked(figureImage(content, bare(), 100), corner);
        content.mmPerPixel = 0.1;       // 20 mm across: 5 mm, which is 50 px and 50 dots
        const QImage image = figureImage(content, bare(), 100);
        QVERIFY(inked(image, corner) != without);
        int longest = 0;
        for (int y = 50; y < 100; y++) {
            int run = 0;
            for (int x = 0; x < 200; x++) {
                run = qGray(image.pixel(x, y)) < 40 ? run + 1 : 0;
                longest = std::max(longest, run);
            }
        }
        QVERIFY2(std::abs(longest - 50) <= 1, qPrintable(QString::number(longest)));
        FigureLook look = bare();
        look.lengthBar = false;
        QCOMPARE(inked(figureImage(content, look, 100), corner), without);
        content.mmPerPixel = 0.0;
        QCOMPARE(figureImage(content, bare(), 100), figureImage(content, look, 100));
    }

    void it_is_saved_as_png_with_its_resolution_and_as_pdf_with_its_size()
    {
        QTemporaryDir folder;
        FigureLook look;
        look.dotsPerInch = 300;
        const QString png = folder.filePath(QStringLiteral("map.png"));
        QCOMPARE(saveFigure(png, sample(), look), QString());
        const QImage back(png);
        QCOMPARE(back.width(), 1004);
        QCOMPARE(back.dotsPerMeterX(), 11811);

        const QString pdf = folder.filePath(QStringLiteral("map.pdf"));
        QCOMPARE(saveFigure(pdf, sample(), look), QString());
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        QVERIFY(text.startsWith("%PDF"));
        // 85 mm are 240.9 points
        const QByteArray box = text.mid(text.indexOf("/MediaBox"), 40);
        QVERIFY2(box.contains("[0 0 241") || box.contains("[0 0 240.9"), box.constData());
        QVERIFY(text.contains("/Font"));        // letters, not a picture of them

        QVERIFY(!saveFigure(folder.filePath(QStringLiteral("none/map.png")), sample(), look).isEmpty());
        QVERIFY(!saveFigure(folder.filePath(QStringLiteral("none/map.pdf")), sample(), look).isEmpty());
        QVERIFY(!saveFigure(png, FigureContent(), look).isEmpty());
    }
};

QTEST_MAIN(TestFigure)
#include "test_figure.moc"
