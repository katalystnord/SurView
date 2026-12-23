#pragma once

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

// Which photograph of the left camera belongs with which of the right.
//
// ⚑ PAIRING IS A CORRECTNESS PROBLEM, as frame order is (core/Sequence.h). Two
// cameras one photograph out of step give a perfectly plausible and entirely
// wrong shape, and nothing downstream can tell. So photographs are paired by
// the number in their names and never by their place in a list, and what has no
// partner is named rather than moved up one.
struct ImagePairing
{
    QVector<QPair<QString, QString>> pairs;   // left, right, by rising number
    QStringList leftAlone;                    // no partner with that number
    QStringList rightAlone;
    QString problem;                          // why nothing could be paired
};

// The number is the last run of digits in the name that differs between a
// camera's own photographs, so "003_cam1.png" is number 3 and not 1.
ImagePairing pairByNumber(const QStringList &left, const QStringList &right);
