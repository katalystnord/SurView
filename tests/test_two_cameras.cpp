// A project measured with two cameras: which photographs belong together, what
// a run hands on, and that everything downstream reads millimeters.
//
// NEGATIVE CHECKS (2026-12-24), twenty-three, each red: photographs paired by
// place; the order of the list kept; a number asked of a single pair; the right
// camera's sizes not looked at; first order stated; the mask left off, and put
// on when switched off; a blank frame ending the run; depth with its sign
// turned; a place 1 mm out; failures without a reason; pixel maps offered; no
// height; a gauge read in the photograph, or labelled px; the noise floor judged
// in pixels; a point never located kept in the file; zeros in either file;
// coordinates called pixels; a landmark in the hole given a place; the project
// still version 5; the right photographs lost on opening.

#include "core/CarriedCamera.h"
#include "core/CalibrationFile.h"
#include "core/FieldExport.h"
#include "core/FieldLayout.h"
#include "core/PointReadout.h"
#include "core/Project.h"
#include "core/Series.h"
#include "core/StereoRunner.h"
#include "core/TwoCameras.h"

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

using namespace stereo_photos;

namespace {

ImageRecord record(const QString &name, int width = kPhoto.width, int height = kPhoto.height)
{
    ImageRecord r;
    r.filePath = QStringLiteral("/somewhere/") + name;
    r.fileName = name;
    r.width = width;
    r.height = height;
    r.sha256 = QStringLiteral("hash of ") + name;
    return r;
}

QVector<ImageRecord> records(const QStringList &names)
{
    QVector<ImageRecord> all;
    for (const QString &name : names)
        all << record(name);
    return all;
}

} // namespace

class TestTwoCameras : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Rig m_rig;
    cv::Mat m_drawing = pattern();
    Surface m_before{0.0, 0.2, {0, 0, 420}};
    Surface m_after = m_before;
    QStringList m_left, m_right;    // reference, stretched
    QVector<CorrelationResult> m_frames;
    RegionOfInterest m_roi;

    QString photo(const QString &name, int camera, const Surface &surface, int seed)
    {
        const QString path = m_dir.filePath(name);
        cv::imwrite(path.toStdString(), m_rig.photograph(camera, surface, m_drawing, seed));
        return path;
    }

    static QVector<CorrelationResult> run(StereoRunner &runner, QString *failure = nullptr)
    {
        QVector<CorrelationResult> frames;
        connect(&runner, &SequenceRunner::frameFinished, &runner,
                [&](int, const CorrelationResult &result) { frames << result; });
        connect(&runner, &SequenceRunner::failed, &runner, [&](const QString &why) {
            if (failure)
                *failure = why;
        });
        runner.run();
        return frames;
    }

    static CorrelationSettings settings()
    {
        CorrelationSettings s;
        s.gridStep = 14;
        s.strainRadius = 60;
        return s;
    }

private slots:
    void initTestCase()
    {
        m_after.stretchX = 0.02;
        m_after.stretchY = -0.006;
        m_after.tilt += 0.03;
        m_after.middle += cv::Vec3d(1, 0.5, -4);
        m_left = {photo("l0.png", 0, m_before, 1), photo("l1.png", 0, m_after, 2)};
        m_right = {photo("r0.png", 1, m_before, 3), photo("r1.png", 1, m_after, 4)};

        RegionShape outer, hole;
        outer.kind = RegionShape::Rectangle;
        outer.points = {{60, 80}, {740, 560}};
        hole.kind = RegionShape::Ellipse;
        hole.role = RegionShape::Cut;
        hole.points = {{350, 270}, {450, 370}};
        m_roi.shapes = {outer, hole};

        QString failure;
        StereoRunner runner(settings(), m_roi, m_rig.c, m_left.at(0), m_right.at(0), {m_left.at(1)},
                            {m_right.at(1)});
        m_frames = run(runner, &failure);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        QCOMPARE(m_frames.size(), 1);
    }

    // --- which photographs belong together ----------------------------------

    void photographs_are_paired_by_number_and_never_by_place()
    {
        const auto left = records({"L_10.tif", "L_2.tif", "L_3.tif", "L_4.tif"});
        const auto right = records({"R_2.tif", "R_4.tif", "R_10.tif", "R_7.tif"});
        const TwoCameraPlan plan = planTwoCameras(record("L_1.tif"), left, record("R_1.tif"), right, m_rig.c);
        QVERIFY2(plan.refusal.isEmpty(), qPrintable(plan.refusal));
        QCOMPARE(plan.order, (QVector<int>{1, 3, 0}));      // 2, 4, 10
        QCOMPARE(plan.partner, (QVector<int>{0, 1, 2}));
        QCOMPARE(plan.partnerOf(0), 2);
        QCOMPARE(plan.partnerOf(2), -1);
        QVERIFY(plan.skipped.value(2).contains("same number"));
        QCOMPARE(plan.rightAlone, QStringList{"R_7.tif"});
    }

    // Each camera's name can end in its own number: with one photograph from
    // each there is nothing to mistake.
    void a_single_pair_needs_no_number()
    {
        const TwoCameraPlan plan = planTwoCameras(record("GT4-0000_0.tif"), records({"GT4-0273_0.tif"}),
                                                  record("GT4-0000_1.tif"), records({"GT4-0273_1.tif"}), m_rig.c);
        QVERIFY2(plan.refusal.isEmpty(), qPrintable(plan.refusal));
        QCOMPARE(plan.order, QVector<int>{0});
        QCOMPARE(plan.partner, QVector<int>{0});
    }

    void what_is_missing_is_named_in_the_order_it_is_needed()
    {
        const auto some = records({"a_1.tif"});
        const ImageRecord none, there = record("a.tif");
        const auto why = [&](const ImageRecord &l, const QVector<ImageRecord> &lt, const ImageRecord &r,
                             const QVector<ImageRecord> &rt, const StereoCalibration &c) {
            const TwoCameraPlan plan = planTwoCameras(l, lt, r, rt, c);
            return plan.isEmpty() ? plan.refusal : QString();
        };
        QVERIFY(why(none, {}, none, {}, {}).contains("calibration"));
        QVERIFY(why(none, {}, none, {}, m_rig.c).contains("left camera's reference"));
        QVERIFY(why(there, {}, none, {}, m_rig.c).contains("right camera's reference"));
        QVERIFY(why(there, {}, there, {}, m_rig.c).contains("left camera's target"));
        QVERIFY(why(there, some, there, {}, m_rig.c).contains("right camera's target"));
        QVERIFY(why(there, some, record("a.tif", 640, 480), some, m_rig.c).contains("640×480"));
        const TwoCameraPlan odd =
            planTwoCameras(there, {record("a_1.tif"), record("a_2.tif")}, there,
                           {record("b_1.tif"), record("b_2.tif", 640, 480)}, m_rig.c);
        QCOMPARE(odd.order, QVector<int>{0});
        QVERIFY(odd.skipped.value(1).contains("b_2.tif"));
    }

    // --- the run ------------------------------------------------------------

    void a_run_measures_the_region_in_millimeters()
    {
        const CorrelationResult &frame = m_frames.first();
        QVERIFY(frame.twoCameras.used);
        QVERIFY(frame.restrictedToRoi);
        QVERIFY(frame.converged > 0.95 * frame.total());
        int checked = 0;
        const auto axis = [](const double (&a)[3]) { return cv::Vec3d(a[0], a[1], a[2]); };
        for (const CorrelationPoint &point : frame.points) {
            QCOMPARE(point.converged, point.space.measured);
            if (!point.converged)
                continue;
            cv::Vec3d from, to;
            QVERIFY(m_rig.moved(QPoint(int(point.x), int(point.y)), m_before, m_after, from, to));
            const SpecimenAxes &axes = frame.twoCameras.axes;
            QVERIFY(std::fabs(point.space.dx - (to - from).dot(axis(axes.x))) < 0.03);
            QVERIFY(std::fabs(point.space.dy - (to - from).dot(axis(axes.y))) < 0.03);
            QVERIFY(std::fabs(point.space.dz - (to - from).dot(axis(axes.z))) < 0.08);
            QVERIFY(std::fabs(point.space.x - (from - axis(axes.origin)).dot(axis(axes.x))) < 0.03);
            checked++;
        }
        QVERIFY(checked > 500);
        QCOMPARE(frame.noiseFloorMeasured, frame.converged);
        QCOMPARE(frame.conditioningUnusable, 0);
    }

    // The hole shows the plate's own pattern here, so what a mask changes is
    // the share it was measured on and not the answer.
    void subsets_beside_a_cut_are_measured_clear_of_it()
    {
        const CorrelationResult &frame = m_frames.first();
        QVERIFY(frame.maskingApplied);
        QVERIFY(frame.maskedPoints > 5);
        for (const CorrelationPoint &point : frame.points)
            QCOMPARE(point.masked, point.validShare + point.changedShare < 1.f);
        CorrelationSettings off = settings();
        off.maskAtCuts = false;
        StereoRunner runner(off, m_roi, m_rig.c, m_left.at(0), m_right.at(0), {m_left.at(1)}, {m_right.at(1)});
        const QVector<CorrelationResult> frames = run(runner);
        QCOMPARE(frames.size(), 1);
        QVERIFY(!frames.first().maskingApplied);
        QCOMPARE(frames.first().maskedPoints, 0);
        QVERIFY(frames.first().subsetsReachingAHole > 5);
        // And the mask reaches the solver: beside the cut the answers differ.
        int differ = 0;
        for (int i = 0; i < frame.points.size(); i++)
            differ += frame.points.at(i).masked && frames.first().points.at(i).u != frame.points.at(i).u;
        QVERIFY(differ > 5);
    }

    // The plate torn across its middle, 0.25 mm open.
    void a_crack_is_found_in_the_left_photograph()
    {
        QVERIFY(m_frames.first().cracksLookedFor);
        QCOMPARE(m_frames.first().cracks.size(), 0);
        Surface torn = m_before;
        torn.torn = 0.25;
        const QString left = photo("torn_l.png", 0, torn, 5), right = photo("torn_r.png", 1, torn, 6);
        CorrelationSettings s = settings();
        s.gridStep = 10;
        RegionOfInterest middle;
        middle.shapes << RegionShape{RegionShape::Rectangle, RegionShape::Add, {{60, 200}, {740, 430}}};
        StereoRunner runner(s, middle, m_rig.c, m_left.at(0), m_right.at(0), {left}, {right});
        const QVector<CorrelationResult> frames = run(runner);
        QCOMPARE(frames.size(), 1);
        const CorrelationResult &frame = frames.first();
        QCOMPARE(frame.cracks.size(), 1);
        QVERIFY2(frame.cracks.first().length() > 600, qPrintable(crackStatement(frame)));
        // where the plate's middle is seen, and by as much as it opened there
        for (const CrackPlace &place : frame.cracks.first().places) {
            cv::Vec3d a, b, c, d;
            const int x = int(place.at.x()), y = int(place.at.y());
            QVERIFY(m_rig.moved(QPoint(x, y - 6), m_before, torn, a, b) && m_rig.moved(QPoint(x, y + 6), m_before, torn, c, d));
            QVERIFY2(cv::norm(b - a) < 0.01 && std::abs(cv::norm(d - c) - 0.25) < 0.01, qPrintable(QStringLiteral("%1, %2").arg(x).arg(y)));
        }
        QVERIFY(crackReport(frame).first().contains(QStringLiteral("left photograph")));
        QCOMPARE(frame.picture, m_rig.c.leftSize);
    }

    // What a lost frame costs is that frame.
    void a_frame_with_nothing_in_it_does_not_end_the_sequence()
    {
        const QString blank = m_dir.filePath("blank.png");
        cv::imwrite(blank.toStdString(), cv::Mat(kPhoto, CV_8U, cv::Scalar(90)));
        QString failure;
        StereoRunner runner(settings(), m_roi, m_rig.c, m_left.at(0), m_right.at(0), {blank, m_left.at(1)},
                            {blank, m_right.at(1)});
        const QVector<CorrelationResult> frames = run(runner, &failure);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        QCOMPARE(frames.size(), 2);
        QCOMPARE(frames.at(0).converged, 0);
        QVERIFY(!frames.at(0).points.first().failureReason.isEmpty());
        QCOMPARE(frames.at(1).converged, m_frames.first().converged);
    }

    void a_run_states_the_settings_it_used_and_not_those_it_ignored()
    {
        CorrelationSettings panel;
        panel.solver = CorrelationSettings::ICLM;
        panel.shapeOrder = 1;
        panel.separateSessions = true;
        panel.perspective = true;
        panel.recovery.enabled = false;
        panel.subsetRadius = 21;
        const CorrelationSettings used = twoCameraSettings(panel);
        QCOMPARE(used.solver, CorrelationSettings::ICGN);
        QCOMPARE(used.shapeOrder, 2);
        QVERIFY(!used.separateSessions && !used.perspective && used.recovery.enabled);
        QCOMPARE(used.subsetRadius, 21);
        QVERIFY(used.maskAtCuts && used.leaveOutChanged && !carriedCameraSettings(panel).leaveOutChanged);
    }

    // --- what is read from it -----------------------------------------------

    void each_kind_of_run_is_offered_its_own_maps_and_they_all_hold_something()
    {
        for (const FieldChannelInfo &info : offeredFieldChannels(false))
            QVERIFY(info.unit != QStringLiteral("mm"));
        bool height = false;
        for (const FieldChannelInfo &info : offeredFieldChannels(true)) {
            QVERIFY(info.channel != FieldChannel::DisplacementX);
            double low = 0, high = 0;
            // all but the one that needs several photographs of a visit, and that one is not to be picked
            const bool holds = info.channel != FieldChannel::MovementRepeatScatter;
            QVERIFY2(fieldValueRange(m_frames.first(), info.channel, low, high) == holds, qPrintable(info.name));
            QVERIFY2(fieldChannelHasValues(info.channel, m_frames.first()) == holds
                     || info.channel == FieldChannel::RecoveredOnSecondPass, qPrintable(info.name));
            QVERIFY(!info.note.isEmpty());
            height |= info.channel == FieldChannel::Height;
        }
        QVERIFY(height);
        // Out of the specimen: 4 mm nearer the cameras, less one side and more
        // the other as it tilts, so the middle of the range is the 4.
        double low = 0, high = 0;
        fieldValueRange(m_frames.first(), FieldChannel::MovementZ, low, high);
        QVERIFY2(low > 0 && std::fabs((low + high) / 2 - 4) < 0.5,
                 qPrintable(QStringLiteral("%1 to %2").arg(low).arg(high)));
        for (const FieldSeriesChoice &choice : offeredFieldSeries(true))
            QVERIFY2(fieldSeries(m_frames, choice.channel, choice.aggregate).measuredCount() == 1,
                     qPrintable(choice.name));
    }

    // In the photograph this gauge would also read the plate coming nearer.
    void a_gauge_reads_the_stretch_in_space()
    {
        const Extensometer along{"G", 150, 180, 650, 200}, up{"H", 200, 150, 210, 500};
        const ExtensometerReading a = readExtensometer(along, m_frames.first());
        QVERIFY(a.measured);
        QVERIFY2(std::fabs(a.strain - 0.02) < 3e-4, qPrintable(QString::number(a.strain)));
        QVERIFY(a.referenceLength > 80 && a.referenceLength < 100);     // mm
        QVERIFY(std::fabs(readExtensometer(up, m_frames.first()).strain + 0.006) < 3e-4);
        QCOMPARE(extensometerSeries(along, m_frames, ExtensometerQuantity::Length).unit, QString("mm"));
    }

    void a_point_reads_out_in_millimeters_with_its_uncertainty()
    {
        int at = 0;
        while (!m_frames.first().points.at(at).converged)
            at++;
        const PointReadout readout = pointReadout(m_frames.first(), at);
        QStringList labels;
        for (const ReadoutLine &line : readout.lines) {
            labels << line.label;
            if (line.label == "Movement x, y, z") {
                QVERIFY(line.value.endsWith("mm"));
                QVERIFY(line.note.contains("lower bound"));
                QVERIFY(!line.warning);
            }
        }
        QVERIFY(labels.contains("Movement x, y, z"));
        QVERIFY(labels.contains("Mismatch between the photographs"));
        QVERIFY(labels.contains("Expected error x, y, z"));
        QVERIFY(labels.contains("Expected error of strain"));
        QVERIFY(!labels.contains("Expected error"));        // px of one photograph
        QVERIFY(!labels.contains("Magnitude"));

        // Toward the cameras only, it hardly moves in the left photograph, and
        // is still a movement.
        CorrelationPoint nearer = m_frames.first().points.at(at);
        nearer.u = nearer.v = 0.0001f;
        QVERIFY(!displacementIsBelowNoiseFloor(nearer));
        nearer.space.dx = nearer.space.dy = nearer.space.dz = 0.0001f;
        QVERIFY(displacementIsBelowNoiseFloor(nearer));
    }

    void the_report_says_what_it_cannot_show()
    {
        const QString report = twoCameraReport(m_frames.first()).join('\n');
        QVERIFY(report.contains("lower bound", Qt::CaseInsensitive));
        QVERIFY(report.contains(twoCameraLimitation()));
        QVERIFY(report.contains("Expected error of the movement"));
        QVERIFY(twoCameraReport(CorrelationResult()).isEmpty());
        QVERIFY(!report.contains("Where the cameras stood"));
        QVERIFY(report.contains("Ground marked as standing still puts it back") && report.contains(camerasTurnedLabel()));
    }

    // --- the files ----------------------------------------------------------

    void the_exported_field_is_the_surface_in_millimeters()
    {
        CorrelationResult frame = m_frames.first();
        // One lost in this frame, one never located.
        int lost = -1, never = -1;
        for (int i = 0; i < frame.points.size() && never < 0; i++) {
            if (!frame.points.at(i).converged)
                continue;
            (lost < 0 ? lost : never) = i;
        }
        frame.points[lost].converged = frame.points[lost].space.measured = false;
        frame.points[never].converged = false;
        frame.points[never].space = SpaceReading();

        FieldProvenance provenance;
        provenance.reference = record("l0.png");
        provenance.rightTarget = record("r1.png");
        provenance.calibrationSha256 = "abc";
        const CorrelationPoint *inside = nullptr;
        for (int i = never + 1; i < frame.points.size() && !inside; i++) {
            const CorrelationPoint &p = frame.points.at(i);
            if (p.x > 200 && p.y > 200 && p.converged)
                inside = &p;
        }
        provenance.landmarks = {{"corner", inside->x, inside->y}, {"hole", 400, 320}};
        const QString path = m_dir.filePath("field.vtu");
        QCOMPARE(writeFieldVtu(path, frame, provenance), QString());
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(path.toLocal8Bit().constData());
        reader->Update();
        vtkUnstructuredGrid *grid = reader->GetOutput();
        QCOMPARE(int(grid->GetNumberOfPoints()), int(frame.points.size()) - 1);
        const auto text = [&](const char *name) {
            auto *array = vtkStringArray::SafeDownCast(grid->GetFieldData()->GetAbstractArray(name));
            return array ? QString::fromStdString(array->GetValue(0)) : QString();
        };
        QCOMPARE(text("coordinates"), QString("specimen_mm"));
        QCOMPARE(text("right_target_image_sha256"), QString("hash of r1.png"));
        QCOMPARE(text("camera_calibration_sha256"), QString("abc"));
        QVERIFY(text("two_cameras").contains(twoCameraLimitation()));
        QVERIFY(text("result").contains("1 point(s) were never located"));

        // On a measured point it is that point, and in the hole it is nowhere.
        auto *marks = vtkDataArray::SafeDownCast(grid->GetFieldData()->GetAbstractArray("landmark_mm"));
        QVERIFY(marks);
        QVERIFY(std::fabs(marks->GetComponent(0, 0) - inside->space.x) < 1e-4);
        QVERIFY(std::fabs(marks->GetComponent(0, 2) - inside->space.z) < 1e-4);
        QVERIFY(std::isnan(marks->GetComponent(1, 0)));

        auto *moved = grid->GetPointData()->GetArray("displacement");
        auto *pixel = grid->GetPointData()->GetArray("reference_px");
        auto *errors = grid->GetPointData()->GetArray("displacement_expected_error");
        auto *strainErrors = grid->GetPointData()->GetArray("strain_expected_error");
        QVERIFY(errors && strainErrors && errors->GetNumberOfComponents() == 3);
        QVERIFY(moved && pixel && grid->GetPointData()->GetArray("displacement_sigma"));
        QVERIFY(!grid->GetPointData()->GetArray("displacement_noise_floor"));
        int row = 0, blank = 0;
        for (int i = 0; i < frame.points.size(); i++) {
            const CorrelationPoint &point = frame.points.at(i);
            if (!point.space.located)
                continue;
            double at[3];
            grid->GetPoint(row, at);
            QCOMPARE(float(at[0]), point.space.x);
            QCOMPARE(float(at[1]), point.space.y);
            QCOMPARE(float(at[2]), point.space.z);
            QCOMPARE(float(pixel->GetComponent(row, 1)), point.y);
            if (point.converged) {
                QCOMPARE(float(moved->GetComponent(row, 2)), point.space.dz);
                QVERIFY(point.space.error() > 0.f && point.strainError > 0.f);
                QCOMPARE(float(errors->GetComponent(row, 0)), point.space.errorX);
                QCOMPARE(float(errors->GetComponent(row, 2)), point.space.errorZ);
                QCOMPARE(float(strainErrors->GetTuple1(row)), point.strainError);
            } else {
                QVERIFY(std::isnan(errors->GetComponent(row, 2)));
                QVERIFY(std::isnan(moved->GetComponent(row, 2)));
                blank++;
            }
            row++;
        }
        QVERIFY(blank >= 1);
    }

    void the_table_leaves_empty_what_was_not_measured()
    {
        CorrelationResult frame = m_frames.first();
        frame.points[0].converged = frame.points[0].space.measured = false;
        const QString path = m_dir.filePath("field.csv");
        QCOMPARE(writeFieldCsv(path, frame, FieldProvenance()), QString());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        QStringList rows;
        for (const QByteArray &line : file.readAll().split('\n'))
            if (!line.startsWith('#') && !line.isEmpty())
                rows << QString::fromUtf8(line);
        const QStringList names = rows.at(0).split(','), first = rows.at(1).split(','), second = rows.at(2).split(',');
        QCOMPARE(first.size(), names.size());
        const int z = int(names.indexOf("dz_mm"));
        QVERIFY(z > 0);
        QVERIFY(first.at(z).isEmpty());
        const int off = int(names.indexOf("error_dz_mm"));
        QVERIFY(off > 0 && first.at(off).isEmpty() && second.at(off).toDouble() > 0);
        QVERIFY(!first.at(names.indexOf("z_mm")).isEmpty());
        QVERIFY(std::fabs(second.at(z).toDouble() - frame.points.at(1).space.dz) < 1e-4);
    }

    void a_project_with_two_cameras_opens_as_it_was_saved()
    {
        const QString calibration = m_dir.filePath("rig.svcal");
        QCOMPARE(writeCalibration(calibration, m_rig.c, "pin"), QString());
        Project project;
        project.referencePath = m_left.at(0);
        project.targetPaths = {m_left.at(1)};
        project.otherViews = {{m_right.at(0), {m_right.at(1)}}};
        project.calibrationPath = calibration;
        const QString path = m_dir.filePath("two.svproj");
        QCOMPARE(saveProject(path, project), QString());
        ProjectLoad back = loadProject(path);
        QVERIFY2(back.ok(), qPrintable(back.failure));
        QVERIFY(back.missing.isEmpty() && back.changed.isEmpty());
        QCOMPARE(back.project.otherViews.size(), 1);
        QCOMPARE(back.project.otherViews.at(0).referencePath, m_right.at(0));
        QCOMPARE(back.project.otherViews.at(0).targetPaths, QStringList{m_right.at(1)});
        QCOMPARE(back.project.calibrationPath, calibration);

        // Another calibration under the same name measures something else.
        StereoCalibration other = m_rig.c;
        other.shift[0] *= 1.01;
        QCOMPARE(writeCalibration(calibration, other, "pin"), QString());
        back = loadProject(path);
        QCOMPARE(back.changed, QStringList{calibration});
    }

    // An older SurView would measure the left camera alone, in pixels.
    void only_a_project_with_two_cameras_is_refused_by_an_older_surview()
    {
        const auto version = [&](const Project &project) {
            const QString path = m_dir.filePath("v.svproj");
            saveProject(path, project);
            QFile file(path);
            return file.open(QIODevice::ReadOnly)
                       ? QJsonDocument::fromJson(file.readAll()).object()["version"].toInt()
                       : 0;
        };
        Project project;
        project.referencePath = m_left.at(0);
        project.settings.leaveOutChanged = false;   // a reason of its own
        project.settings.followLight = false;       // and so is this
        QCOMPARE(version(project), 5);
        project.otherViews = {{m_right.at(0), {}}};
        QCOMPARE(version(project), 6);
    }
};

QTEST_GUILESS_MAIN(TestTwoCameras)
#include "test_two_cameras.moc"
