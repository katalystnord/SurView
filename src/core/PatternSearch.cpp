#include "core/PatternSearch.h"

#include "core/Clipping.h"
#include "core/Correlation.h"
#include "core/Masking.h"
#include "core/RoiDetect.h"
#include "core/StrainError.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace opencorr;

namespace pattern_search {

namespace {

constexpr int kAround = 24;             // depths a point's surface is taken from
constexpr int kRounds = 8;              // of passes over what failed

// Of the strain at each point, from what the movements around it may be off by.
void strainErrors(StereoFrame &frame, const std::vector<POI2DS> &on, const QVector<QPoint> &points,
                  const StereoMatchSettings &settings, const ValidPixelMask2D *ground, int threads)
{
    const SharedPattern shared(settings.subsetRadius, 2);
    std::vector<StrainBend> bends(size_t(frame.points.size()));
#pragma omp parallel for schedule(dynamic, 16) num_threads(threads)
    for (int i = 0; i < int(frame.points.size()); i++) {
        const StereoMovement &point = frame.points.at(i);
        if (!point.hasStrain())
            continue;
        const int around = int(std::ceil(settings.strainRadius));
        Eigen::MatrixXf same;
        const bool parted = ground && ground->fillWeight(points.at(i).x(), points.at(i).y(), around, around, same) < same.size();
        std::vector<int> used;
        Eigen::Vector3d middle = Eigen::Vector3d::Zero();
        for (int j = 0; j < int(on.size()); j++) {
            const QPoint apart = points.at(j) - points.at(i);
            if (std::abs(apart.x()) > point.strainReach + 1 || std::abs(apart.y()) > point.strainReach + 1)
                continue;
            if (parted && (std::abs(apart.x()) > around || std::abs(apart.y()) > around || same(apart.y() + around, apart.x() + around) == 0.f))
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
            const StereoMovement &its = frame.points.at(j);
            const double *c = std::isfinite(its.ownErrors[0]) ? its.ownErrors : its.errors;
            Eigen::Matrix3d about;
            about << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
            const double alongX = x.dot(about * x), alongY = y.dot(about * y);
            // not a number stays one, and leaves this strain without an error
            const Eigen::Vector3d gone(its.movement.x, its.movement.y, its.movement.z);
            support.append({points.at(j), off.dot(x), off.dot(y), alongX, alongY, gone.dot(x), gone.dot(y)});
        }
        frame.points[i].strainError = float(strainError(support, shared));
        // asked about the point itself, which at an edge is not the middle of them
        const Point3D &here = on[size_t(i)].ref_coor;
        const Eigen::Vector3d own = Eigen::Vector3d(here.x, here.y, here.z) - middle;
        for (StrainSupport &one : support) {
            one.x -= own.dot(x);
            one.y -= own.dot(y);
        }
        bends[size_t(i)] = strainBend(support, shared);
        frame.points[i].strainFlattened = flattened(bends[size_t(i)]);
    }
    frame.leastFlatteningSeen = leastSeen(bends);
}

} // namespace

QString tr(const char *text) { return QCoreApplication::translate("StereoMatch", text); }

double middle(std::vector<double> values)
{
    if (values.empty())
        return SpacePoint::kNone;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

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

QPointF gone(const POI2D &poi, double dx, double dy)
{
    const float *p = poi.deformation.p;
    const auto along = [&](const float *c) {
        return c[0] + c[1] * dx + c[2] * dy + 0.5 * c[3] * dx * dx + c[4] * dx * dy + 0.5 * c[5] * dy * dy;
    };
    return {along(p), along(p + 6)};
}

QPointF seenAt(const POI2D &poi) { return {double(poi.x) + poi.deformation.u, double(poi.y) + poi.deformation.v}; }

QString inWords(const std::function<void()> &work)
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

Step part(const std::function<bool(double)> &goOn, double from, double to)
{
    return [=](double done) {
        if (goOn && !goOn(from + (to - from) * done))
            throw Stopped();
    };
}

std::unique_ptr<Image2D> PatternSearch::read(const QString &path, QSize size, const QString &otherSize)
{
    auto image = std::make_unique<Image2D>(path.toStdString());
    if (image->width <= 0)
        throw tr("%1 could not be read.").arg(path);
    if (!size.isEmpty() && (image->width != size.width() || image->height != size.height()))
        throw otherSize;
    return image;
}

SiftFeatures2D PatternSearch::featuresOf(const Image2D &image)
{
    SiftFeatures2D found;
    SIFT2D().find(image.cv_mat, found);
    return found;
}

void PatternSearch::matchFeatures(const SiftFeatures2D &from, const SiftFeatures2D &to, SIFT2D &sift)
{
    // Its search among the features draws random numbers. The same photographs
    // give the same answer every time, to the last digit.
    cv::setRNGSeed(1);
    sift.match(from, to);
}

void PatternSearch::prepareReference(Image2D &target)
{
    const int radius = settings.subsetRadius;
    // Second order, because perspective bends a patch.
    solver = std::make_unique<ICGN2D2>(radius, radius, float(settings.convergence), float(settings.maxIterations), threads);
    solver->setImages(*left, target);
    mask.reset();
    if (settings.cuts.isValid() && settings.cuts.hasCuts()) {
        mask = std::make_unique<ValidPixelMask2D>(*engineRegion(settings.cuts, QSize(left->width, left->height)),
                                                  left->width, left->height, kMaskPullIn);
    }
    const float share = float(settings.minValidShare);
    solver->setValidPixels(mask.get(), share);
    solver->prepareRef();
    // The noise floor is of the reference patch, the same in every photograph
    // it is looked for in.
    reliability = std::make_unique<Uncertainty2D>(radius, radius, threads);
    reliability->setImages(*left, target);
    reliability->setValidPixels(mask.get(), share);
    reliability->prepareRef();
    m_darkest = double(left->eg_mat.minCoeff());
    m_brightest = double(left->eg_mat.maxCoeff());
}

float PatternSearch::clipped(QPoint point) const
{
    const Image2D &image = *left;
    return float(clippedShare([&image](int x, int y) { return double(image.eg_mat(y, x)); }, image.width, image.height,
                              point.x(), point.y(), settings.subsetRadius, m_darkest, m_brightest));
}

int PatternSearch::inRounds(Image2D &target, std::vector<Sighting> &seen, std::vector<Known> known, const At &at,
                            const Start &start, const std::function<Known(int)> &learned,
                            const std::function<void()> &review, int &rounds, const Step &step)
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
            begun[k] = start(i, near, known, queue[k], round);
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

void PatternSearch::inLeft(Image2D &now, const SiftFeatures2D &features, std::vector<Sighting> &seen, int &rounds,
                           const Step &step)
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
        [&](int i, const std::vector<int> &near, const std::vector<Known> &all, POI2D &poi, int) {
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

std::vector<POI2D> PatternSearch::queueOf(const std::vector<Sighting> &seen) const
{
    std::vector<POI2D> queue;
    for (const Sighting &one : seen) {
        queue.push_back(one.poi);
        if (!one.found)
            queue.back().result.zncc = -1.f;
    }
    return queue;
}

WithoutChanged PatternSearch::leaveOut(Image2D &on, Image2D &target, std::vector<Sighting> &seen, const ChangedPixels *before)
{
    std::vector<POI2D> queue = queueOf(seen);
    GivenUp poor{std::vector<char>(seen.size(), 0), float(settings.leastCorrelation)};
    for (size_t i = 0; i < seen.size(); i++) {
        const float zncc = seen[i].poi.result.zncc;
        // Below zero it never settled, for the same reason; at zero it was not looked for.
        if (!seen[i].found && zncc != 0.f && zncc < poor.least) {
            poor.points[i] = 1;
            queue[i].result.zncc = std::max(zncc, 1e-6f);
        }
    }
    solver->setImages(on, target);
    if (&on != left.get())
        solver->prepareRef();
    solver->prepareTar();
    const float share = float(settings.minValidShare);
    WithoutChanged rest = leaveOutChanged(on, target, queue, settings.subsetRadius, 2, mask.get(), before, threads,
                                          [&](const ValidPixelMask2D &kept, std::vector<POI2D> &again) {
        solver->setValidPixels(&kept, share);
        solver->compute(again);
        return true;
    }, &poor);
    solver->setValidPixels(mask.get(), share);
    for (size_t i = 0; i < seen.size(); i++) {
        if (!rest.without[i])
            continue;
        seen[i].poi = queue[i];
        if (!seen[i].found) {
            seen[i].found = seen[i].secondPass = true;
            seen[i].problem.clear();
        }
    }
    if (&on != left.get()) {
        solver->setImages(*left, target);
        solver->prepareRef();
    }
    return rest;
}

PatternSearch::Measured PatternSearch::again(Image2D &target, std::vector<Sighting> &seen, const ChangedPixels *before, bool worn)
{
    Measured by;
    by.rest.without.assign(seen.size(), 0);
    if (worn)
        by.rest = leaveOut(*left, target, seen, before);
    if (!settings.followLight)
        return by;
    const float share = float(settings.minValidShare);
    const auto follow = [&] {
        std::vector<POI2D> queue = queueOf(seen);
        solver->setImages(*left, target);
        solver->prepareTar();
        const auto without = [&](int i) { return bool(by.rest.without[size_t(i)]); };
        ChangedLight light = followLight(*left, target, queue, settings.subsetRadius, 2,
                                         [&](int i) { return without(i) ? by.rest.kept.get() : mask.get(); }, threads,
                                         [&](Image2D &made, const std::vector<int> &which, std::vector<POI2D> &points) {
            solver->setImages(made, target);
            solver->prepareRef();
            for (const bool worn_ : {false, true}) {
                std::vector<size_t> some;
                std::vector<POI2D> these;
                for (size_t k = 0; k < which.size(); k++)
                    if (without(which[k]) == worn_) {
                        some.push_back(k);
                        these.push_back(points[k]);
                    }
                solver->setValidPixels(worn_ ? by.rest.kept.get() : mask.get(), share);
                solver->compute(these);
                for (size_t k = 0; k < some.size(); k++)
                    points[some[k]] = these[k];
            }
            return true;
        });
        solver->setValidPixels(mask.get(), share);
        if (!light.reference)
            return false;
        solver->setImages(*left, target);
        solver->prepareRef();
        for (size_t i = 0; i < seen.size(); i++)
            if (seen[i].found && queue[i].result.zncc > 0.f)
                seen[i].poi = queue[i];
        by.light = std::move(light);
        return true;
    };
    // What wore off shows better once the light is the same, and the light once that is left out.
    if (follow() && worn) {
        by.rest = leaveOut(*by.light.reference, target, seen, before);
        follow();
    }
    return by;
}

std::vector<POI2D> PatternSearch::judged(Image2D &target, const std::vector<Sighting> &seen, const Measured *by)
{
    std::vector<POI2D> queue = queueOf(seen);
    const WithoutChanged *rest = by ? &by->rest : nullptr;
    Image2D *made = by ? by->light.reference.get() : nullptr;
    reliability->setImages(made ? *made : *left, target);
    if (made)
        reliability->prepareRef();
    reliability->prepareTar();
    const auto done = [&] {
        if (made) {
            reliability->setImages(*left, target);
            reliability->prepareRef();
        }
        return queue;
    };
    if (!rest || !rest->kept) {
        reliability->compute(queue);
        return done();
    }
    const float share = float(settings.minValidShare);
    for (const bool without : {false, true}) {
        reliability->setValidPixels(without ? rest->kept.get() : mask.get(), share);
#pragma omp parallel for schedule(dynamic, 64) num_threads(threads)
        for (int i = 0; i < int(queue.size()); i++) {
            if (bool(rest->without[size_t(i)]) == without)
                reliability->compute(&queue[size_t(i)]);
        }
    }
    reliability->setValidPixels(mask.get(), share);
    return done();
}

QVector<CrackLine> PatternSearch::cracksIn(Image2D &target, const std::vector<Sighting> &seen, const Measured *by) const
{
    const PointLattice &lattice = settings.lattice;
    std::vector<POI2D> found;
    std::vector<int> index;
    for (size_t i = 0; i < seen.size(); i++) {
        const QPoint at = points.at(qsizetype(i));
        const int column = qRound((at.x() - lattice.originX) / lattice.step), row = qRound((at.y() - lattice.originY) / lattice.step);
        if (!seen[i].found || column < 0 || row < 0 || column >= lattice.columns || row >= lattice.rows
            || std::hypot(lattice.originX + column * lattice.step - at.x(), lattice.originY + row * lattice.step - at.y()) > 0.5)
            continue;       // those on still ground lie elsewhere
        found.push_back(seen[i].poi);
        index.push_back(row * lattice.columns + column);
    }
    QuinticBspline spline(target);
    spline.prepare();
    return findCracks((by && by->light.reference ? *by->light.reference : *left).eg_mat, spline, found, index, lattice, settings.subsetRadius, settings.region, threads);
}

std::vector<MatchPulls> PatternSearch::pullsIn(Image2D &target, const std::vector<Sighting> &seen,
                                                const Measured *by) const
{
    const WithoutChanged *rest = by ? &by->rest : nullptr;
    const Image2D &on = by && by->light.reference ? *by->light.reference : *left;
    std::vector<MatchPulls> pulls(seen.size());
    QuinticBspline spline(target);
    spline.prepare();
#pragma omp parallel for schedule(dynamic, 64) num_threads(threads)
    for (size_t i = 0; i < seen.size(); i++) {
        if (seen[i].found)
            pulls[i] = matchPulls(on.eg_mat, spline, seen[i].poi, settings.subsetRadius, 2,
                                  rest && rest->kept && rest->without[i] ? rest->kept.get() : mask.get());
    }
    return pulls;
}

void PatternSearch::strain(StereoFrame &frame, const QVector<SpacePoint> &from, const std::vector<float> &least) const
{
    const float none = std::numeric_limits<float>::quiet_NaN();
    std::vector<POI2DS> on;
    for (qsizetype i = 0; i < frame.points.size(); i++) {      // those on still ground come after them
        const StereoMovement &point = frame.points.at(i);
        POI2DS poi(float(points.at(i).x()), float(points.at(i).y()));
        // Not-a-number where nothing was measured, which keeps it out of its
        // neighbors' fits and gives it none of its own.
        const SpacePoint at = point.isMeasured() ? from.at(i) : SpacePoint();
        poi.ref_coor = Point3D(float(at.x), float(at.y), float(at.z));
        poi.deformation.u = float(point.movement.x);
        poi.deformation.v = float(point.movement.y);
        poi.deformation.w = float(point.movement.z);
        poi.result.r1r2_zncc = poi.result.r1t1_zncc = poi.result.r1t2_zncc = least[size_t(i)];
        // The engine leaves them alone where it makes no fit, and an unfitted
        // strain is not a strain of zero.
        poi.strain.exx = poi.strain.eyy = poi.strain.exy = none;
        on.push_back(poi);
    }
    Strain fit(float(settings.strainRadius), settings.strainMinPoints, threads);
    fit.setZnccThreshold(kStrainFitCorrelationFloor);
    fit.setApproximation(settings.strainMeasure == StrainMeasure::GreenLagrange ? 2 : 1);
    const std::shared_ptr<ValidPixelMask2D> ground = strainGround(settings.region, QSize(left->width, left->height));
    fit.setValidPixels(ground.get());
    fit.prepare(on);
    fit.compute(on);
    for (qsizetype i = 0; i < frame.points.size(); i++) {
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
    strainErrors(frame, on, points, settings, ground.get(), threads);
}

} // namespace pattern_search
