#pragma once

#include "core/BoardStill.h"
#include "core/CalibrationBoard.h"
#include "core/SideOverlap.h"
#include "core/StereoMatch.h"
#include "core/ViewNetwork.h"

#include <QStringList>

#include <array>
#include <optional>

// 3D from one camera, carried around something that stands still
// (docs/specs/one-camera-3d-design.md). Measuring only: no window.
//
// A STATE is the photographs taken of the specimen at one time, from different places and all with
// the calibration board in them. The first is the reference; movements are counted from it.
//
// ⚑ EVERY POINT IS LOOKED FOR FROM ONE REFERENCE PHOTOGRAPH, in every photograph of every state,
// so nothing adds up from state to state.
//
// A SIDE is a reference photograph with points of its own. All round a specimen there are several, and they
// are in one frame because the camera's places are: never laid over each other on the specimen.
//
// ⚑ STATES ARE TIED TO EACH OTHER BY THE BOARD, and by code markers fixed to what the board is fixed to where
// photographs do not show it. Laying them over each other on the specimen would take up the movement
// that is asked for.

struct OneCameraSideJob
{
    int referencePhoto = 0;     // of the first state; `points` are its pixels
    QVector<QPoint> points;
    RegionOfInterest cuts;      // drawn on that photograph, and so this side's alone
    RegionOfInterest region;    // the same, whether or not its cuts are left out of the patches
    PointLattice lattice;       // the grid the points are of, for the search for cracks; none is made without
};

struct OneCameraJob
{
    CalibrationBoard board;
    // As measured on the board that was printed, mm; the design's where 0.
    double checkLengthX = 0.0, checkLengthY = 0.0;
    QVector<QStringList> states;
    // ⚑ In the order they were taken: that is how movement during a state is found.
    QVector<OneCameraSideJob> sides;    // the first gives the axes
    StereoMatchSettings settings;       // without cuts
};

struct OneCameraPhoto
{
    int state = 0;
    QString path;
    QString problem;            // why it was left out; empty when used
    int dots = 0;               // of the board, found in it
    int points = 0;             // of the specimen, located with its help
    double boardError = 0.0;    // px, rms
    double pointError = 0.0;    // px, rms
};

// How far the specimen moved while a state was being photographed, first to last (driftOver()), along
// the specimen's axes; one standard deviation beside it. Not a number where it cannot be told.
struct StateDrift
{
    double by[3] = {SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone};
    double sigma[3] = {SpacePoint::kNone, SpacePoint::kNone, SpacePoint::kNone};
    std::array<double, 9> spread{};     // the covariance `sigma` is the diagonal of, mm2
    std::optional<bool> moved;          // told already, along other axes
    bool isKnown() const { return by[0] == by[0]; }
    bool isMovement() const;    // more than three standard deviations, along any axis
};

// Along the axes of a side that lies to the first one as toFirstSide() says.
StateDrift driftFromSide(const StateDrift &drift, const std::array<double, 12> &toFirst);

// All of it in the side's reference photograph's own frame (x right, y down, z away, mm), as with two
// cameras; movements along `axes`.
struct OneCameraSide
{
    int view = 0;                       // of ViewNetwork::views, its reference photograph
    // ⚑ x is the same direction on all sides, the first one's, but on one that looks along it. y and z are the side's own, z toward its camera.
    SpecimenAxes axes;
    QVector<StereoMatch> reference;     // `right` is not used
    // From the second one on; one that could not be measured says why, and the others go on. `left` is
    // where the reference photograph would have it, taken now; both correlations are the least of all.
    QVector<StereoFrame> states;
    double noise = 0.0;                 // gray levels, of the reference photograph
    double mismatch = SpacePoint::kNone;    // px, the middle one, on the reference state
};

struct OneCameraResult
{
    QString problem;            // why nothing was measured; empty otherwise
    QVector<OneCameraPhoto> photos;
    ViewNetwork network;        // a view for each photograph used, in that order; the board's frame
    QVector<OneCameraSide> sides;
    QVector<SideOverlap> overlaps;

    QVector<StateDrift> drifts;         // of every state, the reference state's first; along the first side's axes
    // Of every state against the first one, whose own says nothing: whether the board stood where it did,
    // by code markers beside it. Told, and never corrected for.
    QVector<BoardStill> boardStill;
};

// Where the axes of a side are, seen from the first side's, as TwoCameraRecord::toFirst has it.
std::array<double, 12> toFirstSide(const OneCameraResult &result, int side);

// The fewest photographs a point is placed from: with two, nothing tells a wrong match.
inline constexpr int kLeastViews = 3;

OneCameraResult measureOneCamera(const OneCameraJob &job, const std::function<bool(double)> &goOn = {});
