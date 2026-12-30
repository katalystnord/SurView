#include "gui/FieldColours.h"

#include "core/FieldLayout.h"

#include <vtkColorTransferFunction.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkNew.h>
#include <vtkScalarBarActor.h>
#include <vtkTextProperty.h>

void buildFieldColourTable(vtkLookupTable *table, const ColorMap &map, bool zeroNeutral, bool flag,
                           double lowest, double highest)
{
    if (!table)
        return;

    // ⚑ A FLAG GETS TWO COLOURS, not a ramp through 254 it can never take. A
    // rainbow over a two-state channel says there is a continuum between the
    // states and invites a reader to look for the middle of it. Two flat
    // colours say what is true: a point is one thing or the other.
    if (flag) {
        table->SetNumberOfTableValues(2);
        table->SetRange(lowest, highest);
        table->Build();
        // The quiet colour for the ordinary case, so the eye goes to the
        // repairs rather than to the bulk of the field that needed none.
        table->SetTableValue(0, 0.29, 0.40, 0.52, 1.0);
        table->SetTableValue(1, 0.98, 0.58, 0.16, 1.0);
        table->SetNanColor(0.55, 0.55, 0.58, 0.45);
        table->Modified();
        return;
    }

    constexpr int kEntries = 256;
    table->SetNumberOfTableValues(kEntries);
    table->SetRange(lowest, highest);
    table->Build();   // sizes the table; the entries below replace it
    table->SetUseAboveRangeColor(false);
    table->SetUseBelowRangeColor(false);

    vtkNew<vtkColorTransferFunction> colors;
    fillColors(colors, map, lowest, highest, zeroNeutral);
    for (int i = 0; i < kEntries; i++) {
        double c[3];
        colors->GetColor(lowest + (highest - lowest) * i / (kEntries - 1), c);
        table->SetTableValue(i, c[0], c[1], c[2], 1.0);
    }

    // Rejected, unreached, or unfitted: visibly not data, in every channel.
    table->SetNanColor(0.55, 0.55, 0.58, 0.45);
    table->Modified();
}

void markBeyondTheScale(vtkLookupTable *table, const ColorMap &map, double least, double most)
{
    const double *range = table->GetRange();
    const double hair = 1e-6 * (range[1] - range[0]);
    table->SetAboveRangeColor(map.above[0], map.above[1], map.above[2], 1.0);
    table->SetBelowRangeColor(map.below[0], map.below[1], map.below[2], 1.0);
    table->SetUseAboveRangeColor(most > range[1] + hair);
    table->SetUseBelowRangeColor(least < range[0] - hair);
}

void styleScale(vtkScalarBarActor *scale, int letters)
{
    // Unconstrained, or VTK scales the letters to the bar and a narrow one's cannot be read.
    scale->SetUnconstrainedFontSize(true);
    scale->SetVerticalTitleSeparation(8);
    for (vtkTextProperty *text : {scale->GetLabelTextProperty(), scale->GetTitleTextProperty()}) {
        text->BoldOff();
        text->ItalicOff();
        text->ShadowOff();
        text->SetColor(1.0, 1.0, 1.0);
        text->SetFontSize(letters);
    }
}

void labelScale(vtkScalarBarActor *scale, double lowest, double highest, bool flag)
{
    // A flag's two states and no others: a scale with 0.25 and 0.5 on it would offer readings
    // the data can never give.
    const QVector<double> shown = flag ? QVector<double>{lowest, highest} : fieldScaleValues(lowest, highest);
    vtkNew<vtkDoubleArray> values;
    for (double value : shown)
        values->InsertNextValue(value);
    scale->SetUseCustomLabels(true);
    scale->SetCustomLabels(values);
    scale->SetNumberOfLabels(int(shown.size()));
    // Enough figures that the labels differ from one another (core/FieldLayout.h).
    const QByteArray digits = QByteArray::number(fieldScaleSignificantDigits(lowest, highest));
    scale->SetLabelFormat(flag ? "%.0f" : ("%." + digits + "g").constData());
}
