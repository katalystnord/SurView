#include "core/Project.h"

#include "core/Defaults.h"

#include "core/ImageRecord.h"

#include <QDateTime>
#include <QTimeZone>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>

#include <algorithm>

namespace
{

constexpr const char *kMagic = "SurView DIC project";
// 2 since 2026-10-10: the region is a list of shapes. An older SurView would
// find no region in it and silently measure the whole image; with the version
// raised it refuses the file, in words, instead. Version 1 files still open.
//
// 3 since 2026-10-15: a shape may be GROUND, which is not part of the region. A
// version 2 SurView reads any shape that is not a cut as an addition, and would
// open a project with ground in it and measure the bench; with the version
// raised it refuses the file instead. Version 2 files still open as they were.
//
// 4 since 2026-10-16: the region may carry a KNOWN LENGTH. A version 3 SurView
// would open the project without it and fit a separate session's camera scale
// on the specimen, measuring a different strain; it refuses the file instead.
//
// 5 since 2026-10-17: the run may fit a separate session's camera as TILTED
// (CorrelationSettings::perspective). A version 4 SurView would ignore the
// setting and fit a similarity to a tilted camera; it refuses the file instead.
//
// 6 since 2026-12-24, and only for a project with more than one camera: OTHER
// VIEWS and a calibration. A version 5 SurView would open it as the first
// camera's alone and measure in pixels what was measured in millimeters. A
// project with one camera is still written as version 5, which it is.
//
// 7 since 2026-12-24, and only for one camera with separate sessions on ground
// and CorrelationSettings::tiltAutomatic: a version 5 SurView would measure a
// tilted camera's pictures as if it had not tilted.
//
// 9 since 2026-12-27, and only for one camera carried around: STATES of many photographs. An older
// SurView would find a reference and nothing to measure, and save the project without them.
//
// 10 since 2026-12-27, and only for one camera with more than one SIDE: a version 9 SurView would open the first alone.
// 11 since 2026-12-27, and only where one mark of several is the specimen: version 10 would take all of them.
// 12 since 2026-12-28, and only for one camera that leaves out where the pattern changed: an older
// SurView would measure worn places as they are.
// 13 since 2026-12-28, and only for scans with still ground marked, or measured without what changed in
// them: an older SurView would leave the scanner's own change, or the changed material, in the strain.
// 14 since 2026-12-28, and only for two cameras with still ground marked: an older SurView would take
// them to stand where they were calibrated.
// 18 since 2027-01-01, and only for scans measured on each side of a crack by itself: an older SurView would
// measure across. And for two cameras whose distance a known length gives, which it would take as calibrated.
// 15 since 2026-12-28, and only with several photographs of each visit: an older SurView would show
// each as a moment of its own.
constexpr int kVersion = 18;           // each side of a crack in a scan by itself
constexpr int kVersionLight = 17;      // light followed within the subsets
constexpr int kVersionTurned = 16;     // two cameras that turned
constexpr int kVersionVisits = 15;
constexpr int kVersionMovedCameras = 14;
constexpr int kVersionStillScans = 13;
constexpr int kVersionLeftOut = 12;
constexpr int kVersionMark = 11;
constexpr int kVersionSides = 10;
constexpr int kVersionCarried = 9;
constexpr int kVersionMaterial = 8;     // a scan's specimen marked
constexpr int kVersionTilt = 7;
constexpr int kVersionTwoCameras = 6;
constexpr int kVersionOneCamera = 5;

QString hashOf(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return QString();
    return QString::fromLatin1(hash.result().toHex());
}

// Relative where the image sits at or below the project's own folder, absolute
// otherwise. Half a rule on purpose: an image somewhere else entirely is not
// made portable by writing "../../../elsewhere" and pretending.
QString storedPath(const QDir &base, const QString &absolute)
{
    const QString relative = base.relativeFilePath(absolute);
    return relative.startsWith(QStringLiteral("..")) ? absolute : relative;
}

QJsonObject imageEntry(const QDir &base, const QString &path)
{
    QJsonObject entry;
    entry[QStringLiteral("path")] = storedPath(base, QFileInfo(path).absoluteFilePath());
    entry[QStringLiteral("sha256")] = hashOf(path);
    return entry;
}

// Resolves an entry back to a file, and says what was wrong with it.
struct Resolved
{
    QString path;
    bool exists = false;
    bool changed = false;
};

Resolved resolve(const QDir &base, const QJsonObject &entry)
{
    Resolved out;
    const QString stored = entry[QStringLiteral("path")].toString();
    out.path = QDir::isAbsolutePath(stored) ? stored
                                            : QDir::cleanPath(base.absoluteFilePath(stored));
    out.exists = QFileInfo::exists(out.path);
    if (!out.exists)
        return out;

    const QString was = entry[QStringLiteral("sha256")].toString();
    if (!was.isEmpty())
        out.changed = hashOf(out.path) != was;
    return out;
}

// ⚑ By the hash of the scan as it was read, not made anew: a series can be hundreds of
// gigabytes. It is held against the files when they are next measured.
QJsonObject scanEntry(const QDir &base, const VolumeScan &scan)
{
    const VolumeRecord &r = scan.record;
    QJsonObject entry;
    QJsonArray files;
    for (const QString &file : r.files)
        files.append(storedPath(base, QFileInfo(file).absoluteFilePath()));
    entry[QStringLiteral("files")] = files;
    entry[QStringLiteral("sha256")] = r.sha256;
    entry[QStringLiteral("name")] = r.name;
    entry[QStringLiteral("size")] = QJsonArray{r.x, r.y, r.z};
    entry[QStringLiteral("values")] = r.valueType;
    entry[QStringLiteral("range")] = QJsonArray{r.least, r.most};
    if (r.voxelMm > 0)
        entry[QStringLiteral("voxelMm")] = r.voxelMm;
    entry[QStringLiteral("voxelShape")] = QJsonArray{r.voxelShape[0], r.voxelShape[1], r.voxelShape[2]};
    if (scan.seconds)
        entry[QStringLiteral("seconds")] = *scan.seconds;
    if (scan.newtons)
        entry[QStringLiteral("newtons")] = *scan.newtons;
    return entry;
}

VolumeScan readScan(const QDir &base, const QJsonObject &entry, QStringList &away)
{
    VolumeScan scan;
    VolumeRecord &r = scan.record;
    bool there = true;
    for (const QJsonValue &file : entry[QStringLiteral("files")].toArray()) {
        const QString stored = file.toString();
        r.files << (QDir::isAbsolutePath(stored) ? stored : QDir::cleanPath(base.absoluteFilePath(stored)));
        there = there && QFileInfo::exists(r.files.last());
    }
    r.sha256 = entry[QStringLiteral("sha256")].toString();
    r.name = entry[QStringLiteral("name")].toString();
    const QJsonArray size = entry[QStringLiteral("size")].toArray(), range = entry[QStringLiteral("range")].toArray(),
                     shape = entry[QStringLiteral("voxelShape")].toArray();
    r.x = size.at(0).toInt();
    r.y = size.at(1).toInt();
    r.z = size.at(2).toInt();
    r.valueType = entry[QStringLiteral("values")].toString();
    r.least = range.at(0).toDouble();
    r.most = range.at(1).toDouble();
    r.voxelMm = entry[QStringLiteral("voxelMm")].toDouble();
    for (int d = 0; d < 3; d++)
        r.voxelShape[size_t(d)] = shape.at(d).toDouble(1.0);
    if (entry.contains(QStringLiteral("seconds")))
        scan.seconds = entry[QStringLiteral("seconds")].toDouble();
    if (entry.contains(QStringLiteral("newtons")))
        scan.newtons = entry[QStringLiteral("newtons")].toDouble();
    if (!there && !r.files.isEmpty())
        away << r.name;
    return scan;
}

// What is marked on one reference picture, which with several sides there are several of.

QJsonObject regionToJson(const RegionOfInterest &region)
{
    // One entry per shape, in the order they apply, each its kind, whether it
    // cuts or is ground, and its points in the [x, y] form every point here uses.
    QJsonArray shapes;
    for (const RegionShape &shape : region.shapes) {
        QJsonObject entry;
        entry[QStringLiteral("kind")] = shape.kind == RegionShape::Rectangle ? QStringLiteral("rectangle")
                                        : shape.kind == RegionShape::Ellipse ? QStringLiteral("ellipse")
                                                                             : QStringLiteral("polygon");
        entry[QStringLiteral("cut")] = shape.isCut();
        if (shape.isGround())
            entry[QStringLiteral("ground")] = true;
        QJsonArray points;
        for (const QPoint &vertex : shape.points) {
            QJsonArray point;
            point.append(vertex.x());
            point.append(vertex.y());
            points.append(point);
        }
        entry[QStringLiteral("points")] = points;
        shapes.append(entry);
    }
    QJsonObject roi;
    roi[QStringLiteral("shapes")] = shapes;
    roi[QStringLiteral("origin")] = int(region.origin);
    // The detector's own caveat travels with the region it describes; reopened
    // without it, a detected region would stop saying what it cannot represent.
    if (!region.limitation.isEmpty())
        roi[QStringLiteral("limitation")] = region.limitation;
    // Its two ends, when one is marked. Version 4: a version 3 SurView would
    // open the project without it and fit the camera's scale on the specimen.
    if (region.knownLength.marked) {
        const KnownLength &known = region.knownLength;
        roi[QStringLiteral("knownLength")] =
            QJsonArray{QJsonArray{known.a.x(), known.a.y()},
                       QJsonArray{known.b.x(), known.b.y()}};
        if (known.millimeters > 0.0)
            roi[QStringLiteral("knownLengthMm")] = known.millimeters;
    }
    return roi;
}

RegionOfInterest regionFromJson(const QJsonObject &roi)
{
    RegionOfInterest region;
    const auto pointsOf = [](const QJsonArray &array) {
        QVector<QPoint> points;
        for (const QJsonValue &value : array) {
            const QJsonArray point = value.toArray();
            points << QPoint(point.at(0).toInt(), point.at(1).toInt());
        }
        return points;
    };
    if (roi.contains(QStringLiteral("shapes"))) {
        for (const QJsonValue &value : roi[QStringLiteral("shapes")].toArray()) {
            const QJsonObject entry = value.toObject();
            RegionShape shape;
            const QString kind = entry[QStringLiteral("kind")].toString();
            shape.kind = kind == QStringLiteral("rectangle") ? RegionShape::Rectangle
                         : kind == QStringLiteral("ellipse") ? RegionShape::Ellipse
                                                             : RegionShape::Polygon;
            shape.role = entry[QStringLiteral("ground")].toBool() ? RegionShape::Ground
                         : entry[QStringLiteral("cut")].toBool()  ? RegionShape::Cut
                                                                  : RegionShape::Add;
            shape.points = pointsOf(entry[QStringLiteral("points")].toArray());
            // A shape that encloses nothing is dropped on the way in rather than
            // carried as something to keep re-checking.
            if (shape.isValid())
                region.shapes.append(shape);
        }
    } else {
        // ⚑ A project written before shapes existed: one outer boundary and its
        // holes, which is exactly "+ polygon, then a cut polygon per hole".
        // Read as that, so a saved session measures the same region it did.
        RegionShape outline;
        outline.points = pointsOf(roi[QStringLiteral("vertices")].toArray());
        if (outline.isValid()) {
            region.shapes.append(outline);
            for (const QJsonValue &ring : roi[QStringLiteral("holes")].toArray()) {
                RegionShape hole;
                hole.role = RegionShape::Cut;
                hole.points = pointsOf(ring.toArray());
                if (hole.isValid())
                    region.shapes.append(hole);
            }
        }
    }
    region.limitation = roi[QStringLiteral("limitation")].toString();
    if (roi.contains(QStringLiteral("knownLength"))) {
        const QVector<QPoint> ends = pointsOf(roi[QStringLiteral("knownLength")].toArray());
        if (ends.size() == 2) {
            region.knownLength.marked = true;
            region.knownLength.a = ends.at(0);
            region.knownLength.b = ends.at(1);
            region.knownLength.millimeters =
                std::max(0.0, roi[QStringLiteral("knownLengthMm")].toDouble());
        }
    }
    region.origin =
        RegionOfInterest::Origin(roi[QStringLiteral("origin")].toInt());
    return region;
}

QJsonArray landmarksToJson(const QVector<Landmark> &marks)
{
    QJsonArray landmarks;
    for (const Landmark &mark : marks) {
        QJsonObject entry;
        entry[QStringLiteral("name")] = mark.name;
        entry[QStringLiteral("x")] = mark.x;
        entry[QStringLiteral("y")] = mark.y;
        landmarks.append(entry);
    }
    return landmarks;
}

QVector<Landmark> landmarksFromJson(const QJsonArray &array)
{
    QVector<Landmark> marks;
    for (const QJsonValue &value : array) {
        const QJsonObject entry = value.toObject();
        marks.append(Landmark{entry[QStringLiteral("name")].toString(),
                                              entry[QStringLiteral("x")].toDouble(),
                                              entry[QStringLiteral("y")].toDouble()});
    }
    return marks;
}

QJsonArray gaugesToJson(const QVector<Extensometer> &placed)
{
    QJsonArray gauges;
    for (const Extensometer &gauge : placed) {
        QJsonObject entry;
        entry[QStringLiteral("name")] = gauge.name;
        entry[QStringLiteral("ax")] = gauge.ax;
        entry[QStringLiteral("ay")] = gauge.ay;
        entry[QStringLiteral("bx")] = gauge.bx;
        entry[QStringLiteral("by")] = gauge.by;
        gauges.append(entry);
    }
    return gauges;
}

QVector<Extensometer> gaugesFromJson(const QJsonArray &array)
{
    QVector<Extensometer> placed;
    for (const QJsonValue &value : array) {
        const QJsonObject entry = value.toObject();
        Extensometer gauge;
        gauge.name = entry[QStringLiteral("name")].toString();
        gauge.ax = entry[QStringLiteral("ax")].toDouble();
        gauge.ay = entry[QStringLiteral("ay")].toDouble();
        gauge.bx = entry[QStringLiteral("bx")].toDouble();
        gauge.by = entry[QStringLiteral("by")].toDouble();
        // A gauge of no length divides by zero computing strain. One cannot be
        // placed through the interface, but a file can be edited, and a bad
        // value should cost the gauge rather than the session.
        if (gauge.isValid())
            placed.append(gauge);
    }
    return placed;
}

QJsonObject probeToJson(const LineProbe &line)
{
    QJsonObject probe;
    probe[QStringLiteral("name")] = line.name;
    probe[QStringLiteral("ax")] = line.ax;
    probe[QStringLiteral("ay")] = line.ay;
    probe[QStringLiteral("bx")] = line.bx;
    probe[QStringLiteral("by")] = line.by;
    return probe;
}

// Absent from a file written before probes existed, which then opens with none; and a probe of no length, which only
// an edited file can hold, costs the probe rather than the session.
LineProbe probeFromJson(const QJsonObject &probe)
{
    LineProbe read;
    read.name = probe[QStringLiteral("name")].toString();
    read.ax = probe[QStringLiteral("ax")].toDouble();
    read.ay = probe[QStringLiteral("ay")].toDouble();
    read.bx = probe[QStringLiteral("bx")].toDouble();
    read.by = probe[QStringLiteral("by")].toDouble();
    return read.isValid() ? read : LineProbe();
}

}  // namespace

QString saveProject(const QString &path, const Project &project)
{
    const QString name = QFileInfo(path).fileName();
    const QDir base(QFileInfo(path).absolutePath());

    QJsonObject root;
    root[QStringLiteral("format")] = QString::fromLatin1(kMagic);
    const bool oneCamera = project.otherViews.isEmpty() && project.calibrationPath.isEmpty();
    const VolumeSettings &scans = project.volumes.settings;
    root[QStringLiteral("version")] = !project.volumes.isEmpty() && scans.ownSide ? kVersion
        : !project.carried && !oneCamera && project.settings.camerasTurned && !project.roi.hasGround() && project.roi.knownLength.isValid() ? kVersion
        : !project.carried && !project.referencePath.isEmpty() && project.settings.followLight ? kVersionLight
        : !project.carried && !oneCamera && project.settings.camerasTurned ? kVersionTurned
        : !project.carried && project.settings.photographsPerVisit > 1 ? kVersionVisits
        : !project.carried && !oneCamera && project.roi.hasGround() ? kVersionMovedCameras
        : !scans.ground.isEmpty() || (!project.volumes.isEmpty() && scans.leaveOutChanged) ? kVersionStillScans
        : !project.carried && !project.referencePath.isEmpty() && project.settings.leaveOutChanged
            ? kVersionLeftOut
        : project.volumes.settings.material.rule == VolumeMaterial::Rule::File
                                                 && project.volumes.settings.material.mark != 0 ? kVersionMark
        : project.carried && !project.otherSides.isEmpty() ? kVersionSides
        : project.carried ? kVersionCarried
        : project.volumes.settings.material.isChosen() ? kVersionMaterial
        : !oneCamera ? kVersionTwoCameras
        : project.settings.separateSessions && project.settings.tiltAutomatic
                && !project.settings.perspective && project.roi.hasGround()
            ? kVersionTilt
            : kVersionOneCamera;

    if (!project.referencePath.isEmpty())
        root[QStringLiteral("reference")] = imageEntry(base, project.referencePath);

    QJsonArray targets;
    for (const QString &target : project.targetPaths)
        targets.append(imageEntry(base, target));
    root[QStringLiteral("targets")] = targets;

    if (project.carried) {
        QJsonObject carried;
        QJsonArray states;
        for (const QStringList &state : project.states) {
            QJsonArray images;
            for (const QString &photo : state)
                images.append(imageEntry(base, photo));
            states.append(images);
        }
        carried[QStringLiteral("states")] = states;
        if (!project.boardPath.isEmpty())
            carried[QStringLiteral("board")] = imageEntry(base, project.boardPath);
        carried[QStringLiteral("checkLengths")] = QJsonArray{project.checkLengthX, project.checkLengthY};
        QJsonArray sides;
        for (const Project::Side &side : project.otherSides) {
            QJsonObject entry{{QStringLiteral("reference"), imageEntry(base, side.referencePath)},
                              {QStringLiteral("region"), regionToJson(side.roi)},
                              {QStringLiteral("extensometers"), gaugesToJson(side.extensometers)},
                              {QStringLiteral("landmarks"), landmarksToJson(side.landmarks)}};
            if (side.probe.isValid())
                entry[QStringLiteral("lineProbe")] = probeToJson(side.probe);
            sides.append(entry);
        }
        if (!sides.isEmpty())
            carried[QStringLiteral("otherSides")] = sides;
        root[QStringLiteral("carriedCamera")] = carried;
    }

    if (!oneCamera) {
        QJsonArray views;
        for (const Project::View &view : project.otherViews) {
            QJsonObject entry;
            if (!view.referencePath.isEmpty())
                entry[QStringLiteral("reference")] = imageEntry(base, view.referencePath);
            QJsonArray images;
            for (const QString &target : view.targetPaths)
                images.append(imageEntry(base, target));
            entry[QStringLiteral("targets")] = images;
            views.append(entry);
        }
        root[QStringLiteral("otherViews")] = views;
        if (!project.calibrationPath.isEmpty())
            root[QStringLiteral("calibration")] = imageEntry(base, project.calibrationPath);
    }

    root[QStringLiteral("region")] = regionToJson(project.roi);

    root[QStringLiteral("settings")] = correlationSettingsToJson(project.settings);
    root[QStringLiteral("referenceUpdate")] = referencePolicyToJson(project.referenceUpdate);

    QJsonObject times;
    times[QStringLiteral("source")] = frameTimeSourceKey(project.frameTimes.source);
    times[QStringLiteral("pattern")] = project.frameTimes.pattern;
    times[QStringLiteral("framesPerSecond")] = project.frameTimes.framesPerSecond;
    times[QStringLiteral("secondsBetween")] = project.frameTimes.secondsBetween;
    if (project.frameTimes.fromLoading)
        times[QStringLiteral("loadedAt")] =
            QDateTime::fromSecsSinceEpoch(project.frameTimes.loadedAt, QTimeZone::utc())
                .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss"));
    root[QStringLiteral("frameTimes")] = times;

    QJsonObject forces;
    for (const FrameForceSourceChoice &choice : offeredFrameForceSources()) {
        if (choice.source == project.frameForces.source)
            forces[QStringLiteral("source")] = choice.key;
    }
    if (!project.frameForces.recordPath.isEmpty())
        forces[QStringLiteral("record")] = imageEntry(base, project.frameForces.recordPath);
    forces[QStringLiteral("recordTimeAtZero")] = project.frameForces.recordTimeAtZero;
    forces[QStringLiteral("massKg")] = project.frameForces.massKg;
    forces[QStringLiteral("massOnReference")] = project.frameForces.massOnReference;
    QJsonObject typed;
    for (auto it = project.frameForces.typed.cbegin(); it != project.frameForces.typed.cend(); ++it)
        typed[it.key()] = it.value();
    if (!typed.isEmpty())
        forces[QStringLiteral("typed")] = typed;
    root[QStringLiteral("frameForces")] = forces;

    const QJsonArray landmarks = landmarksToJson(project.landmarks);
    if (!landmarks.isEmpty())
        root[QStringLiteral("landmarks")] = landmarks;
    if (project.markerSideMm > 0.0)
        root[QStringLiteral("markerSideMm")] = project.markerSideMm;
    if (project.goal.isSet())
        root[QStringLiteral("measurementGoal")] = QJsonObject{
            {QStringLiteral("smallestMovementMm"), project.goal.smallestMovementMm},
            {QStringLiteral("subsetRadius"), project.goal.subsetRadius},
            {QStringLiteral("promisedNoisePx"), project.goal.promisedNoisePx},
            {QStringLiteral("plannedPxPerMm"), project.goal.plannedPxPerMm},
            {QStringLiteral("name"), project.goal.name}};

    QJsonArray marks;
    for (const Mark &mark : project.marks) {
        QJsonObject entry;
        entry[QStringLiteral("name")] = mark.name;
        entry[QStringLiteral("kind")] = mark.kind == Mark::Dot    ? QStringLiteral("dot")
                                        : mark.kind == Mark::Code ? QStringLiteral("code")
                                                                  : QStringLiteral("patch");
        entry[QStringLiteral("x")] = mark.at.x();
        entry[QStringLiteral("y")] = mark.at.y();
        entry[QStringLiteral("radius")] = mark.radius;
        if (mark.kind == Mark::Code)
            entry[QStringLiteral("number")] = mark.number;
        entry[QStringLiteral("still")] = mark.still;
        marks.append(entry);
    }
    if (!marks.isEmpty())
        root[QStringLiteral("marks")] = marks;
    QJsonArray markGauges;
    for (const MarkGauge &gauge : project.markGauges)
        markGauges.append(QJsonArray{gauge.a, gauge.b});
    if (!markGauges.isEmpty())
        root[QStringLiteral("markLengths")] = markGauges;

    if (!project.volumes.isEmpty()) {
        const VolumeSettings &s = project.volumes.settings;
        QJsonObject volumes;
        if (project.volumes.reference.record.isValid())
            volumes[QStringLiteral("reference")] = scanEntry(base, project.volumes.reference);
        QJsonArray scans;
        for (const VolumeScan &scan : project.volumes.scans)
            scans.append(scanEntry(base, scan));
        volumes[QStringLiteral("scans")] = scans;
        volumes[QStringLiteral("subsetRadius")] = s.subsetRadius;
        volumes[QStringLiteral("step")] = s.step;
        volumes[QStringLiteral("leastCorrelation")] = s.leastCorrelation;
        volumes[QStringLiteral("secondPass")] = s.secondPass;
        volumes[QStringLiteral("throughScans")] = s.throughScans;
        volumes[QStringLiteral("leaveOutChanged")] = s.leaveOutChanged;
        volumes[QStringLiteral("ownSide")] = s.ownSide;
        volumes[QStringLiteral("strain")] = s.strain;
        volumes[QStringLiteral("strainRadius")] = s.strainRadius;
        volumes[QStringLiteral("strainMeasure")] = s.strainMeasure == StrainMeasure::GreenLagrange
                                                       ? QStringLiteral("green_lagrange") : QStringLiteral("cauchy");
        if (s.box.isValid()) {
            volumes[QStringLiteral("box")] = QJsonArray{s.box.from[0], s.box.from[1], s.box.from[2],
                                                        s.box.to[0], s.box.to[1], s.box.to[2]};
        }
        QJsonArray ground;
        for (const VolumeBox &b : s.ground)
            ground.append(QJsonArray{b.from[0], b.from[1], b.from[2], b.to[0], b.to[1], b.to[2]});
        if (!ground.isEmpty())
            volumes[QStringLiteral("stillGround")] = ground;
        if (const VolumeMaterial &m = s.material; m.isChosen()) {
            QJsonObject material{{QStringLiteral("grayValues"), QJsonArray{m.least, m.most}}, {QStringLiteral("gaps"), m.pores}};
            if (m.rule == VolumeMaterial::Rule::File) {
                material[QStringLiteral("file")] = scanEntry(base, {m.file, {}, {}});
                if (m.mark != 0)
                    material[QStringLiteral("mark")] = m.mark;
            }
            volumes[QStringLiteral("specimen")] = material;
        }
        if (project.volumes.voxelMm > 0)
            volumes[QStringLiteral("voxelMm")] = project.volumes.voxelMm;
        QJsonArray landmarks;
        for (const VolumeLandmark &mark : project.volumes.landmarks)
            landmarks.append(QJsonObject{{QStringLiteral("name"), mark.name}, {QStringLiteral("at"), QJsonArray{mark.at[0], mark.at[1], mark.at[2]}}});
        if (!landmarks.isEmpty())
            volumes[QStringLiteral("landmarks")] = landmarks;
        root[QStringLiteral("volumes")] = volumes;
    }

    if (const RadiographSession &session = project.radiographs; !session.isEmpty()) {
        const auto stored = [&](const QString &path) { return storedPath(base, QFileInfo(path).absoluteFilePath()); };
        QJsonObject radiographs{{QStringLiteral("heights"), session.settings.one.heights},
                                {QStringLiteral("piece"), QJsonArray{session.settings.one.from, session.settings.one.to}},
                                {QStringLiteral("voxelUm"), session.settings.voxelUm}};
        if (session.scan.isValid())
            radiographs[QStringLiteral("scan")] = scanEntry(base, {session.scan, {}, {}});
        if (!session.own.isEmpty())
            radiographs[QStringLiteral("own")] = stored(session.own);
        QJsonArray visits;
        for (const RadiographPair &visit : session.visits) {
            QJsonArray pictures;
            for (const RadiographPlace &place : visit.places)
                pictures.append(QJsonObject{{QStringLiteral("file"), stored(place.path)}, {QStringLiteral("picture"), place.picture},
                                            {QStringLiteral("angle"), place.angle}, {QStringLiteral("taken"), place.taken.toString(Qt::ISODateWithMs)}});
            QJsonObject entry{{QStringLiteral("pictures"), pictures}};
            if (visit.seconds)
                entry[QStringLiteral("seconds")] = *visit.seconds;
            if (visit.newtons)
                entry[QStringLiteral("newtons")] = *visit.newtons;
            visits.append(entry);
        }
        radiographs[QStringLiteral("visits")] = visits;
        root[QStringLiteral("radiographs")] = radiographs;
    }

    root[QStringLiteral("extensometers")] = gaugesToJson(project.extensometers);

    if (project.probe.isValid())
        root[QStringLiteral("lineProbe")] = probeToJson(project.probe);

    // Beside the old one until it is whole: a full disk must not cost what was saved before.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return QObject::tr("Could not write %1: %2.").arg(name, file.errorString());
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit())
        return QObject::tr("Could not finish writing %1: %2.").arg(name, file.errorString());
    return QString();
}

ProjectLoad loadProject(const QString &path)
{
    ProjectLoad out;
    const QString name = QFileInfo(path).fileName();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        out.failure = QObject::tr("Could not open %1: %2.").arg(name, file.errorString());
        return out;
    }

    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        out.failure = QObject::tr("%1 is not a SurView project file.").arg(name);
        return out;
    }

    const QJsonObject root = document.object();
    if (root[QStringLiteral("format")].toString() != QString::fromLatin1(kMagic)) {
        out.failure = QObject::tr("%1 is not a SurView project file.").arg(name);
        return out;
    }
    if (root[QStringLiteral("version")].toInt() > kVersion) {
        out.failure = QObject::tr("%1 was written by a newer version of SurView "
                                  "and cannot be opened by this one.").arg(name);
        return out;
    }

    const QDir base(QFileInfo(path).absolutePath());

    // Empty for a file that is gone, which is reported.
    const auto found = [&](const QJsonValue &value) {
        const Resolved file = resolve(base, value.toObject());
        if (!file.exists)
            out.missing << file.path;
        else if (file.changed)
            out.changed << file.path;
        return file.exists ? file.path : QString();
    };
    const auto foundAll = [&](const QJsonValue &values) {
        QStringList paths;
        for (const QJsonValue &value : values.toArray()) {
            const QString path = found(value);
            if (!path.isEmpty())
                paths << path;
        }
        return paths;
    };
    if (root.contains(QStringLiteral("reference")))
        out.project.referencePath = found(root[QStringLiteral("reference")]);
    out.project.targetPaths = foundAll(root[QStringLiteral("targets")]);
    for (const QJsonValue &value : root[QStringLiteral("otherViews")].toArray()) {
        const QJsonObject entry = value.toObject();
        Project::View view;
        if (entry.contains(QStringLiteral("reference")))
            view.referencePath = found(entry[QStringLiteral("reference")]);
        view.targetPaths = foundAll(entry[QStringLiteral("targets")]);
        out.project.otherViews.append(view);
    }
    if (root.contains(QStringLiteral("carriedCamera"))) {
        const QJsonObject carried = root[QStringLiteral("carriedCamera")].toObject();
        out.project.carried = true;
        for (const QJsonValue &state : carried[QStringLiteral("states")].toArray())
            out.project.states.append(foundAll(state));
        if (carried.contains(QStringLiteral("board")))
            out.project.boardPath = found(carried[QStringLiteral("board")]);
        const QJsonArray lengths = carried[QStringLiteral("checkLengths")].toArray();
        out.project.checkLengthX = lengths.at(0).toDouble();
        out.project.checkLengthY = lengths.at(1).toDouble();
        for (const QJsonValue &value : carried[QStringLiteral("otherSides")].toArray()) {
            const QJsonObject entry = value.toObject();
            Project::Side side;
            side.referencePath = found(entry[QStringLiteral("reference")]);
            side.roi = regionFromJson(entry[QStringLiteral("region")].toObject());
            side.extensometers = gaugesFromJson(entry[QStringLiteral("extensometers")].toArray());
            side.probe = probeFromJson(entry[QStringLiteral("lineProbe")].toObject());
            side.landmarks = landmarksFromJson(entry[QStringLiteral("landmarks")].toArray());
            // Without its picture there is nothing the rest belongs to. That it is gone is reported.
            if (!side.referencePath.isEmpty())
                out.project.otherSides.append(side);
        }
    }
    if (root.contains(QStringLiteral("calibration")))
        out.project.calibrationPath = found(root[QStringLiteral("calibration")]);

    out.project.roi = regionFromJson(root[QStringLiteral("region")].toObject());

    out.project.settings =
        correlationSettingsFromJson(root[QStringLiteral("settings")].toObject());
    // ⚑ A file from before it existed was measured without, and must measure so again.
    if (!root[QStringLiteral("settings")].toObject().contains(QStringLiteral("leaveOutChanged")))
        out.project.settings.leaveOutChanged = false;
    if (!root[QStringLiteral("settings")].toObject().contains(QStringLiteral("followLight")))
        out.project.settings.followLight = false;
    out.project.referenceUpdate =
        referencePolicyFromJson(root[QStringLiteral("referenceUpdate")].toObject());

    const QJsonObject times = root[QStringLiteral("frameTimes")].toObject();
    FrameTimeSettings &frameTimes = out.project.frameTimes;
    for (const FrameTimeSourceChoice &choice : offeredFrameTimeSources()) {
        if (choice.key == times[QStringLiteral("source")].toString())
            frameTimes.source = choice.source;
    }
    frameTimes.pattern = times[QStringLiteral("pattern")].toString(frameTimes.pattern);
    frameTimes.framesPerSecond =
        times[QStringLiteral("framesPerSecond")].toDouble(frameTimes.framesPerSecond);
    frameTimes.secondsBetween =
        times[QStringLiteral("secondsBetween")].toDouble(frameTimes.secondsBetween);

    // Written without a zone, because it is whatever the camera's clock read.
    const QString loadedAt = times[QStringLiteral("loadedAt")].toString();
    const QDateTime loaded(QDate::fromString(loadedAt.left(10), QStringLiteral("yyyy-MM-dd")),
                           QTime::fromString(loadedAt.mid(11), QStringLiteral("HH:mm:ss")), QTimeZone::utc());
    if (loaded.date().isValid() && loaded.time().isValid()) {
        frameTimes.fromLoading = true;
        frameTimes.loadedAt = loaded.toSecsSinceEpoch();
    }

    const QJsonObject forces = root[QStringLiteral("frameForces")].toObject();
    FrameForceSettings &frameForces = out.project.frameForces;
    for (const FrameForceSourceChoice &choice : offeredFrameForceSources()) {
        if (choice.key == forces[QStringLiteral("source")].toString())
            frameForces.source = choice.source;
    }
    if (forces.contains(QStringLiteral("record"))) {
        const Resolved record = resolve(base, forces[QStringLiteral("record")].toObject());
        frameForces.recordPath = record.path;
        if (record.changed)
            out.recordChanged = record.path;
    }
    frameForces.recordTimeAtZero = forces[QStringLiteral("recordTimeAtZero")].toDouble();
    frameForces.massKg = forces[QStringLiteral("massKg")].toDouble();
    frameForces.massOnReference = forces[QStringLiteral("massOnReference")].toBool();
    const QJsonObject typed = forces[QStringLiteral("typed")].toObject();
    for (auto it = typed.begin(); it != typed.end(); ++it) {
        if (it.value().isDouble())
            frameForces.typed.insert(it.key(), it.value().toDouble());
    }

    out.project.landmarks = landmarksFromJson(root[QStringLiteral("landmarks")].toArray());
    out.project.markerSideMm = std::max(0.0, root[QStringLiteral("markerSideMm")].toDouble());
    const QJsonObject goal = root[QStringLiteral("measurementGoal")].toObject();
    out.project.goal = {goal[QStringLiteral("smallestMovementMm")].toDouble(), goal[QStringLiteral("subsetRadius")].toInt(),
                        goal[QStringLiteral("promisedNoisePx")].toDouble(), goal[QStringLiteral("plannedPxPerMm")].toDouble(),
                        goal[QStringLiteral("name")].toString()};
    for (const QJsonValue &value : root[QStringLiteral("marks")].toArray()) {
        const QJsonObject entry = value.toObject();
        Mark mark;
        mark.name = entry[QStringLiteral("name")].toString();
        const QString kind = entry[QStringLiteral("kind")].toString();
        mark.kind = kind == QLatin1String("code") ? Mark::Code : kind == QLatin1String("patch") ? Mark::Patch : Mark::Dot;
        mark.at = {entry[QStringLiteral("x")].toDouble(), entry[QStringLiteral("y")].toDouble()};
        mark.radius = entry[QStringLiteral("radius")].toDouble();
        mark.number = entry[QStringLiteral("number")].toInt();
        mark.still = entry[QStringLiteral("still")].toBool();
        out.project.marks.append(mark);
    }
    for (const QJsonValue &value : root[QStringLiteral("markLengths")].toArray())
        out.project.markGauges.append({value.toArray().at(0).toInt(-1), value.toArray().at(1).toInt(-1)});

    if (const QJsonObject volumes = root[QStringLiteral("volumes")].toObject(); !volumes.isEmpty()) {
        VolumeSession &session = out.project.volumes;
        if (volumes.contains(QStringLiteral("reference")))
            session.reference = readScan(base, volumes[QStringLiteral("reference")].toObject(), out.volumesAway);
        for (const QJsonValue &scan : volumes[QStringLiteral("scans")].toArray())
            session.scans << readScan(base, scan.toObject(), out.volumesAway);
        VolumeSettings &s = session.settings;
        s.subsetRadius = volumes[QStringLiteral("subsetRadius")].toInt(s.subsetRadius);
        s.step = volumes[QStringLiteral("step")].toInt(s.step);
        s.leastCorrelation = volumes[QStringLiteral("leastCorrelation")].toDouble(s.leastCorrelation);
        s.secondPass = volumes[QStringLiteral("secondPass")].toBool(s.secondPass);
        s.throughScans = volumes[QStringLiteral("throughScans")].toBool(s.throughScans);
        // measured with it when it was made
        s.leaveOutChanged = volumes[QStringLiteral("leaveOutChanged")].toBool(false);
        s.ownSide = volumes[QStringLiteral("ownSide")].toBool(false);
        s.strain = volumes[QStringLiteral("strain")].toBool(s.strain);
        s.strainRadius = volumes[QStringLiteral("strainRadius")].toDouble(s.strainRadius);
        s.strainMeasure = volumes[QStringLiteral("strainMeasure")].toString() == QLatin1String("cauchy")
                              ? StrainMeasure::Cauchy : StrainMeasure::GreenLagrange;
        const auto boxOf = [](const QJsonArray &six) {
            VolumeBox box;
            for (int d = 0; d < 3 && six.size() == 6; d++) {
                box.from[size_t(d)] = six.at(d).toInt();
                box.to[size_t(d)] = six.at(d + 3).toInt();
            }
            return box;
        };
        s.box = boxOf(volumes[QStringLiteral("box")].toArray());
        for (const QJsonValue &box : volumes[QStringLiteral("stillGround")].toArray())
            s.ground << boxOf(box.toArray());
        if (const QJsonObject material = volumes[QStringLiteral("specimen")].toObject(); !material.isEmpty()) {
            VolumeMaterial &m = s.material;
            const QJsonArray gray = material[QStringLiteral("grayValues")].toArray();
            m.rule = VolumeMaterial::Rule::GrayValues;
            m.least = gray.at(0).toDouble();
            m.most = gray.at(1).toDouble();
            m.pores = material[QStringLiteral("gaps")].toInt(m.pores);
            if (material.contains(QStringLiteral("file"))) {
                m.rule = VolumeMaterial::Rule::File;
                m.file = readScan(base, material[QStringLiteral("file")].toObject(), out.volumesAway).record;
                m.mark = material[QStringLiteral("mark")].toInt();
            }
        }
        session.voxelMm = std::max(0.0, volumes[QStringLiteral("voxelMm")].toDouble());
        for (const QJsonValue &value : volumes[QStringLiteral("landmarks")].toArray()) {
            const QJsonArray at = value.toObject()[QStringLiteral("at")].toArray();
            // off the volume where there are not three, so that the window refuses it by name
            session.landmarks << VolumeLandmark{value.toObject()[QStringLiteral("name")].toString(),
                                                {at.at(0).toDouble(-1), at.at(1).toDouble(-1), at.at(2).toDouble(-1)}};
        }
    }

    if (const QJsonObject radiographs = root[QStringLiteral("radiographs")].toObject(); !radiographs.isEmpty()) {
        RadiographSession &session = out.project.radiographs;
        const auto path = [&](const QJsonValue &value) {
            const QString stored = value.toString();
            const QString there = stored.isEmpty() || QDir::isAbsolutePath(stored) ? stored : QDir::cleanPath(base.absoluteFilePath(stored));
            // both pictures of a visit are mostly in one file, which is told once
            if (const QString name = QFileInfo(there).fileName(); !there.isEmpty() && !QFileInfo::exists(there) && !out.volumesAway.contains(name))
                out.volumesAway << name;
            return there;
        };
        if (radiographs.contains(QStringLiteral("scan")))
            session.scan = readScan(base, radiographs[QStringLiteral("scan")].toObject(), out.volumesAway).record;
        session.own = path(radiographs[QStringLiteral("own")]);
        session.settings.one.heights = radiographs[QStringLiteral("heights")].toInt(session.settings.one.heights);
        const QJsonArray piece = radiographs[QStringLiteral("piece")].toArray();
        session.settings.one.from = std::max(0.0, piece.at(0).toDouble());
        session.settings.one.to = std::max(0.0, piece.at(1).toDouble());
        session.settings.voxelUm = std::max(0.0, radiographs[QStringLiteral("voxelUm")].toDouble());
        for (const QJsonValue &value : radiographs[QStringLiteral("visits")].toArray()) {
            const QJsonObject entry = value.toObject();
            const QJsonArray pictures = entry[QStringLiteral("pictures")].toArray();
            RadiographPair visit;
            for (int j = 0; j < 2; j++) {
                const QJsonObject one = pictures.at(j).toObject();
                visit.places[size_t(j)] = {path(one[QStringLiteral("file")]), std::max(0, one[QStringLiteral("picture")].toInt()),
                                           one[QStringLiteral("angle")].toDouble(),
                                           QDateTime::fromString(one[QStringLiteral("taken")].toString(), Qt::ISODateWithMs)};
            }
            if (entry.contains(QStringLiteral("seconds")))
                visit.seconds = entry[QStringLiteral("seconds")].toDouble();
            if (entry.contains(QStringLiteral("newtons")))
                visit.newtons = entry[QStringLiteral("newtons")].toDouble();
            session.visits << visit;
        }
    }

    out.project.extensometers = gaugesFromJson(root[QStringLiteral("extensometers")].toArray());
    out.project.probe = probeFromJson(root[QStringLiteral("lineProbe")].toObject());

    return out;
}
