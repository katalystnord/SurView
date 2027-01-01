// Saving what a session was, and getting it back.
//
// WHY THIS EXISTS. New, Open and Save Project have been on the File menu since
// the first window and did nothing but report themselves unimplemented. That is
// honest and it is still a promise the application makes and does not keep, and
// it is the most conspicuous gap against every other DIC GUI: pyALDIC saves a
// whole session to one file.
//
// ⚑ A project stores WHERE the images are, never the images. Embedding them
// would make the file enormous and, worse, would let it drift from the pictures
// on disk without saying so. Storing paths creates the opposite risk, which is
// the one this file is mostly about: the images can move, or change, between
// saving and opening. So each is recorded with the SHA-256 it had, and a
// project that opens against different pixels says so rather than measuring
// them quietly.
//
// NEGATIVE CHECK (2026-09-01): five breaks. Four went red on the case named for
// them: storing absolute paths, omitting the hash, dropping a missing image
// silently, and failing to restore the strain measure.
//
// ⚑ The fifth stayed green and found a gap. Removing the format check entirely
// changed nothing, because the only "not a project" case used a plain text
// file, which the JSON parser rejects first -- so the check that says the file
// is OURS was never exercised, and any .json from any other tool would have
// opened as an empty session with default settings. A valid-JSON case was added
// and the break then reddened it.

#include "core/Project.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "roi_helpers.h"

#include <QTest>

#ifndef Q_OS_WIN
#include <csignal>
#include <sys/resource.h>
#endif

namespace
{

QString writeImage(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    file.open(QIODevice::WriteOnly);
    file.write(contents);
    return path;
}

Project sampleProject(const QString &dir)
{
    Project project;
    project.referencePath = writeImage(dir + QStringLiteral("/ref.tif"), "reference");
    project.targetPaths << writeImage(dir + QStringLiteral("/t_00.tif"), "one")
                        << writeImage(dir + QStringLiteral("/t_01.tif"), "two");

    project.roi.origin = RegionOfInterest::Drawn;
    setOutline(project.roi, {QPoint(10, 20), QPoint(90, 20), QPoint(90, 80), QPoint(10, 80)});

    project.settings.solver = CorrelationSettings::ICLM;
    project.settings.shapeOrder = 2;
    project.settings.subsetRadius = 21;
    project.settings.gridStep = 7;
    project.settings.maxIterations = 25;
    project.settings.convergence = 0.0005;
    project.settings.strainEnabled = true;
    project.settings.strainRadius = 33.0;
    project.settings.strainMinPoints = 8;
    project.settings.strainMeasure = StrainMeasure::GreenLagrange;
    // Separate sessions with a tilted camera: both off by default.
    project.settings.separateSessions = true;
    project.settings.perspective = true;
    project.settings.tiltAutomatic = false;
    project.settings.leaveOutChanged = false;
    project.settings.followLight = false;

    // Deliberately every field different from its default, so a field the
    // writer forgot cannot pass by coming back as the default it never left.
    project.settings.recovery.enabled = false;
    project.settings.recovery.retryBelowZncc = 0.55;
    project.settings.recovery.reliableZncc = 0.85;
    project.settings.recovery.maxRounds = 6;

    // Every one of the four, the unused ones included: switching the source back
    // and forth must not cost what was typed.
    project.frameForces.source = FrameForceSource::RecordByTime;
    project.frameForces.recordPath =
        QStringLiteral(SURVIEW_TEST_FIXTURES "/mattersense_record/manifest.msrec");
    project.frameForces.recordTimeAtZero = -12.75;
    project.frameForces.typed = {{QStringLiteral("aa"), -3.5}, {QStringLiteral("bb"), 0.0}};
    project.frameTimes.source = FrameTimeSource::FrameInterval;
    project.frameTimes.pattern = QStringLiteral("cam_{ms}ms");
    project.frameTimes.framesPerSecond = 0.125;
    project.frameTimes.secondsBetween = 1800.5;
    project.frameTimes.fromLoading = true;
    // 2026-03-29 02:30:00, which does not exist where this test stands (kInStockholm)
    project.frameTimes.loadedAt = 1774751400;
    project.frameForces.massKg = 12.375;
    project.frameForces.massOnReference = true;

    // Gauges are part of the session: a user who placed three of them on a
    // specimen and reopened the file to find them gone has lost work that took
    // careful clicking to produce.
    Extensometer gauge;
    gauge.name = QStringLiteral("E1");
    gauge.ax = 40.0;
    gauge.ay = 60.5;
    gauge.bx = 160.0;
    gauge.by = 61.5;
    project.extensometers.append(gauge);

    // The line probe too, for the same reason. Lopsided in all four numbers.
    project.probe.name = QStringLiteral("P");
    project.probe.ax = 12.5;
    project.probe.ay = 80.0;
    project.probe.bx = 190.0;
    project.probe.by = 33.25;

    // A hole, because a region that reopened without one would measure across
    // exactly the place the user went to the trouble of excluding.
    addCut(project.roi, {QPoint(40, 40), QPoint(60, 40), QPoint(60, 60), QPoint(40, 60)});
    // And one of each other kind, both signs, the box corners stored last-first
    // and lopsided, so a file that lost a kind, a sign or the corners' order
    // reads back as a different region.
    RegionShape ellipse;
    ellipse.kind = RegionShape::Ellipse;
    ellipse.role = RegionShape::Cut;
    ellipse.points = {QPoint(85, 70), QPoint(66, 51)};
    project.roi.shapes.append(ellipse);
    // Ground between them, lopsided, so a file that read it back as an
    // addition or a cut would change the region measured as well.
    RegionShape stationary;
    stationary.role = RegionShape::Ground;
    stationary.points = {QPoint(150, 5), QPoint(190, 9), QPoint(187, 40)};
    project.roi.shapes.append(stationary);
    RegionShape island;
    island.kind = RegionShape::Rectangle;
    island.points = {QPoint(48, 52), QPoint(45, 43)};
    project.roi.shapes.append(island);
    // A known length with its second end first in both axes, so a file that
    // swapped the ends or the axes reads back as a different one.
    project.roi.knownLength.marked = true;
    project.roi.knownLength.a = QPoint(171, 12);
    project.roi.knownLength.b = QPoint(23, 88);
    project.roi.knownLength.millimeters = 12.625;
    project.markerSideMm = 12.625;
    project.goal = {0.005, 21, 0.0042, 37.5, QStringLiteral("plate.json")};
    project.marks = {{QStringLiteral("M1"), Mark::Dot, {10.25, 20.5}, 6.75, 0, true},
                     {QStringLiteral("C7"), Mark::Code, {30.5, 21.5}, 12.5, 7, false},
                     {QStringLiteral("left island"), Mark::Patch, {50, 22}, 18, 0, false}};
    project.markGauges = {{2, 1}};
    VolumeRecord scan;
    scan.files = {dir + QStringLiteral("/ct/a1.tif"), dir + QStringLiteral("/ct/a2.tif")};
    scan.sha256 = QStringLiteral("abc");
    scan.name = QStringLiteral("a1.tif to a2.tif");
    scan.x = 40;
    scan.y = 50;
    scan.z = 2;
    scan.valueType = QStringLiteral("16-bit");
    scan.least = 3;
    scan.most = 900;
    scan.voxelMm = 0.004;
    scan.voxelShape = {1, 1, 2.5};
    project.volumes.reference = {scan, {}, 0.0};
    scan.name = QStringLiteral("later");
    project.volumes.scans = {{scan, 86400.0, 19.5}, {scan, {}, {}}};
    project.volumes.settings.subsetRadius = 9;
    project.volumes.settings.step = 11;
    project.volumes.settings.leastCorrelation = 0.65;
    project.volumes.settings.secondPass = false;
    project.volumes.settings.throughScans = false;
    project.volumes.settings.leaveOutChanged = false;
    project.volumes.settings.ownSide = false;
    project.volumes.settings.strain = false;
    project.volumes.settings.strainRadius = 33;
    project.volumes.settings.strainMeasure = StrainMeasure::Cauchy;
    project.volumes.settings.box = {{1, 2, 3}, {4, 5, 6}};
    project.volumes.voxelMm = 0.0041;
    project.volumes.landmarks = {{QStringLiteral("pin"), {3.25, 41, 1}}, {QStringLiteral("notch"), {7, 8.5, 0}}};
    project.radiographs.scan = scan;
    project.radiographs.own = QStringLiteral("/scans/own.txrm");
    project.radiographs.settings.one = {13, 40, 210};
    project.radiographs.settings.voxelUm = 4.125;
    const QDateTime taken(QDate(2026, 11, 3), QTime(9, 41, 7, 250));
    project.radiographs.visits = {{{RadiographPlace{QStringLiteral("/scans/a.txrm"), 3, 20.25, taken}, RadiographPlace{QStringLiteral("/scans/b.xrm"), 0, -70.5, taken.addSecs(60)}}, 86400.5, 19.5},
                                  {{RadiographPlace{QStringLiteral("/scans/c.txrm"), 0, 1, {}}, RadiographPlace{QStringLiteral("/scans/c.txrm"), 1, 91, {}}}, {}, {}}};
    project.landmarks = {{QStringLiteral("left hole"), 31.25, 118.5},
                         {QStringLiteral("corner"), 170.0, 4.0}};

    project.referenceUpdate.enabled = true;
    project.referenceUpdate.znccThreshold = 0.85;
    project.referenceUpdate.percentile = 0.8;
    return project;
}


// Removes every recorded sha256 from a project document, in place, and says
// whether it found any. Written as a walk rather than a fixed path so it does
// not have to know where the entries live.
bool stripHashes(QJsonObject &object);

bool stripHashesIn(QJsonValueRef value)
{
    if (value.isObject()) {
        QJsonObject child = value.toObject();
        const bool found = stripHashes(child);
        value = child;
        return found;
    }
    if (value.isArray()) {
        QJsonArray array = value.toArray();
        bool found = false;
        for (int i = 0; i < array.size(); i++) {
            QJsonValueRef item = array[i];
            found = stripHashesIn(item) || found;
        }
        value = array;
        return found;
    }
    return false;
}

bool stripHashes(QJsonObject &object)
{
    bool found = false;
    const QStringList keys = object.keys();
    for (const QString &key : keys) {
        if (key == QStringLiteral("sha256")) {
            object.remove(key);
            found = true;
            continue;
        }
        QJsonValueRef value = object[key];
        found = stripHashesIn(value) || found;
    }
    return found;
}

}  // namespace

[[maybe_unused]] const bool kInStockholm = qputenv("TZ", "Europe/Stockholm");

class TestProject : public QObject
{
    Q_OBJECT

private slots:
    void two_cameras_put_back_by_ground_are_refused_by_an_older_surview();
    void a_project_with_still_ground_in_its_scans_is_refused_by_an_older_surview();
    void everything_a_session_was_comes_back_when_it_is_opened();
    void the_file_says_what_wrote_it();
    void images_beside_the_project_are_stored_relative_to_it();
    void a_project_moved_with_its_images_still_opens();
    void an_image_that_has_gone_missing_is_named_not_dropped();
    void an_image_that_changed_since_it_was_saved_is_reported();
    void something_that_is_not_a_project_is_refused_with_a_reason();
    void a_path_that_cannot_be_written_is_reported_as_a_reason();
    void a_hole_of_three_corners_survives_the_round_trip();
    void a_project_written_before_shapes_opens_as_the_same_region();
    void an_entry_with_no_recorded_hash_is_not_reported_as_changed();
    void ground_is_kept_from_a_surview_that_would_measure_it();
    void a_known_length_is_kept_from_a_surview_that_would_ignore_it();
    void a_tilted_camera_is_kept_from_a_surview_that_would_fit_a_similarity();
    void a_project_from_before_changed_patterns_were_left_out_measures_as_it_did();
    void a_project_from_before_the_light_was_followed_measures_as_it_did();
    void a_project_from_before_tilts_were_looked_for_measures_as_it_did();

#ifndef Q_OS_WIN
    // As on a full disk: no file may grow beyond a few bytes. Red with the file written in place, as it was until
    // 2026-12-27: what was left was no project at all.
    void a_save_that_fails_leaves_the_project_that_was_there()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("test.svproj");
        Project project;
        project.settings.subsetRadius = 21;
        QCOMPARE(saveProject(path, project), QString());
        rlimit before;
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);
        rlimit little = before;
        little.rlim_cur = 100;
        const auto handler = std::signal(SIGXFSZ, SIG_IGN);
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &little), 0);
        project.settings.subsetRadius = 33;
        const QString why = saveProject(path, project);
        const bool restored = setrlimit(RLIMIT_FSIZE, &before) == 0;
        std::signal(SIGXFSZ, handler);
        QVERIFY(restored);
        QVERIFY(!why.isEmpty());
        const ProjectLoad kept = loadProject(path);
        QVERIFY2(kept.ok(), qPrintable(kept.failure));
        QCOMPARE(kept.project.settings.subsetRadius, 21);
    }
#endif
};

void TestProject::everything_a_session_was_comes_back_when_it_is_opened()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project saved = sampleProject(dir.path());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));

    QVERIFY2(saveProject(path, saved).isEmpty(), "saving reported a failure");

    ProjectLoad loaded = loadProject(path);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));

    QCOMPARE(QFileInfo(loaded.project.referencePath).canonicalFilePath(),
             QFileInfo(saved.referencePath).canonicalFilePath());
    QCOMPARE(loaded.project.targetPaths.size(), 2);
    // Every shape, in order, kind and sign and corners alike.
    QCOMPARE(loaded.project.roi.shapes.size(), saved.roi.shapes.size());
    for (int i = 0; i < saved.roi.shapes.size(); i++)
        QVERIFY2(loaded.project.roi.shapes.at(i) == saved.roi.shapes.at(i),
                 qPrintable(QStringLiteral("shape %1 came back as %2, saved as %3")
                                .arg(i + 1)
                                .arg(loaded.project.roi.shapes.at(i).describe(),
                                     saved.roi.shapes.at(i).describe())));
    QCOMPARE(loaded.project.roi.origin, saved.roi.origin);
    QVERIFY2(loaded.project.roi.knownLength == saved.roi.knownLength,
             qPrintable(loaded.project.roi.knownLength.describe()));

    // Every setting, not a subset: a project that restores the region but
    // silently resets the solver measures something different from what was
    // saved while looking as though it did not.
    QCOMPARE(loaded.project.settings.solver, saved.settings.solver);
    QCOMPARE(loaded.project.settings.shapeOrder, saved.settings.shapeOrder);
    QCOMPARE(loaded.project.settings.subsetRadius, saved.settings.subsetRadius);
    QCOMPARE(loaded.project.settings.gridStep, saved.settings.gridStep);
    QCOMPARE(loaded.project.settings.maxIterations, saved.settings.maxIterations);
    QCOMPARE(loaded.project.settings.convergence, saved.settings.convergence);
    QCOMPARE(loaded.project.settings.separateSessions, saved.settings.separateSessions);
    QCOMPARE(loaded.project.settings.perspective, saved.settings.perspective);
    QVERIFY(!loaded.project.settings.tiltAutomatic);
    QCOMPARE(loaded.project.settings.strainEnabled, saved.settings.strainEnabled);
    QCOMPARE(loaded.project.settings.strainRadius, saved.settings.strainRadius);
    QCOMPARE(loaded.project.settings.strainMinPoints, saved.settings.strainMinPoints);
    QCOMPARE(int(loaded.project.settings.strainMeasure),
             int(saved.settings.strainMeasure));

    QCOMPARE(int(loaded.project.frameForces.source), int(saved.frameForces.source));
    QCOMPARE(QFileInfo(loaded.project.frameForces.recordPath).canonicalFilePath(),
             QFileInfo(saved.frameForces.recordPath).canonicalFilePath());
    QCOMPARE(loaded.project.frameForces.recordTimeAtZero, -12.75);
    QCOMPARE(loaded.project.frameForces.typed, saved.frameForces.typed);
    QVERIFY(loaded.recordChanged.isEmpty());
    QCOMPARE(loaded.project.landmarks.size(), 2);
    QCOMPARE(loaded.project.markerSideMm, 12.625);
    QCOMPARE(loaded.project.goal.smallestMovementMm, 0.005);
    QCOMPARE(loaded.project.goal.subsetRadius, 21);
    QCOMPARE(loaded.project.goal.promisedNoisePx, 0.0042);
    QCOMPARE(loaded.project.goal.plannedPxPerMm, 37.5);
    QCOMPARE(loaded.project.goal.name, QStringLiteral("plate.json"));
    QCOMPARE(loaded.project.marks.size(), 3);
    for (int i = 0; i < 3; i++) {
        QCOMPARE(loaded.project.marks.at(i).name, saved.marks.at(i).name);
        QCOMPARE(loaded.project.marks.at(i).kind, saved.marks.at(i).kind);
        QCOMPARE(loaded.project.marks.at(i).at, saved.marks.at(i).at);
        QCOMPARE(loaded.project.marks.at(i).radius, saved.marks.at(i).radius);
        QCOMPARE(loaded.project.marks.at(i).number, saved.marks.at(i).number);
        QCOMPARE(loaded.project.marks.at(i).still, saved.marks.at(i).still);
    }
    QCOMPARE(loaded.project.markGauges.size(), 1);
    QCOMPARE(loaded.project.markGauges.first().a, 2);
    QCOMPARE(loaded.project.markGauges.first().b, 1);
    const VolumeSession &volumes = loaded.project.volumes, &were = saved.volumes;
    QCOMPARE(volumes.scans.size(), 2);
    for (const auto &[now, was] : {std::pair{&volumes.reference, &were.reference}, {&volumes.scans.at(0), &were.scans.at(0)},
                                   {&volumes.scans.at(1), &were.scans.at(1)}}) {
        QCOMPARE(now->record.files, was->record.files);
        QCOMPARE(now->record.name, was->record.name);
        QCOMPARE(now->record.sha256, was->record.sha256);
        QVERIFY(now->record.x == 40 && now->record.y == 50 && now->record.z == 2);
        QCOMPARE(now->record.valueType, was->record.valueType);
        QVERIFY(now->record.least == 3 && now->record.most == 900);
        QCOMPARE(now->record.voxelMm, 0.004);
        QCOMPARE(now->record.voxelShape, was->record.voxelShape);
        // no time and time zero are two things
        QCOMPARE(now->seconds, was->seconds);
        QCOMPARE(now->newtons, was->newtons);
    }
    QCOMPARE(volumes.settings.subsetRadius, 9);
    QCOMPARE(volumes.settings.step, 11);
    QCOMPARE(volumes.settings.leastCorrelation, 0.65);
    QVERIFY(!volumes.settings.secondPass && !volumes.settings.throughScans && !volumes.settings.strain && !volumes.settings.leaveOutChanged && !volumes.settings.ownSide);
    QCOMPARE(volumes.settings.strainRadius, 33.0);
    QVERIFY(volumes.settings.strainMeasure == StrainMeasure::Cauchy);
    QVERIFY(volumes.settings.box == were.settings.box);
    QCOMPARE(volumes.voxelMm, 0.0041);
    QCOMPARE(volumes.landmarks.size(), 2);
    const RadiographSession &shots = loaded.project.radiographs, &before = saved.radiographs;
    // "/scans" has a drive's letter in front of it on Windows
    const auto whole = [](const QString &path) { return QFileInfo(path).absoluteFilePath(); };
    QCOMPARE(shots.scan.sha256, before.scan.sha256);
    QCOMPARE(shots.scan.files.size(), before.scan.files.size());
    for (int i = 0; i < shots.scan.files.size(); i++)
        QCOMPARE(shots.scan.files.at(i), whole(before.scan.files.at(i)));
    QCOMPARE(shots.own, whole(before.own));
    QVERIFY(shots.settings.one.heights == 13 && shots.settings.one.from == 40 && shots.settings.one.to == 210 && shots.settings.voxelUm == 4.125);
    QCOMPARE(shots.visits.size(), 2);
    for (int i = 0; i < 2; i++) {
        QVERIFY(shots.visits[i].seconds == before.visits[i].seconds && shots.visits[i].newtons == before.visits[i].newtons);
        for (size_t j = 0; j < 2; j++) {
            const RadiographPlace &a = shots.visits[i].places[j], &b = before.visits[i].places[j];
            QVERIFY(a.path == whole(b.path) && a.picture == b.picture && a.angle == b.angle && a.taken == b.taken);
        }
    }
    for (int i = 0; i < 2; i++) {
        QCOMPARE(volumes.landmarks.at(i).name, were.landmarks.at(i).name);
        QCOMPARE(volumes.landmarks.at(i).at, were.landmarks.at(i).at);
    }
    // the files are not there, which costs none of what was typed
    QCOMPARE(loaded.volumesAway.size(), 8);
    for (int i = 0; i < 2; i++) {
        QCOMPARE(loaded.project.landmarks.at(i).name, saved.landmarks.at(i).name);
        QCOMPARE(loaded.project.landmarks.at(i).x, saved.landmarks.at(i).x);
        QCOMPARE(loaded.project.landmarks.at(i).y, saved.landmarks.at(i).y);
    }
    QCOMPARE(int(loaded.project.frameTimes.source), int(saved.frameTimes.source));
    QCOMPARE(loaded.project.frameTimes.pattern, saved.frameTimes.pattern);
    QCOMPARE(loaded.project.frameTimes.framesPerSecond, saved.frameTimes.framesPerSecond);
    QCOMPARE(loaded.project.frameTimes.secondsBetween, saved.frameTimes.secondsBetween);
    QVERIFY(loaded.project.frameTimes.fromLoading);
    QCOMPARE(loaded.project.frameTimes.loadedAt, saved.frameTimes.loadedAt);
    QCOMPARE(loaded.project.frameForces.massKg, 12.375);
    QVERIFY(loaded.project.frameForces.massOnReference);

    QCOMPARE(loaded.project.extensometers.size(), saved.extensometers.size());
    QVERIFY(!loaded.project.extensometers.isEmpty());
    QCOMPARE(loaded.project.extensometers.first().name,
             saved.extensometers.first().name);
    QCOMPARE(loaded.project.extensometers.first().ax,
             saved.extensometers.first().ax);
    QCOMPARE(loaded.project.extensometers.first().ay,
             saved.extensometers.first().ay);
    QCOMPARE(loaded.project.extensometers.first().bx,
             saved.extensometers.first().bx);
    QCOMPARE(loaded.project.extensometers.first().by,
             saved.extensometers.first().by);

    QVERIFY2(loaded.project.probe.isValid(), "the line probe did not come back");
    QCOMPARE(loaded.project.probe.name, saved.probe.name);
    QCOMPARE(loaded.project.probe.ax, saved.probe.ax);
    QCOMPARE(loaded.project.probe.ay, saved.probe.ay);
    QCOMPARE(loaded.project.probe.bx, saved.probe.bx);
    QCOMPARE(loaded.project.probe.by, saved.probe.by);

    QVERIFY(loaded.project.roi.hasCuts());

    QCOMPARE(loaded.project.settings.recovery.enabled,
             saved.settings.recovery.enabled);
    QCOMPARE(loaded.project.settings.recovery.retryBelowZncc,
             saved.settings.recovery.retryBelowZncc);
    QCOMPARE(loaded.project.settings.recovery.reliableZncc,
             saved.settings.recovery.reliableZncc);
    QCOMPARE(loaded.project.settings.recovery.maxRounds,
             saved.settings.recovery.maxRounds);

    QCOMPARE(loaded.project.referenceUpdate.enabled, saved.referenceUpdate.enabled);
    QCOMPARE(loaded.project.referenceUpdate.znccThreshold,
             saved.referenceUpdate.znccThreshold);
    QCOMPARE(loaded.project.referenceUpdate.percentile,
             saved.referenceUpdate.percentile);
}

void TestProject::the_file_says_what_wrote_it()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(saveProject(path, sampleProject(dir.path())).isEmpty());

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(file.readAll());

    // A file with no version is a file nothing can ever safely change.
    QVERIFY2(text.contains(QStringLiteral("SurView")), qPrintable(text.left(400)));
    QVERIFY2(text.contains(QStringLiteral("version")), qPrintable(text.left(400)));
}

void TestProject::images_beside_the_project_are_stored_relative_to_it()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(saveProject(path, sampleProject(dir.path())).isEmpty());

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(file.readAll());

    // So a folder holding the project and its images can be copied to another
    // machine, or another user's home, and still open. An absolute path would
    // make the file work only where it was written.
    QVERIFY2(!text.contains(dir.path()),
             "the project stored absolute paths and cannot be moved");
    QVERIFY2(text.contains(QStringLiteral("ref.tif")), qPrintable(text.left(400)));
}

void TestProject::a_project_moved_with_its_images_still_opens()
{
    QTemporaryDir from;
    QTemporaryDir to;
    QVERIFY(from.isValid() && to.isValid());

    const Project saved = sampleProject(from.path());
    QVERIFY(saveProject(from.filePath(QStringLiteral("s.svproj")), saved).isEmpty());

    // Move the lot, as copying a results folder to a colleague would.
    for (const QString &name : {QStringLiteral("s.svproj"), QStringLiteral("ref.tif"),
                                QStringLiteral("t_00.tif"), QStringLiteral("t_01.tif")}) {
        QVERIFY(QFile::copy(from.filePath(name), to.filePath(name)));
    }

    const ProjectLoad loaded = loadProject(to.filePath(QStringLiteral("s.svproj")));
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QVERIFY2(loaded.missing.isEmpty(), qPrintable(loaded.missing.join(QLatin1Char(' '))));
    QVERIFY2(loaded.project.referencePath.startsWith(to.path()),
             qPrintable(loaded.project.referencePath));
}

void TestProject::an_image_that_has_gone_missing_is_named_not_dropped()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project saved = sampleProject(dir.path());
    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(saveProject(path, saved).isEmpty());

    QVERIFY(QFile::remove(dir.filePath(QStringLiteral("t_01.tif"))));

    const ProjectLoad loaded = loadProject(path);
    // Opened, not refused: one missing frame out of two should not cost the
    // session. But named, because a sequence quietly one frame shorter than it
    // was is a different measurement wearing the same name.
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QCOMPARE(loaded.missing.size(), 1);
    QVERIFY2(loaded.missing.first().contains(QStringLiteral("t_01.tif")),
             qPrintable(loaded.missing.first()));
    QCOMPARE(loaded.project.targetPaths.size(), 1);
}

void TestProject::an_image_that_changed_since_it_was_saved_is_reported()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project saved = sampleProject(dir.path());
    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(saveProject(path, saved).isEmpty());

    // Same name, different pixels. This is the case that makes storing paths
    // rather than images safe to do at all: without the hash, the session comes
    // back looking identical and measures something else.
    writeImage(dir.filePath(QStringLiteral("t_00.tif")), "something else entirely");

    const ProjectLoad loaded = loadProject(path);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QCOMPARE(loaded.changed.size(), 1);
    QVERIFY2(loaded.changed.first().contains(QStringLiteral("t_00.tif")),
             qPrintable(loaded.changed.first()));

    // Still opened. The user is told, and decides.
    QCOMPARE(loaded.project.targetPaths.size(), 2);
}

void TestProject::something_that_is_not_a_project_is_refused_with_a_reason()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("notes.txt"));
    writeImage(path, "this is not a project file");

    const ProjectLoad loaded = loadProject(path);
    QVERIFY2(!loaded.failure.isEmpty(), "a text file was accepted as a project");
    QVERIFY2(loaded.failure.contains(QStringLiteral("notes.txt")),
             qPrintable(loaded.failure));

    const ProjectLoad missing = loadProject(dir.filePath(QStringLiteral("no.svproj")));
    QVERIFY2(!missing.failure.isEmpty(), "a file that does not exist was accepted");

    // ⚑ Valid JSON that is not ours. Found by negative check: the case above
    // uses a plain text file, which the JSON parser rejects before the format
    // check is ever reached, so removing that check left everything green. Any
    // .json at all would have opened as an empty session with default settings
    // and no sign that it was not a project.
    const QString json = dir.filePath(QStringLiteral("elsewhere.json"));
    // No version field, deliberately: with one, the newer-version guard would
    // reject it first and the format check would still go unexercised. That is
    // exactly how the first attempt at this case passed for the wrong reason.
    writeImage(json, "{\"some\": \"other tool's file\"}");
    const ProjectLoad wrong = loadProject(json);
    QVERIFY2(!wrong.failure.isEmpty(),
             "a JSON file from another tool was accepted as a project");
    QVERIFY2(wrong.failure.contains(QStringLiteral("elsewhere.json")),
             qPrintable(wrong.failure));
}

void TestProject::a_path_that_cannot_be_written_is_reported_as_a_reason()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString reason =
        saveProject(dir.filePath(QStringLiteral("no/such/place/s.svproj")),
                    sampleProject(dir.path()));
    QVERIFY2(!reason.isEmpty(), "a failed save reported success");
    QVERIFY2(reason.contains(QStringLiteral("s.svproj")), qPrintable(reason));
}


void TestProject::a_hole_of_three_corners_survives_the_round_trip()
{
    // ⚑ Three corners is the SMALLEST ring that encloses anything, and the
    // boundary of the rule that drops the ones that do not. Every hole in
    // these cases is a rectangle, so "three or more" and "more than three"
    // are the same rule to them -- and under the stricter one a triangular
    // hole is silently dropped on the way in. The region then measures
    // straight across a hole the user drew round, and the points inside it
    // correlate background against itself and report that nothing moved.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Project saved = sampleProject(dir.path());
    saved.roi.shapes.resize(1);
    addCut(saved.roi, {QPoint(40, 40), QPoint(60, 40), QPoint(50, 60)});

    const QString path = dir.filePath(QStringLiteral("triangle.svproj"));
    QVERIFY2(saveProject(path, saved).isEmpty(), "saving reported a failure");

    const ProjectLoad loaded = loadProject(path);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QCOMPARE(loaded.project.roi.shapes.size(), 2);
    QVERIFY(loaded.project.roi.shapes.at(1).isCut());
    QCOMPARE(loaded.project.roi.shapes.at(1).points.size(), 3);
    QVERIFY(loaded.project.roi.shapes.at(1) == saved.roi.shapes.at(1));

    // And a ring that encloses nothing is still dropped, so the case is about
    // the boundary rather than about keeping everything.
    Project degenerate = sampleProject(dir.path());
    degenerate.roi.shapes.resize(1);
    addCut(degenerate.roi, {QPoint(40, 40), QPoint(60, 40)});
    const QString twoPath = dir.filePath(QStringLiteral("two.svproj"));
    QVERIFY(saveProject(twoPath, degenerate).isEmpty());
    QVERIFY2(!loadProject(twoPath).project.roi.hasCuts(),
             "a two-corner ring was carried in as a hole");
}

void TestProject::ground_is_kept_from_a_surview_that_would_measure_it()
{
    // ⚑ A SurView from before ground reads a shape that is not a cut as an
    // addition, so it would open a project with ground in it and measure the
    // bench. The version is raised so that it refuses the file instead, in
    // words. And a file from that SurView, version 2, still opens, its shapes
    // added and cut as they were.
    //
    // Negative checks (2026-10-15): the version left at 2, red here; ground
    // not written, red on the round trip (everything a session was) at shape 4.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(saveProject(path, sampleProject(dir.path())).isEmpty());
    QFile written(path);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(written.readAll()).object();
    QVERIFY2(root[QStringLiteral("version")].toInt() >= 3,
             "a SurView that knows no ground would open this file");

    const QString older = dir.filePath(QStringLiteral("older.svproj"));
    QFile file(older);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(R"({
        "format": "SurView DIC project",
        "version": 2,
        "region": {
            "shapes": [
                {"kind": "rectangle", "cut": false, "points": [[0, 0], [80, 50]]},
                {"kind": "ellipse", "cut": true, "points": [[20, 10], [40, 30]]}
            ],
            "origin": 0
        }
    })");
    file.close();
    const ProjectLoad loaded = loadProject(older);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QCOMPARE(loaded.project.roi.shapes.size(), 2);
    QCOMPARE(int(loaded.project.roi.shapes.at(0).role), int(RegionShape::Add));
    QCOMPARE(int(loaded.project.roi.shapes.at(1).role), int(RegionShape::Cut));
}

void TestProject::a_known_length_is_kept_from_a_surview_that_would_ignore_it()
{
    // Negative checks (2026-10-16): the version left at 3, red here; the known
    // length not written, and its ends swapped on the way in, each red on the
    // round trip (everything a session was).
    //
    // A SurView from before the known length opens a version 3 file and fits
    // the camera's scale on the specimen, measuring a different strain from
    // the one this project was set up to measure. The version is raised so it
    // refuses the file instead; a project with no known length reads back
    // with none.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(saveProject(path, sampleProject(dir.path())).isEmpty());
    QFile written(path);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(written.readAll()).object();
    QVERIFY2(root[QStringLiteral("version")].toInt() >= 4,
             "a SurView that knows no known length would open this file");

    Project plain = sampleProject(dir.path());
    plain.roi.knownLength = KnownLength();
    const QString plainPath = dir.filePath(QStringLiteral("plain.svproj"));
    QVERIFY(saveProject(plainPath, plain).isEmpty());
    QVERIFY(!loadProject(plainPath).project.roi.knownLength.marked);
}

void TestProject::a_tilted_camera_is_kept_from_a_surview_that_would_fit_a_similarity()
{
    // A SurView from before the perspective fit opens a version 4 file, ignores
    // the setting it does not know, and fits a similarity to a tilted camera:
    // a different measurement from the one this project was set up to make.
    // The version is raised so it refuses the file instead.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("tilted.svproj"));
    QVERIFY(saveProject(path, sampleProject(dir.path())).isEmpty());
    QFile written(path);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(written.readAll()).object();
    QVERIFY2(root[QStringLiteral("version")].toInt() >= 5,
             "a SurView that fits only a similarity would open this file");
}

void TestProject::two_cameras_put_back_by_ground_are_refused_by_an_older_surview()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("two.svproj"));
    Project project = sampleProject(dir.path());
    QVERIFY(project.roi.hasGround());
    const auto version = [&] {
        QFile file(path);
        return saveProject(path, project).isEmpty() && file.open(QIODevice::ReadOnly)
                   ? QJsonDocument::fromJson(file.readAll()).object()[QStringLiteral("version")].toInt() : -1;
    };
    QVERIFY(version() < 14);
    project.calibrationPath = project.referencePath;
    QCOMPARE(version(), 14);
    project.roi.shapes.removeIf([](const RegionShape &shape) { return shape.isGround(); });
    QVERIFY(version() < 14);
    // told by the speckle instead
    const KnownLength length = std::exchange(project.roi.knownLength, {});
    QVERIFY(length.isValid());
    project.settings.camerasTurned = true;
    QCOMPARE(version(), 16);
    QVERIFY(loadProject(path).project.settings.camerasTurned);
    // and how far apart they stand by a known length, which one from before would leave as calibrated
    project.roi.knownLength = length;
    QCOMPARE(version(), 18);
    project.settings.camerasTurned = false;
    QVERIFY(version() < 14);
    project.calibrationPath.clear();
    QVERIFY(version() < 14);
}

void TestProject::a_project_with_still_ground_in_its_scans_is_refused_by_an_older_surview()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("scans.svproj"));
    Project project = sampleProject(dir.path());
    project.volumes.settings.ground = {{{1, 2, 3}, {41, 42, 43}}, {{5, 6, 7}, {55, 56, 57}}};
    QVERIFY(saveProject(path, project).isEmpty());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(QJsonDocument::fromJson(file.readAll()).object()[QStringLiteral("version")].toInt(), 13);
    const VolumeSettings back = loadProject(path).project.volumes.settings;
    QCOMPARE(back.ground, project.volumes.settings.ground);
    QVERIFY(back.box == project.volumes.settings.box);

    // and one that measures each side of a crack by itself, which one from before that does not
    {
        Project apart = project;
        apart.volumes.settings.ownSide = true;
        const QString other = dir.filePath(QStringLiteral("apart.svproj"));
        QVERIFY(saveProject(other, apart).isEmpty());
        QFile saved(other);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QJsonObject now = QJsonDocument::fromJson(saved.readAll()).object();
        saved.close();
        QCOMPARE(now[QStringLiteral("version")].toInt(), 18);
        QVERIFY(loadProject(other).project.volumes.settings.ownSide);
        QJsonObject before = now[QStringLiteral("volumes")].toObject();
        before.remove(QStringLiteral("ownSide"));
        now[QStringLiteral("volumes")] = before;
        now[QStringLiteral("version")] = 17;
        QVERIFY(saved.open(QIODevice::WriteOnly));
        saved.write(QJsonDocument(now).toJson());
        saved.close();
        QVERIFY(!loadProject(other).project.volumes.settings.ownSide);
    }

    // and so is one measured without what changed inside; one from before that keeps it in
    project.volumes.settings.ground.clear();
    project.volumes.settings.leaveOutChanged = true;
    file.close();        // Windows replaces no file that is open
    QVERIFY(saveProject(path, project).isEmpty());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QCOMPARE(root[QStringLiteral("version")].toInt(), 13);
    QVERIFY(loadProject(path).project.volumes.settings.leaveOutChanged);
    QJsonObject volumes = root[QStringLiteral("volumes")].toObject();
    volumes.remove(QStringLiteral("leaveOutChanged"));
    root[QStringLiteral("volumes")] = volumes;
    root[QStringLiteral("version")] = 11;
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(root).toJson());
    file.close();
    QVERIFY(!loadProject(path).project.volumes.settings.leaveOutChanged);
}

void TestProject::a_project_from_before_changed_patterns_were_left_out_measures_as_it_did()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("worn.svproj"));
    Project project = sampleProject(dir.path());
    project.settings.leaveOutChanged = true;
    // with two cameras as with one, and no ground, which is newer still
    const RegionOfInterest region = project.roi;
    project.roi.shapes.removeIf([](const RegionShape &shape) { return shape.isGround(); });
    project.calibrationPath = dir.filePath(QStringLiteral("pair.json"));
    QVERIFY(saveProject(path, project).isEmpty());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QCOMPARE(root[QStringLiteral("version")].toInt(), 12);
    project.roi = region;
    project.otherViews.clear();
    project.calibrationPath.clear();
    QVERIFY(saveProject(path, project).isEmpty());
    QVERIFY(file.open(QIODevice::ReadOnly));
    root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    // A SurView that would keep the worn places in refuses the file.
    QCOMPARE(root[QStringLiteral("version")].toInt(), 12);
    QVERIFY(loadProject(path).project.settings.leaveOutChanged);

    QJsonObject settings = root[QStringLiteral("settings")].toObject();
    settings.remove(QStringLiteral("leaveOutChanged"));
    root[QStringLiteral("settings")] = settings;
    root[QStringLiteral("version")] = 5;
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(root).toJson());
    file.close();
    QVERIFY(!loadProject(path).project.settings.leaveOutChanged);
}

void TestProject::a_project_from_before_the_light_was_followed_measures_as_it_did()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("stained.svproj"));
    Project project = sampleProject(dir.path());
    project.settings.followLight = true;
    QVERIFY(saveProject(path, project).isEmpty());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    // A SurView that would not follow it refuses the file.
    QCOMPARE(root[QStringLiteral("version")].toInt(), 17);
    QVERIFY(loadProject(path).project.settings.followLight);

    QJsonObject settings = root[QStringLiteral("settings")].toObject();
    settings.remove(QStringLiteral("followLight"));
    root[QStringLiteral("settings")] = settings;
    root[QStringLiteral("version")] = 12;
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(root).toJson());
    file.close();
    QVERIFY(!loadProject(path).project.settings.followLight);
}

void TestProject::a_project_from_before_tilts_were_looked_for_measures_as_it_did()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("sessions.svproj"));
    Project project = sampleProject(dir.path());
    project.settings.perspective = false;
    project.settings.separateSessions = true;
    project.settings.tiltAutomatic = true;
    project.otherViews.clear();
    project.calibrationPath.clear();
    QVERIFY(project.roi.hasGround());
    const auto written = [&] {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()
                                              : QJsonObject();
    };
    // A SurView that would not look for the tilt refuses the file.
    QVERIFY(saveProject(path, project).isEmpty());
    QJsonObject root = written();
    QCOMPARE(root[QStringLiteral("version")].toInt(), 7);
    QVERIFY(loadProject(path).project.settings.tiltAutomatic);

    // And one that never had the setting did not look.
    QJsonObject settings = root[QStringLiteral("settings")].toObject();
    QVERIFY(settings.contains(QStringLiteral("tiltAutomatic")));
    settings.remove(QStringLiteral("tiltAutomatic"));
    root[QStringLiteral("settings")] = settings;
    root[QStringLiteral("version")] = 5;
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(root).toJson());
    file.close();
    QVERIFY(!loadProject(path).project.settings.tiltAutomatic);

    // Where it changes nothing, an older SurView may still open the file.
    project.settings.separateSessions = false;
    QVERIFY(saveProject(path, project).isEmpty());
    QCOMPARE(written()[QStringLiteral("version")].toInt(), 5);
}

void TestProject::a_project_written_before_shapes_opens_as_the_same_region()
{
    // ⚑ Every project saved before 2026-10-10 states its region as an outer
    // ring and holes. It must open as exactly that region -- "+ polygon, then a
    // cut polygon per hole" -- or a saved session would quietly measure
    // somewhere else. Written by hand in the old form, since nothing writes it
    // any more; a hole of two corners in it is dropped, as it always was.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("old.svproj"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(R"({
        "format": "SurView DIC project",
        "version": 1,
        "region": {
            "vertices": [[10, 20], [90, 20], [95, 80], [10, 70]],
            "origin": 1,
            "holes": [[[40, 40], [60, 40], [50, 55]], [[1, 1], [2, 2]]]
        }
    })");
    file.close();

    const ProjectLoad loaded = loadProject(path);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    const RegionOfInterest &roi = loaded.project.roi;
    QCOMPARE(roi.shapes.size(), 2);
    QCOMPARE(roi.shapes.at(0).kind, RegionShape::Polygon);
    QVERIFY(!roi.shapes.at(0).isCut());
    QCOMPARE(roi.shapes.at(0).points,
             (QVector<QPoint>{QPoint(10, 20), QPoint(90, 20), QPoint(95, 80), QPoint(10, 70)}));
    QCOMPARE(roi.shapes.at(1).kind, RegionShape::Polygon);
    QVERIFY(roi.shapes.at(1).isCut());
    QCOMPARE(roi.shapes.at(1).points,
             (QVector<QPoint>{QPoint(40, 40), QPoint(60, 40), QPoint(50, 55)}));
    QCOMPARE(roi.origin, RegionOfInterest::Detected);
    QVERIFY(!regionContains(roi, 50, 45));
    QVERIFY(regionContains(roi, 20, 30));
}

void TestProject::an_entry_with_no_recorded_hash_is_not_reported_as_changed()
{
    // A project written before hashes were recorded, or edited by hand, has
    // entries with no sha256. Nothing is known about whether those images
    // changed, and "unknown" must not be reported as "changed" -- a session
    // that cries wolf about every image is one whose warnings stop being read,
    // which costs exactly the case above.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project saved = sampleProject(dir.path());
    const QString path = dir.filePath(QStringLiteral("hashless.svproj"));
    QVERIFY(saveProject(path, saved).isEmpty());

    // Strip every recorded hash, leaving the paths alone.
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    QJsonObject root = document.object();
    QVERIFY(stripHashes(root));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(root).toJson());
    file.close();

    const ProjectLoad loaded = loadProject(path);
    QVERIFY2(loaded.failure.isEmpty(), qPrintable(loaded.failure));
    QVERIFY2(loaded.changed.isEmpty(),
             qPrintable(QStringLiteral("images with no recorded hash were reported as "
                                       "changed: %1")
                            .arg(loaded.changed.join(QStringLiteral(", ")))));
    QVERIFY2(loaded.missing.isEmpty(), "and none was reported missing");
}

// ⚑ A SECOND SURVIVOR IS EQUIVALENT TOO (2026-09-10): the guard reading
// `parse error OR the document is not an object`, narrowed to AND. A document
// that parses but is not an object - a JSON array, say - then falls through to
// the format check, where an empty object has no "format" field and produces
// the SAME refusal, in the same words. The guard is worth keeping because it
// says what it means at the point it means it, but no assertion can tell the
// two apart.
//
// ⚑ One survivor in Project.cpp is EQUIVALENT: `bool exists = false` in
// Resolved. resolve() assigns out.exists from QFileInfo::exists() before any
// return, so the initialiser is dead and no input can observe it. `changed` is
// a different matter and is checked above, because it keeps its initial value
// whenever an entry carries no recorded hash.

QTEST_MAIN(TestProject)
#include "test_project.moc"
