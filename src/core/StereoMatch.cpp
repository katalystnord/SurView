#include "core/StereoMatch.h"

#include "core/Correlation.h"

#include <QCoreApplication>
#include <QThread>

#include <algorithm>
#include <cmath>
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

// How deep the surface is at a pixel. 1/z and not z, because across a plane 1/z
// is exactly linear in the picture.
struct Depth
{
    Point2D at;
    double inverse = 0.0;
};

double middle(std::vector<double> values)
{
    if (values.empty())
        return SpacePoint::kNone;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

// 1/z = c0 + c1 dx + c2 dy about a pixel, from the depths nearest to it. A
// wrong feature match has any depth at all, so each is judged against the rest.
std::optional<Eigen::Vector3d> surfaceAround(const Point2D &at, const std::vector<Depth> &depths,
                                             const std::vector<int> &near)
{
    std::vector<int> use = near;
    Eigen::Vector3d fit = Eigen::Vector3d::Zero();
    // The first judgment is by the middle depth alone, which a few wrong ones
    // cannot move; the slope across so small a patch is slight beside them.
    for (int round = 0; round < 5; round++) {
        std::vector<double> off, all;
        for (int i : near) {
            const Eigen::Vector3d row(1.0, depths[i].at.x - at.x, depths[i].at.y - at.y);
            all.push_back(depths[i].inverse - (round == 0 ? 0.0 : row.dot(fit)));
        }
        if (round == 0) {
            const double center = middle(all);
            for (double &value : all)
                value -= center;
        }
        for (double value : all)
            off.push_back(std::fabs(value));
        const double limit = std::max(4.0 * 1.4826 * middle(off), 1e-6 * std::fabs(depths[near[0]].inverse));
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
            rows.row(i) << 1.0, depths[use[i]].at.x - at.x, depths[use[i]].at.y - at.y;
            values(i) = depths[use[i]].inverse;
        }
        const Eigen::ColPivHouseholderQR<Eigen::MatrixXd> solver(rows);
        if (solver.rank() < 3)
            return std::nullopt;        // all on a line: no slope across it
        fit = solver.solve(values);
    }
    return fit;
}

// What the left patch looks like to the right camera, as the solver's start.
bool predict(POI2D &poi, const StereoSurface &surface, const Eigen::Vector3d &depth, double reach)
{
    const auto shift = [&](double dx, double dy) {
        const QPointF left(poi.x + dx, poi.y + dy);
        return surface.across(left, depth.dot(Eigen::Vector3d(1.0, dx, dy))) - left;
    };
    const double h = reach;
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

} // namespace

StereoMatching matchStereo(const QString &leftImage, const QString &rightImage,
                           const StereoCalibration &calibration, const QVector<QPoint> &points,
                           const StereoMatchSettings &settings, const std::function<bool(double)> &goOn)
{
    StereoMatching result;
    if (points.isEmpty()) {
        result.problem = tr("There are no points to measure.");
        return result;
    }
    const int threads = solverThreadCount(QThread::idealThreadCount());
    omp_set_num_threads(threads);
    const auto stopped = [&](double done) {
        if (!goOn || goOn(done))
            return false;
        result.problem = tr("Stopped.");
        return true;
    };

    try {
        Image2D left(leftImage.toStdString()), right(rightImage.toStdString());
        const auto wrongSize = [](const Image2D &image, QSize size) {
            return !size.isEmpty() && (image.width != size.width() || image.height != size.height());
        };
        if (left.width <= 0 || right.width <= 0) {
            result.problem = tr("%1 could not be read.").arg(left.width <= 0 ? leftImage : rightImage);
            return result;
        }
        if (wrongSize(left, calibration.leftSize) || wrongSize(right, calibration.rightSize)) {
            result.problem = tr("The photographs are not the size the cameras were calibrated at.");
            return result;
        }

        const StereoSurface surface(calibration);
        SIFT2D sift;
        sift.setImages(left, right);
        sift.prepare();
        // Its search among the features draws random numbers. The same photographs
        // give the same answer every time, to the last digit.
        cv::setRNGSeed(1);
        sift.compute();
        std::vector<Depth> depths;
        for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
            const Point2D &l = sift.ref_matched_kp[i], &r = sift.tar_matched_kp[i];
            const SpacePoint place = surface.locate({l.x, l.y}, {r.x, r.y});
            if (place.isMeasured() && place.mismatch < kFeatureMismatch)
                depths.push_back({l, 1.0 / place.z});
        }
        result.features = int(depths.size());
        if (result.features < kLeastAround) {
            result.problem = tr("Only %1 features were found in both photographs where the calibration allows "
                                "them, too few to begin from. The two may not be of the same moment, or not from "
                                "these cameras.").arg(result.features);
            return result;
        }
        if (stopped(0.3))
            return result;

        // Second order, because perspective bends a patch.
        ICGN2D2 solver(settings.subsetRadius, settings.subsetRadius, float(settings.convergence),
                       float(settings.maxIterations), threads);
        solver.setImages(left, right);
        solver.prepare();
        Uncertainty2D noise(settings.subsetRadius, settings.subsetRadius, threads);
        noise.setImages(left, right);
        noise.prepare();
        if (stopped(0.4))
            return result;

        result.points.resize(points.size());
        for (qsizetype i = 0; i < points.size(); i++) {
            result.points[i].left = points.at(i);
            result.points[i].problem = tr("The surface around it is not known.");
        }

        for (int round = 0; round <= kRounds; round++) {
            std::vector<int> open;
            for (int i = 0; i < int(points.size()); i++) {
                if (!result.points.at(i).isMatched())
                    open.push_back(i);
            }
            if (open.empty())
                break;
            if (round > 0) {        // from here on by what the solver itself found
                depths.clear();
                for (const StereoMatch &point : result.points) {
                    if (point.isMatched())
                        depths.push_back({Point2D(point.left.x(), point.left.y()), 1.0 / point.place.z});
                }
            }
            if (int(depths.size()) < kLeastAround)
                break;

            std::vector<POI2D> queue(open.size(), POI2D(0, 0));
            std::vector<char> begun(open.size(), 0);
            const int around = std::min(kAround, int(depths.size()));
#pragma omp parallel for schedule(dynamic, 64)
            for (int k = 0; k < int(open.size()); k++) {
                const QPoint &at = points.at(open[k]);
                queue[k] = POI2D(at.x(), at.y());
                std::vector<std::pair<float, int>> far(depths.size());
                for (int j = 0; j < int(depths.size()); j++) {
                    const float dx = depths[j].at.x - at.x(), dy = depths[j].at.y - at.y();
                    far[j] = {dx * dx + dy * dy, j};
                }
                std::nth_element(far.begin(), far.begin() + around - 1, far.end());
                std::vector<int> near;
                for (int j = 0; j < around; j++)
                    near.push_back(far[j].second);
                if (const auto depth = surfaceAround(queue[k], depths, near))
                    begun[k] = predict(queue[k], surface, *depth, settings.subsetRadius);
            }
            std::vector<POI2D> ready;
            std::vector<int> whose;
            for (size_t k = 0; k < open.size(); k++) {
                if (begun[k]) {
                    ready.push_back(queue[k]);
                    whose.push_back(open[k]);
                }
            }
            solver.compute(ready);
            noise.compute(ready);

            int gained = 0;
            for (size_t k = 0; k < ready.size(); k++) {
                const POI2D &poi = ready[k];
                StereoMatch &point = result.points[whose[k]];
                point.zncc = poi.result.zncc;
                if (!(poi.result.zncc >= 0.f)) {
                    point.problem = QString::fromStdString(statusDescription(poi.result.zncc));
                    continue;
                }
                if (poi.result.zncc < float(settings.leastCorrelation)) {
                    point.problem = tr("The two cameras do not show the same pattern here.");
                    continue;
                }
                point.right = QPointF(double(poi.x) + poi.deformation.u, double(poi.y) + poi.deformation.v);
                point.sigma = poi.result.sigma > 0.f ? poi.result.sigma : 0.f;
                // The left pixel is where it is by definition; all the
                // uncertainty is in where the right camera has it.
                const double sure = point.sigma > 0.f ? point.sigma : 1.0;
                point.place = surface.locate(QPointF(point.left), point.right, sure, sure);
                if (!point.place.isMeasured()) {
                    point.problem = tr("The two sights do not meet in front of the cameras.");
                    continue;
                }
                point.problem.clear();
                gained++;
            }

            // Judged against the rest: a calibration that is a little off raises
            // the mismatch of every point, and that is not the points' fault.
            std::vector<double> mismatches;
            for (const StereoMatch &point : result.points) {
                if (point.isMatched())
                    mismatches.push_back(point.place.mismatch);
            }
            result.mismatch = middle(mismatches);
            const double limit = std::max(0.3, 5.0 * result.mismatch);
            for (int i : whose) {
                StereoMatch &point = result.points[i];
                if (point.isMatched() && point.place.mismatch > limit) {
                    point.problem = tr("The match is %1 px off the line the cameras allow.")
                                        .arg(point.place.mismatch, 0, 'f', 2);
                    point.place = SpacePoint();
                    gained--;
                }
            }
            if (round > 0)
                result.secondPass += gained;
            if (stopped(0.6 + 0.4 * (round + 1) / (kRounds + 1)))
                return result;
            if (round > 0 && gained == 0)
                break;
        }
        for (StereoMatch &point : result.points) {
            if (point.isMatched())
                result.matched++;
            else
                point.place = SpacePoint();
        }
        if (result.matched == 0)
            result.problem = tr("Nothing in the two photographs could be matched.");
    } catch (const std::string &why) {
        result.problem = QString::fromStdString(why);
    } catch (const std::exception &why) {
        result.problem = QString::fromLatin1(why.what());
    }
    return result;
}
