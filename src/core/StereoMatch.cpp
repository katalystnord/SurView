#include "core/StereoMatch.h"

#include "core/Clipping.h"
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/MatchError.h"
#include "core/RoiDetect.h"
#include "core/StrainError.h"

#include <QCoreApplication>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include <omp.h>

#include "opencorr.h"

using namespace opencorr;

namespace {

constexpr int kAround = 24;             // depths a point's surface is taken from
constexpr int kLeastAround = 6;
constexpr double kFeatureMismatch = 2.0; // px; a feature's place is that rough
constexpr int kRounds = 8;              // of passes over what failed

QString tr(const char *text) { return QCoreApplication::translate("StereoMatch", text); }

// Something known at a pixel, to be carried to the points around it: 1/z, or how
// far that pixel has moved. 1/z and not z, because across a plane 1/z is exactly
// linear in the picture.
struct Known
{
    Point2D at;
    double value[2] = {0.0, 0.0};
};

double middle(std::vector<double> values)
{
    if (values.empty())
        return SpacePoint::kNone;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

// value = c0 + c1 dx + c2 dy about a pixel, from what is known nearest to it. A
// wrong feature match can say anything at all, so each is judged against the
// rest, but never more finely than `least`.
std::optional<Eigen::Vector3d> fitAround(const Point2D &at, const std::vector<Known> &known, int which,
                                         const std::vector<int> &near, double least)
{
    std::vector<int> use = near;
    Eigen::Vector3d fit = Eigen::Vector3d::Zero();
    // The first judgment is by the middle value alone, which a few wrong ones
    // cannot move; the slope across so small a patch is slight beside them.
    for (int round = 0; round < 5; round++) {
        std::vector<double> off, all;
        for (int i : near) {
            const Eigen::Vector3d row(1.0, known[i].at.x - at.x, known[i].at.y - at.y);
            all.push_back(known[i].value[which] - (round == 0 ? 0.0 : row.dot(fit)));
        }
        if (round == 0) {
            const double center = middle(all);
            for (double &value : all)
                value -= center;
        }
        for (double value : all)
            off.push_back(std::fabs(value));
        const double limit = std::max(4.0 * 1.4826 * middle(off), least);
        use.clear();
        for (size_t i = 0; i < near.size(); i++) {
            if (off[i] <= limit)
                use.push_back(near[i]);
        }
        if (int(use.size()) < kLeastAround)
            return std::nullopt;
        Eigen::MatrixXd rows(use.size(), 3);
        Eigen::VectorXd values(use.size());
        for (size_t i = 0; i < use.size(); i++) {
            rows.row(i) << 1.0, known[use[i]].at.x - at.x, known[use[i]].at.y - at.y;
            values(i) = known[use[i]].value[which];
        }
        const Eigen::ColPivHouseholderQR<Eigen::MatrixXd> solver(rows);
        if (solver.rank() < 3)
            return std::nullopt;        // all on a line: no slope across it
        fit = solver.solve(values);
    }
    return fit;
}

// The solver's start, from where the pixels around a point are thought to go.
template <typename Shift> bool predict(POI2D &poi, const Shift &shift, double h)
{
    const QPointF o = shift(0, 0), e = shift(h, 0), w = shift(-h, 0), s = shift(0, h), n = shift(0, -h);
    const QPointF se = shift(h, h), nw = shift(-h, -h), ne = shift(h, -h), sw = shift(-h, h);
    const auto fill = [&](double (QPointF::*c)() const, float *p) {
        p[0] = float((o.*c)());
        p[1] = float(((e.*c)() - (w.*c)()) / (2 * h));
        p[2] = float(((s.*c)() - (n.*c)()) / (2 * h));
        p[3] = float(((e.*c)() + (w.*c)() - 2 * (o.*c)()) / (h * h));
        p[4] = float(((se.*c)() + (nw.*c)() - (ne.*c)() - (sw.*c)()) / (4 * h * h));
        p[5] = float(((s.*c)() + (n.*c)() - 2 * (o.*c)()) / (h * h));
    };
    fill(&QPointF::x, poi.deformation.p);
    fill(&QPointF::y, poi.deformation.p + 6);
    return std::all_of(std::begin(poi.deformation.p), std::end(poi.deformation.p),
                       [](float value) { return std::isfinite(value); });
}

// How far a pixel (dx, dy) from the point has gone, by a solved deformation.
QPointF gone(const POI2D &poi, double dx, double dy)
{
    const float *p = poi.deformation.p;
    const auto along = [&](const float *c) {
        return c[0] + c[1] * dx + c[2] * dy + 0.5 * c[3] * dx * dx + c[4] * dx * dy + 0.5 * c[5] * dy * dy;
    };
    return {along(p), along(p + 6)};
}

// What one photograph shows of the points of the left reference.
struct Sighting
{
    POI2D poi{0, 0};
    QString problem;
    bool found = false;
    bool secondPass = false;
};

QPointF seenAt(const POI2D &poi) { return {double(poi.x) + poi.deformation.u, double(poi.y) + poi.deformation.v}; }

struct Stopped {};

} // namespace

struct StereoMeasurer::Private
{
    StereoCalibration calibration;
    StereoSurface surface;
    QVector<QPoint> points;
    StereoMatchSettings settings;
    int threads = 1;

    StereoMatching reference;
    SpecimenAxes axes;
    std::unique_ptr<Image2D> left;          // the reference; the solver keeps looking at it
    SiftFeatures2D leftFeatures;
    std::unique_ptr<ICGN2D2> solver;
    std::unique_ptr<Uncertainty2D> reliability;
    std::unique_ptr<ValidPixelMask2D> mask;
    std::vector<float> sigma;
    std::vector<MatchPulls> rightPulls;     // of the reference's matches

    Private(const StereoCalibration &c, const QVector<QPoint> &p, const StereoMatchSettings &s)
        : calibration(c), surface(c), points(p), settings(s)
    {
    }

    std::unique_ptr<Image2D> read(const QString &path, QSize size) const
    {
        auto image = std::make_unique<Image2D>(path.toStdString());
        if (image->width <= 0)
            throw tr("%1 could not be read.").arg(path);
        if (!size.isEmpty() && (image->width != size.width() || image->height != size.height()))
            throw tr("The photographs are not the size the cameras were calibrated at.");
        return image;
    }

    // Finding them costs more than all the solving, so each photograph is
    // searched once and used for every match it takes part in.
    static SiftFeatures2D featuresOf(const Image2D &image)
    {
        SiftFeatures2D found;
        SIFT2D().find(image.cv_mat, found);
        return found;
    }

    static void matchFeatures(const SiftFeatures2D &from, const SiftFeatures2D &to, SIFT2D &sift)
    {
        // Its search among the features draws random numbers. The same photographs
        // give the same answer every time, to the last digit.
        cv::setRNGSeed(1);
        sift.match(from, to);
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
                known.push_back({l, {1.0 / place.z, 0.0}});
        }
        if (int(known.size()) < kLeastAround)
            throw tr("Only %1 features were found in both photographs where the calibration allows "
                     "them, too few to begin from. The two may not be of the same moment, or not from "
                     "these cameras.").arg(known.size());
        return known;
    }

    // Looks for every point not yet found or given up on, in rounds: first from
    // the features, then from the solved neighbors of what failed. Returns how
    // many the later rounds added.
    //   at(i)              where to look among what is known
    //   start(i, near, known, poi)   the first guess; false if there is none
    //   learned(i)         what a found point adds to what is known
    //   review()           may take points back
    template <typename At, typename Start, typename Learned, typename Review>
    int inRounds(Image2D &target, std::vector<Sighting> &seen, std::vector<Known> known, const At &at,
                 const Start &start, const Learned &learned, const Review &review,
                 int &rounds, const std::function<void(double)> &step)
    {
        solver->setImages(*left, target);
        solver->prepareTar();
        std::vector<int> wanted;
        for (int i = 0; i < int(seen.size()); i++) {
            if (seen[i].problem.isEmpty())
                wanted.push_back(i);
        }
        const auto count = [&] {
            return int(std::count_if(wanted.begin(), wanted.end(), [&](int i) { return seen[i].found; }));
        };
        int first = 0;
        for (int round = 0; round <= kRounds; round++) {
            std::vector<int> open;
            for (int i : wanted) {
                if (!seen[i].found)
                    open.push_back(i);
            }
            if (open.empty())
                break;
            if (round > 0) {        // from here on by what the solver itself found
                known.clear();
                for (int i : wanted) {
                    if (seen[i].found)
                        known.push_back(learned(i));
                }
            }
            if (int(known.size()) < kLeastAround)
                break;

            std::vector<POI2D> queue(open.size(), POI2D(0, 0));
            std::vector<char> begun(open.size(), 0);
            const int around = std::min(kAround, int(known.size()));
#pragma omp parallel for schedule(dynamic, 64)
            for (int k = 0; k < int(open.size()); k++) {
                const int i = open[k];
                queue[k] = POI2D(points.at(i).x(), points.at(i).y());
                const Point2D here = at(i);
                std::vector<std::pair<float, int>> far(known.size());
                for (int j = 0; j < int(known.size()); j++) {
                    const float dx = known[j].at.x - here.x, dy = known[j].at.y - here.y;
                    far[j] = {dx * dx + dy * dy, j};
                }
                std::nth_element(far.begin(), far.begin() + around - 1, far.end());
                std::vector<int> near;
                for (int j = 0; j < around; j++)
                    near.push_back(far[j].second);
                begun[k] = start(i, near, known, queue[k]);
            }
            std::vector<POI2D> ready;
            std::vector<int> whose;
            for (size_t k = 0; k < open.size(); k++) {
                if (begun[k]) {
                    ready.push_back(queue[k]);
                    whose.push_back(open[k]);
                } else if (seen[open[k]].problem.isEmpty()) {
                    seen[open[k]].problem = tr("too little is known around it to begin from");
                }
            }
            const int before = count();
            solver->compute(ready);
            for (size_t k = 0; k < ready.size(); k++) {
                Sighting &one = seen[whose[k]];
                one.poi = ready[k];
                // Which includes not having settled: the engine marks that here.
                if (!(one.poi.result.zncc >= 0.f))
                    one.problem = int(one.poi.result.zncc) == STATUS_TOO_FEW_VALID_PIXELS
                                      ? tooLittleOutsideTheCuts(settings.minValidShare)
                                      : QString::fromStdString(statusDescription(one.poi.result.zncc));
                else if (one.poi.result.zncc < float(settings.leastCorrelation))
                    one.problem = tr("the photographs do not show the same pattern here");
                else {
                    one.problem.clear();
                    one.found = true;
                    one.secondPass = round > 0;
                }
            }
            review();
            const int after = count();
            if (round == 0)
                first = after;
            rounds = std::max(rounds, round);
            step(double(round + 1) / (kRounds + 1));
            if (round > 0 && after <= before)
                return after - first;
        }
        return count() - first;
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
            [&](int i, const std::vector<int> &near, const std::vector<Known> &all, POI2D &poi) {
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
                return Known{Point2D(float(p.x()), float(p.y())), {1.0 / places[i].z, 0.0}};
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

    // The points of the left reference in a later left photograph.
    void inLeft(Image2D &now, const SiftFeatures2D &features, std::vector<Sighting> &seen, int &rounds, const std::function<void(double)> &step)
    {
        SIFT2D sift;
        matchFeatures(leftFeatures, features, sift);
        std::vector<Known> moved;
        for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
            const Point2D &a = sift.ref_matched_kp[i], &b = sift.tar_matched_kp[i];
            moved.push_back({a, {double(b.x) - a.x, double(b.y) - a.y}});
        }
        if (int(moved.size()) < kLeastAround)
            throw tr("Only %1 features of the left reference photograph were found again in this one, too few "
                     "to begin from.").arg(moved.size());
        inRounds(
            now, seen, moved, [&](int i) { return Point2D(points.at(i).x(), points.at(i).y()); },
            [&](int i, const std::vector<int> &near, const std::vector<Known> &all, POI2D &poi) {
                const Point2D here(points.at(i).x(), points.at(i).y());
                const auto u = fitAround(here, all, 0, near, 0.02), v = fitAround(here, all, 1, near, 0.02);
                return u && v && predict(poi, [&](double dx, double dy) {
                    const Eigen::Vector3d row(1.0, dx, dy);
                    return QPointF(u->dot(row), v->dot(row));
                }, settings.subsetRadius);
            },
            [&](int i) {
                const POI2D &poi = seen[i].poi;
                return Known{Point2D(poi.x, poi.y), {poi.deformation.u, poi.deformation.v}};
            },
            [] {}, rounds, step);
    }

    // How sharply each match is fixed (the engine's beta) in the photograph
    // just searched. The noise floor comes with it, and is the reference's.
    std::vector<POI2D> judged(Image2D &target, const std::vector<Sighting> &seen)
    {
        std::vector<POI2D> queue;
        for (const Sighting &one : seen) {
            queue.push_back(one.poi);
            if (!one.found)
                queue.back().result.zncc = -1.f;
        }
        reliability->setImages(*left, target);
        reliability->prepareTar();
        reliability->compute(queue);
        return queue;
    }

    // How the parts of each subset disagree about the match in this photograph.
    std::vector<MatchPulls> pullsIn(Image2D &target, const std::vector<Sighting> &seen) const
    {
        std::vector<MatchPulls> pulls(seen.size());
        BicubicBspline spline(target);
        spline.prepare();
#pragma omp parallel for schedule(dynamic, 64) num_threads(threads)
        for (size_t i = 0; i < seen.size(); i++) {
            if (seen[i].found)
                pulls[i] = matchPulls(left->eg_mat, spline, seen[i].poi, settings.subsetRadius, 2, mask.get());
        }
        return pulls;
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

    // Of the strain at each point, from what the movements around it may be off by.
    void strainErrors(StereoFrame &frame, const std::vector<POI2DS> &on) const
    {
        const SharedPattern shared(settings.subsetRadius, 2);
#pragma omp parallel for schedule(dynamic, 16) num_threads(threads)
        for (int i = 0; i < int(frame.points.size()); i++) {
            const StereoMovement &point = frame.points.at(i);
            if (!point.hasStrain())
                continue;
            std::vector<int> used;
            Eigen::Vector3d middle = Eigen::Vector3d::Zero();
            for (int j = 0; j < int(on.size()); j++) {
                const QPoint apart = points.at(j) - points.at(i);
                if (std::abs(apart.x()) > point.strainReach + 1 || std::abs(apart.y()) > point.strainReach + 1)
                    continue;
                const POI2DS &near = on[size_t(j)];
                if (std::hypot(apart.x(), apart.y()) > point.strainReach + 1e-3 || !frame.points.at(j).isMeasured()
                    || std::min({near.result.r1r2_zncc, near.result.r1t1_zncc, near.result.r1t2_zncc}) < kStrainFitCorrelationFloor)
                    continue;
                used.push_back(j);
                middle += Eigen::Vector3d(near.ref_coor.x, near.ref_coor.y, near.ref_coor.z);
            }
            if (used.size() < 3)
                continue;
            middle /= double(used.size());
            Eigen::Matrix3d spread = Eigen::Matrix3d::Zero();
            for (int j : used) {
                const Point3D &at = on[size_t(j)].ref_coor;
                const Eigen::Vector3d off = Eigen::Vector3d(at.x, at.y, at.z) - middle;
                spread += off * off.transpose();
            }
            // the plane the strain was fitted in, as the engine lays it
            const Eigen::Vector3d out = Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d>(spread).eigenvectors().col(0);
            const Eigen::Vector3d x = (Eigen::Vector3d::UnitX() - out.x() * out).normalized(), y = out.cross(x);
            QVector<StrainSupport> support;
            for (int j : used) {
                const Point3D &at = on[size_t(j)].ref_coor;
                const Eigen::Vector3d off = Eigen::Vector3d(at.x, at.y, at.z) - middle;
                const double *c = frame.points.at(j).errors;
                Eigen::Matrix3d about;
                about << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
                const double alongX = x.dot(about * x), alongY = y.dot(about * y);
                // not a number stays one, and leaves this strain without an error
                support.append({points.at(j), off.dot(x), off.dot(y), alongX, alongY});
            }
            frame.points[i].strainError = float(strainError(support, shared));
        }
    }

    void strain(StereoFrame &frame) const
    {
        const float none = std::numeric_limits<float>::quiet_NaN();
        std::vector<POI2DS> on;
        for (qsizetype i = 0; i < points.size(); i++) {
            const StereoMovement &point = frame.points.at(i);
            POI2DS poi(float(points.at(i).x()), float(points.at(i).y()));
            // Not-a-number where nothing was measured, which keeps it out of its
            // neighbors' fits and gives it none of its own.
            const SpacePoint from = point.isMeasured() ? axes.place(reference.points.at(i).place) : SpacePoint();
            poi.ref_coor = Point3D(float(from.x), float(from.y), float(from.z));
            poi.deformation.u = float(point.movement.x);
            poi.deformation.v = float(point.movement.y);
            poi.deformation.w = float(point.movement.z);
            poi.result.r1r2_zncc = reference.points.at(i).zncc;
            poi.result.r1t1_zncc = point.leftZncc;
            poi.result.r1t2_zncc = point.rightZncc;
            // The engine leaves them alone where it makes no fit, and an unfitted
            // strain is not a strain of zero.
            poi.strain.exx = poi.strain.eyy = poi.strain.exy = none;
            on.push_back(poi);
        }
        Strain fit(float(settings.strainRadius), settings.strainMinPoints, threads);
        fit.setZnccThreshold(kStrainFitCorrelationFloor);
        fit.setApproximation(settings.strainMeasure == StrainMeasure::GreenLagrange ? 2 : 1);
        fit.prepare(on);
        fit.compute(on);
        for (qsizetype i = 0; i < points.size(); i++) {
            StereoMovement &point = frame.points[i];
            const StrainVector3D &e = on[size_t(i)].strain;
            if (!point.isMeasured() || !std::isfinite(e.exx) || !std::isfinite(e.eyy) || !std::isfinite(e.exy))
                continue;
            point.exx = e.exx;
            point.eyy = e.eyy;
            point.exy = e.exy;
            point.strainReach = on[size_t(i)].strain_reach;
            frame.strained++;
        }
        strainErrors(frame, on);
    }
};

namespace {

// Runs the work and turns whatever stops it into words.
template <typename Work> QString inWords(const Work &work)
{
    try {
        work();
        return {};
    } catch (const Stopped &) {
        return tr("Stopped.");
    } catch (const QString &why) {
        return why;
    } catch (const std::string &why) {
        return QString::fromStdString(why);
    } catch (const std::exception &why) {
        return QString::fromLatin1(why.what());
    }
}

// A stretch of the whole, for a step that counts from 0 to 1 itself.
std::function<void(double)> part(const StereoMeasurer::GoOn &goOn, double from, double to)
{
    return [=](double done) {
        if (goOn && !goOn(from + (to - from) * done))
            throw Stopped();
    };
}

} // namespace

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
    const int radius = d->settings.subsetRadius;

    result.problem = inWords([&] {
        if (d->points.isEmpty())
            throw tr("There are no points to measure.");
        const auto step = part(goOn, 0.0, 0.4);
        d->left = d->read(leftPath, d->calibration.leftSize);
        const auto right = d->read(rightPath, d->calibration.rightSize);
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

        // Second order, because perspective bends a patch.
        d->solver = std::make_unique<ICGN2D2>(radius, radius, float(d->settings.convergence),
                                              float(d->settings.maxIterations), d->threads);
        d->solver->setImages(*d->left, *right);
        d->mask.reset();
        if (d->settings.cuts.isValid() && d->settings.cuts.hasCuts()) {
            d->mask = std::make_unique<ValidPixelMask2D>(
                *engineRegion(d->settings.cuts, QSize(d->left->width, d->left->height)), d->left->width,
                d->left->height, kMaskPullIn);
        }
        const float share = float(d->settings.minValidShare);
        d->solver->setValidPixels(d->mask.get(), share);
        d->solver->prepareRef();
        step(1.0);

        std::vector<Sighting> seen(size_t(d->points.size()));
        std::vector<SpacePoint> places(seen.size());
        result.secondPass = d->inRight(*right, known, nullptr, seen, places, result.mismatch, result.rounds,
                                      part(goOn, 0.4, 0.9));

        // The noise floor is of the reference patch, the same in every photograph
        // it is looked for in.
        d->reliability = std::make_unique<Uncertainty2D>(radius, radius, d->threads);
        d->reliability->setImages(*d->left, *right);
        d->reliability->setValidPixels(d->mask.get(), share);
        d->reliability->prepareRef();
        const std::vector<POI2D> queue = d->judged(*right, seen);
        result.noise = Uncertainty2D::noiseStdDev(*d->left);
        d->rightPulls = d->pullsIn(*right, seen);

        const Image2D &leftImage = *d->left;
        const double darkest = double(leftImage.eg_mat.minCoeff()), brightest = double(leftImage.eg_mat.maxCoeff());
        const auto pixel = [&leftImage](int x, int y) { return double(leftImage.eg_mat(y, x)); };

        for (size_t i = 0; i < seen.size(); i++) {
            StereoMatch point;
            point.left = d->points.at(qsizetype(i));
            point.zncc = seen[i].poi.result.zncc;
            point.problem = seen[i].problem;
            point.secondPass = seen[i].secondPass;
            point.clippedShare = float(clippedShare(pixel, leftImage.width, leftImage.height, point.left.x(),
                                                    point.left.y(), radius, darkest, brightest));
            if (d->mask)
                point.validShare = d->mask->validShare(point.left.x(), point.left.y(), radius, radius);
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
        const auto left = d->read(leftImage, d->calibration.leftSize);
        const auto right = d->read(rightImage, d->calibration.rightSize);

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

        const std::vector<Known> known = d->depths(leftFeatures, rightFeatures);
        std::vector<Sighting> inRight(inLeft.size());
        for (size_t i = 0; i < inLeft.size(); i++) {
            if (!inLeft[i].found)
                inRight[i].problem = inLeft[i].problem.isEmpty() ? tr("too little is known around it to begin from")
                                                                 : inLeft[i].problem;
        }
        std::vector<SpacePoint> places(inLeft.size());
        d->inRight(*right, known, &inLeft, inRight, places, frame.mismatch, frame.rounds, part(goOn, 0.6, 0.85));
        const std::vector<POI2D> leftJudged = d->judged(*left, inLeft), rightJudged = d->judged(*right, inRight);
        const std::vector<MatchPulls> leftPulls = d->pullsIn(*left, inLeft), rightPulls = d->pullsIn(*right, inRight);

        for (size_t i = 0; i < inLeft.size(); i++) {
            StereoMovement point;
            point.problem = inRight[i].problem;
            point.leftZncc = inLeft[i].poi.result.zncc;
            point.rightZncc = inRight[i].poi.result.zncc;
            if (inRight[i].found) {
                point.left = seenAt(inLeft[i].poi);
                point.right = seenAt(inRight[i].poi);
                point.place = places[i];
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
        if (frame.measured == 0)
            throw tr("Nothing of the reference could be found in these photographs.");
        if (d->settings.strain)
            d->strain(frame);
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
