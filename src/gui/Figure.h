#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

class QPainter;

// A measured map as a picture for an article: so wide, with letters of a stated size and as many
// dots to the inch as a journal asks.
//
// ⚑ Drawn anew, never the screen enlarged: the letters stay letters in a PDF, and nothing of the size
// of a window comes into it. What is drawn is what the map in the main window is drawn from.

struct FigureContent
{
    QImage photograph;              // in the gray values on screen
    // One value to each point of the grid, row by row; not-a-number where nothing was measured.
    int columns = 0, rows = 0;
    QVector<float> values;
    double originX = 0.0, originY = 0.0, step = 0.0;    // in pixels of the photograph

    QVector<QRgb> colors;           // evenly over the scale, low end first
    double lowest = 0.0, highest = 0.0;
    bool twoStates = false;         // a flag: two colors and nothing between
    // Where something lies beyond the scale: its color, else 0.
    QRgb above = 0, below = 0;
    QString quantity, unit;

    double mmPerPixel = 0.0;        // 0: no scale is known
    QRectF zoomed;                  // the part on screen; null where that is all of it

    bool isEmpty() const { return photograph.isNull() || values.isEmpty() || colors.isEmpty(); }
};

struct FigureLook
{
    enum Bar { BarRight, BarBelow, NoBar };
    enum Part { WholePhotograph, AroundTheMap, AsZoomed };

    double widthMm = 85.0;          // one column of most journals
    double letters = 8.0;           // points
    int dotsPerInch = 600;
    Bar bar = BarRight;
    Part part = WholePhotograph;
    bool photograph = true;
    bool smooth = true;             // between points that were measured, and only there
    bool lengthBar = true;          // where there is a scale
    double cover = 1.0;             // how much of the photograph the map hides

    bool operator==(const FigureLook &) const = default;
};

// The part of the photograph drawn, px.
QRectF figurePart(const FigureContent &content, const FigureLook &look);

QSizeF figureSizeMm(const FigureContent &content, const FigureLook &look);

// Onto anything that knows its dots to the inch, its upper left corner at the painter's origin.
void paintFigure(QPainter &painter, const FigureContent &content, const FigureLook &look);

QImage figureImage(const FigureContent &content, const FigureLook &look, int dotsPerInch);

// By the ending of its name: .pdf, or .png with its dots to the inch stated. Empty on success.
QString saveFigure(const QString &path, const FigureContent &content, const FigureLook &look);

// The numbers beside the bar share a power of ten where they would be long without: 0.0012 is
// then written 1.2 and the title says "in 10⁻³". 0 where they stand as they are.
int figurePowerOfTen(double lowest, double highest);
QString figureBarTitle(const FigureContent &content);
// The numbers themselves, low end first.
QStringList figureBarNumbers(const FigureContent &content);

// The length drawn for so many millimeters across: 1, 2 or 5 times a power of ten, at most a third.
double figureLengthBar(double acrossMm);
