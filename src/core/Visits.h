#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

struct CorrelationResult;

// Several photographs of the same moment, each measured by itself and their answers combined: for
// a test that is visited rather than filmed, where a visit costs an hour and a photograph nothing.
//
// ⚑ THE REFERENCE'S NOISE IS IN EVERY ANSWER, the same each time, so more photographs of a later
// visit alone gain less than a half however many there are. Several of the reference visit take
// that away too: what is reported is the later photographs' average less the reference visit's.
//
// ⚑ Only noise averages out. What every photograph has in common stays: a changed pattern, a
// camera that moved between the visits, an error of the lens.
//
// It is also the only place where the scatter is seen and not calculated: photographs of one
// moment should agree, and where they differ by more than their noise something else moves.

struct VisitRecord
{
    int photographs = 0;        // of this visit; 0 where they were not combined
    int ofReference = 0;        // and of the reference's, itself counted
    // The middle point's, for one photograph, px or with two cameras mm: how far they differ, and
    // how far image noise alone would make them.
    double scatter = -1.0, fromNoise = -1.0;

    bool isUsed() const { return photographs > 0; }
};

// `reference` holds the further photographs of the reference visit, measured against the first.
CorrelationResult combineVisit(const QVector<CorrelationResult> &photographs, const QVector<CorrelationResult> &reference);

// Which visit an image belongs to, from 0 for the reference's; `place` counts the target images
// from 1, as imported, so that one that could not be measured does not move the rest.
inline int visitOf(int place, int perVisit) { return perVisit > 1 ? place / perVisit : place; }

QString photographsPerVisitLabel();
// Of the choice, given how many target images there are.
QString photographsPerVisitNote(int perVisit, int targets);
QStringList visitReport(const CorrelationResult &result);
