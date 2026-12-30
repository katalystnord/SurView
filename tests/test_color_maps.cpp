// The colors a map is drawn in, and the choice of them.
//
// Negative checks, 2026-12-31. Broken one at a time, each turned the case named red:
//   the middle of a lopsided strain scale put halfway instead of at zero
//     -> zero_strain_is_the_neutral_gray_on_a_lopsided_scale
//   a chosen map kept under one name for every quantity
//     -> a_map_chosen_for_one_quantity_leaves_the_others_alone
//   the colors for beyond the scale switched on always
//     -> a_scale_that_holds_everything_marks_nothing_as_beyond_it
//   an icon's name misspelled
//     -> every_icon_asked_for_by_name_draws_something

#include "gui/ColorMap.h"
#include "gui/FieldColours.h"
#include "gui/Look.h"

#include <QDirIterator>
#include <QImage>
#include <QRegularExpression>
#include <QTest>

#include <vtkLookupTable.h>
#include <vtkNew.h>

namespace {

const ColorMap &blueToRed() { return *colorMap(QStringLiteral("cool to warm")); }

bool near(const double *c, double r, double g, double b, double within = 0.01)
{
    return std::abs(c[0] - r) < within && std::abs(c[1] - g) < within && std::abs(c[2] - b) < within;
}

} // namespace

class TestColorMaps : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { Q_INIT_RESOURCE(icons); }

    // ParaView's own values for its default map, so a field opened there looks the same.
    void blue_to_red_is_paraviews_cool_to_warm()
    {
        vtkNew<vtkLookupTable> table;
        buildFieldColourTable(table, blueToRed(), false, false, 2.0, 6.0);
        double c[3];
        table->GetColor(2.0, c);
        QVERIFY(near(c, 0.2314, 0.2980, 0.7529));
        table->GetColor(4.0, c);
        QVERIFY(near(c, 0.865, 0.865, 0.865, 0.015));
        table->GetColor(6.0, c);
        QVERIFY(near(c, 0.7059, 0.0157, 0.1490));
        // a quarter up: its diverging space, not a straight mix of blue and gray
        table->GetColor(3.0, c);
        QVERIFY(near(c, 0.553, 0.690, 0.996, 0.02));
    }

    void zero_strain_is_the_neutral_gray_on_a_lopsided_scale()
    {
        vtkNew<vtkLookupTable> table;
        buildFieldColourTable(table, blueToRed(), true, false, -0.002, 0.010);
        double c[3];
        table->GetColor(0.0, c);
        QVERIFY2(near(c, 0.865, 0.865, 0.865, 0.02), "zero is tinted");
        // as strong a color is as large a value: the small end is a pale blue only
        table->GetColor(-0.002, c);
        QVERIFY2(c[2] > c[0] && c[0] > 0.6, "a small compression drawn as the strongest");
        table->GetColor(0.010, c);
        QVERIFY(near(c, 0.7059, 0.0157, 0.1490));
    }

    void a_map_of_two_states_has_two_colors_whatever_was_chosen()
    {
        vtkNew<vtkLookupTable> table;
        for (const ColorMap &map : colorMaps()) {
            buildFieldColourTable(table, map, false, true, 0.0, 1.0);
            QCOMPARE(table->GetNumberOfTableValues(), 2);
        }
    }

    void what_was_not_measured_is_no_color_of_any_map()
    {
        vtkNew<vtkLookupTable> table;
        for (const ColorMap &map : colorMaps()) {
            buildFieldColourTable(table, map, false, false, 0.0, 1.0);
            QVERIFY2(table->GetNanColor()[3] < 0.6, "an unmeasured point is as solid as a measured one");
        }
    }

    void a_value_beyond_a_set_scale_has_a_color_the_scale_does_not()
    {
        vtkNew<vtkLookupTable> table;
        for (const ColorMap &map : colorMaps()) {
            buildFieldColourTable(table, map, false, false, 0.0, 1.0);
            markBeyondTheScale(table, map, -1.0, 2.0);
            double out[3], in[3];
            for (double beyond : {-0.5, 1.5}) {
                table->GetColor(beyond, out);
                for (int i = 0; i <= 50; i++) {
                    table->GetColor(i / 50.0, in);
                    QVERIFY2(std::abs(out[0] - in[0]) + std::abs(out[1] - in[1]) + std::abs(out[2] - in[2]) > 0.15,
                             qPrintable(QStringLiteral("%1: beyond the scale looks like %2 on it").arg(map.name).arg(i / 50.0)));
                }
            }
        }
    }

    void a_scale_that_holds_everything_marks_nothing_as_beyond_it()
    {
        vtkNew<vtkLookupTable> table;
        buildFieldColourTable(table, blueToRed(), false, false, 0.0, 1.0);
        markBeyondTheScale(table, blueToRed(), 0.0, 1.0);
        QVERIFY(!table->GetUseAboveRangeColor() && !table->GetUseBelowRangeColor());
        markBeyondTheScale(table, blueToRed(), 0.0, 3.0);
        QVERIFY(table->GetUseAboveRangeColor() && !table->GetUseBelowRangeColor());
    }

    void what_was_measured_and_how_well_start_in_different_colors()
    {
        QCOMPARE(QString(usualColorMap(true).key), QStringLiteral("cool to warm"));
        QCOMPARE(QString(usualColorMap(false).key), QStringLiteral("viridis"));
    }

    void a_map_chosen_for_one_quantity_leaves_the_others_alone()
    {
        chooseColorMap(QStringLiteral("Strain exx"), QStringLiteral("heat"), true);
        QCOMPARE(QString(colorMapOf(QStringLiteral("Strain exx"), true).key), QStringLiteral("heat"));
        QCOMPARE(QString(colorMapOf(QStringLiteral("Strain eyy"), true).key), QStringLiteral("cool to warm"));
        chooseColorMap(QStringLiteral("Strain exx"), QStringLiteral("a map of another version"), true);
        QCOMPARE(QString(colorMapOf(QStringLiteral("Strain exx"), true).key), QStringLiteral("cool to warm"));
    }

    // ⚑ A QIcon that can draw nothing is not null, so its pixels are asked for, and the names
    // are read out of the sources: a misspelled one leaves an empty button and nothing else.
    void every_icon_asked_for_by_name_draws_something()
    {
        QStringList names;
        const QRegularExpression call(QStringLiteral("(?:toolIcon\\(|set\\(m_\\w+, |frame\\()(?:\\w+ \\? )?(?:QStringLiteral\\()?\"([\\w-]+)\"\\)?(?: : QStringLiteral\\(\"([\\w-]+)\"\\))?"));
        QDirIterator files(QStringLiteral(SURVIEW_SOURCES "/gui"), {QStringLiteral("*.cpp")});
        while (files.hasNext()) {
            QFile file(files.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            for (auto it = call.globalMatch(QString::fromUtf8(file.readAll())); it.hasNext();) {
                const auto match = it.next();
                names << match.captured(1);
                if (!match.captured(2).isEmpty())
                    names << match.captured(2);
            }
        }
        names.removeDuplicates();
        QVERIFY2(names.size() > 30, qPrintable(names.join(' ')));
        for (const QString &name : names) {
            const QImage picture = toolIcon(name).pixmap(24, 24).toImage();
            bool ink = false;
            for (int y = 0; y < picture.height(); y++)
                for (int x = 0; x < picture.width(); x++)
                    ink = ink || qAlpha(picture.pixel(x, y)) > 128;
            QVERIFY2(ink, qPrintable(name));
        }
    }
};

QTEST_MAIN(TestColorMaps)
#include "test_color_maps.moc"
