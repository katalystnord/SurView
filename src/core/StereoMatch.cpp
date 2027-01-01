#include "core/StereoMatch.h"

#include "core/Correlation.h"
#include "core/PatternSearch.h"

#include <QThread>

#include <algorithm>
#include <cmath>
#include <map>

#include <omp.h>

using namespace opencorr;
using namespace pattern_search;

struct StereoMeasurer::Private : PatternSearch
{
    StereoCalibration calibration;
    StereoSurface surface;

    StereoMatching reference;
    SpecimenAxes axes;
    std::vector<float> sigma;
    std::vector<MatchPulls> rightPulls;     // of the reference's matches

    // The points asked for come first; those on still ground after them, or the two ends of a length.
    qsizetype asked = 0;
    bool byLength() const { return settings.camerasTurned && !settings.ground.hasGround() && settings.length.isValid(); }
    SiftFeatures2D rightFeatures;           // of the reference
    std::map<std::pair<float, float>, SpacePoint> groundLeft, groundRight;    // its features there

    ChangedPixels differed;     // between the two cameras on the reference

    Private(const StereoCalibration &c, const QVector<QPoint> &p, const StereoMatchSettings &s)
        : calibration(c), surface(c)
    {
        points = p;
        settings = s;
        asked = points.size();
        if (asked > 0 && settings.ground.hasGround())
            points += groundPlaces(settings.ground, settings.subsetRadius, c.leftSize);
        else if (asked > 0 && settings.camerasTurned && settings.length.isValid())
            points += {settings.length.a, settings.length.b};
    }

    static std::unique_ptr<Image2D> photograph(const QString &path, QSize size)
    {
        return read(path, size, tr("The photographs are not the size the cameras were calibrated at."));
    }

    // How deep the surface is, where both photographs of one moment show a feature.
    std::vector<Known> depths(const SiftFeatures2D &leftNow, const SiftFeatures2D &rightNow, const StereoSurface &by,
                              const std::function<void(const Point2D &, const Point2D &, const SpacePoint &)> &each = {}) const
    {
        SIFT2D sift;
        matchFeatures(leftNow, rightNow, sift);
        std::vector<Known> known;
        for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
            const Point2D &l = sift.ref_matched_kp[i], &r = sift.tar_matched_kp[i];
            const SpacePoint place = by.locate({l.x, l.y}, {r.x, r.y});
            if (!place.isMeasured() || !(place.mismatch < kFeatureMismatch))
                continue;
            known.push_back({l, {by.inverseDepth(place)}});
            if (each)
                each(l, r, place);
        }
        if (int(known.size()) < kLeastAround)
            throw tr("Only %1 features were found in both photographs where the calibration allows "
                     "them, too few to begin from. The two may not be of the same moment, or not from "
                     "these cameras.").arg(known.size());
        return known;
    }

    // Where the cameras stand now, near enough to look from: by the reference's features on the
    // still ground, found again. Where that cannot be told, where they stood.
    CamerasMoved roughly(const SiftFeatures2D &leftNow, const SiftFeatures2D &rightNow) const
    {
        QVector<GroundSight> seen;
        const auto look = [&](const SiftFeatures2D &before, const SiftFeatures2D &now, const auto &places, QPointF GroundSight::*in) {
            SIFT2D sift;
            matchFeatures(before, now, sift);
            for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
                const Point2D &from = sift.ref_matched_kp[i], &to = sift.tar_matched_kp[i];
                const auto place = places.find({from.x, from.y});
                if (place == places.end())
                    continue;
                GroundSight one;
                one.place = place->second;
                one.*in = QPointF(to.x, to.y);
                seen.append(one);
            }
        };
        look(leftFeatures, leftNow, groundLeft, &GroundSight::left);
        look(rightFeatures, rightNow, groundRight, &GroundSight::right);
        CamerasMoved cameras = findCameras(calibration, seen, true);
        if (!cameras.isValid()) {
            cameras.left = CameraPlace();
            cameras.right = rightPlace(calibration);
        }
        return cameras;
    }

    // How the cameras point at each other now, near enough to look from.
    CamerasMoved roughlyTurned(const SiftFeatures2D &leftNow, const SiftFeatures2D &rightNow) const
    {
        SIFT2D sift;
        matchFeatures(leftNow, rightNow, sift);
        QVector<GroundSight> seen;
        for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
            const Point2D &l = sift.ref_matched_kp[i], &r = sift.tar_matched_kp[i];
            seen.append({SpacePoint(), QPointF(l.x, l.y), QPointF(r.x, r.y)});
        }
        CamerasMoved cameras = findTurned(calibration, seen, true);
        if (!cameras.isValid())
            cameras.right = rightPlace(calibration);
        return cameras;
    }

    // The points in the right photograph of a moment, given where the left one
    // of that moment has them. `leftNow` null means the reference itself.
    int inRight(Image2D &right, const std::vector<Known> &known, const std::vector<Sighting> *leftNow,
                std::vector<Sighting> &seen, std::vector<SpacePoint> &places, double &usual, int &rounds,
                const std::function<void(double)> &step, const StereoSurface &by)
    {
        const auto nowAt = [&](int i) {
            return leftNow ? seenAt((*leftNow)[i].poi) : QPointF(points.at(i));
        };
        return inRounds(
            right, seen, known,
            [&](int i) { const QPointF p = nowAt(i); return Point2D(float(p.x()), float(p.y())); },
            [&](int i, const std::vector<int> &near, const std::vector<Known> &all, POI2D &poi, int) {
                const QPointF from(points.at(i)), now = nowAt(i);
                const auto depth = fitAround(Point2D(float(now.x()), float(now.y())), all, 0, near,
                                             1e-6 * std::fabs(all[near[0]].value[0]));
                return depth && predict(poi, [&](double dx, double dy) {
                    QPointF pixel = from + QPointF(dx, dy);
                    if (leftNow)
                        pixel += gone((*leftNow)[i].poi, dx, dy);
                    const QPointF off = pixel - now;
                    return by.across(pixel, depth->dot(Eigen::Vector3d(1.0, off.x(), off.y())))
                           - from - QPointF(dx, dy);
                }, settings.subsetRadius);
            },
            [&](int i) {
                const QPointF p = nowAt(i);
                return Known{Point2D(float(p.x()), float(p.y())), {by.inverseDepth(places[i])}};
            },
            [&] { locateAll(by, leftNow, seen, places, usual); }, rounds, step);
    }

    // Where the found points are, by these cameras, and which cannot be there.
    void locateAll(const StereoSurface &by, const std::vector<Sighting> *leftNow, std::vector<Sighting> &seen,
                   std::vector<SpacePoint> &places, double &usual) const
    {
        std::vector<double> mismatches;
        for (size_t i = 0; i < seen.size(); i++) {
            if (!seen[i].found)
                continue;
            const QPointF at = leftNow ? seenAt((*leftNow)[i].poi) : QPointF(points.at(qsizetype(i)));
            const double sure = sigma.empty() || !(sigma[i] > 0.f) ? 1.0 : double(sigma[i]);
            places[i] = by.locate(at, seenAt(seen[i].poi), sure, sure);
            if (places[i].isMeasured()) {
                mismatches.push_back(places[i].mismatch);
            } else {
                seen[i].found = false;
                seen[i].problem = tr("the two sights do not meet in front of the cameras");
            }
        }
        // Judged against the rest: a calibration that is a little off raises
        // the mismatch of every point, and that is not the points' fault.
        usual = middle(mismatches);
        const double limit = std::max(0.3, 5.0 * usual);
        for (size_t i = 0; i < seen.size(); i++) {
            if (seen[i].found && places[i].mismatch > limit) {
                seen[i].found = false;
                seen[i].problem = tr("the match is off the line the cameras allow");
            }
        }
    }

    Eigen::Matrix3d alongAxes() const
    {
        Eigen::Matrix3d along;
        along << Eigen::Map<const Eigen::RowVector3d>(axes.x), Eigen::Map<const Eigen::RowVector3d>(axes.y),
            Eigen::Map<const Eigen::RowVector3d>(axes.z);
        return along;
    }

    // What the cameras' places leave uncertain, added to both figures of a movement.
    void addCameras(StereoMovement &point, const std::array<double, 6> &c, std::vector<double> &along, std::vector<double> &out) const
    {
        Eigen::Matrix3d spread;
        spread << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
        const Eigen::Matrix3d turned = alongAxes() * spread * alongAxes().transpose();
        const double add[6] = {turned(0, 0), turned(0, 1), turned(0, 2), turned(1, 1), turned(1, 2), turned(2, 2)};
        // ⚑ Wrong for all the points together, which stretches nothing between them.
        std::copy_n(point.errors, 6, point.ownErrors);
        for (int k = 0; k < 6; k++) {
            point.movement.covariance[k] += add[k];
            point.errors[k] += add[k];
        }
        along.push_back(std::sqrt(std::max(add[0], add[3])));
        out.push_back(std::sqrt(add[5]));
    }

    QString lostEnd(qsizetype which, const QString &why) const
    {
        return tr("The end of the known length at (%1, %2) was not found: %3. Both cameras have to see it every time, and it needs "
                  "some pattern of its own. Mark another, or take it off.")
            .arg(points.at(which).x()).arg(points.at(which).y()).arg(why);
    }

    // Of a length between two places, what its change since the reference may be off by, as a share of it.
    double lengthSure(const StereoMovement &a, const StereoMovement &b) const
    {
        const Eigen::Vector3d off = alongAxes() * Eigen::Vector3d(b.place.x - a.place.x, b.place.y - a.place.y, b.place.z - a.place.z);
        const Eigen::Vector3d along = off.normalized();
        double squares = 0;
        for (const StereoMovement *end : {&a, &b}) {
            const double *c = end->errors;
            Eigen::Matrix3d spread;
            spread << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
            squares += along.dot(spread * along);
        }
        return std::sqrt(squares) / off.norm();
    }

    // What the movement may be off by. The place on the reference is where one pixel of the
    // left photograph is seen, so there only the match in the right one can be off.
    void movementErrors(StereoMovement &point, const SpacePoint &before, const MatchPulls &rightBefore,
                        const MatchPulls &leftNow, const MatchPulls &rightNow, const StereoSurface &by) const
    {
        if (rightBefore.cols() == 0 || leftNow.cols() == 0 || rightNow.cols() == 0)
            return;
        double was[3][4], now[3][4];
        surface.slopes(before, was);
        by.slopes(point.place, now);
        using Slopes = Eigen::Matrix<double, 3, 4, Eigen::RowMajor>;
        const Eigen::Map<const Slopes> from(&was[0][0]), to(&now[0][0]);
        const Eigen::Matrix<double, 3, Eigen::Dynamic> off =
            to.leftCols<2>() * leftNow + to.rightCols<2>() * rightNow - from.rightCols<2>() * rightBefore;
        const Eigen::Matrix<double, 3, Eigen::Dynamic> turned = alongAxes() * off;
        const Eigen::Matrix3d spread = turned * turned.transpose();
        const double kept[6] = {spread(0, 0), spread(0, 1), spread(0, 2), spread(1, 1), spread(1, 2), spread(2, 2)};
        std::copy_n(kept, 6, point.errors);
        point.error = float(std::max(leftNow.rowwise().norm().maxCoeff(), rightNow.rowwise().norm().maxCoeff()));
    }

};

StereoMeasurer::StereoMeasurer(const StereoCalibration &calibration, const QVector<QPoint> &points,
                               const StereoMatchSettings &settings)
    : d(std::make_unique<Private>(calibration, points, settings))
{
}

StereoMeasurer::~StereoMeasurer() = default;

const StereoMatching &StereoMeasurer::reference() const { return d->reference; }
const SpecimenAxes &StereoMeasurer::axes() const { return d->axes; }

const StereoMatching &StereoMeasurer::setReference(const QString &leftPath, const QString &rightPath,
                                                   const GoOn &goOn)
{
    StereoMatching &result = d->reference;
    result = StereoMatching();
    d->axes = SpecimenAxes();
    d->sigma.clear();
    d->threads = solverThreadCount(QThread::idealThreadCount());
    omp_set_num_threads(d->threads);

    result.problem = inWords([&] {
        if (d->points.isEmpty())
            throw tr("There are no points to measure.");
        const auto step = part(goOn, 0.0, 0.4);
        d->left = Private::photograph(leftPath, d->calibration.leftSize);
        const auto right = Private::photograph(rightPath, d->calibration.rightSize);
#pragma omp parallel sections
        {
#pragma omp section
            d->leftFeatures = Private::featuresOf(*d->left);
#pragma omp section
            d->rightFeatures = Private::featuresOf(*right);
        }
        d->groundLeft.clear();
        d->groundRight.clear();
        const std::vector<Known> known = d->depths(d->leftFeatures, d->rightFeatures, d->surface,
                                                   [&](const Point2D &l, const Point2D &r, const SpacePoint &place) {
            if (isOnGround(d->settings.ground, int(std::lround(l.x)), int(std::lround(l.y)))) {
                d->groundLeft[{l.x, l.y}] = place;
                d->groundRight[{r.x, r.y}] = place;
            }
        });
        result.features = int(known.size());
        step(0.75);

        d->prepareReference(*right);
        step(1.0);

        std::vector<Sighting> seen(size_t(d->points.size()));
        std::vector<SpacePoint> places(seen.size());
        d->inRight(*right, known, nullptr, seen, places, result.mismatch, result.rounds,
                                      part(goOn, 0.4, 0.9), d->surface);

        const Private::Measured byRight = d->again(*right, seen, nullptr, false);
        if (byRight.light.reference)
            d->locateAll(d->surface, nullptr, seen, places, result.mismatch);
        const std::vector<POI2D> queue = d->judged(*right, seen, &byRight);
        result.noise = Uncertainty2D::noiseStdDev(*d->left);
        d->rightPulls = d->pullsIn(*right, seen, &byRight);
        // What the two cameras see differently already, which is no change of the pattern.
        if (d->settings.leaveOutChanged) {
            QuinticBspline there(*right);
            there.prepare();
            d->differed = changedPixels(d->left->eg_mat, there, d->queueOf(seen), d->settings.subsetRadius, 2, d->mask.get(), d->threads);
        }

        for (size_t i = 0; i < seen.size(); i++) {
            StereoMatch point;
            point.left = d->points.at(qsizetype(i));
            point.zncc = seen[i].poi.result.zncc;
            point.problem = seen[i].problem;
            point.secondPass = seen[i].secondPass;
            point.clippedShare = d->clipped(point.left);
            if (d->mask)
                point.validShare = d->mask->validShare(point.left.x(), point.left.y(), d->settings.subsetRadius, d->settings.subsetRadius);
            d->sigma.push_back(0.f);
            if (seen[i].found) {
                point.right = seenAt(seen[i].poi);
                if (queue[i].result.sigma > 0.f)
                    d->sigma.back() = point.sigma = queue[i].result.sigma;
                const double sure = point.sigma > 0.f ? point.sigma : 1.0;
                point.place = d->surface.locate(QPointF(point.left), point.right, sure, sure);
                result.matched += qsizetype(i) < d->asked;
                result.secondPass += qsizetype(i) < d->asked && point.secondPass;
            }
            result.points.append(point);
        }
        if (result.matched == 0)
            throw tr("Nothing in the two photographs could be matched.");
        for (qsizetype i = d->asked; d->byLength() && i < result.points.size(); i++)
            if (!result.points.at(i).isMatched())
                throw d->lostEnd(i, result.points.at(i).problem);
        QVector<SpacePoint> found;
        for (qsizetype i = 0; i < d->asked; i++)
            found.append(result.points.at(i).place);
        d->axes = specimenAxes(found);
        part(goOn, 0.9, 1.0)(1.0);
    });
    return result;
}

StereoFrame StereoMeasurer::measure(const QString &leftImage, const QString &rightImage, const GoOn &goOn)
{
    StereoFrame frame;
    omp_set_num_threads(d->threads);
    frame.problem = inWords([&] {
        if (!d->reference.problem.isEmpty())
            throw d->reference.problem;
        if (!d->axes.isValid())
            throw tr("Too few points were located on the reference to give the specimen axes.");
        const auto left = Private::photograph(leftImage, d->calibration.leftSize);
        const auto right = Private::photograph(rightImage, d->calibration.rightSize);

        std::vector<Sighting> inLeft(size_t(d->points.size()));
        for (size_t i = 0; i < inLeft.size(); i++) {
            if (!d->reference.points.at(qsizetype(i)).isMatched())
                inLeft[i].problem = tr("it was not located on the reference");
        }
        SiftFeatures2D leftFeatures, rightFeatures;
#pragma omp parallel sections
        {
#pragma omp section
            leftFeatures = Private::featuresOf(*left);
#pragma omp section
            rightFeatures = Private::featuresOf(*right);
        }
        d->inLeft(*left, leftFeatures, inLeft, frame.rounds, part(goOn, 0.2, 0.5));
        const Private::Measured byLeft = d->again(*left, inLeft, nullptr, d->settings.leaveOutChanged);
        const WithoutChanged &leftRest = byLeft.rest;
        if (d->settings.lattice.columns > 0) {
            // The left photographs alone show it: what opens on the specimen opens there.
            frame.cracks = d->cracksIn(*left, inLeft, &byLeft);
            frame.cracksLookedFor = true;
        }

        const bool byGround = d->settings.ground.hasGround();
        if (byGround)
            frame.cameras = d->roughly(leftFeatures, rightFeatures);
        const bool bySpeckle = !byGround && d->settings.camerasTurned;
        if (bySpeckle)
            frame.cameras = d->roughlyTurned(leftFeatures, rightFeatures);
        StereoSurface surface = byGround || bySpeckle ? StereoSurface(d->calibration, frame.cameras.left, frame.cameras.right)
                                         : StereoSurface(d->calibration);
        const std::vector<Known> known = d->depths(leftFeatures, rightFeatures, surface);
        std::vector<Sighting> inRight(inLeft.size());
        for (size_t i = 0; i < inLeft.size(); i++) {
            if (!inLeft[i].found)
                inRight[i].problem = inLeft[i].problem.isEmpty() ? tr("too little is known around it to begin from")
                                                                 : inLeft[i].problem;
        }
        std::vector<SpacePoint> places(inLeft.size());
        d->inRight(*right, known, &inLeft, inRight, places, frame.mismatch, frame.rounds, part(goOn, 0.6, 0.85), surface);
        const Private::Measured byRight = d->again(*right, inRight, d->settings.leaveOutChanged ? &d->differed : nullptr,
                                                   d->settings.leaveOutChanged);
        const WithoutChanged &rightRest = byRight.rest;
        frame.changedLight = std::max(byLeft.light.share, byRight.light.share);
        if (byGround) {
            QVector<GroundSight> ground;
            for (size_t i = size_t(d->asked); i < inRight.size(); i++) {
                GroundSight one;
                one.place = d->reference.points.at(qsizetype(i)).place;
                if (inRight[i].found) {
                    one.left = seenAt(inLeft[i].poi);
                    one.right = seenAt(inRight[i].poi);
                }
                ground.append(one);
            }
            frame.cameras = findCameras(d->calibration, ground);
            if (!frame.cameras.problem.isEmpty())
                throw frame.cameras.problem;
            surface = StereoSurface(d->calibration, frame.cameras.left, frame.cameras.right);
        }
        if (bySpeckle) {
            QVector<GroundSight> sights;
            QVector<SpacePoint> before, now;
            for (size_t i = 0; i < size_t(d->asked); i++) {
                if (!inRight[i].found)
                    continue;
                sights.append({SpacePoint(), seenAt(inLeft[i].poi), seenAt(inRight[i].poi)});
                before.append(d->reference.points.at(qsizetype(i)).place);
            }
            const SharedPattern shared(d->settings.subsetRadius, 2);
            frame.cameras = findTurned(d->calibration, sights, false, &shared);
            if (!frame.cameras.problem.isEmpty())
                throw frame.cameras.problem;
            if (d->byLength()) {
                std::array<SpacePoint, 2> was;
                std::array<GroundSight, 2> is;
                for (size_t k = 0; k < 2; k++) {
                    const size_t i = size_t(d->asked) + k;
                    if (!inRight[i].found)
                        throw d->lostEnd(qsizetype(i), inRight[i].problem);
                    was[k] = d->reference.points.at(qsizetype(i)).place;
                    is[k] = {SpacePoint(), seenAt(inLeft[i].poi), seenAt(inRight[i].poi)};
                }
                heldToLength(d->calibration, frame.cameras, was, is);
                if (!frame.cameras.problem.isEmpty())
                    throw frame.cameras.problem;
            }
            surface = StereoSurface(d->calibration, frame.cameras.left, frame.cameras.right);
            for (const GroundSight &one : sights)
                now.append(surface.locate(one.left, one.right));
            heldStill(d->calibration, frame.cameras, before, now);
            surface = StereoSurface(d->calibration, frame.cameras.left, frame.cameras.right);
        }
        // by where the cameras stand, and those found only without what changed
        if (byGround || bySpeckle || d->settings.leaveOutChanged || d->settings.followLight)
            d->locateAll(surface, &inLeft, inRight, places, frame.mismatch);
        frame.changedPattern = std::max(leftRest.share, rightRest.share);
        const std::vector<POI2D> leftJudged = d->judged(*left, inLeft, &byLeft),
                                 rightJudged = d->judged(*right, inRight, &byRight);
        const std::vector<MatchPulls> leftPulls = d->pullsIn(*left, inLeft, &byLeft),
                                      rightPulls = d->pullsIn(*right, inRight, &byRight);

        std::vector<double> camerasAlong, camerasOut;
        for (size_t i = 0; i < size_t(d->asked); i++) {
            StereoMovement point;
            point.problem = inRight[i].problem;
            point.leftZncc = inLeft[i].poi.result.zncc;
            point.rightZncc = inRight[i].poi.result.zncc;
            if (inRight[i].found) {
                point.left = seenAt(inLeft[i].poi);
                point.right = seenAt(inRight[i].poi);
                point.place = places[i];
                point.validShare = d->reference.points.at(qsizetype(i)).validShare;
                const int radius = d->settings.subsetRadius, x = d->points.at(qsizetype(i)).x(), y = d->points.at(qsizetype(i)).y();
                const float whole = point.validShare;
                for (const WithoutChanged *rest : {&leftRest, &rightRest}) {
                    if (rest->without[i])
                        point.validShare = std::min(point.validShare, rest->kept->validShare(x, y, radius, radius));
                }
                point.changedShare = whole - point.validShare;
                frame.changedPoints += point.changedShare > 0.f;
                if (rightRest.without[i]) {
                    // the only one of the two that moved after its place was found
                    const double l = leftJudged[i].result.sigma, r = rightJudged[i].result.sigma;
                    const SpacePoint again = l > 0 && r > 0 ? surface.locate(point.left, point.right, l, r)
                                                            : surface.locate(point.left, point.right);
                    if (again.isMeasured())
                        point.place = again;
                }
                if (point.changedShare > 0.f)
                    point.sigma = std::max(leftJudged[i].result.sigma, rightJudged[i].result.sigma);
                point.secondPass = inLeft[i].secondPass || inRight[i].secondPass;
                const float a = leftJudged[i].result.beta, b = rightJudged[i].result.beta;
                if (a > 0.f && b > 0.f)
                    point.conditioning = std::max(a, b);
                point.movement = d->axes.movement(d->reference.points.at(qsizetype(i)).place, point.place);
                d->movementErrors(point, d->reference.points.at(qsizetype(i)).place, d->rightPulls[i], leftPulls[i],
                                  rightPulls[i], surface);
                if (byGround)
                    d->addCameras(point, spreadFrom(d->calibration, frame.cameras, point.place), camerasAlong, camerasOut);
                frame.measured++;
            }
            frame.points.append(point);
        }
        if (bySpeckle) {
            QVector<GroundSight> sights;
            for (const StereoMovement &point : frame.points)
                if (point.isMeasured())
                    sights.append({SpacePoint(), point.left, point.right});
            QVector<GroundSight> length;
            if (d->byLength()) {
                StereoMovement ends[2];
                for (size_t k = 0; k < 2; k++) {
                    const size_t i = size_t(d->asked) + k;
                    length.append({SpacePoint(), seenAt(inLeft[i].poi), seenAt(inRight[i].poi)});
                    ends[k].place = surface.locate(length.last().left, length.last().right);
                    d->movementErrors(ends[k], d->reference.points.at(qsizetype(i)).place, d->rightPulls[i], leftPulls[i],
                                      rightPulls[i], surface);
                }
                frame.cameras.lengthSure = d->lengthSure(ends[0], ends[1]);
            }
            const TurnUncertain uncertain = turnUncertain(d->calibration, frame.cameras, sights, length);
            frame.stretchUncertain = uncertain.stretch;
            size_t next = 0;
            for (StereoMovement &point : frame.points)
                if (point.isMeasured())
                    d->addCameras(point, uncertain.places[next++], camerasAlong, camerasOut);
        }
        if ((byGround || bySpeckle) && frame.measured > 0) {
            frame.camerasAlong = middle(camerasAlong);
            frame.camerasOut = middle(camerasOut);
        }
        for (size_t i = 0; i < size_t(d->asked); i++) {
            const auto kept = [i](const WithoutChanged &rest) { return rest.stayed.empty() || !rest.stayed[i]; };
            frame.changedTooMuch += frame.points.at(qsizetype(i)).isMeasured() && !(kept(leftRest) && kept(rightRest));
        }
        if (frame.measured == 0)
            throw tr("Nothing of the reference could be found in these photographs.");
        if (d->settings.strain) {
            QVector<SpacePoint> from;
            std::vector<float> least;
            for (qsizetype i = 0; i < frame.points.size(); i++) {
                const StereoMatch &first = d->reference.points.at(i);
                from.append(d->axes.place(first.place));
                least.push_back(std::min({first.zncc, frame.points.at(i).leftZncc, frame.points.at(i).rightZncc}));
            }
            d->strain(frame, from, least);
            // An even stretch is in every strain alike.
            for (StereoMovement &point : frame.points)
                if (bySpeckle && point.strainError >= 0)
                    point.strainError = float(std::hypot(double(point.strainError), frame.stretchUncertain));
        }
        part(goOn, 0.95, 1.0)(1.0);
    });
    return frame;
}

StereoMatching matchStereo(const QString &leftImage, const QString &rightImage,
                           const StereoCalibration &calibration, const QVector<QPoint> &points,
                           const StereoMatchSettings &settings, const std::function<bool(double)> &goOn)
{
    StereoMeasurer one(calibration, points, settings);
    return one.setReference(leftImage, rightImage, goOn);
}
