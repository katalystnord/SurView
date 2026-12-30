#pragma once

#include <QString>
#include <QVector>

struct CorrelationResult;

// Laying a measured result out over its own grid, ready to be rendered.
//
// Separated from the viewport because it is where a result stops being a list
// and becomes a picture, and getting it wrong is invisible: points placed by
// their position in the list rather than by the cell they belong to still
// produce a smooth, plausible field -- just shifted. That was a real risk the
// moment a region of interest made the list sparse.
//
// A cell with no point, a point the solver rejected, and a point whose strain
// fit declined are ALL not-a-number in the channel concerned: none of them was
// measured, and a rejected point is not a displacement of zero any more than an
// unfitted one is a strain of zero.

// What a field can be drawn as. One entry per quantity the run produces.
enum class FieldChannel
{
    DisplacementMagnitude,
    DisplacementX,
    DisplacementY,
    StrainXX,
    StrainYY,
    StrainXY,

    // How far a point can be trusted, as two different questions rather than
    // one score. See CorrelationPoint for what each of them can and cannot see.
    ExpectedError,
    NoiseFloor,
    MatchConditioning,

    // What the photograph held under each subset: the share of it the camera
    // recorded nothing in, at the image's own darkest or brightest value. Not
    // a judgement of the match, which is why it is a map of its own -- the
    // question it answers is WHERE the glare or the crushed shadow is.
    ClippedShare,

    // Not a measurement at all, but provenance: whether this point was measured
    // on the first solve or repaired by the second pass. On the map rather than
    // only in the run report because the count answers "how many" and a reader's
    // actual question is WHERE -- repaired points clustered along one edge mean
    // something quite different from repaired points scattered evenly.
    RecoveredOnSecondPass,

    // Measured with two cameras only, in mm along the specimen's own axes; the
    // three displacements above are then not offered. See core/TwoCameras.h.
    Movement,
    MovementX,
    MovementY,
    MovementZ,
    Height,
    MovementNoiseFloor,
    MovementExpectedError,
    CameraMismatch,

    // Of the strain, with one camera or two (core/StrainError.h).
    StrainExpectedError,
    StrainFlattened,

    // How far photographs of one visit differ (core/Visits.h), px, and with two cameras mm.
    RepeatScatter,
    MovementRepeatScatter,
};

// One channel the viewport offers, as its selector shows it.
//
// Single source of truth, in the same sense as offeredSolverChoices(): the
// selector is built from this list and the tests walk it, so a channel cannot
// be offered to a user without something checking that it lays out.
struct FieldChannelInfo
{
    FieldChannel channel;
    QString name;
    QString unit;

    // What this channel is NOT, in one sentence, shown beside it. A number on a
    // colour scale is trusted; this is where each channel says what it cannot
    // tell you, next to the number rather than in documentation nobody has
    // open.
    QString note;

    // True where the values come from the strain fit rather than the
    // correlation, which is what decides whether a channel can be shown at all
    // for a given result.
    bool fromStrainFit;

    // True where zero is a physical state rather than an accident of where the
    // reference frame sits, so the colour scale should be centred on it.
    // Strain qualifies and displacement does not: a specimen that merely moved
    // has a large displacement and no strain at all.
    bool centredOnZero;
};

QVector<FieldChannelInfo> offeredFieldChannels(bool twoCameras = false);

// Whether a run of that kind carries the channel at all, and the one to show
// first.
bool fieldChannelApplies(FieldChannel channel, bool twoCameras);
FieldChannel firstFieldChannel(bool twoCameras);
QString fieldChannelName(FieldChannel channel);
QString fieldChannelUnit(FieldChannel channel);
bool fieldChannelIsInMillimeters(FieldChannel channel);
QString fieldChannelNote(FieldChannel channel);

// True where the quantity is a pure ratio and has no unit. The scale bar still
// prints "dimensionless" for these, because a blank there reads as an
// oversight; running prose says nothing, because "runs from 0.004 to 0.006
// dimensionless" is not a sentence anyone writes.
bool fieldChannelIsDimensionless(FieldChannel channel);
bool fieldChannelIsStrain(FieldChannel channel);

// Whether only a run that fitted strain has it: the strains and their expected error.
bool fieldChannelNeedsStrain(FieldChannel channel);
// Whether this run has anything to show on it. Offered and disabled where not, since an empty
// map, or one all of one color, cannot be told from a fault.
bool fieldChannelHasValues(FieldChannel channel, const CorrelationResult &result);

// True where the channel takes two values and no others, so every rule written
// for a continuous quantity is wrong for it.
//
// ⚑ A colour scale's five evenly spaced ticks read 0, 0.25, 0.5, 0.75, 1 over a
// flag, and three of those cannot occur -- the same flaw already recorded as
// the reason a displacement scale is not centred on zero, one channel along.
// The scale bar asks this before deciding how many labels to draw, and the
// prose asks it before trying to describe a range.
bool fieldChannelIsFlag(FieldChannel channel);

// True where the channel says how far a measurement can be trusted rather than
// what it measured. Larger is worse in both, which is the opposite reading from
// every other channel and has to be said on screen.
bool fieldChannelIsReliability(FieldChannel channel);
bool fieldChannelIsCentredOnZero(FieldChannel channel);

// True for what the specimen did: a movement, a strain, a place in space. False for what is
// told about the measuring of it, which starts in another color map (gui/ColorMap.h).
bool fieldChannelIsMeasurement(FieldChannel channel);

// The channel's value in every cell of the grid, not-a-number where nothing
// was measured.
QVector<float> layoutField(const CorrelationResult &result, FieldChannel channel);

// Smallest and largest value the channel actually holds. False when the
// channel measured nothing.
bool fieldValueRange(const CorrelationResult &result, FieldChannel channel,
                     double &lowest, double &highest);

// How many SIGNIFICANT digits a colour scale's tick labels need in order to
// differ from one another over this range, for use with a %g-style format.
//
// Significant digits rather than decimal places, because the two quantities on
// display sit at opposite ends of the number line and a fixed number of
// decimals fails at both: displacement runs in whole pixels, where two decimals
// print "3.00" against all five ticks of a near-uniform field and read as a
// broken instrument, while strain runs at 1e-3 and below, where enough decimals
// to separate the ticks gives "0.000000083" and reads as a wall of zeros. One
// count of significant digits, fed to %g, gets "3.0015" and "8.3e-08" from the
// same rule. Capped at both ends: too few is a rounded summary rather than a
// measurement, too many is float noise dressed as precision.
int fieldScaleSignificantDigits(double lowest, double highest);

// The values written beside a colour scale: its two ends as they are, and round values
// between, none so near an end that the two would be written over each other.
QVector<double> fieldScaleValues(double lowest, double highest);

// The noise floor's spread across the field: the smallest, and the value 95
// per cent of measured points beat.
//
// ⚑ Not the maximum. On a photograph the grid covers unspeckled background as
// well as specimen, and a subset out there has almost no gradient energy, so
// its noise floor is enormous while it correlates perfectly well. Reporting the
// maximum made an excellent field read as "0.0052 to 2.31 px" -- and the very
// next line of the same report already used a percentile, so the two disagreed
// about the same quantity.
//
// False when no point of the run carries a measured noise floor.
// The middle one of the solved points' expected errors, px, and how many times the middle
// noise floor it is; false where either is not known.
bool expectedErrorSpread(const CorrelationResult &result, double &typical, double &highest, double &timesFloor);

// From this many times the noise floor on, more than noise is at work. Under noise alone it
// was 1.2 to 2.6 on simulated photographs.
inline constexpr double kNotNoiseAbove = 4.0;

// The middle one of the strains' expected errors, and what 95 per cent are under; false
// where none is known.
bool strainErrorSpread(const CorrelationResult &result, double &typical, double &highest);

bool noiseFloorSpread(const CorrelationResult &result, double &lowest,
                      double &typicalHighest);

// The worst noise floor set against the largest displacement measured, as a
// ratio, phrased for a reader. Empty when there is nothing to compare: no
// reliability measured, or a specimen that did not move, where a ratio would be
// noise divided by noise.
//
// Exists because "0.004 px" alone is unreadable -- whether it is excellent or
// useless depends entirely on how much movement it is qualifying -- and because
// the alternative, colouring the map against some absolute idea of a good noise
// floor, would mean inventing a threshold that depends on the measurement being
// attempted. This invents nothing: it is the run's own two numbers.
QString noiseFloorAgainstMovement(const CorrelationResult &result);

// The range a colour scale should span, which is not always the range the data
// occupies: a signed channel is widened to sit symmetrically about zero, so the
// scale's midpoint means "no strain" rather than "the middle of what happened".
bool fieldColourRange(const CorrelationResult &result, FieldChannel channel,
                      double &lowest, double &highest);
