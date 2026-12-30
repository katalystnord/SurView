#include "core/Masking.h"
#include "core/Correlation.h"
#include "core/Clipping.h"
#include "core/CodeMarkers.h"
#include "core/ChangedLight.h"
#include "core/ChangedPattern.h"
#include "core/MatchError.h"
#include "core/RetryReach.h"
#include "core/StrainError.h"
#include "core/RoiDetect.h"

#include "core/PoiGrid.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

#include <omp.h>

#include "opencorr.h"

using namespace opencorr;

namespace {

// Build the solver the settings ask for. Returned as the DIC base so the
// chunked loop below does not care which one it got.
std::unique_ptr<DIC> makeSolver(const CorrelationSettings &settings, int threads)
{
    const int r = settings.subsetRadius;
    const auto convergence = float(settings.convergence);
    const auto iterations = float(settings.maxIterations);

    switch (settings.solver) {
    case CorrelationSettings::ICGN:
        if (settings.shapeOrder == 2)
            return std::make_unique<ICGN2D2>(r, r, convergence, iterations, threads);
        return std::make_unique<ICGN2D1>(r, r, convergence, iterations, threads);

    case CorrelationSettings::ICLM:
        if (settings.shapeOrder == 2)
            return std::make_unique<ICLM2D2>(r, r, convergence, iterations, threads);
        return std::make_unique<ICLM2D1>(r, r, convergence, iterations, threads);

    case CorrelationSettings::NewtonRaphson:
        // First order only; CorrelationSettings::isAvailable() refuses the
        // second-order combination before a run is ever started.
        return std::make_unique<NR2D1>(r, r, convergence, iterations, threads);
    }
    return nullptr;
}

}  // namespace

int solverThreadCount(int coresAvailable)
{
    return coresAvailable > 1 ? coresAvailable - 1 : 1;
}


QString CorrelationSettings::strainWarning() const
{
    if (!strainEnabled)
        return QString();
    return strainSubregionWarning(strainRadius, gridStep, strainMinPoints);
}

bool CorrelationSettings::isAvailable() const
{
    if (solver == NewtonRaphson && shapeOrder != 1)
        return false;
    return true;
}

QString CorrelationSettings::unavailableReason() const
{
    if (solver == NewtonRaphson && shapeOrder != 1) {
        return QObject::tr("The engine implements Newton-Raphson for the "
                           "first-order shape function only.");
    }
    return QString();
}

QString shapeOrderName(int shapeOrder)
{
    return shapeOrder == 2 ? QObject::tr("Second order (quadratic)")
                           : QObject::tr("First order (affine)");
}

QString solverDisplayName(CorrelationSettings::Solver solver)
{
    switch (solver) {
    case CorrelationSettings::ICGN:
        return QObject::tr("ICGN");
    case CorrelationSettings::NewtonRaphson:
        return QObject::tr("Newton-Raphson");
    case CorrelationSettings::ICLM:
        return QObject::tr("IC-LM");
    }
    return QString();
}

QVector<SolverChoice> offeredSolverChoices()
{
    QVector<SolverChoice> choices;
    for (auto solver : {CorrelationSettings::ICGN,
                        CorrelationSettings::NewtonRaphson,
                        CorrelationSettings::ICLM}) {
        for (int order : {1, 2}) {
            CorrelationSettings probe;
            probe.solver = solver;
            probe.shapeOrder = order;
            // Asked of the settings rather than listed here, so this cannot
            // drift from what a run will actually accept.
            if (probe.isAvailable())
                choices.append(SolverChoice{solver, order});
        }
    }
    return choices;
}

CorrelationRunner::CorrelationRunner(CorrelationSettings settings,
                                     RegionOfInterest roi,
                                     QString referencePath, QString targetPath,
                                     QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_roi(std::move(roi))
    , m_referencePath(std::move(referencePath))
    , m_targetPath(std::move(targetPath))
{
}

void CorrelationRunner::cancel()
{
    m_cancelled = true;
}

void CorrelationRunner::run()
{
    QElapsedTimer timer;
    timer.start();

    const int threads = solverThreadCount(QThread::idealThreadCount());
    omp_set_num_threads(threads);

    try {
        Image2D ref_img(m_referencePath.toStdString());
        Image2D tar_img(m_targetPath.toStdString());

        if (ref_img.width <= 0 || ref_img.height <= 0) {
            emit failed(tr("The engine could not read the reference image."));
            return;
        }
        // ⚑ A target from a separate session is measured against the reference
        // directly, frame by frame. A followed point sits in the frame it was
        // followed to, whose camera is not the one the alignment describes.
        if (m_settings.separateSessions && !m_seeding.isEmpty()) {
            emit failed(tr("A target from a separate session is measured against the "
                           "reference directly, one pair at a time; it cannot be "
                           "followed from an earlier frame. Turn reference updating "
                           "off."));
            return;
        }
        if (!m_settings.separateSessions
            && (tar_img.width != ref_img.width || tar_img.height != ref_img.height)) {
            emit failed(tr("Reference and target differ in size (%1×%2 and "
                           "%3×%4). They must describe the same pixel grid, "
                           "unless they come from separate sessions: \"%5\".")
                            .arg(ref_img.width)
                            .arg(ref_img.height)
                            .arg(tar_img.width)
                            .arg(tar_img.height)
                            .arg(separateSessionsLabel()));
            return;
        }

        // --- a target from a separate session --------------------------------
        // The camera move between the sessions, as a similarity fitted by the
        // engine on stationary ground, or failing that on what is measured.
        // Applied to COORDINATES only: each point starts from it, is measured on
        // the target as recorded, and is carried back below. Nothing resampled.
        CorrelationResult result;
        // A homography: a similarity is one with no tilt, so one path serves
        // both, and the perspective fit is only a different one handed in.
        Homography2D camera;
        if (m_settings.separateSessions) {
            SessionAlignmentRecord &record = result.alignment;
            record.targetWidth = tar_img.width;
            record.targetHeight = tar_img.height;

            // Membership only, so no image size: given one, engineRegion() adds
            // the whole image first (the masking convention, where only a cut
            // removes) and every pixel would count as ground.
            //
            // The ground is marked as shapes of the region (core/Roi.h), so it
            // reaches every frame of a sequence by the same route as the region.
            const RegionOfInterest ground = groundOf(m_roi);
            std::shared_ptr<OrderedRegion2D> fitOn;
            QRect fitBounds(0, 0, ref_img.width, ref_img.height);
            if (ground.isValid()) {
                fitOn = engineRegion(ground);
                record.fittedOn = SessionAlignmentRecord::Ground;
                // "ground: 4 shapes, ..." less the word the report already says.
                record.ground = groundSummary(m_roi).section(QStringLiteral(": "), 1);
                const GroundOverlap overlap = groundInsideRegion(m_roi);
                record.groundPixels = overlap.groundPixels;
                record.groundInsideRegion = overlap.insideRegion;
                fitBounds = ground.bounds().intersected(fitBounds);
            } else if (m_roi.isValid()) {
                fitOn = engineRegion(m_roi);
                record.fittedOn = SessionAlignmentRecord::MeasuredRegion;
                fitBounds = m_roi.bounds().intersected(fitBounds);
            } else {
                record.fittedOn = SessionAlignmentRecord::WholeImage;
            }

            // The refinement's subsets: the run's own grid step, widened only
            // as far as keeps a large image to a few thousand of them.
            const int alignStep = alignmentStep(m_settings.gridStep, fitBounds);

            // ⚑ Perspective on ground only: on the specimen a homography takes up
            // every uniform strain. Refused rather than quietly fitting a
            // similarity to a camera the reader said had tilted.
            if (m_settings.perspective && record.fittedOn != SessionAlignmentRecord::Ground) {
                emit failed(tr("\"%1\" is on, and fits the camera move on ground marked as "
                               "stationary; none is marked. Fitted on the specimen it would "
                               "take up every uniform strain as the camera's. %2 on the "
                               "toolbar marks ground, or turn the setting off in the "
                               "Reference section.")
                                .arg(perspectiveLabel(), markGroundLabel()));
                return;
            }
            record.shapeOrder = m_settings.shapeOrder;

            emit progress(0, 1, tr("aligning the two sessions"));
            SessionAlignment2D aligner(m_settings.subsetRadius, alignStep, threads);
            aligner.setImages(ref_img, tar_img);
            aligner.setGround(fitOn.get());
            aligner.setPerspective(m_settings.perspective);
            const bool onGround = record.fittedOn == SessionAlignmentRecord::Ground;

            // The known length gives the scale where the fit cannot: not on
            // ground, which measures the scale itself from far more than two points.
            const KnownLength &known = m_roi.knownLength;
            record.knownLengthMarked = known.isValid();
            if (known.isValid() && record.fittedOn != SessionAlignmentRecord::Ground) {
                record.knownLengthA = known.a;
                record.knownLengthB = known.b;
                record.knownLengthReference = known.length();
                aligner.setKnownLength(Point2D(float(known.a.x()), float(known.a.y())),
                                       Point2D(float(known.b.x()), float(known.b.y())));
            }
            const auto fitted = [&](SessionAlignment2D &aligner, bool lookForTilt) {
                // The feature matcher draws random numbers: seeded, the same images give
                // the same report to the last digit.
                cv::setRNGSeed(1);
                AlignmentResult fit = aligner.compute();
                // ⚑ Fitted afresh and not taken from the check: that one starts from
                // the fit without a tilt, which under a strong tilt loses most of
                // the ground (at 30 degrees it is 0.03 px out and this one 0.001).
                if (lookForTilt && m_settings.tiltAutomatic && !m_settings.perspective && onGround) {
                    const bool aligned = fit.status == AlignmentStatus::ok;
                    if (!aligned || (fit.projective_fitted
                                     && groundShowsTilt(fit.residual_rms, fit.projective_rms))) {
                        aligner.setPerspective(true);
                        cv::setRNGSeed(1);
                        const AlignmentResult tilted = aligner.compute();
                        // Most of the ground has to agree: eight unknowns can be
                        // made to pass near a handful of subsets that do not.
                        if (tilted.status == AlignmentStatus::ok
                            && 2 * tilted.refined_used >= tilted.refined_points) {
                            record.tiltFound = true;
                            record.plainRms = aligned ? fit.residual_rms : 0.0;
                            fit = tilted;
                        }
                    }
                }
                return fit;
            };
            AlignmentResult fit = fitted(aligner, true);

            // Code markers on the ground say which place is which. They are
            // turned to where the ground's own pattern gives no camera move, or
            // gives one that puts them in the wrong place: a bench with a
            // repeating pattern can match itself a whole repeat away.
            if (onGround) {
                const CodeMarkers inReference = readCodeMarkers(m_referencePath);
                const CodeMarkers inTarget = readCodeMarkers(m_targetPath);
                record.markersDiffer = differentMarkersNote(inReference, inTarget, ground);
                const SharedMarkers shared = markersOnGround(inReference, inTarget, ground);
                std::vector<Point2D> from, to;
                for (int m = 0; m < shared.reference.size(); m++) {
                    for (int c = 0; c < 4; c++) {
                        const QPointF a = shared.reference.at(m).corner[c];
                        const QPointF b = shared.target.at(m).corner[c];
                        from.emplace_back(float(a.x()), float(a.y()));
                        to.emplace_back(float(b.x()), float(b.y()));
                    }
                }
                // How far the fit puts each marker from where it was read.
                double farthest = 0.0;
                int misplaced = 0;
                if (fit.status == AlignmentStatus::ok) {
                    const Homography2D move =
                        fit.perspective ? fit.projective : Homography2D::from(fit.transform);
                    for (size_t m = 0; m < from.size(); m += 4) {
                        double off = 0.0;
                        for (size_t c = m; c < m + 4; c++) {
                            const Point2D p = move.map(from[c]);
                            off += std::hypot(double(p.x - to[c].x), double(p.y - to[c].y)) / 4;
                        }
                        misplaced += off > kMarkerMisplaced;
                        farthest = std::max(farthest, off);
                    }
                }
                // ⚑ Half of them and not one: a single marker that was knocked
                // must not overturn ground that agrees with all the others.
                const bool wrong = misplaced >= 2 && 2 * misplaced >= int(shared.reference.size());
                record.markersDisagreed = wrong ? farthest : 0.0;
                if (markersCanAlign(shared.reference) && (fit.status != AlignmentStatus::ok || wrong)) {
                    // Correlated on the markers alone, with a subset that fits on
                    // them: beside them the ground has shown it cannot serve.
                    RegionOfInterest onMarkers;
                    double side = shared.reference.first().side();
                    for (const CodeMarker &m : shared.reference) {
                        onMarkers.shapes.append(
                            groundOfMarker(m, QSize(ref_img.width, ref_img.height)));
                        onMarkers.shapes.last().role = RegionShape::Add;
                        side = std::min(side, m.side());
                    }
                    const std::shared_ptr<OrderedRegion2D> markerGround = engineRegion(onMarkers);
                    const int radius = markerSubsetRadius(shared.reference, m_settings.subsetRadius);
                    SessionAlignment2D byMarkers(radius, std::max(2, int(side / 12)), threads);
                    byMarkers.setImages(ref_img, tar_img);
                    byMarkers.setGround(markerGround.get());
                    byMarkers.setPerspective(m_settings.perspective);
                    byMarkers.setMatches(from, to);
                    const bool tiltWas = record.tiltFound;
                    const double plainWas = record.plainRms;
                    record.tiltFound = false;
                    record.plainRms = 0.0;
                    // A tilt needs the picture's corners: three markers can
                    // carry one that is not there.
                    const AlignmentResult marked =
                        fitted(byMarkers, shared.reference.size() >= 4);
                    if (marked.status == AlignmentStatus::ok) {
                        fit = marked;
                        record.markers = markerNumbers(shared.reference);
                    } else {
                        record.tiltFound = tiltWas;
                        record.plainRms = plainWas;
                    }
                }
            }
            if (fit.known_length_used) {
                record.knownLengthUsed = true;
                record.knownLengthTarget = std::hypot(
                    double(fit.known_length_target[1].x - fit.known_length_target[0].x),
                    double(fit.known_length_target[1].y - fit.known_length_target[0].y));
                record.knownLengthCorrelation =
                    std::min(fit.known_length_zncc[0], fit.known_length_zncc[1]);
                record.knownLengthEndsInside = knownLengthEndsInsideRegion(m_roi);
            }

            record.matches = fit.matches;
            record.inliers = fit.inliers;
            record.groundPoints = fit.refined_points;
            record.groundPointsUsed = fit.refined_used;
            record.residualRms = fit.residual_rms;
            if (onGround) {
                for (size_t i = 0; i < fit.refined_centre.size(); i++) {
                    if (fit.refined_kept[i] || !std::isfinite(fit.refined_residual[i]))
                        continue;
                    record.groundMoved.append({QPoint(qRound(fit.refined_centre[i].x),
                                                      qRound(fit.refined_centre[i].y)),
                                               double(fit.refined_residual[i])});
                }
            }

            if (fit.status == AlignmentStatus::known_length_unmeasured) {
                // Which end, in the reader's own coordinates, as the engine says:
                // ⚑ not inferred from the correlations, which read zero for both
                // when the second end is refused at the edge before either is
                // correlated (it blamed the first, which was fine). A subset that
                // cannot be placed reads as a status code, not a correlation.
                const int end = fit.known_length_failed_end == 1 ? 1 : 0;
                const QPoint at = end == 0 ? known.a : known.b;
                const float zncc = fit.known_length_zncc[end];
                emit failed(tr("The known length could not be measured on the target: "
                               "its end at (%1, %2) %3. Each end must sit on distinct "
                               "pattern or a mark seen in both sessions, a subset "
                               "radius clear of the edge of both images; %4 marks it "
                               "again.")
                                .arg(at.x())
                                .arg(at.y())
                                .arg(zncc > 0.f
                                         ? tr("correlated at %1, below 0.9").arg(zncc, 0, 'f', 3)
                                         : tr("could not be correlated there"))
                                .arg(markKnownLengthLabel()));
                return;
            }
            if (fit.status == AlignmentStatus::too_few_ground_points
                && record.fittedOn == SessionAlignmentRecord::Ground
                && fit.refined_points < kMinGroundSubsets) {
                // Not a failure to correlate: the ground cannot hold enough
                // subsets to try, which is a matter of its size and is said so.
                emit failed(tr("The target could not be aligned to the reference. %1")
                                .arg(tooFewGroundSubsetsNote(fit.refined_points,
                                                             m_settings.subsetRadius)));
                return;
            }
            if (fit.status != AlignmentStatus::ok) {
                const QString why = fit.status == AlignmentStatus::too_few_ground_points
                    ? tr("only %1 of %2 subsets correlated and agreed with the camera "
                         "move.").arg(fit.refined_used).arg(fit.refined_points)
                    : tr("only %1 features were found in common, %2 of them "
                         "agreeing.").arg(fit.matches).arg(fit.inliers);
                emit failed(tr("The target could not be aligned to the reference: %1 "
                               "Marking a larger stretch of stationary ground, or a "
                               "target with more of the same scene in view, gives the "
                               "alignment more to work with.").arg(why));
                return;
            }

            record.scale = fit.transform.scale;
            record.angleDegrees = fit.transform.angle * 180.0 / M_PI;
            record.shiftX = fit.transform.tx;
            record.shiftY = fit.transform.ty;
            camera = fit.perspective ? fit.projective : Homography2D::from(fit.transform);

            // The region measured, sampled on a 33 x 33 lattice over its box (the
            // whole image without one), for what the camera move does across
            // it: the local scale under a tilt, or how far the perspective
            // check departs from a similarity. 9 x 9 was tried first and missed
            // the tilted fixture's scale range by 0.0016 at each end, since the
            // extremes lie on the region's edge between lattice points.
            const RegionOfInterest &measured = m_roi;
            const QRect over = measured.isValid()
                ? measured.bounds().intersected(QRect(0, 0, ref_img.width, ref_img.height))
                : QRect(0, 0, ref_img.width, ref_img.height);
            QVector<Point2D> across;
            constexpr int kAcross = 32;
            for (int j = 0; j <= kAcross; j++) {
                for (int i = 0; i <= kAcross; i++) {
                    const int x = over.left() + (over.width() - 1) * i / kAcross;
                    const int y = over.top() + (over.height() - 1) * j / kAcross;
                    if (!measured.isValid() || regionContains(measured, x, y))
                        across.append(Point2D(float(x), float(y)));
                }
            }
            if (fit.perspective) {
                record.perspective = true;
                record.tiltedRms = fit.projective_rms;
                for (int k = 0; k < 9; k++)
                    record.homography[k] = fit.projective.h[k];
                double least = 0, most = 0;
                for (int k = 0; k < across.size(); k++) {
                    double jac[4];
                    fit.projective.jacobian(across.at(k), jac);
                    const double local = std::sqrt(std::abs(jac[0] * jac[3] - jac[1] * jac[2]));
                    least = k == 0 ? local : std::min(least, local);
                    most = k == 0 ? local : std::max(most, local);
                }
                record.scaleLeast = least;
                record.scaleMost = most;
                // ⚑ Under a tilt there is no one turn: the tilt itself turns the
                // picture locally, by different amounts in different places (the
                // test pair's camera turned 3.5 degrees, and its homography turns
                // the region's centre by 2.3). So the turn reported is the local
                // one at the region's centre, and said to be.
                double centre[4];
                fit.projective.jacobian(Point2D(float(over.center().x()), float(over.center().y())),
                                        centre);
                record.angleDegrees =
                    std::atan2(centre[2] - centre[1], centre[0] + centre[3]) * 180.0 / M_PI;
            } else if (fit.projective_fitted
                       && record.fittedOn == SessionAlignmentRecord::Ground) {
                double apart = 0;
                for (const Point2D &at : across) {
                    const Point2D a = fit.projective.map(at), b = fit.transform.map(at);
                    apart = std::max(apart, double(std::hypot(a.x - b.x, a.y - b.y)));
                }
                record.perspectiveDeparture = apart;
                record.plainRms = fit.residual_rms;
                record.tiltedRms = fit.projective_rms;
            }
            emit progress(1, 1, tr("aligning the two sessions"));
        }

        // Where the points go is worked out by buildPoiGrid() (core/PoiGrid.h),
        // which is engine-free and therefore testable on its own. Membership in
        // the region is still the engine's own judgement -- it is handed in as
        // the predicate, so the boundary means the same thing here as it does
        // wherever else the shape is used.
        const int radius = m_settings.subsetRadius;

        // ⚑ The engine's own shapes answer membership, every shape in the
        // region's order, so a boundary means the same thing here as
        // everywhere else it is used (regionInsideTest(), core/RoiDetect.h).
        const std::function<bool(int, int)> inside = regionInsideTest(m_roi);

        std::vector<POI2D> queue;
        std::vector<int> gridIndex;
        // How far each followed point sits from the whole pixel it is measured
        // on; empty for a run on a grid, whose points are whole pixels.
        QVector<QPointF> subPixel;

        if (m_seeding.isEmpty()) {
            const PoiGrid grid = buildPoiGrid(
                ref_img.width, ref_img.height, radius, m_settings.gridStep, m_roi,
                inside);

            if (!grid.isValid()) {
                emit failed(grid.refusal);
                return;
            }

            queue.reserve(size_t(grid.cells.size()));
            gridIndex.reserve(size_t(grid.cells.size()));
            for (const PoiGridCell &cell : grid.cells) {
                queue.emplace_back(Point2D(float(cell.x), float(cell.y)));
                gridIndex.push_back(cell.gridIndex);
            }

            // How many of the points that WILL be measured have a subset
            // reaching ground a cut removed. Computed here, where the grid and
            // the subset radius are both known, and reported with the run.
            if (m_roi.hasCuts()) {
                for (const PoiGridCell &cell : grid.cells) {
                    if (subsetReachesACut(m_roi, cell.x, cell.y, radius))
                        result.subsetsReachingAHole++;
                }
            }

            result.gridColumns = grid.columns;
            result.gridRows    = grid.rows;
            result.originX     = float(grid.originX);
            result.originY     = float(grid.originY);
            result.step        = grid.step;
            result.restrictedToRoi = grid.restricted;
            if (grid.restricted)
                result.roi = m_roi;
        } else {
            // Positions handed in, because these points have been followed from
            // an earlier frame and are no longer where a grid would put them.
            // Deliberately NOT filtered against the image bounds here: a point
            // that has moved out of the picture is a measurement that failed,
            // and the engine says so in its own words. Dropping it quietly
            // would shrink the field with no account of why.
            //
            // ⚑ EACH ON ITS NEAREST WHOLE PIXEL. The engine reads a reference
            // subset at the TRUNCATED position of a point and warps the target
            // from the exact one, so a point handed in at 194.6 is measured as
            // if it sat at 194 and its answer is wrong by the 0.6 px between
            // them. A followed point is between pixels almost always, so every
            // frame after a re-anchor was off by half a pixel on average while
            // correlating perfectly. Measured on the whole pixel, the answer is
            // carried back to the followed position after the solve (see
            // "back to where each followed point is", below).
            queue.reserve(size_t(m_seeding.points.size()));
            gridIndex.reserve(size_t(m_seeding.points.size()));
            subPixel.reserve(m_seeding.points.size());
            for (const PoiSeeding::Seed &seed : m_seeding.points) {
                const float x = std::round(seed.x);
                const float y = std::round(seed.y);
                queue.emplace_back(Point2D(x, y));
                subPixel.append(QPointF(double(seed.x - x), double(seed.y - y)));
                gridIndex.push_back(seed.gridIndex);
            }

            result.gridColumns = m_seeding.gridColumns;
            result.gridRows    = m_seeding.gridRows;
            result.originX     = m_seeding.originX;
            result.originY     = m_seeding.originY;
            result.step        = m_seeding.step;
            result.restrictedToRoi = m_seeding.restrictedToRoi;
            if (m_seeding.restrictedToRoi)
                result.roi = m_roi;
        }

        // --- subsets beside a cut -------------------------------------------
        // Built once from the region: ground is every pixel no cut removed,
        // pulled back kMaskPullIn from each cut. The region's outer boundary
        // removes nothing here, so a subset reaching past it keeps every pixel,
        // as it always has (decision 1, 2026-10-11).
        //
        // ⚑ Where the cuts ARE in the image measured against. On the original
        // reference that is where they were drawn. A sequence that has
        // re-anchored measures against a later frame, where every cut has moved
        // and deformed with the specimen, so the sequence carries them there by
        // what it banked (core/CarriedCuts.h). A mask left where the cuts were drawn would remove the wrong
        // pixels while saying it had removed the right ones, so a cut that
        // could not be carried leaves the frame unmasked, saying why.
        std::unique_ptr<ValidPixelMask2D> mask;
        if (m_settings.maskAtCuts && m_roi.isValid() && m_roi.hasCuts()) {
            const RegionOfInterest *cutsHere = nullptr;
            if (m_referenceIsTheOriginal) {
                cutsHere = &m_roi;
            } else if (m_carried.isValid()) {
                cutsHere = &m_carried.region;
                result.maskCarried = true;
            } else {
                result.maskingNote = !m_carried.refusal.isEmpty()
                    ? m_carried.refusal
                    : tr("Subsets beside a cut were not masked on this frame: the "
                         "run has re-anchored to a later frame, where the cuts no "
                         "longer sit where they were drawn.");
            }
            if (cutsHere) {
                mask = std::make_unique<ValidPixelMask2D>(
                    *engineRegion(*cutsHere, QSize(ref_img.width, ref_img.height)),
                    ref_img.width, ref_img.height, kMaskPullIn);
                result.maskingApplied = true;
                result.maskPullIn = kMaskPullIn;
                result.minValidShare = m_settings.minValidShare;
            }
        }
        // Narrowed to float once, here: the engine compares a float share with
        // it, and 0.25 widened back would sit on the other side of a boundary.
        const float minValidShare = float(m_settings.minValidShare);

        // Never zero: an empty grid is a refusal from buildPoiGrid() above, and
        // a seeding with no points is treated as no seeding at all.
        const int total = int(queue.size());
        emit progress(0, total, tr("estimating displacement"));

        // Integer-pixel first guess for every point, then the sub-pixel solve.
        // Both are chunked so Stop stays responsive through either stage.
        FFTCC2D fftcc(radius, radius, threads);
        fftcc.setImages(ref_img, tar_img);
        fftcc.setValidPixels(mask.get(), minValidShare);

        std::unique_ptr<DIC> solver = makeSolver(m_settings, threads);
        if (!solver) {
            emit failed(tr("No engine solver matches the chosen settings."));
            return;
        }
        solver->setImages(ref_img, tar_img);
        solver->setValidPixels(mask.get(), minValidShare);
        solver->prepare();

        result.points.reserve(total);

        // The first estimate at every point, kept after the solver has
        // overwritten it: a point refused near an edge is judged against the
        // movement it was estimated to have (see subsetCarriedPastTheEdge()).
        std::vector<std::pair<float, float>> estimate(size_t(total),
                                                      {qQNaN(), qQNaN()});

        // How far the SOLVER got. Points beyond this still hold the integer-
        // pixel FFTCC estimate, which is a starting guess and not a
        // measurement -- on a stopped run they must not be reported as results.
        int solvedUpTo = 0;

        for (int stage = 0; stage < 2 && !m_cancelled; stage++) {
            const QString stageName = stage == 0
                                          ? tr("estimating displacement")
                                          : tr("refining to sub-pixel");
            for (int start = 0; start < total; start += m_chunkPoints) {
                if (m_cancelled)
                    break;

                const int count = std::min(m_chunkPoints, total - start);
                std::vector<POI2D> chunk(queue.begin() + start,
                                         queue.begin() + start + count);

                if (stage == 0) {
                    // Aligned: the camera move is the starting guess. FFTCC
                    // compares two images on one pixel grid, which these are not.
                    if (m_settings.separateSessions) {
                        for (POI2D &poi : chunk)
                            camera.seed(poi);
                    } else {
                        fftcc.compute(chunk);
                    }
                    for (int k = 0; k < count; k++) {
                        estimate[size_t(start + k)] = {chunk[size_t(k)].deformation.u,
                                                       chunk[size_t(k)].deformation.v};
                    }
                } else {
                    solver->compute(chunk);
                    solvedUpTo = start + count;
                }

                std::copy(chunk.begin(), chunk.end(), queue.begin() + start);
                emit progress(start + count, total, stageName);
            }
        }

        // ⚑ Asked of the flag once, here, rather than set at the point the loop
        // breaks. Set inside the chunk loop it was missed entirely whenever the
        // cancel arrived during the LAST chunk of a stage: the outer loop's own
        // `!m_cancelled` condition then ended the run without passing through
        // the break that recorded it. On a grid small enough to be a single
        // chunk that was every cancel, and the run reported a clean finish over
        // a solve it had abandoned -- a result claiming to be complete when it
        // is not, which is the worst thing this class can produce.
        //
        // Found by the sequence suite, which cancels mid-frame and asks the
        // interrupted frame whether it knows: that case,
        // stopping_reaches_into_the_frame_that_is_running, is the regression
        // guard for this line.
        if (m_cancelled)
            result.cancelled = true;

        // --- a second pass at the points that were not measured well ----------
        //
        // Most points a solve loses are not unmeasurable places on the specimen;
        // they are places where the initial guess was poor. RegionFit2D fits an
        // affine displacement field to the reliable points around a bad one, and
        // that fit is a far better starting point than the one that failed.
        //
        // ⚑ THE FIT IS AN INITIAL GUESS, NEVER AN ANSWER. The engine resets a
        // fitted point's correlation to zero precisely because the value is
        // borrowed from the neighbours. So every fitted point goes straight back
        // through the same solver, and what is reported is a real correlation
        // measured at that point. The rules for which points are attempted,
        // which are trusted to seed, and which answers are kept all live in
        // core/Recovery.h, where they are engine-free and tested exhaustively.
        //
        // Rounds, not one pass: each round's recoveries become the next round's
        // seeds, so repair spreads inward from good ground. The middle of a
        // large failed patch has no reliable neighbour at all on the first
        // round.
        std::vector<bool> recovered(size_t(total), false);
        result.recoveryRequested = m_settings.recovery.enabled;

        if (m_settings.recovery.enabled && !m_cancelled) {
            const RecoveryNeighbourhood hood =
                recoveryNeighbourhood(m_settings.recovery, result.step);
            RegionFit2D region_fit(hood.searchRadius, hood.minNeighbours,
                                   threads);

            // A view of the queue in the terms core/Recovery.h reasons about.
            // The judgement of what counts as a failure stays the engine's, via
            // isFailureStatus(), exactly as it does in the final conversion.
            auto viewOfQueue = [&]() {
                CorrelationResult view;
                view.step = result.step;
                view.points.reserve(total);
                for (int i = 0; i < total; i++) {
                    const POI2D &poi = queue[size_t(i)];
                    CorrelationPoint point;
                    point.gridIndex = gridIndex[size_t(i)];
                    point.x = poi.x;
                    point.y = poi.y;
                    point.zncc = poi.result.zncc;
                    point.converged = !isFailureStatus(poi.result.zncc);
                    point.recovered = recovered[size_t(i)];
                    view.points.append(point);
                }
                return view;
            };

            CorrelationResult view = viewOfQueue();
            result.stillUnrecovered =
                int(pointsNeedingRecovery(view, m_settings.recovery).size());

            const QString stageName = tr("repairing points that failed");
            RetryReach reach(hood.searchRadius, hood.minNeighbours, threads);
            int accepted = 1;   // enough to enter the loop
            int round = 0;

            while (!m_cancelled && recoveryShouldContinue(round, accepted,
                                                          m_settings.recovery)
                   && recoveryCanRun(view, m_settings.recovery)) {
                const QVector<int> seedIndices =
                    recoverySeeds(view, m_settings.recovery);
                const QVector<int> failed =
                    pointsNeedingRecovery(view, m_settings.recovery);
                const std::vector<int> worth =
                    reach.worthTrying(queue, {failed.begin(), failed.end()},
                                      {seedIndices.begin(), seedIndices.end()});
                const QVector<int> attempted(worth.begin(), worth.end());
                if (attempted.isEmpty())
                    break;

                emit progress(0, attempted.size(), stageName);

                std::vector<POI2D> seeds;
                seeds.reserve(size_t(seedIndices.size()));
                for (int index : seedIndices)
                    seeds.push_back(queue[size_t(index)]);

                std::vector<POI2D> trial;
                trial.reserve(size_t(attempted.size()));
                for (int index : attempted)
                    trial.push_back(queue[size_t(index)]);

                region_fit.setNeighbor(seeds);
                region_fit.prepare();

                // Chunked for the reason every other engine call here is: the
                // whole-queue call blocks with no progress and no way to stop.
                const int trialCount = int(trial.size());
                for (int start = 0; start < trialCount; start += m_chunkPoints) {
                    if (m_cancelled)
                        break;
                    const int count = std::min(m_chunkPoints, trialCount - start);
                    std::vector<POI2D> chunk(trial.begin() + start,
                                             trial.begin() + start + count);
                    region_fit.compute(chunk);
                    solver->compute(chunk);
                    std::copy(chunk.begin(), chunk.end(), trial.begin() + start);
                    emit progress(start + count, trialCount, stageName);
                }
                if (m_cancelled)
                    break;

                QVector<CorrelationPoint> resolved;
                resolved.reserve(trialCount);
                for (const POI2D &poi : trial) {
                    CorrelationPoint point;
                    point.x = poi.x;
                    point.y = poi.y;
                    point.u = poi.deformation.u;
                    point.v = poi.deformation.v;
                    point.zncc = poi.result.zncc;
                    point.converged = !isFailureStatus(poi.result.zncc);
                    resolved.append(point);
                }

                const QVector<int> kept =
                    acceptRecoveryRound(view, attempted, resolved);

                // The same answers, written back to the engine's own points, so
                // the reliability pass and the strain fit that follow see the
                // repaired field rather than the one before it.
                // Both lists are in the same order, so they are walked together.
                for (int i = 0, k = 0; i < attempted.size() && k < kept.size(); i++) {
                    if (attempted[i] != kept[k])
                        continue;
                    k++;
                    queue[size_t(attempted[i])] = trial[size_t(i)];
                    recovered[size_t(attempted[i])] = true;
                }

                accepted = int(kept.size());
                round++;
            }

            result.recoveryRounds = round;

            // ⚑ Counted from the marks, not summed over the rounds. A point
            // can improve in one round and improve again in a later one, and
            // summing each round's acceptances counts it twice -- so a run
            // reported 42 points recovered while 41 points carried the mark,
            // and the field and the report disagreed by one. What a reader is
            // owed is how many POINTS were recovered, which is what the marks
            // say.
            result.recoveredPoints =
                int(std::count(recovered.begin(), recovered.end(), true));
            result.stillUnrecovered =
                int(pointsNeedingRecovery(viewOfQueue(),
                                          m_settings.recovery).size());
        }

        // --- where the pattern itself changed ---------------------------------
        // Everything so far took the pattern for the same one, moved. What came off
        // or was added pulls at every subset that reaches it, so it is looked for
        // with the answers there are, and those subsets measured again without it.
        // The new answers lie better and show more of it, hence the rounds.
        WithoutChanged rest;
        rest.without.assign(size_t(total), 0);
        // another reference and the same target, whose spline costs more
        const auto onReference = [](DIC &by) {
            if (auto *quick = dynamic_cast<InverseCompositional2D *>(&by))
                quick->prepareRef();
            else
                by.prepare();
        };
        std::unique_ptr<Image2D> inTheLight;    // the reference, where light changed within the subsets
        const auto leaveOut = [&](Image2D &on) {
            result.changeLookedFor = true;
            const QString stageName = tr("leaving out what changed");
            rest = leaveOutChanged(on, tar_img, queue, radius, m_settings.shapeOrder, mask.get(), nullptr, threads,
                                   [&](const ValidPixelMask2D &kept, std::vector<POI2D> &again) {
                solver->setValidPixels(&kept, minValidShare);
                const int count = int(again.size());
                for (int start = 0; start < count && !m_cancelled; start += m_chunkPoints) {
                    const int end = std::min(count, start + m_chunkPoints);
                    std::vector<POI2D> chunk(again.begin() + start, again.begin() + end);
                    solver->compute(chunk);
                    std::copy(chunk.begin(), chunk.end(), again.begin() + start);
                    emit progress(end, count, stageName);
                }
                return !m_cancelled;
            });
            result.changedPattern = rest.share;
            result.changedTooMuch = rest.tooMuch;
            solver->setValidPixels(mask.get(), minValidShare);
        };
        const std::unique_ptr<ValidPixelMask2D> &unchanged = rest.kept;
        const std::vector<char> &withoutChanged = rest.without;
        const auto maskOf = [&](int i) { return withoutChanged[size_t(i)] ? unchanged.get() : mask.get(); };
        const auto follow = [&] {
            result.lightLookedFor = true;
            int round = 0;
            ChangedLight light = followLight(ref_img, tar_img, queue, radius, m_settings.shapeOrder, maskOf, threads,
                                             [&](Image2D &made, const std::vector<int> &which, std::vector<POI2D> &again) {
                const QString stageName = tr("following the light, round %1").arg(++round);
                solver->setImages(made, tar_img);
                onReference(*solver);
                int done = 0;
                for (const bool without : {false, true}) {
                    std::vector<size_t> some;
                    for (size_t k = 0; k < which.size(); k++)
                        if (bool(withoutChanged[size_t(which[k])]) == without)
                            some.push_back(k);
                    solver->setValidPixels(without ? unchanged.get() : mask.get(), minValidShare);
                    for (size_t start = 0; start < some.size() && !m_cancelled; start += size_t(m_chunkPoints)) {
                        const size_t end = std::min(some.size(), start + size_t(m_chunkPoints));
                        std::vector<POI2D> chunk;
                        for (size_t k = start; k < end; k++)
                            chunk.push_back(again[some[k]]);
                        solver->compute(chunk);
                        for (size_t k = start; k < end; k++)
                            again[some[k]] = chunk[k - start];
                        done += int(end - start);
                        emit progress(done, int(which.size()), stageName);
                    }
                }
                return !m_cancelled;
            });
            solver->setValidPixels(mask.get(), minValidShare);
            if (!light.reference)
                return false;
            result.changedLight = light.share;
            inTheLight = std::move(light.reference);
            solver->setImages(*inTheLight, tar_img);
            onReference(*solver);
            return true;
        };
        if (m_settings.leaveOutChanged && !m_cancelled)
            leaveOut(ref_img);
        // What wore off shows better once the light is the same, and the light once that is left out.
        if (m_settings.followLight && !m_cancelled && follow() && m_settings.leaveOutChanged && !m_cancelled) {
            leaveOut(*inTheLight);
            if (!m_cancelled)
                follow();
        }
        if (m_cancelled)
            result.cancelled = true;
        // What the points were measured on, and are judged on.
        Image2D &onWhat = inTheLight ? *inTheLight : ref_img;

        QuinticBspline moved(tar_img);
        if (!m_cancelled)
            moved.prepare();

        // --- lines the movement jumps across ------------------------------------
        // On a frame measured against a later reference only what opened since then shows, at
        // places that are not the reference's, so it is not looked for there.
        if (!m_cancelled && m_referenceIsTheOriginal) {
            emit progress(0, total, tr("looking for cracks"));
            result.cracks = findCracks(onWhat.eg_mat, moved, queue, gridIndex,
                                       {result.gridColumns, result.gridRows, result.step, result.originX, result.originY},
                                       radius, m_roi, threads);
            result.cracksLookedFor = true;
            emit progress(total, total, tr("looking for cracks"));
        }

        // --- how far each point can be trusted --------------------------------
        // Always run, with no setting to turn it off: under tenet 9 the account
        // of how far a measurement can be trusted is not an optional extra, and
        // it is not free: it takes about as long as the solve itself (measured
        // 2026-12-23, optimized: half of a run each). Skipped only on a stopped run, where the points it would
        // qualify are first guesses rather than measurements.
        std::vector<float> errors;
        if (!m_cancelled) {
            Uncertainty2D reliability(radius, radius, threads);
            reliability.setImages(onWhat, tar_img);
            reliability.setValidPixels(mask.get(), minValidShare);
            reliability.prepare();
            // Another for the points measured without what changed: it holds one mask.
            std::unique_ptr<Uncertainty2D> onTheRest;
            if (unchanged) {
                onTheRest = std::make_unique<Uncertainty2D>(radius, radius, threads);
                onTheRest->setImages(onWhat, tar_img);
                onTheRest->setValidPixels(unchanged.get(), minValidShare);
                onTheRest->prepare();
            }

            errors.assign(queue.size(), -1.f);

            const QString stageName = tr("checking reliability");
            emit progress(0, total, stageName);

            // Chunked for the same reason the solve and the strain fit are:
            // the engine's whole-queue call blocks with no progress and no way
            // to stop.
            for (int start = 0; start < total; start += m_chunkPoints) {
                if (m_cancelled)
                    break;
                const int count = std::min(m_chunkPoints, total - start);
#pragma omp parallel for num_threads(threads)
                for (int i = start; i < start + count; i++) {
                    POI2D &poi = queue[size_t(i)];
                    (withoutChanged[size_t(i)] ? *onTheRest : reliability).compute(&poi);
                    if (!isFailureStatus(poi.result.zncc)) {
                        errors[size_t(i)] = float(matchError(onWhat.eg_mat, moved, poi, radius,
                                                             m_settings.shapeOrder, maskOf(i)));
                    }
                }
                emit progress(start + count, total, stageName);
            }

            // The one number every noise floor in the field was scaled by. A
            // map of noise floors cannot be read without it.
            result.referenceNoise = Uncertainty2D::noiseStdDev(onWhat);
        }

        // --- back to where each followed point is ---------------------------
        // A followed point was measured on its nearest whole pixel (see the
        // seeding above), so its answer is the movement of the material there.
        // Its position is left on that pixel: a sequence reports every point
        // where it started (composeTotalField()), and strain is fitted there.
        // Carried the fraction of a pixel back to the followed point by the
        // subset's own displacement gradient, which is exact for a movement
        // that is affine across the subset -- the engine's own sub-pixel centre
        // offset for ICGN does the same, and every solver returns the gradient.
        // After the reliability pass, which probes the solution where it was
        // found; before strain, whose fit needs each displacement at the
        // position it belongs to.
        for (int i = 0; i < subPixel.size(); i++) {
            POI2D &poi = queue[size_t(i)];
            const float fx = float(subPixel.at(i).x());
            const float fy = float(subPixel.at(i).y());
            if (!isFailureStatus(poi.result.zncc)) {
                poi.deformation.u += poi.deformation.ux * fx + poi.deformation.uy * fy;
                poi.deformation.v += poi.deformation.vx * fx + poi.deformation.vy * fy;
            }
        }

        // --- back into the reference frame -------------------------------------
        // Aligned, every answer so far is where the material went IN THE TARGET:
        // the solve, the second pass and the reliability probe all work there.
        // Carried back through the camera move here, before strain, so the field
        // and its gradient are the specimen's own and in reference pixels.
        if (m_settings.separateSessions) {
            for (POI2D &poi : queue) {
                if (!isFailureStatus(poi.result.zncc))
                    camera.toReference(poi);
            }
        }

        // --- strain ---------------------------------------------------------
        // Fitted from the solved displacements, so it can only run once they
        // exist. Skipped outright on a stopped run: a gradient fitted through
        // points the solver never reached would be a strain field built partly
        // from first guesses.
        if (m_settings.strainEnabled && !m_cancelled) {
            // Sentinel first. The engine leaves a POI's strain untouched when
            // its fit declines, and POI2D starts life with strain zeroed -- so
            // without this, "the fit found nothing here" and "this point is
            // unstrained" are the same three zeros. Not-a-number is the only
            // value the engine will never write.
            const float unfitted = std::numeric_limits<float>::quiet_NaN();
            for (POI2D &poi : queue) {
                poi.strain.exx = unfitted;
                poi.strain.eyy = unfitted;
                poi.strain.exy = unfitted;
            }

            Strain strain(float(m_settings.strainRadius),
                          m_settings.strainMinPoints, threads);
            strain.setZnccThreshold(kStrainFitCorrelationFloor);
            strain.setDescription(1);   // Lagrangian: gradients about the reference
            strain.setApproximation(
                m_settings.strainMeasure == StrainMeasure::GreenLagrange ? 2 : 1);
            // ⚑ A FOLLOWED POINT'S STRAIN IS FITTED ON ITS TOTAL MOVEMENT, at the
            // position it started from. What this frame measured is the
            // increment from the reference the run last moved on to, and its
            // gradient is the strain since THEN; the field is reported as the
            // movement from the original reference at the original positions
            // (composeTotalField(), core/ReferenceUpdate.h), so its strain must
            // be measured the same way or a re-anchored frame reports the strain
            // since the last re-anchor under the original reference's name.
            // A lost point's position is unknown, so it fits no neighbour.
            std::vector<POI2D> fitted;
            std::vector<POI2D> &fitOn = m_seeding.isEmpty() ? queue : fitted;
            if (!m_seeding.isEmpty()) {
                fitted = queue;
                for (int i = 0; i < total; i++) {
                    const PoiSeeding::Seed &seed = m_seeding.points.at(i);
                    POI2D &poi = fitted[size_t(i)];
                    poi.x = seed.x0;
                    poi.y = seed.y0;
                    poi.deformation.u += seed.bankedU;
                    poi.deformation.v += seed.bankedV;
                    if (seed.lost)
                        poi.result.zncc = -1.f;
                }
            }
            // Each point with those on the same ground (core/SameGround.h).
            const std::shared_ptr<ValidPixelMask2D> ground = strainGround(m_roi, QSize(ref_img.width, ref_img.height));
            strain.setValidPixels(ground.get());
            strain.prepare(fitOn);

            const QString stageName = tr("fitting strain");
            emit progress(0, total, stageName);

            // Chunked for the same reason the solve is: the engine's own
            // whole-queue call would block with no progress and no way to stop.
            // Each point still fits against the WHOLE queue -- only the loop is
            // divided, never the neighbourhood.
            for (int start = 0; start < total; start += m_chunkPoints) {
                if (m_cancelled)
                    break;
                const int count = std::min(m_chunkPoints, total - start);
#pragma omp parallel for num_threads(threads)
                for (int i = start; i < start + count; i++)
                    strain.compute(&fitOn[size_t(i)], fitOn);
                emit progress(start + count, total, stageName);
            }
            if (!m_seeding.isEmpty()) {
                for (int i = 0; i < total; i++) {
                    queue[size_t(i)].strain = fitted[size_t(i)].strain;
                    queue[size_t(i)].strain_reach = fitted[size_t(i)].strain_reach;
                }
            }

            result.strainRequested = true;
            result.strainMeasure = m_settings.strainMeasure;
            result.strainRadius = m_settings.strainRadius;
        }
        result.picture = QSize(ref_img.width, ref_img.height);

        const QString notReached = tr("not reached before the run was stopped");

        // The extremes the reference image actually holds, against which each
        // subset's clipped share is judged (core/Clipping.h).
        const double darkest = double(ref_img.eg_mat.minCoeff());
        const double brightest = double(ref_img.eg_mat.maxCoeff());
        const auto referencePixel = [&ref_img](int x, int y) {
            return double(ref_img.eg_mat(y, x));
        };

        for (int i = 0; i < total; i++) {
            const POI2D &poi = queue[size_t(i)];
            CorrelationPoint point;
            point.gridIndex = gridIndex[size_t(i)];
            point.x    = poi.x;
            point.y    = poi.y;
            point.u    = poi.deformation.u;
            point.v    = poi.deformation.v;
            point.zncc = poi.result.zncc;

            // Of every point attempted, failed ones included: a hole in the
            // field over glare is explained by it as well.
            const double share = clippedShare(referencePixel, ref_img.width,
                                              ref_img.height, qRound(poi.x),
                                              qRound(poi.y), radius, darkest,
                                              brightest);
            if (share >= 0.0) {
                point.clippedShare = float(share);
                point.clippedShareMeasured = true;
            }

            // The share the engine measured it on, asked of the same mask at
            // the same centre: the whole pixel the point was measured on, which
            // for a followed point is the nearest one (see the seeding above).
            if (mask) {
                point.validShare = mask->validShare(qRound(poi.x), qRound(poi.y), radius, radius);
                point.masked = point.validShare < 1.f;
            }
            if (withoutChanged[size_t(i)]) {
                const float kept = unchanged->validShare(qRound(poi.x), qRound(poi.y), radius, radius);
                point.changedShare = point.validShare - kept;
                point.validShare = kept;
            }

            if (i >= solvedUpTo) {
                // Stopped before the solver reached this point. Counted and
                // named, not silently dropped: the grid the run set out to
                // measure is part of what happened.
                point.converged = false;
                point.failureReason = notReached;
                result.failuresByReason[notReached]++;
            } else {
                // The engine reports a failure as a negative code in the same
                // field it otherwise uses for correlation, and
                // isFailureStatus() is its own test for which negatives are
                // codes rather than genuinely poor correlations. Asking it here
                // keeps that judgement in the engine.
                point.converged = !isFailureStatus(poi.result.zncc);
                if (point.converged) {
                    result.converged++;
                    if (point.masked)
                        result.maskedPoints++;
                    if (point.changedShare > 0.f)
                        result.changedPoints++;
                    if (point.clippedShareMeasured
                        && double(point.clippedShare) > kMostlyClipped)
                        result.mostlyClipped++;
                    // Solved, but too poorly correlated to be trusted as input
                    // to a neighbour's strain fit. Counted so a sparse strain
                    // field over a dense displacement field has a stated
                    // reason rather than looking like a bug.
                    if (poi.result.zncc < kStrainFitCorrelationFloor)
                        result.belowStrainFloor++;

                    // Fitted only where the engine wrote over the sentinel --
                    // all three components come from one fit, so one of them
                    // answers for all -- and only at a point whose OWN
                    // displacement was measured.
                    //
                    // ⚑ That second condition is not the engine's. Strain::
                    // compute() fits at every point it is given: a rejected
                    // centre merely excludes itself from its own regression and
                    // still receives a value from its neighbours. That value is
                    // an extrapolation into a place the instrument measured
                    // nothing, indistinguishable downstream from a measured
                    // one, and it made a run report "strain fitted at 1092 of
                    // the 1025 solved points".
                    // ⚑ STRICTLY positive, not merely non-negative. The engine
                    // marks both of these -1 when it cannot produce a value,
                    // which a >= 0 test would exclude -- but POI2D::clear()
                    // leaves them at 0, and zero is the flattering reading for
                    // both: a zero noise floor claims a perfect measurement and
                    // a zero conditioning a perfectly sharp cost. Neither is
                    // reachable as a real result (sigma is a square root of a
                    // positive ratio, beta a sum of non-zero reciprocal slopes),
                    // so anything not above zero was never written.
                    //
                    // Found by a negative check: with the reliability pass
                    // removed, a >= 0 test happily reported a noise floor of
                    // exactly zero at every solved point.
                    if (poi.result.sigma > 0.f) {
                        point.noiseFloor = poi.result.sigma;
                        point.noiseFloorMeasured = true;
                        result.noiseFloorMeasured++;
                    }
                    if (!errors.empty())
                        point.expectedError = errors[size_t(i)];
                    if (poi.result.beta > 0.f) {
                        point.conditioning = poi.result.beta;
                        point.conditioningMeasured = true;
                    } else {
                        // ⚑ Among converged points this cannot mean "not
                        // computed": that fires only for a failed or
                        // out-of-bounds point, neither of which reaches here.
                        // It means the probe found the cost unusable, which is
                        // the strongest caution the metric gives, so it is
                        // counted rather than left blank.
                        result.conditioningUnusable++;
                    }

                    if (result.strainRequested && !std::isnan(poi.strain.exx)) {
                        point.strainFitted = true;
                        point.exx = poi.strain.exx;
                        point.eyy = poi.strain.eyy;
                        point.exy = poi.strain.exy;
                        point.strainReach = poi.strain_reach;
                        result.strainFitted++;
                    }
                } else {
                    point.failureReason = QString::fromStdString(
                        statusDescription(poi.result.zncc));
                    // ⚑ The engine reports a subset out of bounds and an
                    // invalid estimate under one code, which reads to anyone
                    // looking at the hole as a fault in their photograph. Near
                    // an edge with the specimen moving toward it, it is the
                    // specimen's movement, and the reader is told so.
                    if (int(poi.result.zncc) == STATUS_INVALID_SUBSET_OR_GUESS
                        && subsetCarriedPastTheEdge(
                            poi.x, poi.y, radius, estimate[size_t(i)].first,
                            estimate[size_t(i)].second, tar_img.width,
                            tar_img.height)) {
                        point.failureReason = kCarriedPastTheEdge;
                    }
                    // In our words, naming the setting and the remedy: the
                    // engine's describe the mask, and a reader knows cuts.
                    if (int(poi.result.zncc) == STATUS_TOO_FEW_VALID_PIXELS)
                        point.failureReason = tooLittleOutsideTheCuts(m_settings.minValidShare);
                    result.failuresByReason[point.failureReason]++;
                }
            }
            point.recovered = recovered[size_t(i)];
            result.points.append(point);
        }

        // A followed point's is stated once its movement is whole (SequenceRunner).
        if (m_seeding.isEmpty())
            stateStrainErrors(result, radius, m_settings.shapeOrder);

        result.secondsElapsed = timer.elapsed() / 1000.0;
        emit finished(result);
    } catch (const std::string &message) {
        // OpenCorr throws std::string, not std::exception.
        emit failed(tr("The engine stopped: %1")
                        .arg(QString::fromStdString(message)));
    } catch (const std::exception &error) {
        emit failed(tr("The engine stopped: %1").arg(QString::fromLatin1(error.what())));
    }
}
