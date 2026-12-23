#pragma once

#include <QJsonObject>
#include <QPoint>
#include <QPointF>
#include <QSizeF>
#include <QString>

// A calibration board as the program that made it describes it (PatternFab
// docs/specs/calibration-board-v1.md). Read at the file level only (tenet 6):
// what counts is what the file says, not which program wrote it.
struct CalibrationBoard
{
    QString id;                 // eight characters, also on the board itself
    int columns = 0;
    int rows = 0;
    double spacing = 0.0;       // mm, between dot centres
    double dotDiameter = 0.0;   // mm
    double ringHole = 0.0;      // mm
    QPoint originRing;          // column, row
    QPoint xRing;
    QPoint yRing;
    QPointF firstDot;           // mm from the board's top left, y down
    QSizeF size;                // mm
    // As designed. What a finished board measures is that board's own, and a
    // printer can scale its two directions differently.
    double checkLengthX = 0.0;  // mm
    double checkLengthY = 0.0;  // mm

    bool isOpen() const { return !id.isEmpty(); }
};

// Empty on success, otherwise the reason, and `board` is left as it was. A file
// whose id does not match its numbers was changed after the board was made, and
// is refused: every length measured through it would be wrong with no sign.
QString readCalibrationBoard(const QString &path, CalibrationBoard &board);

// The same as an object, for a file that carries its board inside it.
QString calibrationBoardFromJson(const QJsonObject &object, CalibrationBoard &board);
QJsonObject calibrationBoardToJson(const CalibrationBoard &board);
