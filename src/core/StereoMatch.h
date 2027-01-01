#pragma once

#include "core/CrackSearch.h"
#include "core/CamerasMoved.h"
#include "core/Roi.h"
#include "core/StereoSurface.h"
#include "core/StrainFit.h"

#include <QPoint>
#include <QString>
#include <QVector>

#include <functional>

// Finding in the right camera's photograph what the left one shows, taken at
// the same moment.
//
// ⚑ THE CALIBRATION MAKES THE FIRST GUESS. Two cameras that look toward each
// other see a patch sheared, squeezed and in perspective, and a solver started
// from a mere shift does not find it. But where the cameras stand is known, so
// how deep the surface is around a point says exactly what its patch looks like
// from the other side. The depths come first from features found in both
// photographs, and for points that failed from their solved neighbors.
//
// What is reported is always the solver's own answer on the photographs, never
// the guess.

struct StereoMatch
{
    QPoint left;            // px, as asked
    QPointF right;          // px, where the right camera has it
    float zncc = 0.f;
    float sigma = 0.f;      // px, the noise floor of the match; 0 if unknown
    float validShare = 1.f; // of the patch, clear of the cuts (core/Masking.h)
    float clippedShare = -1.f;      // of the patch (core/Clipping.h); -1 if unknown
    bool secondPass = false;        // found from its neighbors
    SpacePoint place;       // in the left camera's frame, mm
    QString problem;        // why there is no match; empty when there is

    bool isMatched() const { return problem.isEmpty() && place.isMeasured(); }
};

struct StereoMatching
{
    QString problem;            // why nothing was measured; empty otherwise
    QVector<StereoMatch> points;    // one for each asked, in that order
    int features = 0;           // found in both photographs and agreeing with the cameras
    int matched = 0;
    int secondPass = 0;         // of those, found from their neighbors
    // px, the middle one of all the points' mismatches. ⚑ The calibration's
    // figure more than the matches': cameras that are no longer where they
    // were raise it everywhere at once.
    double mismatch = SpacePoint::kNone;
    double noise = 0.0;         // gray levels, estimated in the left photograph
    int rounds = 0;             // of the second pass
};

struct StereoMatchSettings
{
    int subsetRadius = 16;
    int maxIterations = 20;
    double convergence = 0.001;
    // Below this a match is not one.
    double leastCorrelation = 0.8;

    // Ground cut out of this region is left out of the patches beside it. Every
    // match is made from the left reference photograph, where the cuts were
    // drawn, so they are where they were drawn for every frame.
    RegionOfInterest cuts;
    double minValidShare = 0.25;
    // Where the pattern itself changed since the reference (core/ChangedPattern.h).
    bool leaveOutChanged = false;
    // Where light changed within a patch (core/ChangedLight.h), between the two cameras as well.
    bool followLight = false;
    // How the points asked for lie, where cracks are to be looked for (core/CrackSearch.h).
    PointLattice lattice;
    // The region measured, over which strain keeps to its own side of a crack
    // (core/SameGround.h), whether or not the cuts are left out of the patches.
    RegionOfInterest region;

    // Ground marked in this one stood still: where it is seen now tells where the cameras stand
    // now (core/CamerasMoved.h). Without any they are taken to stand where they did.
    RegionOfInterest ground;

    // The cameras may have turned since: told from the speckle at every moment (findTurned()). Not with ground.
    bool camerasTurned = false;
    // And may stand farther apart or closer: told by a length that stayed the same, where one is marked.
    KnownLength length;

    // Of the surface (core/StrainFit.h says what fitting it means). The radius
    // is in the left reference photograph, as in a run with one camera.
    bool strain = true;
    double strainRadius = 25.0;     // px
    int strainMinPoints = 5;
    StrainMeasure strainMeasure = StrainMeasure::Cauchy;
};

// Where the points of one left photograph are in the right one.
//
// `goOn` is asked between steps, with how far it is from 0 to 1; false stops.
StereoMatching matchStereo(const QString &leftImage, const QString &rightImage,
                           const StereoCalibration &calibration, const QVector<QPoint> &points,
                           const StereoMatchSettings &settings = {},
                           const std::function<bool(double)> &goOn = {});

// One point in one later pair of photographs, against the reference.
struct StereoMovement
{
    QPointF left, right;        // px, where the two cameras have it now
    float leftZncc = 0.f, rightZncc = 0.f;
    float error = -1.f;         // px, the larger of the two matches' expected errors; -1 if unknown
    // What `movement` may be off by, from those and the reference's, as its covariance.
    // ⚑ With what the matches share: paint that came off pulls both cameras' the same way,
    // which carries the point along the surface and hardly toward the cameras.
    double errors[6] = {SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone,
                        SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone};
    // The part of them that is each point's own, where the rest is shared by all: what strain goes by. Not a number:
    // all of it is.
    double ownErrors[6] = {SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone,
                           SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone};
    float strainError = -1.f;   // core/StrainError.h; -1 if unknown
    float strainFlattened = -1.f;   // the same; 0 for nothing told from noise, -1 for not looked for
    float conditioning = -1.f;  // the worse of the two matches' beta; -1 if unusable
    float validShare = 1.f;     // of the subset, in the camera that had less of it
    float changedShare = 0.f;   // left out there because the pattern changed
    float sigma = -1.f;         // px, the noise floor on what was left; -1 where the reference's holds
    bool secondPass = false;
    SpacePoint place;           // now, in the left camera's frame, mm
    SpacePoint movement;        // since the reference, along the specimen's axes, mm
    QString problem;

    // Along the surface where the point lies: x is the specimen's x laid down
    // on it. ⚑ There is no strain through the surface: nothing measured it.
    double exx = SpacePoint::kNone, eyy = SpacePoint::kNone, exy = SpacePoint::kNone;
    double strainReach = SpacePoint::kNone;     // px, the farthest point its fit used

    bool isMeasured() const { return problem.isEmpty() && movement.isMeasured(); }
    bool hasStrain() const { return exx == exx; }
};

struct StereoFrame
{
    QString problem;
    QVector<StereoMovement> points;     // in the order of the points asked for
    int measured = 0;
    int strained = 0;
    double leastFlatteningSeen = 0.0;       // at the middle point
    int rounds = 0;
    double mismatch = SpacePoint::kNone;    // px, the middle one, as in StereoMatching
    double changedPattern = 0.0;            // share of the pattern that changed, in the camera that saw more
    int changedPoints = 0, changedTooMuch = 0;
    double changedLight = 0.0;              // share of the points whose light changed within the patch, the same way
    bool cracksLookedFor = false;
    QVector<CrackLine> cracks;              // in the left reference photograph
    // Where the cameras stood, by the still ground; and what that leaves uncertain in a movement,
    // mm, at the middle point: along the specimen, and out of it. Nothing tried without ground.
    CamerasMoved cameras;
    double camerasAlong = 0.0, camerasOut = 0.0;
    double stretchUncertain = 0.0;          // even over all, for how the cameras turned
};

// Measures a specimen with two cameras: first where it is, then how it moved.
//
// ⚑ EVERY FRAME IS MEASURED FROM THE LEFT REFERENCE PHOTOGRAPH, in both cameras.
// The four photographs of a frame then all show the patch that was chosen, and
// nothing adds up from frame to frame.
class StereoMeasurer
{
public:
    using GoOn = std::function<bool(double)>;   // how far, 0 to 1; false stops

    StereoMeasurer(const StereoCalibration &calibration, const QVector<QPoint> &points,
                   const StereoMatchSettings &settings = {});
    ~StereoMeasurer();

    // Where the specimen is. Once, first; the axes come from it.
    const StereoMatching &setReference(const QString &leftImage, const QString &rightImage, const GoOn &goOn = {});
    const StereoMatching &reference() const;
    const SpecimenAxes &axes() const;

    StereoFrame measure(const QString &leftImage, const QString &rightImage, const GoOn &goOn = {});

private:
    struct Private;
    std::unique_ptr<Private> d;
};
