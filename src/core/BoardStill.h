#pragma once

#include "core/ViewNetwork.h"

#include <functional>

// Whether the calibration board stood where it did, told by code markers fixed beside it (core/CodeMarkers.h).
//
// With one camera carried around, everything is measured against the board, and a board somebody moved looks
// exactly like a specimen that moved. A marker on the same table tells: seen from the board, it moves too.
//
// ⚑ A MARKER ON THE BOARD ITSELF, OR ON THE SPECIMEN, TELLS THE WRONG THING: one goes where the board goes, the
// other is meant to move. The caller leaves both out.

struct MarkerSight
{
    int view = 0;
    int marker = 0;             // any number that is the marker's own
    QPointF corner[4];          // px
};

struct MarkerAgainstBoard
{
    int marker = 0;
    // How far, mm, the corner of it that went farthest, and how sure a corner is along one direction.
    double by = 0.0;
    double sigma = 0.0;
    bool moved = false;         // by more than the uncertainty can be
    // ⚑ Not shown to have moved, and not shown to have stood where another moved: too badly seen to tell.
    bool cannotTell = false;
};

struct BoardStill
{
    enum Verdict {
        Unknown,                // no marker was seen well enough both times
        Stood,                  // at least one marker is where it was, seen well enough to say so
        Moved,                  // all of them went, as one: it was the board
        BoardOrMarker,          // the only one went, or several and not as one
    };
    Verdict verdict = Unknown;
    QVector<MarkerAgainstBoard> markers;    // by number

    double largest() const;     // mm, of those that count for the verdict
    double sure() const;        // mm, one standard deviation, the best of the markers that count for it
    QVector<int> numbers(bool moved) const;     // without those that cannot tell
    QVector<int> untold() const;
};

// `before` and `after` are the views of the two states. `counts` says of a place, in the board's frame, whether a
// marker there is one to go by. ⚑ `byBoard` solved without the specimen, as for driftOver().
BoardStill boardAgainstMarkers(const ViewNetwork &byBoard, const QVector<int> &before, const QVector<int> &after,
                               const QVector<MarkerSight> &sights, const std::function<bool(const SpacePoint &)> &counts = {});
