#include "core/CarriedCamera.h"

#include "core/CodeMarkers.h"
#include "core/PoiGrid.h"
#include "core/RoiDetect.h"
#include "core/Sequence.h"
#include "core/SpaceResult.h"
#include "core/TwoCameras.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <algorithm>
#include <cmath>

namespace {

QStringList photographsIn(const QDir &folder)
{
    QStringList paths;
    for (const QFileInfo &file : folder.entryInfoList({QStringLiteral("*.tif"), QStringLiteral("*.tiff"), QStringLiteral("*.png"),
                                                       QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.bmp")},
                                                      QDir::Files))
        paths << file.absoluteFilePath();
    return sortIntoSequenceOrder(paths);
}

QString counted(int photographs) { return photographs == 1 ? QObject::tr("1 photograph") : QObject::tr("%1 photographs").arg(photographs); }

} // namespace

QStringList CarriedState::paths() const
{
    QStringList all;
    for (const ImageRecord &photo : photos)
        all << photo.filePath;
    return all;
}

QVector<CarriedState> statesIn(const QString &folder)
{
    QVector<CarriedState> states;
    const auto add = [&](const QDir &from) {
        CarriedState state;
        state.folder = from.absolutePath();
        state.name = from.dirName();
        for (const QString &path : photographsIn(from))
            state.photos.append(ImageRecord::fromFile(path));
        if (!state.photos.isEmpty())
            states.append(state);
    };
    const QDir top(folder);
    add(top);
    if (states.isEmpty()) {
        QStringList inside;
        for (const QFileInfo &one : top.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            inside << one.absoluteFilePath();
        for (const QString &one : sortIntoSequenceOrder(inside))
            add(QDir(one));
    }
    return states;
}

CarriedPlan planCarried(const CalibrationBoard &board, const QVector<CarriedState> &states, const QVector<ImageRecord> &sides)
{
    CarriedPlan plan;
    if (!board.isOpen()) {
        plan.refusal = QObject::tr("Open the file of the calibration board that stands beside the specimen.");
    } else if (states.isEmpty()) {
        plan.refusal = QObject::tr("Add the photographs of each state: a folder for every time the specimen was photographed.");
    } else if (states.size() < 2) {
        plan.refusal = QObject::tr("Add a second state. Movement is counted from the first one.");
    } else if (states.first().photos.size() < kLeastViews) {
        plan.refusal = QObject::tr("The first state, %1, has %2. At least %3 are needed, from different places.")
                           .arg(states.first().name, counted(int(states.first().photos.size()))).arg(kLeastViews);
    } else {
        const QStringList photos = states.first().paths();
        for (int side = 0; side < sides.size() && plan.refusal.isEmpty(); side++) {
            const int photo = int(photos.indexOf(sides.at(side).filePath)), twice = int(plan.sidePhotos.indexOf(photo));
            if (photo < 0 && sides.size() == 1)
                plan.refusal = QObject::tr("The reference image has to be one of the photographs of the first state, %1.").arg(states.first().name);
            else if (photo < 0)
                plan.refusal = QObject::tr("The picture of side %1, %2, has to be one of the photographs of the first state, %3.")
                                   .arg(side + 1).arg(sides.at(side).fileName, states.first().name);
            else if (twice >= 0)
                plan.refusal = QObject::tr("Sides %1 and %2 are the same photograph. Remove one of them.").arg(twice + 1).arg(side + 1);
            plan.sidePhotos.append(photo);
        }
        if (sides.isEmpty())
            plan.refusal = QObject::tr("The reference image has to be one of the photographs of the first state, %1.").arg(states.first().name);
    }
    if (!plan.refusal.isEmpty())
        return plan;
    for (int i = 1; i < states.size(); i++) {
        if (states.at(i).photos.size() < kLeastViews)
            plan.skipped.insert(i, QObject::tr("it has %1, and at least %2 are needed").arg(counted(int(states.at(i).photos.size()))).arg(kLeastViews));
        else
            plan.order.append(i);
    }
    if (plan.order.isEmpty())
        plan.refusal = QObject::tr("None of the later states has %1 photographs or more.").arg(kLeastViews);
    return plan;
}

QString carriedCameraLabel() { return QObject::tr("Measure in 3D with one camera, carried around"); }

QString carriedCameraNote(bool on, const CarriedPlan &plan, const QVector<CarriedState> &states, const ImageRecord &reference)
{
    if (!on) {
        return QObject::tr("For a specimen that stands still, such as one under a weight: photograph it from eight places or so, "
                           "with a calibration board beside it in every picture, and again hours or months later.");
    }
    if (!plan.refusal.isEmpty())
        return plan.refusal;
    QStringList text;
    text << QObject::tr("Ready: %1 to be compared with the first state, %2.")
                .arg(plan.order.size() == 1 ? QObject::tr("1 state") : QObject::tr("%1 states").arg(plan.order.size()), states.first().name);
    if (!plan.skipped.isEmpty())
        text << QObject::tr("%1 will be skipped; the project list says why.").arg(plan.skipped.size());
    if (plan.sidePhotos.size() > 1) {
        text << QObject::tr("%1 sides are measured, each with a region of its own on its own photograph. One is shown at a time, now the "
                            "one of %2: pick another in the project list.").arg(plan.sidePhotos.size()).arg(reference.fileName);
    } else {
        text << QObject::tr("The region is drawn on %1. Only what that photograph shows is measured, so take one that faces the "
                            "specimen: open another of the first state as the reference image to use it instead.").arg(reference.fileName);
        text << QObject::tr("To measure all round a specimen, pick a photograph of the first state that faces another side, and press "
                            "Add This Side.");
    }
    text << carriedCameraLimitation();
    return text.join(QLatin1Char(' '));
}

CorrelationSettings carriedCameraSettings(CorrelationSettings settings)
{
    settings = twoCameraSettings(settings);
    settings.leaveOutChanged = false;
    settings.followLight = false;           // not tried on what is seen from the side
    settings.photographsPerVisit = 1;       // a state has many as it is
    return settings;
}

QString carriedCameraSettingsNote()
{
    return QObject::tr("In 3D the solver is ICGN with a second order shape, because perspective bends a subset, and every "
                       "photograph is searched from the reference image. The second pass always runs. Re-anchoring, "
                       "separate sessions, leaving out a changed pattern and those choices are therefore grayed below.");
}

QString boardNote(const CalibrationBoard &board)
{
    return board.isOpen()
               ? QObject::tr("Board %1: %2 x %3 dots, drawn %4 mm apart. Measure both check lengths on the real board, from the middle "
                             "of one bar to the middle of the other: every length measured is as right as these two.")
                     .arg(board.id).arg(board.columns).arg(board.rows).arg(board.spacing)
               : QObject::tr("PatternFab makes a board and its file together; the eight characters after Id on the board are in the "
                             "file's name.");
}

QString carriedCameraLimitation()
{
    return QObject::tr("Everything is measured against the board: if it was moved between two states, that looks the same as a "
                       "specimen that moved. Two code markers fixed beside it tell them apart.");
}

QString driftStatement(const StateDrift &drift)
{
    if (!drift.isKnown())
        return QObject::tr("whether it stood still cannot be told");
    const auto three = [](const double (&v)[3]) {
        return QObject::tr("%1, %2 and %3 mm").arg(v[0], 0, 'f', 4).arg(v[1], 0, 'f', 4).arg(v[2], 0, 'f', 4);
    };
    return drift.isMovement()
               ? QObject::tr("it MOVED by %1 along x, y and z from the first photograph to the last, sure to %2").arg(three(drift.by), three(drift.sigma))
               : QObject::tr("it stood still, sure to %1 along x, y and z").arg(three(drift.sigma));
}

QString boardStatement(const BoardStill &board)
{
    const auto listed = [](const QVector<int> &numbers) {
        QVector<CodeMarker> all(numbers.size());
        for (int i = 0; i < numbers.size(); i++)
            all[i].number = numbers.at(i);
        return numbers.size() == 1 ? QObject::tr("marker %1").arg(markerNumbers(all)) : QObject::tr("markers %1").arg(markerNumbers(all));
    };
    const auto upperFirst = [](QString text) { return text.isEmpty() ? text : text.replace(0, 1, text.at(0).toUpper()); };
    const QString still = listed(board.numbers(false)), went = listed(board.numbers(true));
    const QString far = QString::number(board.largest(), 'f', 3), sure = QString::number(board.sure(), 'f', 3);
    switch (board.verdict) {
    case BoardStill::Unknown:
        break;
    case BoardStill::Stood: {
        const QString text = QObject::tr("The board stood where it did in the first state, as %1 beside it shows, sure to %2 mm.").arg(still, sure);
        return board.numbers(true).isEmpty() ? text : text + QLatin1Char(' ') + QObject::tr("What did move is %1.").arg(went);
    }
    case BoardStill::Moved:
        return QObject::tr("THE BOARD WAS MOVED since the first state: seen from it, %1 went by up to %2 mm, sure to %3. That is in "
                           "every movement of this state.").arg(went, far, sure);
    case BoardStill::BoardOrMarker:
        return (board.numbers(true).size() == 1
                   ? QObject::tr("THE BOARD WAS MOVED since the first state, or %1 was: by %2 mm, sure to %3. One marker does not tell "
                                 "which. If it was the board, that is in every movement of this state.").arg(went, far, sure)
                   : QObject::tr("Since the first state %1 were moved, by up to %2 mm and not as one. Whether the board was moved as "
                                 "well cannot be told.").arg(went, far))
               + (board.untold().isEmpty() ? QString()
                                           : QLatin1Char(' ') + QObject::tr("%1 was not seen well enough to say.").arg(upperFirst(listed(board.untold()))));
    }
    return QObject::tr("No code marker beside the board was seen well enough in both states to tell whether it was moved.");
}

QString overlapStatement(const SideOverlap &overlap, int side, int state)
{
    const int other = overlap.first == side ? overlap.second : overlap.first;
    const double moved = overlap.movedApart.value(state, std::nan(""));
    const QString text = QObject::tr("Side %1 shows %2 of the same spots: the middle one lies %3 mm from where this side has it")
                             .arg(other + 1).arg(overlap.points).arg(overlap.apart, 0, 'f', 4);
    return std::isfinite(moved) ? QObject::tr("%1, and moved %2 mm differently.").arg(text).arg(moved, 0, 'f', 4) : text + QLatin1Char('.');
}

QStringList carriedCameraReport(const CorrelationResult &result)
{
    const TwoCameraRecord &one = result.twoCameras;
    if (!one.used || !one.carried)
        return {};
    QStringList lines;
    lines << QObject::tr("One camera carried around: %1 of the first state and %2 of this one. Where it stood was found from the "
                         "board, whose dots fit to %3 px or better.")
                 .arg(counted(one.referencePhotographs), counted(one.photographs)).arg(one.boardError, 0, 'f', 3);
    if (one.sides > 1) {
        lines << QObject::tr("This is side %1 of %2.").arg(one.side + 1).arg(one.sides);
        lines << one.overlaps;
        if (one.overlaps.isEmpty())
            lines << QObject::tr("No other side shows the same spots as this one, so nothing checks that it lies right to the others.");
    }
    lines << carriedCameraLimitation();
    if (!one.board.isEmpty())
        lines << one.board;
    if (!one.referenceDrift.isEmpty())
        lines << QObject::tr("While the first state was photographed, %1.").arg(one.referenceDrift);
    if (!one.drift.isEmpty())
        lines << QObject::tr("While this state was photographed, %1.").arg(one.drift);
    if (one.moved)
        lines << QObject::tr("A movement smaller than that may have happened while the photographs were taken, not between the states.");
    for (const QString &photo : one.leftOut)
        lines << QObject::tr("Left out: %1").arg(photo);
    return lines;
}

CarriedRunner::CarriedRunner(CorrelationSettings settings, QVector<Side> sides, OneCameraJob job, QObject *parent)
    : SequenceRunner(carriedCameraSettings(settings), sides.first().roi, QString(), {}, ReferenceUpdatePolicy(), parent)
    , m_job(std::move(job))
    , m_sides(std::move(sides))
{
}

void CarriedRunner::run()
{
    QVector<PoiGrid> grids;
    QVector<CorrelationResult> bases;
    m_job.sides.clear();
    for (int k = 0; k < m_sides.size(); k++) {
        const Side &side = m_sides.at(k);
        const PoiGrid grid = buildPoiGrid(side.photograph.width(), side.photograph.height(), m_settings.subsetRadius, m_settings.gridStep,
                                          side.roi, regionInsideTest(side.roi));
        if (!grid.isValid()) {
            emit failed(m_sides.size() == 1 ? grid.refusal : tr("Side %1: %2").arg(k + 1).arg(grid.refusal));
            return;
        }
        OneCameraSideJob one;
        one.referencePhoto = side.referencePhoto;
        one.points = pointsOf(grid);
        StereoMatchSettings settings;
        CorrelationResult base = spaceBase(m_settings, side.roi, grid, settings);
        one.cuts = settings.cuts;
        settings.cuts = {};
        one.region = settings.region;
        settings.region = {};
        one.lattice = {grid.columns, grid.rows, grid.step, double(grid.originX), double(grid.originY)};
        m_job.settings = settings;
        base.twoCameras.carried = true;
        base.twoCameras.side = k;
        base.twoCameras.sides = int(m_sides.size());
        m_job.sides.append(one);
        grids.append(grid);
        bases.append(base);
    }

    QElapsedTimer clock;
    clock.start();
    const OneCameraResult seen = measureOneCamera(m_job, [this](double done) {
        emit frameProgress(0, 1, int(1000 * done), 1000,
                           done < 0.2 ? tr("finding the board, and where the camera stood")
                           : done < 0.85 ? tr("finding the specimen in every photograph")
                                         : tr("placing its points"));
        return !m_cancelled;
    });
    if (m_cancelled) {
        emit finished(0, true);
        return;
    }
    if (!seen.problem.isEmpty()) {
        emit failed(tr("The photographs could not be measured. %1").arg(seen.problem));
        return;
    }

    const int states = int(seen.sides.first().states.size());
    const double each = double(clock.elapsed()) / 1000.0 / std::max<qsizetype>(1, states * m_sides.size());
    for (int k = 0; k < m_sides.size(); k++) {
        const OneCameraSide &side = seen.sides.at(k);
        CorrelationResult &base = bases[k];
        base.referenceNoise = side.noise;
        base.twoCameras.referenceMismatch = std::isfinite(side.mismatch) ? side.mismatch : 0.0;
        base.twoCameras.axes = side.axes;
        base.twoCameras.toFirst = toFirstSide(seen, k);
        base.twoCameras.referenceDrift = driftStatement(driftFromSide(seen.drifts.first(), base.twoCameras.toFirst));
        for (int i = 0; i < states; i++) {
            const StereoFrame &state = side.states.at(i);
            CorrelationResult result = spaceResult(base, grids.at(k), side.reference, side.axes, state);
            TwoCameraRecord &record = result.twoCameras;
            record.mismatch = std::isfinite(state.mismatch) ? state.mismatch : 0.0;
            for (const SideOverlap &overlap : seen.overlaps)
                if (overlap.first == k || overlap.second == k)
                    record.overlaps << overlapStatement(overlap, k, i);
            for (const OneCameraPhoto &photo : seen.photos) {
                if (photo.state != 0 && photo.state != i + 1)
                    continue;
                if (!photo.problem.isEmpty()) {
                    const QFileInfo file(photo.path);
                    record.leftOut << QObject::tr("%1/%2: %3").arg(file.dir().dirName(), file.fileName(), photo.problem);
                    continue;
                }
                (photo.state == 0 ? record.referencePhotographs : record.photographs)++;
                record.boardError = std::max(record.boardError, photo.boardError);
            }
            if (state.problem.isEmpty()) {
                record.drift = driftStatement(driftFromSide(seen.drifts.at(i + 1), record.toFirst));
                record.board = boardStatement(seen.boardStill.at(i + 1));
            }
            record.moved = seen.drifts.first().isMovement() || seen.drifts.at(i + 1).isMovement();
            result.secondsElapsed = each;
            emit frameFinished(i, result);
        }
    }
    emit finished(states, false);
}
