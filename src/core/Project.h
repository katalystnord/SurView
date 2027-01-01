#pragma once

#include "core/Correlation.h"
#include "core/FrameForce.h"
#include "core/FrameTime.h"
#include "core/Landmark.h"
#include "core/Marks.h"
#include "core/MeasurementGoal.h"
#include "core/ReferenceUpdate.h"
#include "core/Roi.h"
#include "core/Series.h"
#include "core/RadiographSeries.h"
#include "core/VolumeSeries.h"

#include <QString>
#include <QStringList>

// A saved session: which images, which region, which settings.
//
// New, Open and Save Project were on the File menu from the first window and
// did nothing but report themselves unimplemented. This is the promise being
// kept.
//
// ⚑ A project stores WHERE the images are, never the images themselves.
// Embedding them would make the file enormous and let it drift from the
// pictures on disk without saying so. Storing paths creates the opposite risk,
// and it is the one this file is built around: images can move, or change,
// between saving and opening. Each is recorded with the SHA-256 it had, so a
// session that opens against different pixels says so instead of measuring them
// quietly.
//
// Results are not saved. They are reproducible from what is here, and a file
// that carried a field would go stale against its own inputs the moment either
// changed. The .vtu export is where a measurement goes to be kept.

struct Project
{
    QString referencePath;
    QStringList targetPaths;

    // The other cameras' photographs of the same moments. The reference and
    // targets above are the first camera's. One entry with two cameras; a list,
    // because more cameras are the same thing with more entries.
    struct View
    {
        QString referencePath;
        QStringList targetPaths;
    };
    QVector<View> otherViews;
    QString calibrationPath;    // what relates the cameras; empty with one

    // One camera carried around instead (core/CarriedCamera.h): the photographs of each state, the
    // first one's with the reference among them. The targets above are then not written.
    bool carried = false;
    QVector<QStringList> states;
    QString boardPath;
    double checkLengthX = 0.0, checkLengthY = 0.0;      // mm, as measured on the board

    // All round a specimen: the sides after the first, whose reference, region and marks are the project's own.
    struct Side
    {
        QString referencePath;
        RegionOfInterest roi;
        QVector<Extensometer> extensometers;
        LineProbe probe;
        QVector<Landmark> landmarks;
    };
    QVector<Side> otherSides;

    RegionOfInterest roi;
    CorrelationSettings settings;
    ReferenceUpdatePolicy referenceUpdate;

    // Where the frames' times come from. No new file version for it: a SurView
    // that does not know it measures exactly the same thing.
    FrameTimeSettings frameTimes;
    FrameForceSettings frameForces;

    // Named places on the reference. No new file version, as above.
    QVector<Landmark> landmarks;

    // The printed size of the code markers on the specimen, mm, where that is
    // what gives the scale (core/MarkerScale.h). 0 is not given. As above.
    double markerSideMm = 0.0;

    // What the pattern on the specimen was drawn to let a camera see. As above.
    MeasurementGoal goal;

    // The virtual extensometers placed on the reference image. Part of the
    // session, not of a run: placing one takes careful clicking, and a session
    // that reopened without them would have lost work.
    QVector<Extensometer> extensometers;

    // The separate marks to follow and the lengths between them. As the landmarks.
    QVector<Mark> marks;
    QVector<MarkGauge> markGauges;

    // The scans of the inside of a specimen, with their own settings. As the landmarks.
    VolumeSession volumes;
    // One scan and two radiographs of each visit. As above.
    RadiographSession radiographs;

    // The line probe, if one is placed (invalid otherwise), for the same reason.
    LineProbe probe;
};

// What opening a project produced, and what was wrong with it.
struct ProjectLoad
{
    Project project;

    // Fatal: nothing was opened. Phrased for a user and naming the file.
    QString failure;

    // Images the project named that are no longer there, phrased for a user.
    // Reported rather than silently dropped: a sequence one frame shorter than
    // it was is a different measurement wearing the same name.
    QStringList missing;

    // Images that are there and no longer hold the pixels they did when the
    // project was saved.
    QStringList changed;

    // Scans of a volume that are not there now. ⚑ They stay in the list, with the times and
    // forces typed for them: a disk that is not plugged in is no reason to lose those.
    QStringList volumesAway;

    // The test record the forces come from is not the one it was, for the log.
    QString recordChanged;

    bool ok() const { return failure.isEmpty(); }
};

// Writes `project` to `path`. Empty on success, otherwise the reason.
//
// Image paths are stored relative to the project file wherever they sit at or
// below it, so a folder holding a project and its images can be copied to
// another machine and still open.
QString saveProject(const QString &path, const Project &project);

ProjectLoad loadProject(const QString &path);
