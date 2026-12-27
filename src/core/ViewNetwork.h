#pragma once

#include "core/StereoSurface.h"

#include <QSize>
#include <QVector>

#include <Eigen/Core>

#include <array>

// One camera carried around something that stands still: where it stood for every photograph, from a
// board of known size that is in all of them (docs/specs/one-camera-3d-design.md). No engine, no
// photographs and no window: places in pictures go in.
//
// ⚑ EVERYTHING IS IN THE BOARD'S FRAME, in mm. What moves against the board has moved, and a
// board that was moved cannot be told from that.

struct BoardView
{
    QVector<int> dots;          // which of the board's
    QVector<QPointF> places;    // where, px, in the same order
};

// One point of the specimen in one photograph. A point belongs to one state: the same
// spot of the material later is another point, or its movement would be taken for an error.
struct Sight
{
    int view = 0;
    int point = 0;
    QPointF place;              // px
    double sigma = 0.02;        // px, how sure
};

struct ViewPlace
{
    // A point p of the board's frame is at R(turn) * p + shift of the camera's. Radians and mm.
    std::array<double, 3> turn{}, shift{};
    double error = 0.0;         // px, rms over the board's dots
    double sightError = 0.0;    // px, rms over the specimen's points; 0 without any

    std::array<double, 3> camera() const;       // where it stood, mm
};

struct ViewNetwork
{
    QString problem;            // why there is none; empty when there is
    CameraNumbers camera, cameraUncertainty;
    QVector<ViewPlace> views;
    double dotSigma = 0.0;      // px, how sure a dot is, found from how they fit
    // How uncertain the lens and the places are, together: fx fy cx cy k1 k2 p1 p2, then a turn and
    // a shift for each view.
    Eigen::MatrixXd spread;
    QVector<SpacePoint> points; // the specimen's, as solved for with the rest, with all that is
                                // uncertain in them: the matching, the places and the lens

    bool isValid() const { return problem.isEmpty() && !views.isEmpty(); }
};

// A code marker in one photograph, fixed to what the board is fixed to. Nobody has measured where it is.
struct FixedMarker
{
    int view = 0;
    int number = 0;
    std::array<QPointF, 4> corner;  // px
    double sigma = 0.05;            // px
};

// The photographs whose place cannot be told: too little of the board, and too few markers that
// photographs already placed show too. To be left out before solveViews() is asked.
QVector<int> outOfReach(const QVector<BoardView> &views, const QVector<FixedMarker> &markers);

// `board` holds the place of every dot, mm. A photograph without the board is placed by the markers, and those
// by the photographs before it; all of it is then solved for in one.
ViewNetwork solveViews(const QVector<std::array<double, 3>> &board, QSize picture, const QVector<BoardView> &views,
                       const QVector<Sight> &sights = {}, const QVector<FixedMarker> &markers = {});

// Where a point is that these photographs show, all of the same point. Its uncertainty is that of
// the matching alone. Not measured with fewer than two.
struct Located
{
    SpacePoint point;
    Eigen::Matrix<double, 3, Eigen::Dynamic> bySights;  // mm per px: two columns a sight, x and y
    Eigen::Matrix<double, 3, Eigen::Dynamic> byCameras; // against ViewNetwork::spread
};
Located locateFully(const ViewNetwork &network, const QVector<Sight> &sights);
SpacePoint locate(const ViewNetwork &network, const QVector<Sight> &sights);

// Where a photograph shows a place; not-a-number behind the camera.
QPointF seenBy(const ViewNetwork &network, int view, const SpacePoint &place);

// How far the specimen moved between the first and the last of some photographs that should all show it in
// one place, if it moved steadily; mm, in the board's frame. `views` in the order they were taken.
//
// ⚑ `byBoard` MUST HAVE BEEN SOLVED WITHOUT THE SPECIMEN: places of the camera found with its points
// have taken up part of what moved.
//
// ⚑ A camera carried one way around a specimen that drifts sideways sees much what it would see of one that
// lies nearer. Taking the first place again at the end is what tells the two apart, and the uncertainty says
// how well.
struct Drift
{
    bool known = false;
    Eigen::Vector3d by = Eigen::Vector3d::Zero();
    Eigen::Matrix3d spread = Eigen::Matrix3d::Zero();
};
Drift driftOver(const ViewNetwork &byBoard, const QVector<int> &views, const QVector<Sight> &sights);
