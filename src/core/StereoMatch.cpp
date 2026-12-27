#include "core/StereoMatch.h"

#include "core/Correlation.h"
#include "core/PatternSearch.h"

#include <QThread>

#include <algorithm>
#include <cmath>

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

    ChangedPixels differed;     // between the two cameras on the reference

    Private(const StereoCalibration &c, const QVector<QPoint> &p, const StereoMatchSettings &s)
        : calibration(c), surface(c)
    {
        points = p;
        settings = s;
    }

    static std::unique_ptr<Image2D> photograph(const QString &path, QSize size)
    {
        return read(path, size, tr("The photographs are not the size the cameras were calibrated at."));
    }

    // How deep the surface is, where both photographs of one moment show a feature.
    std::vector<Known> depths(const SiftFeatures2D &leftNow, const SiftFeatures2D &rightNow) const
    {
        SIFT2D sift;
        matchFeatures(leftNow, rightNow, sift);
        std::vector<Known> known;
        for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
            const Point2D &l = sift.ref_matched_kp[i], &r = sift.tar_matched_kp[i];
            const SpacePoint place = surface.locate({l.x, l.y}, {r.x, r.y});
            if (place.isMeasured() && place.mismatch < kFeatureMismatch)
                known.push_back({l, {1.0 / place.z}});
        }
        if (int(known.size()) < kLeastAround)
            throw tr("Only %1 features were found in both photographs where the calibration allows "
                     "them, too few to begin from. The two may not be of the same moment, or not from "
                     "these cameras.").arg(known.size());
        return known;
    }

    // The points in the right photograph of a moment, given where the left one
    // of that moment has them. `leftNow` null means the reference itself.
    int inRight(Image2D &right, const std::vector<Known> &known, const std::vector<Sighting> *leftNow,
                std::vector<Sighting> &seen, std::vector<SpacePoint> &places, double &usual, int &rounds,
                const std::function<void(double)> &step)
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
                    return surface.across(pixel, depth->dot(Eigen::Vector3d(1.0, off.x(), off.y())))
                           - from - QPointF(dx, dy);
                }, settings.subsetRadius);
            },
            [&](int i) {
                const QPointF p = nowAt(i);
                return Known{Point2D(float(p.x()), float(p.y())), {1.0 / places[i].z}};
            },
            [&] {
                std::vector<double> mismatches;
                for (size_t i = 0; i < seen.size(); i++) {
                    if (!seen[i].found)
                        continue;
                    if (sigma.empty() || !(sigma[i] > 0.f))
                        places[i] = surface.locate(nowAt(int(i)), seenAt(seen[i].poi));
                    else
                        places[i] = surface.locate(nowAt(int(i)), seenAt(seen[i].poi), sigma[i], sigma[i]);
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
            },
            rounds, step);
    }

    // What the movement may be off by. The place on the reference is where one pixel of the
    // left photograph is seen, so there only the match in the right one can be off.
    void movementErrors(StereoMovement &point, const SpacePoint &before, const MatchPulls &rightBefore,
                        const MatchPulls &leftNow, const MatchPulls &rightNow) const
    {
        if (rightBefore.cols() == 0 || leftNow.cols() == 0 || rightNow.cols() == 0)
            return;
        double was[3][4], now[3][4];
        surface.slopes(before, was);
        surface.slopes(point.place, now);
        using Slopes = Eigen::Matrix<double, 3, 4, Eigen::RowMajor>;
        const Eigen::Map<const Slopes> from(&was[0][0]), to(&now[0][0]);
        const Eigen::Matrix<double, 3, Eigen::Dynamic> off =
            to.leftCols<2>() * leftNow + to.rightCols<2>() * rightNow - from.rightCols<2>() * rightBefore;
        Eigen::Matrix3d along;
        along << Eigen::Map<const Eigen::RowVector3d>(axes.x), Eigen::Map<const Eigen::RowVector3d>(axes.y),
            Eigen::Map<const Eigen::RowVector3d>(axes.z);
        const Eigen::Matrix<double, 3, Eigen::Dynamic> turned = along * off;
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
        SiftFeatures2D rightFeatures;
#pragma omp parallel sections
        {
#pragma omp section
            d->leftFeatures = Private::featuresOf(*d->left);
#pragma omp section
            rightFeatures = Private::featuresOf(*right);
        }
        const std::vector<Known> known = d->depths(d->leftFeatures, rightFeatures);
        result.features = int(known.size());
        step(0.75);

        d->prepareReference(*right);
        step(1.0);

        std::vector<Sighting> seen(size_t(d->points.size()));
        std::vector<SpacePoint> places(seen.size());
        result.secondPass = d->inRight(*right, known, nullptr, seen, places, result.mismatch, result.rounds,
                                      part(goOn, 0.4, 0.9));

        const std::vector<POI2D> queue = d->judged(*right, seen);
        result.noise = Uncertainty2D::noiseStdDev(*d->left);
        d->rightPulls = d->pullsIn(*right, seen);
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
                result.matched++;
            }
            result.points.append(point);
        }
        if (result.matched == 0)
            throw tr("Nothing in the two photographs could be matched.");
        QVector<SpacePoint> found;
        for (const StereoMatch &point : std::as_const(result.points))
            found.append(point.place);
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
        WithoutChanged leftRest, rightRest;
        leftRest.without.assign(inLeft.size(), 0);
        rightRest.without.assign(inLeft.size(), 0);
        if (d->settings.leaveOutChanged)
            leftRest = d->leaveOut(*left, inLeft, nullptr);

        const std::vector<Known> known = d->depths(leftFeatures, rightFeatures);
        std::vector<Sighting> inRight(inLeft.size());
        for (size_t i = 0; i < inLeft.size(); i++) {
            if (!inLeft[i].found)
                inRight[i].problem = inLeft[i].problem.isEmpty() ? tr("too little is known around it to begin from")
                                                                 : inLeft[i].problem;
        }
        std::vector<SpacePoint> places(inLeft.size());
        d->inRight(*right, known, &inLeft, inRight, places, frame.mismatch, frame.rounds, part(goOn, 0.6, 0.85));
        if (d->settings.leaveOutChanged)
            rightRest = d->leaveOut(*right, inRight, &d->differed);
        frame.changedPattern = std::max(leftRest.share, rightRest.share);
        const std::vector<POI2D> leftJudged = d->judged(*left, inLeft, &leftRest),
                                 rightJudged = d->judged(*right, inRight, &rightRest);
        const std::vector<MatchPulls> leftPulls = d->pullsIn(*left, inLeft, &leftRest),
                                      rightPulls = d->pullsIn(*right, inRight, &rightRest);

        for (size_t i = 0; i < inLeft.size(); i++) {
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
                    const SpacePoint again = l > 0 && r > 0 ? d->surface.locate(point.left, point.right, l, r)
                                                            : d->surface.locate(point.left, point.right);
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
                                  rightPulls[i]);
                frame.measured++;
            }
            frame.points.append(point);
        }
        for (size_t i = 0; i < inLeft.size(); i++) {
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
