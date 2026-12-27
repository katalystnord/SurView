// One camera carried around, without measuring: which photographs make a state, what is still missing,
// what is said of a result, and the project. The measuring is test_one_camera, the window
// test_carried_window.
//
// NEGATIVE CHECKS (2026-12-27), nine, each red: one state only from a folder of folders; states or
// photographs as the disk lists them; any reference image let through; a state of two photographs let
// through; photographs left out not said; a movement while photographing not explained; an old version
// number on the project; the measured check lengths not kept. What is said of a moved board came the same day.
//
// Several sides, seven, each red: one photograph for two sides; the wrong side named; a difference that is not a
// number said; that nothing checks a side left out; the old version number; one region for every side; marks lost.
// Later, four more red: x told by its own length on every side; a drift, and its uncertainty, along the first side's
// axes; strain along another x in the file of all sides.
#include "core/CarriedCamera.h"
#include "core/FieldExport.h"
#include "core/Project.h"
#include "core/TwoCameras.h"

#include <vtkDataArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

class TestCarriedCamera : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString file(const QString &path)
    {
        const QString whole = m_dir.filePath(path);
        QDir().mkpath(QFileInfo(whole).absolutePath());
        QFile f(whole);
        if (f.open(QIODevice::WriteOnly))
            f.write(path.toUtf8());
        return whole;
    }
    void state(const QString &folder, int photographs)
    {
        for (int i = 1; i <= photographs; i++)
            file(QString("%1/shot_%2.jpg").arg(folder).arg(i));
    }
    static CalibrationBoard board()
    {
        CalibrationBoard b;
        b.id = "ABCDEF01";
        return b;
    }

private slots:
    void a_folder_of_photographs_is_a_state_and_a_folder_of_those_is_several()
    {
        state("creep/week 10", 3);
        state("creep/week 2", 11);
        file("creep/notes.txt");
        QVERIFY(QDir().mkpath(m_dir.filePath("creep/empty")));
        const auto one = statesIn(m_dir.filePath("creep/week 2"));
        QCOMPARE(one.size(), 1);
        QCOMPARE(one.first().name, QString("week 2"));
        QCOMPARE(one.first().photos.size(), 11);
        QCOMPARE(one.first().photos.at(1).fileName, QString("shot_2.jpg"));     // not shot_10
        QVERIFY(!one.first().photos.at(1).sha256.isEmpty());

        const auto all = statesIn(m_dir.filePath("creep"));
        QCOMPARE(all.size(), 2);
        QCOMPARE(all.at(0).name, QString("week 2"));
        QCOMPARE(all.at(1).name, QString("week 10"));
        QVERIFY(statesIn(m_dir.filePath("creep/empty")).isEmpty());
    }

    void what_is_missing_is_named_in_the_order_it_is_needed()
    {
        state("plan/1", 4);
        state("plan/2", 2);
        state("plan/3", 3);
        const auto all = statesIn(m_dir.filePath("plan"));
        const ImageRecord reference = all.first().photos.at(2);
        QVERIFY(planCarried({}, {}, {}).refusal.contains("board"));
        QVERIFY(planCarried(board(), {}, {}).refusal.contains("photographs of each state"));
        QVERIFY(planCarried(board(), all.mid(0, 1), {reference}).refusal.contains("second state"));
        QVERIFY(planCarried(board(), all.mid(1), {all.at(1).photos.first()}).refusal.contains("The first state, 2, has 2 photographs"));
        QVERIFY(planCarried(board(), all, {all.at(2).photos.first()}).refusal.contains("one of the photographs of the first state, 1"));
        QVERIFY(planCarried(board(), all.mid(0, 2), {reference}).refusal.contains("None of the later states"));

        const CarriedPlan plan = planCarried(board(), all, {reference});
        QVERIFY2(plan.refusal.isEmpty(), qPrintable(plan.refusal));
        QCOMPARE(plan.sidePhotos, QVector<int>{2});
        QCOMPARE(plan.order, QVector<int>{2});
        QVERIFY(plan.skipped.value(1).contains("2 photographs"));
        const QString note = carriedCameraNote(true, plan, all, reference);
        QVERIFY(!note.contains("sides") && note.contains("Add This Side"));
        QVERIFY(note.contains("shot_3.jpg") && note.contains("1 will be skipped") && note.contains(carriedCameraLimitation()));
    }

    void each_side_is_a_photograph_of_the_first_state_and_a_different_one()
    {
        state("round/1", 6);
        state("round/2", 4);
        const auto all = statesIn(m_dir.filePath("round"));
        const auto &first = all.first().photos;
        const CarriedPlan plan = planCarried(board(), all, QVector<ImageRecord>{first.at(1), first.at(4)});
        QVERIFY2(plan.refusal.isEmpty(), qPrintable(plan.refusal));
        QCOMPARE(plan.sidePhotos, (QVector<int>{1, 4}));
        QVERIFY(carriedCameraNote(true, plan, all, first.at(1)).contains("2 sides"));
        const QString other = planCarried(board(), all, {first.at(1), all.at(1).photos.first()}).refusal;
        QVERIFY2(other.contains("side 2") && other.contains("shot_1.jpg") && other.contains("first state, 1"), qPrintable(other));
        const QString twice = planCarried(board(), all, {first.at(1), first.at(3), first.at(1)}).refusal;
        QVERIFY2(twice.contains("Sides 1 and 3"), qPrintable(twice));
    }

    void a_side_says_which_it_is_and_how_well_it_agrees_with_the_others()
    {
        SideOverlap both;
        both.first = 0;
        both.second = 2;
        both.points = 41;
        both.apart = 0.0066;
        both.movedApart = {0.0042, std::numeric_limits<double>::quiet_NaN()};
        const QString seen = overlapStatement(both, 2, 0);
        QVERIFY2(seen.contains("Side 1 shows") && seen.contains("41") && seen.contains("0.0066 mm") && seen.contains("0.0042 mm"), qPrintable(seen));
        QVERIFY(overlapStatement(both, 0, 0).contains("Side 3 shows"));
        QVERIFY(!overlapStatement(both, 0, 1).contains("nan") && !overlapStatement(both, 0, 1).contains("moved"));

        CorrelationResult result;
        result.converged = 1;
        result.twoCameras.used = result.twoCameras.carried = true;
        QVERIFY(!carriedCameraReport(result).join(' ').contains("This is side"));
        result.twoCameras.side = 1;
        result.twoCameras.sides = 4;
        QVERIFY(carriedCameraReport(result).contains("This is side 2 of 4."));
        QVERIFY(carriedCameraReport(result).join(' ').contains("nothing checks"));
        result.twoCameras.overlaps = QStringList{seen};
        QVERIFY(carriedCameraReport(result).contains(seen) && !carriedCameraReport(result).join(' ').contains("nothing checks"));
    }

    void a_specimen_that_moved_while_photographed_is_said_and_one_that_stood_still_is_too()
    {
        StateDrift d;
        QVERIFY(driftStatement(d).contains("cannot be told"));
        for (int k = 0; k < 3; k++) {
            d.by[k] = 0.002;
            d.sigma[k] = 0.001;
        }
        QVERIFY(!d.isMovement() && driftStatement(d).contains("stood still, sure to 0.0010"));
        d.by[1] = -0.0031;
        QVERIFY(d.isMovement() && driftStatement(d).contains("MOVED by 0.0020, -0.0031"));

        // ⚑ Each side's report speaks of its own axes. Here its y is the first side's z, and its z the other way of y.
        d.spread = {1e-6, 0, 0, 0, 1e-6, 0, 0, 0, 9e-6};
        d.by[2] = 0.004;
        const StateDrift its = driftFromSide(d, {1, 0, 0, 0, 0, -1, 0, 1, 0, 5, 6, 7});
        QVERIFY2(driftStatement(its).contains("MOVED by 0.0020, 0.0040 and 0.0031"), qPrintable(driftStatement(its)));
        QVERIFY2(driftStatement(its).contains("sure to 0.0010, 0.0030 and 0.0010"), qPrintable(driftStatement(its)));
        QVERIFY(!driftFromSide(StateDrift(), {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}).isKnown());
    }

    // x comes from the first side, whichever way the region of this one is longer.
    void the_report_says_which_way_x_runs_on_the_other_sides()
    {
        CorrelationResult result;
        TwoCameraRecord &two = result.twoCameras;
        two.used = two.carried = true;
        two.sides = 2;
        two.axes.lengthDecides = true;
        QVERIFY(twoCameraReport(result).first().contains("along its length"));
        two.side = 1;
        QVERIFY2(twoCameraReport(result).first().contains("the same way as on side 1") && !twoCameraReport(result).first().contains("its length"),
                 qPrintable(twoCameraReport(result).first()));
        two.toFirst = {0, 0, 1, 0, 1, 0, -1, 0, 0, 0, 0, 0};
        QVERIFY2(twoCameraReport(result).first().contains("NOT the x of side 1"), qPrintable(twoCameraReport(result).first()));
    }

    void the_file_of_all_sides_has_no_strain_along_another_x()
    {
        QVector<CorrelationResult> sides(2);
        for (int k = 0; k < 2; k++) {
            CorrelationResult &r = sides[k];
            r.gridColumns = r.gridRows = 1;
            r.strainRequested = true;
            r.twoCameras.used = r.twoCameras.carried = true;
            r.twoCameras.side = k;
            r.twoCameras.sides = 2;
            CorrelationPoint p;
            p.gridIndex = 0;
            p.converged = p.strainFitted = p.space.located = true;
            p.exx = p.eyy = p.exy = 0.01f;
            r.points = {p};
        }
        sides[1].twoCameras.toFirst = {0, 0, 1, 0, 1, 0, -1, 0, 0, 0, 0, 0};
        const QString path = m_dir.filePath("all.vtu");
        QCOMPARE(writeSidesVtu(path, sides, FieldProvenance()), QString());
        vtkNew<vtkXMLUnstructuredGridReader> file;
        file->SetFileName(qPrintable(path));
        file->Update();
        for (const char *name : {"strain_exx", "strain_eyy", "strain_exy"}) {
            vtkDataArray *strain = file->GetOutput()->GetPointData()->GetArray(name);
            QVERIFY(strain && strain->GetNumberOfTuples() == 2);
            QVERIFY(std::fabs(strain->GetTuple1(0) - 0.01) < 1e-6 && std::isnan(strain->GetTuple1(1)));
        }
    }

    void a_board_that_was_moved_is_said_and_who_saw_it()
    {
        BoardStill b;
        QVERIFY(boardStatement(b).contains("No code marker"));
        b.markers = {{3, 0.004, 0.002, false}, {7, 0.31, 0.003, true}};
        b.verdict = BoardStill::Stood;
        QVERIFY2(boardStatement(b).contains("as marker 3 beside it shows, sure to 0.002 mm") && boardStatement(b).contains("What did move is marker 7"),
                 qPrintable(boardStatement(b)));
        b.markers[0].moved = true;
        b.verdict = BoardStill::Moved;
        QVERIFY2(boardStatement(b).contains("THE BOARD WAS MOVED since the first state: seen from it, markers 3 and 7 went by up to 0.310 mm, sure to 0.002"),
                 qPrintable(boardStatement(b)));
        b.verdict = BoardStill::BoardOrMarker;
        QVERIFY(boardStatement(b).contains("cannot be told"));
        b.markers[0].moved = false;
        b.markers[0].cannotTell = true;
        QVERIFY2(boardStatement(b).contains("or marker 7 was: by 0.310 mm") && boardStatement(b).contains("Marker 3 was not seen well enough"),
                 qPrintable(boardStatement(b)));
        b.markers.removeFirst();
        QVERIFY(boardStatement(b).contains("or marker 7 was: by 0.310 mm") && !boardStatement(b).contains("well enough"));

        CorrelationResult result;
        result.converged = 1;
        result.twoCameras.used = result.twoCameras.carried = true;
        result.twoCameras.board = boardStatement(b);
        QVERIFY(twoCameraReport(result).contains(boardStatement(b)));
    }

    void the_report_speaks_of_one_camera_and_of_the_photographs_left_out()
    {
        CorrelationResult result;
        result.twoCameras.used = true;
        QVERIFY(carriedCameraReport(result).isEmpty());
        QVERIFY(twoCameraReport(result).join(' ').contains("two cameras"));
        result.converged = 1;
        result.twoCameras.carried = true;
        result.twoCameras.photographs = 7;
        result.twoCameras.referencePhotographs = 8;
        result.twoCameras.leftOut = QStringList{"week 2/shot_4.jpg: no board"};
        const QString said = twoCameraReport(result).join(' ');
        QVERIFY(said.contains("8 photographs of the first state and 7 photographs of this one"));
        QVERIFY(said.contains("Left out: week 2/shot_4.jpg: no board"));
        QVERIFY(said.contains(carriedCameraLimitation()));
        QVERIFY(!said.contains("two cameras") && !said.contains("since the calibration") && !said.contains("calibration's"));
        QVERIFY(!said.contains("smaller than that"));
        result.twoCameras.moved = true;
        QVERIFY(twoCameraReport(result).join(' ').contains("smaller than that"));
    }

    void a_project_keeps_what_was_marked_on_every_side()
    {
        state("sides/a", 5);
        state("sides/b", 3);
        Project project;
        project.referencePath = m_dir.filePath("sides/a/shot_1.jpg");
        project.carried = true;
        for (const CarriedState &one : statesIn(m_dir.filePath("sides")))
            project.states << one.paths();
        Project::Side other;
        other.referencePath = m_dir.filePath("sides/a/shot_4.jpg");
        RegionShape box;
        box.kind = RegionShape::Rectangle;
        box.points = {{20, 30}, {70, 95}};
        RegionShape hole;
        hole.kind = RegionShape::Ellipse;
        hole.role = RegionShape::Cut;
        hole.points = {{30, 40}, {44, 50}};
        other.roi.shapes = {box, hole};
        Extensometer gauge;
        gauge.name = "E1";
        gauge.ax = 21, gauge.ay = 32, gauge.bx = 60, gauge.by = 90;
        other.extensometers = {gauge};
        other.probe.ax = 25, other.probe.ay = 35, other.probe.bx = 66, other.probe.by = 36;
        other.landmarks = {Landmark{"weld", 33.5, 71.25}};
        project.otherSides = {other};
        const QString path = m_dir.filePath("sides.svproj");
        QCOMPARE(saveProject(path, project), QString());
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(f.readAll()).object()["version"].toInt(), 10);

        const ProjectLoad back = loadProject(path);
        QVERIFY2(back.failure.isEmpty(), qPrintable(back.failure));
        QVERIFY(back.project.roi.shapes.isEmpty() && back.project.landmarks.isEmpty());      // the first side's own
        QCOMPARE(back.project.otherSides.size(), 1);
        const Project::Side &side = back.project.otherSides.first();
        QCOMPARE(side.referencePath, other.referencePath);
        QCOMPARE(side.roi.shapes.size(), 2);
        QCOMPARE(side.roi.shapes.at(1).points, hole.points);
        QVERIFY(side.roi.shapes.at(1).isCut());
        QCOMPARE(side.extensometers.size(), 1);
        QCOMPARE(side.extensometers.first().by, 90.0);
        QCOMPARE(side.probe.bx, 66.0);
        QCOMPARE(side.landmarks.size(), 1);
        QCOMPARE(side.landmarks.first().name, QString("weld"));
        QCOMPARE(side.landmarks.first().y, 71.25);
    }

    void a_project_keeps_the_states_and_an_older_surview_refuses_it()
    {
        state("kept/a", 3);
        state("kept/b", 4);
        Project project;
        project.referencePath = m_dir.filePath("kept/a/shot_2.jpg");
        project.carried = true;
        for (const CarriedState &one : statesIn(m_dir.filePath("kept")))
            project.states << one.paths();
        project.boardPath = file("kept/board.json");
        project.checkLengthX = 110.12;
        project.checkLengthY = 79.95;
        const QString path = m_dir.filePath("creep.svproj");
        QCOMPARE(saveProject(path, project), QString());
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(f.readAll()).object()["version"].toInt(), 9);
        f.close();      // Windows lets no file be replaced that is open

        const ProjectLoad back = loadProject(path);
        QVERIFY2(back.failure.isEmpty(), qPrintable(back.failure));
        QVERIFY(back.project.carried);
        QCOMPARE(back.project.states, project.states);
        QCOMPARE(back.project.referencePath, project.referencePath);
        QCOMPARE(back.project.boardPath, project.boardPath);
        QCOMPARE(back.project.checkLengthX, 110.12);
        QCOMPARE(back.project.checkLengthY, 79.95);

        // Any other project is as it was.
        QCOMPARE(saveProject(path, Project()), QString());
        QFile plain(path);
        QVERIFY(plain.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(plain.readAll()).object();
        QCOMPARE(o["version"].toInt(), 5);
        QVERIFY(!o.contains("carriedCamera"));
    }
};

QTEST_GUILESS_MAIN(TestCarriedCamera)
#include "test_carried_camera.moc"
