#include "core/Masking.h"

#include <QObject>

#include <algorithm>

namespace {

QString percent(double share)
{
    return QObject::tr("%1 %").arg(qRound(share * 100.0));
}

// Why a re-anchored frame's cuts are not where they were drawn.
QString carriedSentence()
{
    return QObject::tr("The run had re-anchored to a later frame, so the cuts were "
                       "carried with the specimen to where it had taken them, by "
                       "the movement measured around them.");
}

QString wholeElsewhere(const CorrelationResult &result)
{
    return result.changedPoints > 0 ? QObject::tr("measured_share is below 1 only where the pattern changed.")
                                    : QObject::tr("measured_share is 1 at every point.");
}

}  // namespace

QString maskAtCutsLabel()
{
    return QObject::tr("Leave cuts out of the subsets beside them");
}

QString minValidShareLabel()
{
    return QObject::tr("Least of a subset clear of the cuts");
}

QString tooLittleOutsideTheCuts(double minValidShare)
{
    return QObject::tr("Less than %1 % of its subset lies clear of the cuts, the "
                       "least a point is measured on.")
        .arg(qRound(minValidShare * 100.0));
}

QString maskingPanelNote(const CorrelationSettings &settings, const RegionOfInterest &roi)
{
    if (!roi.isValid() || !roi.hasCuts()) {
        return QObject::tr("The region has no cuts, so every subset keeps all its "
                           "pixels. A cut is made with Analysis > Cut from Region.");
    }
    if (!settings.maskAtCuts) {
        return QObject::tr("Off: a subset beside a cut is correlated over the cut "
                           "too. What shows through a hole does not move with the "
                           "specimen, so those points are pulled toward no movement "
                           "while still correlating well.");
    }
    return QObject::tr("A subset beside a cut is correlated only on the ground clear "
                       "of it, pulled back %1 px from the cut, because the engine's "
                       "gradient and interpolation reach %1 px across an edge. The "
                       "region's outer edge is not masked: a subset reaching past it "
                       "keeps every pixel. A point with less than %2 of its subset "
                       "clear is refused. Each point's share is in its readout.")
        .arg(kMaskPullIn)
        .arg(percent(settings.minValidShare));
}

QString leaveOutChangedLabel()
{
    return QObject::tr("Leave out where the pattern changed");
}

QString leaveOutChangedNote(bool on)
{
    return on ? QObject::tr("Paint that came off, a stain or a scratch pulls at every subset that reaches it. "
                            "Such places are found once the points are measured, and those subsets measured "
                            "again without them. Where nothing changed, nothing is done.")
              : QObject::tr("Off: a subset keeps every pixel, also where paint came off or a stain appeared.");
}

QStringList changedPatternReport(const CorrelationResult &result)
{
    if (!result.changeLookedFor || result.changedPattern <= 0.0)
        return {};
    QStringList lines;
    lines << QObject::tr("The pattern itself had changed on %1 % of what was measured. %2 point(s) were measured "
                         "without those places.")
                 .arg(QString::number(100.0 * result.changedPattern, 'g', 2))
                 .arg(result.changedPoints);
    if (result.changedTooMuch > 0) {
        lines << QObject::tr("At %1 point(s) too little of the pattern was left for that. They keep the answer from "
                             "the whole subset: see their expected error.")
                     .arg(result.changedTooMuch);
    }
    return lines;
}

QString changedPatternStatement(const CorrelationResult &result)
{
    if (!result.changeLookedFor)
        return {};
    if (result.changedPattern <= 0.0)
        return QObject::tr("looked for, and found nowhere.");
    return changedPatternReport(result).join(QLatin1Char(' '))
           + QLatin1Char(' ') + QObject::tr("changed_share is the share, 0 to 1, of each point's subset left out for it.");
}

QString followLightLabel()
{
    return QObject::tr("Follow light that changed within a subset");
}

QString followLightNote(bool on)
{
    return on ? QObject::tr("A stain with soft edges, a bleached place or an edge of shade pulls at every subset it lies "
                            "in. How the light changed is told from the photographs, and the reference is given the "
                            "same before the points are measured again. Where nothing changed, nothing is done.")
              : QObject::tr("Off: brightness and contrast are evened out over each whole subset and no finer.");
}

QStringList changedLightReport(const CorrelationResult &result)
{
    if (!result.lightLookedFor || result.changedLight <= 0.0)
        return {};
    return {QObject::tr("Light or color had changed within the subsets at %1 % of the points, by a stain, bleaching or shade. "
                        "The points were measured on the reference as it would look in that light, and their "
                        "correlation is with that.")
                .arg(QString::number(100.0 * result.changedLight, 'g', 2))};
}

QString changedLightStatement(const CorrelationResult &result)
{
    if (!result.lightLookedFor)
        return {};
    return result.changedLight > 0.0 ? changedLightReport(result).join(QLatin1Char(' ')) : QObject::tr("looked for, and found nowhere.");
}

QStringList maskingReport(const CorrelationResult &result)
{
    QStringList lines;
    if (result.maskingApplied) {
        if (result.maskedPoints > 0) {
            float least = 1.f;
            for (const CorrelationPoint &point : result.points) {
                if (point.masked && point.converged)
                    least = std::min(least, point.validShare);
            }
            lines << QObject::tr("%1 measured point(s) beside a cut were measured on "
                                 "the ground clear of it, pulled back %2 px; the "
                                 "smallest share any of them kept was %3. The outer "
                                 "edge of the region was not masked.")
                         .arg(result.maskedPoints)
                         .arg(result.maskPullIn)
                         .arg(percent(double(least)));
            if (result.maskCarried)
                lines << carriedSentence();
        } else {
            lines << QObject::tr("No measured point's subset reached a cut, so "
                                 "nothing was masked.");
            if (result.maskCarried)
                lines << carriedSentence();
        }
        return lines;
    }

    if (!result.maskingNote.isEmpty())
        lines << result.maskingNote;

    if (result.subsetsReachingAHole > 0) {
        lines << QObject::tr("%1 measured point(s) have a subset reaching into a "
                             "cut. Those subsets include pixels that do not move "
                             "with the specimen, which pulls their answer toward no "
                             "movement. \"%2\" in the Analysis panel leaves them out.")
                     .arg(result.subsetsReachingAHole)
                     .arg(maskAtCutsLabel());
    }
    return lines;
}

QString maskingStatement(const CorrelationResult &result)
{
    if (result.maskingApplied) {
        const QString carried = result.maskCarried
            ? QObject::tr("the run had re-anchored, so the cuts were carried with the "
                          "specimen to the frame measured against, by the movement "
                          "measured around them; ")
            : QString();
        return carried
               + QObject::tr("subsets beside a cut were correlated only on the ground "
                           "clear of it, pulled back %1 px from the cut; a point with "
                           "less than %2 of its subset clear was refused. The "
                           "region's outer edge was not masked. measured_share is "
                           "the share, 0 to 1, of each point's subset that took "
                           "part; %3 solved point(s) were measured on part of theirs.")
            .arg(result.maskPullIn)
            .arg(percent(result.minValidShare))
            .arg(result.maskedPoints);
    }
    if (!result.maskingNote.isEmpty())
        return result.maskingNote + QLatin1Char(' ')
               + wholeElsewhere(result);
    if (result.subsetsReachingAHole > 0) {
        return QObject::tr("subsets beside a cut were NOT masked: %1 measured "
                           "point(s) correlated over a cut. ")
            .arg(result.subsetsReachingAHole) + wholeElsewhere(result);
    }
    return QObject::tr("no subset reached a cut. ") + wholeElsewhere(result);
}
