#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

// A reference and a target photographed in separate sessions: what the run
// recorded about bringing one camera's view onto the other's, and what the
// screen, the report and the files say about it. Engine-free. The alignment
// itself is the engine's SessionAlignment2D, run by core/Correlation.cpp.
//
// The camera move is estimated as a similarity (scale, rotation, shift) and
// applied to COORDINATES: every point starts from it, is measured on the target
// as it was recorded, and is carried back into the reference frame. No image is
// resampled at any step (tenet 10).
//
// ⚑ WHAT IT IS FITTED ON DECIDES WHAT CAN BE MEASURED. On ground marked as
// stationary, nothing about the specimen is absorbed. With no ground, the fit
// can only use what is being measured, and a similarity fitted on the specimen
// takes up the specimen's own rigid motion and uniform dilatation: a real
// strain, lost while every point still reads plausibly. That is allowed (David,
// 2026-10-12: a recovered strip has no ground at all) only because the result
// states it, which is what alignmentLimitation() is for.
// A ground subset the fit left out: it correlated, but was found away from
// where the camera move puts it. Far from the fit, it is ground that moved.
struct MovedGround
{
    QPoint at;            // its centre, reference pixels
    double offset = 0.0;  // px in the target, from where the fit puts it
};

struct SessionAlignmentRecord
{
    enum FittedOn {
        NotAligned,      // same camera, same pixel grid: the ordinary run
        Ground,          // fitted on ground marked as stationary
        MeasuredRegion,  // no ground: fitted on the region being measured
        WholeImage,      // no ground and no region: fitted on the whole image
    };

    FittedOn fittedOn = NotAligned;

    // Reference pixel X to target pixel: x = scale * R(angle) * X + shift.
    double scale = 1.0;
    double angleDegrees = 0.0;   // turning +x toward +y: clockwise on screen
    double shiftX = 0.0;
    double shiftY = 0.0;

    int targetWidth = 0;
    int targetHeight = 0;

    int matches = 0;            // feature matches on what it was fitted on
    int inliers = 0;            // of those, agreeing with the similarity
    int groundPoints = 0;       // subsets correlated to refine it
    int groundPointsUsed = 0;   // of those, kept by the final fit
    double residualRms = 0.0;   // px, of the kept subsets about the fit

    // The ground it was fitted on, as drawn: "4 shapes, rectangle 240 x 30 px,
    // ...". Recorded when the run starts, as the region is, so the report and
    // the files name the ground that was used rather than whatever is marked
    // by the time anyone reads them. Empty unless fitted on ground.
    QString ground;

    // Fitted on ground only: every ground subset that correlated and was left
    // out of the fit, so the report can say WHERE ground disagreed with it, not
    // only that a count fell short. Those near the fit are the fit's own noise
    // tail; those far from it sat on something that moved.
    QVector<MovedGround> groundMoved;

    // The ground marked, and how much of it lies inside the region measured
    // (core/Roi.h, groundInsideRegion()), counted when the run starts.
    qint64 groundPixels = 0;
    qint64 groundInsideRegion = 0;

    // The known length (core/Roi.h): whether one was marked, whether the
    // camera's scale was taken from it, and what it measured. It is used only
    // when the fit is not on ground, which measures the scale itself.
    bool knownLengthMarked = false;
    bool knownLengthUsed = false;
    QPoint knownLengthA;
    QPoint knownLengthB;
    double knownLengthReference = 0.0;   // px, in the reference
    double knownLengthTarget = 0.0;      // px, in the target
    double knownLengthCorrelation = 0.0; // the poorer of its two ends
    int knownLengthEndsInside = 0;       // ends inside the region measured

    // ⚑ A camera TILTED between the sessions (CorrelationSettings::perspective):
    // the move is a homography, its scale is no longer one number, and scale
    // and shiftX/Y above are the similarity through the same ground, kept as a
    // summary only; angleDegrees is the homography's own turn at the centre of
    // the region measured, since under a tilt the turn varies from place to place. The homography itself, row-major, last
    // element 1, reference pixel to target pixel; and the local scale it gives,
    // least and most, across the region measured.
    bool perspective = false;
    double homography[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double scaleLeast = 1.0;
    double scaleMost = 1.0;

    // Fitted on ground as a similarity: how far the engine's perspective check
    // through the same ground departs from it, at most, over the region
    // measured, in target pixels. What tells a tilted camera from a level one
    // in a single run. Negative when the check could not be fitted.
    double perspectiveDeparture = -1.0;
    // How closely each fit follows the ground, px rms. ⚑ The departure alone
    // does not show a tilt: from a narrow strip of ground a camera that never
    // moved departs by 0.2 px across the picture, which is only noise carried
    // far from where it was fitted.
    double plainRms = 0.0;
    double tiltedRms = 0.0;
    // The tilt was found by the run and not asked for. plainRms is then zero if
    // no fit without a tilt could be made at all.
    bool tiltFound = false;

    // The run's shape function order, for what a tilt does to first-order
    // subsets.
    int shapeOrder = 1;

    // Aligned on code markers standing on the ground (core/CodeMarkers.h), which
    // the ground's own pattern could not do, or did wrongly: their numbers, "3,
    // 7 and 11". Empty when the ground's pattern was used.
    QString markers;
    // What the ground's pattern gave, where the markers show it to be wrong: how
    // far it puts the farthest of them from where it is, px. Set with no
    // markers named, they show it to be wrong and could not themselves be used.
    double markersDisagreed = 0.0;
    // The two photographs show different markers on what is measured
    // (differentMarkersNote()), or empty.
    QString markersDiffer;

    bool isAligned() const { return fittedOn != NotAligned; }
};

// The ground the fit left out, as marked on the picture. ⚑ On perfectly still
// ground the fit leaves out a few too, some hundredths of a pixel off, and
// nothing says from where on ground has moved. So every one is marked, and its
// size says how far off it was: full at one pixel and more. Sized against the
// farthest instead, still ground would be marked as boldly as ground that moved.
struct GroundMark
{
    QPoint at;
    double size = 0.0;   // of a full mark, 0 to 1
};
QVector<GroundMark> groundMarks(const SessionAlignmentRecord &alignment);
// Beside the picture, what the marks are; empty when there are none.
QString groundMarksNote(const SessionAlignmentRecord &alignment);

// The fewest ground subsets the alignment refines on: the engine's own minimum
// (SessionAlignment2D::setMinimums, which SurView leaves at its default).
inline constexpr int kMinGroundSubsets = 6;

// The step of the alignment's lattice of ground subsets: the run's own grid
// step, widened only as far as keeps a large fitting area to a few thousand of
// them. One rule for the run and for what the screen predicts about it.
int alignmentStep(int gridStep, const QRect &fitBounds);

// Why ground that holds too few whole subsets cannot align a target: said in
// the project tree while it is drawn, and in a run refused for it.
QString tooFewGroundSubsetsNote(int count, int subsetRadius);

// The Analysis panel's switch, as it reads there and wherever it is named.
QString separateSessionsLabel();

// The Analysis panel's perspective switch, as it reads there and wherever it
// is named; and the note beside it, saying what it does or why it cannot.
QString perspectiveLabel();
QString tiltAutomaticLabel();

// Whether the ground is followed so much better by a camera that tilted that
// it must have. Twice, measured: with no tilt the two are within 1.1 of each
// other, and two is about where correcting begins to lower the error, on wide
// ground (0.05 degrees) and on a narrow strip (0.2 degrees) alike.
bool groundShowsTilt(double plainRms, double tiltedRms);
QString perspectiveNote(bool separateSessions, bool groundMarked, bool on, bool automatic);

// The toolbar tool that marks stationary ground (core/Roi.h), as it reads
// there and wherever the screen names it.
QString markGroundLabel();

// The menu entry that marks a known length, and the one that removes it.
QString markKnownLengthLabel();
QString removeKnownLengthLabel();

// The note under the switch: what it does, or what turning it on would allow.
// On, it says what the camera move is fitted on, which depends on whether any
// ground is marked, and names the tool that marks it.
QString separateSessionsPanelNote(bool on, bool groundMarked = false,
                                  bool knownLengthMarked = false);

// Beside a ground shape that overlaps the region measured, and beside a known
// length with an end inside it: what that does, and how to put it right.
QString groundOverlapNote();
QString knownLengthInsideNote();

// Why the ground tool is unavailable: with one session there is nothing to
// align, and the tool says which switch would change that.
QString markGroundUnavailableNote();

// Why re-anchoring is unavailable while the switch is on. A followed point sits
// in a later frame's camera, which no alignment describes.
QString separateSessionsReanchorNote();

// What an alignment fitted on anything but ground could not measure, in one
// sentence for the report and the files. Empty when nothing was lost.
QString alignmentLimitation(const SessionAlignmentRecord &alignment);

// The run report's lines about the alignment; empty for an ordinary run.
QStringList alignmentReport(const SessionAlignmentRecord &alignment);

// What the exported files say about the alignment, in one statement: the
// report's lines, or that there was none. Stated for an ordinary run too, so a
// file that never mentions it cannot be mistaken for one that did.
QString alignmentStatement(const SessionAlignmentRecord &alignment);
