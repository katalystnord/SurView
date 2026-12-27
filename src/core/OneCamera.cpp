#include "core/OneCamera.h"

#include "core/CodeMarkers.h"
#include "core/Correlation.h"
#include "core/PatternSearch.h"

#include <QMap>
#include <QObject>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <map>

#include <omp.h>

using namespace opencorr;
using namespace pattern_search;

namespace {

constexpr double kAgreeing = 0.3;       // px; up to here photographs agree, whatever is usual

// What one photograph shows of the points, once it has been searched.
struct Seen
{
    std::vector<Sighting> points;
    std::vector<MatchPulls> pulls;
    std::vector<float> beta;
};

// A feature of the reference photograph, and the photographs of a state that show it.
using Tracks = std::map<std::pair<float, float>, QVector<Sight>>;

struct Measurer : PatternSearch
{
    const OneCameraJob &job;
    OneCameraResult &result;
    std::function<bool(double)> goOn;

    QVector<int> photoOf;               // of a view, its place in result.photos
    QVector<QVector<int>> viewsOf;      // of a state
    int referenceView = 0;
    QVector<BoardView> boards;
    std::vector<Seen> seen;             // of a view
    std::vector<float> sigma;           // of a point
    QMap<int, QString> lost;            // a later state, and why it could not be measured
    ViewNetwork byBoard;                // before the specimen had a say in it
    QVector<MarkerSight> markers;       // code markers, in every photograph with the board
    QString family;                     // of the first of them; another family's numbers mean other markers
    QSize size;

    Measurer(const OneCameraJob &j, OneCameraResult &r, std::function<bool(double)> g) : job(j), result(r), goOn(std::move(g))
    {
        points = j.points;
        settings = j.settings;
        threads = solverThreadCount(QThread::idealThreadCount());
        omp_set_num_threads(threads);
    }

    // A test over months must not be lost for one state that went wrong. Without the first there is nothing.
    void lose(int state, const QString &why)
    {
        if (state == 0)
            throw why;
        lost[state] = why;
    }

    static QString wrongSize() { return QObject::tr("The photographs are not all of one size. One camera with one setting takes them all."); }

    // Where the board is in each photograph, and from that where the camera stood.
    void findBoard(const Step &step)
    {
        const CalibrationBoard &b = job.board;
        CameraCalibrator finder(b.columns, b.rows, float(b.spacing), b.originRing.x(), b.originRing.y(),
                                b.xRing.x() - b.originRing.x() + 1, b.yRing.y() - b.originRing.y() + 1);
        const double scaleX = job.checkLengthX > 0 && b.checkLengthX > 0 ? job.checkLengthX / b.checkLengthX : 1.0;
        const double scaleY = job.checkLengthY > 0 && b.checkLengthY > 0 ? job.checkLengthY / b.checkLengthY : 1.0;
        QVector<std::array<double, 3>> dots;
        for (int row = 0; row < b.rows; row++)
            for (int column = 0; column < b.columns; column++)
                dots.append({column * b.spacing * scaleX, row * b.spacing * scaleY, 0.0});

        qsizetype all = 0, done = 0;
        for (const QStringList &state : job.states)
            all += state.size();
        viewsOf.resize(job.states.size());
        referenceView = -1;
        for (int state = 0; state < job.states.size(); state++) {
            for (int k = 0; k < job.states.at(state).size(); k++) {
                OneCameraPhoto photo;
                photo.state = state;
                photo.path = job.states.at(state).at(k);
                if (finder.addImage(photo.path.toStdString())) {
                    BoardView view;
                    const int last = finder.imageCount() - 1;
                    for (int dot : finder.gridIndices(last))
                        view.dots.append(dot);
                    for (const cv::Point2f &at : finder.imagePoints(last))
                        view.places.append(QPointF(at.x, at.y));
                    photo.dots = int(view.dots.size());
                    if (state == 0 && k == job.referencePhoto)
                        referenceView = int(boards.size());
                    viewsOf[state].append(int(boards.size()));
                    readMarkers(photo.path, int(boards.size()));
                    photoOf.append(int(result.photos.size()));
                    boards.append(view);
                } else {
                    photo.problem = QString::fromStdString(finder.lastProblem());
                    if (state == 0 && k == job.referencePhoto)
                        throw QObject::tr("The board could not be read in the reference photograph: %1").arg(photo.problem);
                }
                result.photos.append(photo);
                step(double(++done) / double(all));
            }
            if (viewsOf.at(state).size() < kLeastViews)
                lose(state, QObject::tr("State %1 has %2 photographs the board could be read in. At least %3 are needed.")
                                .arg(state + 1).arg(viewsOf.at(state).size()).arg(kLeastViews));
        }
        if (referenceView < 0)
            throw QObject::tr("There is no reference photograph.");
        size = left ? QSize(left->width, left->height) : QSize();
        m_dots = dots;
        solve({});
        byBoard = result.network;
    }

    void readMarkers(const QString &path, int view)
    {
        const CodeMarkers read = readCodeMarkers(path);
        if (read.found.isEmpty() || (!family.isEmpty() && read.family != family))
            return;
        family = read.family;
        for (const CodeMarker &m : read.found) {
            if (!m.sharp)
                continue;
            MarkerSight s;
            s.view = view;
            s.marker = m.number;
            std::copy(std::begin(m.corner), std::end(m.corner), std::begin(s.corner));
            markers.append(s);
        }
    }

    // A marker goes by the table only if it is neither on the board nor on what is measured.
    bool besideBoth(const SpacePoint &p) const
    {
        const CalibrationBoard &b = job.board;
        const double edge = 2 * b.spacing;
        if (std::fabs(p.z) < 1.0 && p.x > -edge && p.y > -edge && p.x < (b.columns - 1) * b.spacing + edge
            && p.y < (b.rows - 1) * b.spacing + edge)
            return false;
        const QPointF at = seenBy(byBoard, referenceView, p);
        const double near = 3 * settings.subsetRadius;
        for (const QPoint &q : points)
            if (std::fabs(q.x() - at.x()) < near && std::fabs(q.y() - at.y()) < near)
                return false;
        return true;
    }

    void solve(const QVector<Sight> &sights)
    {
        result.network = solveViews(m_dots, size, boards, sights);
        if (!result.network.problem.isEmpty())
            throw result.network.problem;
    }

    // A place in the reference photograph's frame, given in the board's; and back.
    Eigen::Matrix3d referenceTurn() const
    {
        const ViewPlace &v = result.network.views.at(referenceView);
        cv::Matx33d turn;
        cv::Rodrigues(cv::Vec3d(v.turn[0], v.turn[1], v.turn[2]), turn);
        Eigen::Matrix3d r;
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++)
                r(i, k) = turn(i, k);
        return r;
    }
    Eigen::Vector3d referenceShift() const { return Eigen::Map<const Eigen::Vector3d>(result.network.views.at(referenceView).shift.data()); }

    static Eigen::Matrix3d spreadOf(const double *c)
    {
        Eigen::Matrix3d s;
        s << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
        return s;
    }
    static void keep(const Eigen::Matrix3d &s, double *c)
    {
        const double six[6] = {s(0, 0), s(0, 1), s(0, 2), s(1, 1), s(1, 2), s(2, 2)};
        std::copy_n(six, 6, c);
    }

    SpacePoint turned(const SpacePoint &board) const
    {
        SpacePoint p = board;
        if (!board.isMeasured())
            return p;
        const Eigen::Matrix3d r = referenceTurn();
        const Eigen::Vector3d at = r * Eigen::Vector3d(board.x, board.y, board.z) + referenceShift();
        p.x = at[0];
        p.y = at[1];
        p.z = at[2];
        keep(r * spreadOf(board.covariance) * r.transpose(), p.covariance);
        return p;
    }

    // Where the reference photograph has something at this pixel, if it lies this deep (1/z).
    SpacePoint atDepth(QPointF pixel, double inverse, const cv::Matx33d &matrix, const cv::Vec4d &lens,
                       const Eigen::Matrix3d &turn, const Eigen::Vector3d &shift) const
    {
        // Undone here and not by OpenCV, which takes longer to be called than to do it.
        const double x0 = (pixel.x() - matrix(0, 2)) / matrix(0, 0), y0 = (pixel.y() - matrix(1, 2)) / matrix(1, 1);
        double x = x0, y = y0;
        for (int i = 0; i < 12; i++) {
            const double r = x * x + y * y, out = 1 + r * (lens[0] + r * lens[1]);
            const double dx = 2 * lens[2] * x * y + lens[3] * (r + 2 * x * x), dy = lens[2] * (r + 2 * y * y) + 2 * lens[3] * x * y;
            x = (x0 - dx) / out;
            y = (y0 - dy) / out;
        }
        SpacePoint place;
        if (!(inverse > 0))
            return place;
        const Eigen::Vector3d at = turn.transpose() * (Eigen::Vector3d(x, y, 1) / inverse - shift);
        place.x = at[0];
        place.y = at[1];
        place.z = at[2];
        return place;
    }

    static Point2D pixelOf(QPoint p) { return Point2D(float(p.x()), float(p.y())); }

    // The nearest of what is known to a pixel.
    static std::vector<int> nearest(const std::vector<Known> &known, const Point2D &here, int most)
    {
        std::vector<std::pair<float, int>> far(known.size());
        for (int j = 0; j < int(known.size()); j++)
            far[size_t(j)] = {std::hypot(known[size_t(j)].at.x - here.x, known[size_t(j)].at.y - here.y), j};
        const size_t many = std::min(size_t(most), far.size());
        std::partial_sort(far.begin(), far.begin() + std::ptrdiff_t(many), far.end());
        std::vector<int> near;
        for (size_t j = 0; j < many; j++)
            near.push_back(far[j].second);
        return near;
    }

    // Everything one state shows of the specimen. `depth` is how deep the reference photograph has it,
    // 1/z about each point; empty for the reference state, which finds it first.
    void searchState(int state, std::vector<Known> &depth, const Step &step)
    {
        const QVector<int> &views = viewsOf.at(state);
        const ViewNetwork &network = result.network;
        // One photograph at a time, and read again for the solving. ⚑ Finding features takes
        // hundreds of bytes a pixel while it runs: seven small photographs at once took 2 GB more.
        const auto photograph = [&](int view) { return read(result.photos.at(photoOf.at(view)).path, size, wrongSize()); };
        Tracks tracks;
        for (int k = 0; k < views.size(); k++) {
            if (views.at(k) == referenceView)
                continue;
            const SiftFeatures2D features = featuresOf(*photograph(views.at(k)));
            SIFT2D sift;
            matchFeatures(leftFeatures, features, sift);
            for (size_t i = 0; i < sift.ref_matched_kp.size(); i++) {
                const Point2D &a = sift.ref_matched_kp[i], &b = sift.tar_matched_kp[i];
                tracks[{a.x, a.y}].append({views.at(k), 0, QPointF(b.x, b.y), 1.0});
            }
            step(0.4 * double(k + 1) / double(views.size()));
        }

        const CameraNumbers &n = network.camera;
        const cv::Matx33d matrix(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1);
        const cv::Vec4d lens(n.k1, n.k2, n.p1, n.p2);
        const Eigen::Matrix3d turn = referenceTurn();
        const Eigen::Vector3d shift = referenceShift();
        const auto deepAt = [&](const Point2D &here, const std::vector<Known> &known) {
            const std::vector<int> near = nearest(known, here, 24);
            return fitAround(here, known, 0, near, 1e-6 * std::fabs(known[size_t(near.front())].value[0]));
        };
        // What is known at the features: how deep, or how far moved since the reference state.
        std::vector<Known> known;
        for (auto &[at, sights] : tracks) {
            const Point2D here(at.first, at.second);
            if (state == 0)
                sights.append({referenceView, 0, QPointF(here.x, here.y), 1.0});
            const SpacePoint place = locate(network, sights);
            if (!place.isMeasured() || place.mismatch > kFeatureMismatch)
                continue;
            if (state == 0) {
                const Eigen::Vector3d seen = turn * Eigen::Vector3d(place.x, place.y, place.z) + shift;
                known.push_back({here, {1.0 / seen[2]}});
            } else if (const auto deep = deepAt(here, depth)) {
                const SpacePoint was = atDepth(QPointF(here.x, here.y), (*deep)[0], matrix, lens, turn, shift);
                known.push_back({here, {place.x - was.x, place.y - was.y, place.z - was.z}});
            }
        }
        if (int(known.size()) < kLeastAround)
            throw QObject::tr("State %1: only %2 features of the reference photograph were found again in its photographs, "
                              "too few to begin from.").arg(state + 1).arg(known.size());

        // of every point, once: it is the same for all photographs
        std::vector<std::optional<Eigen::Vector3d>> deep(size_t(points.size()));
        std::vector<std::optional<std::array<Eigen::Vector3d, 3>>> moved(size_t(points.size()));
#pragma omp parallel for schedule(dynamic, 64)
        for (int i = 0; i < int(points.size()); i++) {
            const Point2D here = pixelOf(points.at(i));
            deep[size_t(i)] = deepAt(here, state == 0 ? known : depth);
            if (state == 0)
                continue;
            const std::vector<int> near = nearest(known, here, 24);
            const auto x = fitAround(here, known, 0, near, 0.02), y = fitAround(here, known, 1, near, 0.02),
                       z = fitAround(here, known, 2, near, 0.02);
            if (x && y && z)
                moved[size_t(i)] = {*x, *y, *z};
        }

        for (int k = 0; k < views.size(); k++) {
            const int view = views.at(k);
            Seen &here = seen[size_t(view)];
            here.points.assign(size_t(points.size()), Sighting());
            here.pulls.assign(size_t(points.size()), MatchPulls());
            here.beta.assign(size_t(points.size()), 0.f);
            if (view == referenceView) {
                for (int i = 0; i < int(points.size()); i++) {
                    Sighting &one = here.points[size_t(i)];
                    one.poi = POI2D(points.at(i).x(), points.at(i).y());
                    one.poi.result.zncc = 1.f;
                    one.found = true;
                }
                continue;
            }
            const std::unique_ptr<Image2D> photo = photograph(view);
            int rounds = 0;
            inRounds(
                *photo, here.points, known, [&](int i) { return pixelOf(points.at(i)); },
                [&](int i, const std::vector<int> &near, const std::vector<Known> &all, POI2D &poi, int round) {
                    if (round > 0) {        // from its neighbors in this photograph
                        const Point2D at = pixelOf(points.at(i));
                        const auto u = fitAround(at, all, 0, near, 0.02), v = fitAround(at, all, 1, near, 0.02);
                        return u && v && predict(poi, [&](double dx, double dy) {
                            const Eigen::Vector3d row(1.0, dx, dy);
                            return QPointF(u->dot(row), v->dot(row));
                        }, settings.subsetRadius);
                    }
                    const auto &d = deep[size_t(i)];
                    const auto &m = moved[size_t(i)];
                    return d && (state == 0 || m) && predict(poi, [&](double dx, double dy) {
                        const Eigen::Vector3d row(1.0, dx, dy);
                        const QPointF pixel = QPointF(points.at(i)) + QPointF(dx, dy);
                        SpacePoint place = atDepth(pixel, d->dot(row), matrix, lens, turn, shift);
                        if (m) {
                            place.x += (*m)[0].dot(row);
                            place.y += (*m)[1].dot(row);
                            place.z += (*m)[2].dot(row);
                        }
                        return seenBy(network, view, place) - pixel;
                    }, settings.subsetRadius);
                },
                [&](int i) {
                    const POI2D &poi = here.points[size_t(i)].poi;
                    return Known{Point2D(poi.x, poi.y), {poi.deformation.u, poi.deformation.v}};
                },
                [] {}, rounds, [](double) {});
            const std::vector<POI2D> judgedHere = judged(*photo, here.points);
            for (size_t i = 0; i < judgedHere.size(); i++) {
                here.beta[i] = judgedHere[i].result.beta;
                if (sigma[i] <= 0.f && here.points[i].found && judgedHere[i].result.sigma > 0.f)
                    sigma[i] = judgedHere[i].result.sigma;
            }
            here.pulls = pullsIn(*photo, here.points);
            step(0.4 + 0.6 * double(k + 1) / double(views.size()));
        }

        if (state == 0) {
            depth.clear();
            for (int i = 0; i < int(points.size()); i++) {
                const SpacePoint place = locate(network, sightsOf(0, i));
                if (place.isMeasured() && place.mismatch < kFeatureMismatch) {
                    const Eigen::Vector3d at = turn * Eigen::Vector3d(place.x, place.y, place.z) + shift;
                    depth.push_back({pixelOf(points.at(i)), {1.0 / at[2]}});
                }
            }
            if (int(depth.size()) < kLeastAround)
                throw QObject::tr("Nothing in the photographs of the first state could be matched.");
        }
    }

    QVector<Sight> sightsOf(int state, int point) const
    {
        QVector<Sight> sights;
        const double sure = sigma[size_t(point)] > 0.f ? sigma[size_t(point)] : 1.0;
        for (int view : viewsOf.at(state)) {
            const Sighting &one = seen[size_t(view)].points[size_t(point)];
            if (one.found)
                sights.append({view, state * int(points.size()) + point, seenAt(one.poi), sure});
        }
        return sights;
    }

    // Judged against the other points: a camera that is a little off raises the mismatch of all.
    double usualMismatch(int state, int every = 1) const
    {
        std::vector<double> all;
        for (int i = 0; i < int(points.size()); i += every) {
            const SpacePoint place = locate(result.network, sightsOf(state, i));
            if (place.isMeasured())
                all.push_back(place.mismatch);
        }
        return middle(all);
    }

    // A photograph taken after the specimen was touched shows it somewhere else than the others of
    // its state do. Every match in it is perfect, and it would draw every point along and raise the
    // mismatch they are all judged by. So photographs are judged first, each as a whole: the few without
    // which the others agree are set aside, and named.
    void setAsideStrangers(int state)
    {
        const int every = std::max(1, int(points.size() / 200));
        const QVector<int> all = viewsOf.at(state);
        const double before = usualMismatch(state, every);
        double now = before;
        while (now > kAgreeing && viewsOf.at(state).size() > std::max(kLeastViews, int(all.size() / 2 + 1))) {
            const QVector<int> left = viewsOf.at(state);
            double best = 1e300;
            int worst = 0;
            for (int k = 0; k < left.size(); k++) {
                viewsOf[state] = left;
                viewsOf[state].removeAt(k);
                const double without = usualMismatch(state, every);
                if (without < best) {
                    best = without;
                    worst = k;
                }
            }
            viewsOf[state] = left;
            viewsOf[state].removeAt(worst);
            now = best;
        }
        // Where that does not help, the photographs are all at fault, or the camera is.
        if (now > std::max(kAgreeing, before / 3)) {
            viewsOf[state] = all;
            return;
        }
        for (int view : all) {
            if (viewsOf.at(state).contains(view))
                continue;
            if (view == referenceView)
                throw QObject::tr("The reference photograph shows the specimen elsewhere than the others of its state do. "
                                  "Choose another one.");
            result.photos[photoOf.at(view)].problem =
                QObject::tr("it shows the specimen elsewhere than the others of its state do; was something touched?");
        }
    }

    // Takes out the photographs whose match is wrong, while enough others are left to say so.
    QVector<Sight> agreeing(int state, int point, double limit) const
    {
        QVector<Sight> sights = sightsOf(state, point);
        while (sights.size() >= kLeastViews) {
            const SpacePoint all = locate(result.network, sights);
            if (!all.isMeasured())
                return {};
            if (all.mismatch <= limit)
                return sights;
            if (sights.size() == kLeastViews)
                break;
            // The one without which the others agree best. Not the one farthest off: a wrong
            // match draws the place to itself.
            int worst = 0;
            double best = 1e300;
            for (int k = 0; k < int(sights.size()); k++) {
                QVector<Sight> others = sights;
                others.removeAt(k);
                const SpacePoint without = locate(result.network, others);
                if (without.isMeasured() && without.mismatch < best) {
                    best = without.mismatch;
                    worst = k;
                }
            }
            sights.removeAt(worst);
        }
        return {};
    }

    std::vector<QVector<Sight>> agreed(int state, double usual) const
    {
        std::vector<QVector<Sight>> all(size_t(points.size()));
        const double limit = std::max(kAgreeing, 5.0 * usual);
#pragma omp parallel for schedule(dynamic, 16)
        for (int i = 0; i < int(points.size()); i++)
            all[size_t(i)] = agreeing(state, i, limit);
        return all;
    }

    QString whyNot(int state, int point) const
    {
        int found = 0;
        QMap<QString, int> reasons;
        for (int view : viewsOf.at(state)) {
            const Sighting &one = seen[size_t(view)].points[size_t(point)];
            found += one.found;
            if (!one.found)
                reasons[one.problem]++;
        }
        if (found >= kLeastViews)
            return QObject::tr("the photographs do not agree about where it is");
        QString most;
        for (auto it = reasons.cbegin(); it != reasons.cend(); ++it)
            if (most.isEmpty() || it.value() > reasons.value(most))
                most = it.key();
        return QObject::tr("found in %1 photographs of %2 needed; elsewhere, %3").arg(found).arg(kLeastViews).arg(most);
    }

    float leastZncc(const QVector<Sight> &sights, int point) const
    {
        float least = 1.f;
        for (const Sight &s : sights)
            least = std::min(least, seen[size_t(s.view)].points[size_t(point)].poi.result.zncc);
        return least;
    }

    // Movement of one point since the reference, with all that is uncertain in it.
    void movement(StereoMovement &point, int i, const QVector<Sight> &before, const QVector<Sight> &after,
                  const Eigen::Matrix3d &along) const
    {
        const Located from = locateFully(result.network, before), to = locateFully(result.network, after);
        const Eigen::Vector3d by = along * Eigen::Vector3d(to.point.x - from.point.x, to.point.y - from.point.y, to.point.z - from.point.z);
        point.movement.x = by[0];
        point.movement.y = by[1];
        point.movement.z = by[2];
        const Eigen::Matrix<double, 3, Eigen::Dynamic> cameras = along * (to.byCameras - from.byCameras);
        const Eigen::Matrix3d places = cameras * result.network.spread * cameras.transpose();
        keep(places + along * (spreadOf(from.point.covariance) + spreadOf(to.point.covariance)) * along.transpose(),
             point.movement.covariance);

        // How the parts of the subset disagree. What the matches share, as they are all made from
        // the one patch, cancels where the photographs do.
        Eigen::Matrix<double, 3, Eigen::Dynamic> off;
        double worst = 0;
        const auto add = [&](const Located &at, const QVector<Sight> &sights, double sign) {
            for (int k = 0; k < int(sights.size()); k++) {
                if (sights.at(k).view == referenceView)
                    continue;       // the point is what is at that pixel
                const MatchPulls &pulls = seen[size_t(sights.at(k).view)].pulls[size_t(i)];
                if (pulls.cols() == 0)
                    return false;
                if (off.cols() == 0)
                    off = Eigen::Matrix<double, 3, Eigen::Dynamic>::Zero(3, pulls.cols());
                off += sign * at.bySights.middleCols<2>(2 * k) * pulls;
                worst = std::max(worst, pulls.rowwise().norm().maxCoeff());
            }
            return true;
        };
        if (add(from, before, -1) && add(to, after, 1)) {
            off = along * off;
            keep(places + off * off.transpose(), point.errors);
            point.error = float(worst);
        }
    }

    void run()
    {
        if (points.isEmpty())
            throw QObject::tr("There are no points to measure.");
        if (job.states.size() < 2)
            throw QObject::tr("Two states at least are needed: before, and after.");
        if (job.referencePhoto < 0 || job.referencePhoto >= job.states.first().size())
            throw QObject::tr("There is no reference photograph.");
        const int states = int(job.states.size());
        left = read(job.states.first().at(job.referencePhoto), {}, wrongSize());
        findBoard(part(goOn, 0.0, 0.2));
        leftFeatures = featuresOf(*left);
        prepareReference(*left);
        sigma.assign(size_t(points.size()), 0.f);
        seen.resize(size_t(boards.size()));
        std::vector<Known> depth;
        for (int state = 0; state < states; state++) {
            if (lost.contains(state))
                continue;
            try {
                searchState(state, depth, part(goOn, 0.2 + 0.65 * state / states, 0.2 + 0.65 * (state + 1) / states));
            } catch (const QString &why) {
                lose(state, why);
            }
        }
        if (lost.size() == states - 1)
            throw lost.first();

        // Again with the specimen's points, about a subset apart: closer ones say the same thing twice.
        QVector<Sight> ties;
        const int apart = 2 * settings.subsetRadius + 1;
        std::map<std::pair<int, int>, bool> taken;
        std::vector<int> chosen;
        for (int i = 0; i < int(points.size()); i++) {
            bool &there = taken[{points.at(i).x() / apart, points.at(i).y() / apart}];
            if (!there)
                chosen.push_back(i);
            there = true;
        }
        int number = 0;
        std::vector<Drift> drifts(static_cast<size_t>(states));
        for (int state = 0; state < states; state++) {
            if (lost.contains(state))
                continue;
            setAsideStrangers(state);
            const qsizetype before = ties.size();
            const double limit = std::max(kAgreeing, 5.0 * usualMismatch(state));
            for (int i : chosen) {
                const QVector<Sight> sights = agreeing(state, i, limit);
                for (Sight s : sights) {
                    s.point = number;       // of its own in every state
                    ties.append(s);
                }
                number += !sights.isEmpty();
            }
            drifts[size_t(state)] = driftOver(byBoard, viewsOf.at(state), ties.mid(before));
        }
        solve(ties);
        part(goOn, 0.85, 0.9)(1.0);

        // The answers.
        const Eigen::Matrix3d turn = referenceTurn();
        result.mismatch = usualMismatch(0);
        result.noise = Uncertainty2D::noiseStdDev(*left);
        const std::vector<QVector<Sight>> first = agreed(0, result.mismatch);
        std::vector<int> used(size_t(boards.size()), 0);
        QVector<SpacePoint> places;
        for (int i = 0; i < int(points.size()); i++) {
            StereoMatch point;
            const QVector<Sight> &sights = first[size_t(i)];
            point.left = points.at(i);
            point.clippedShare = clipped(point.left);
            if (mask)
                point.validShare = mask->validShare(point.left.x(), point.left.y(), settings.subsetRadius, settings.subsetRadius);
            if (sights.isEmpty()) {
                point.problem = whyNot(0, i);
            } else {
                point.place = turned(locate(result.network, sights));
                point.zncc = leastZncc(sights, i);
                point.sigma = sigma[size_t(i)];
                for (const Sight &s : sights) {
                    used[size_t(s.view)]++;
                    point.secondPass = point.secondPass || seen[size_t(s.view)].points[size_t(i)].secondPass;
                }
            }
            places.append(point.place);
            result.reference.append(point);
        }
        result.axes = specimenAxes(places);
        if (!result.axes.isValid())
            throw QObject::tr("Too few points were located in the first state to give the specimen axes.");
        Eigen::Matrix3d along;
        along << Eigen::Map<const Eigen::RowVector3d>(result.axes.x), Eigen::Map<const Eigen::RowVector3d>(result.axes.y),
            Eigen::Map<const Eigen::RowVector3d>(result.axes.z);
        along = along * turn;

        for (const Drift &drift : drifts) {
            StateDrift one;
            if (drift.known) {
                const Eigen::Vector3d by = along * drift.by;
                const Eigen::Vector3d sure = (along * drift.spread * along.transpose()).diagonal().cwiseSqrt();
                std::copy_n(by.data(), 3, one.by);
                std::copy_n(sure.data(), 3, one.sigma);
            }
            result.drifts.append(one);
        }

        for (int state = 0; state < states; state++)
            result.boardStill.append(state == 0 || lost.contains(state)
                                         ? BoardStill()
                                         : boardAgainstMarkers(byBoard, viewsOf.first(), viewsOf.at(state), markers,
                                                               [this](const SpacePoint &p) { return besideBoth(p); }));

        for (int state = 1; state < states; state++) {
            StereoFrame frame;
            if (lost.contains(state)) {
                frame.problem = lost.value(state);
                result.states.append(frame);
                continue;
            }
            frame.mismatch = usualMismatch(state);
            const std::vector<QVector<Sight>> now = agreed(state, frame.mismatch);
            frame.points.resize(points.size());
#pragma omp parallel for schedule(dynamic, 16)
            for (int i = 0; i < int(points.size()); i++) {
                StereoMovement &point = frame.points[i];
                const QVector<Sight> &sights = now[size_t(i)];
                if (first[size_t(i)].isEmpty() || sights.isEmpty()) {
                    point.problem = first[size_t(i)].isEmpty() ? QObject::tr("it was not located on the reference") : whyNot(state, i);
                    continue;
                }
                point.place = turned(locate(result.network, sights));
                point.leftZncc = point.rightZncc = leastZncc(sights, i);
                point.left = QPointF(points.at(i))
                             + seenBy(result.network, referenceView, locate(result.network, sights))
                             - seenBy(result.network, referenceView, locate(result.network, first[size_t(i)]));
                movement(point, i, first[size_t(i)], sights, along);
                float worst = 0;
                bool usable = true;
                for (const Sight &s : sights) {
                    point.secondPass = point.secondPass || seen[size_t(s.view)].points[size_t(i)].secondPass;
                    usable = usable && seen[size_t(s.view)].beta[size_t(i)] > 0.f;
                    worst = std::max(worst, seen[size_t(s.view)].beta[size_t(i)]);
                }
                if (usable)
                    point.conditioning = worst;
            }
            QVector<SpacePoint> from;
            std::vector<float> least;
            for (int i = 0; i < int(points.size()); i++) {
                const StereoMovement &point = frame.points.at(i);
                frame.measured += point.isMeasured();
                if (point.isMeasured())
                    for (const Sight &s : now[size_t(i)])
                        used[size_t(s.view)]++;
                from.append(result.axes.place(result.reference.at(i).place));
                least.push_back(std::min(result.reference.at(i).zncc, point.leftZncc));
            }
            if (frame.measured == 0)
                frame.problem = QObject::tr("Nothing of the reference could be found in these photographs.");
            else if (settings.strain)
                strain(frame, from, least);
            result.states.append(frame);
            part(goOn, 0.9, 1.0)(double(state) / (states - 1));
        }
        for (int view = 0; view < boards.size(); view++) {
            OneCameraPhoto &photo = result.photos[photoOf.at(view)];
            photo.points = used[size_t(view)];
            photo.boardError = result.network.views.at(view).error;
            photo.pointError = result.network.views.at(view).sightError;
        }
    }

private:
    QVector<std::array<double, 3>> m_dots;
};

} // namespace

bool StateDrift::isMovement() const
{
    for (int k = 0; k < 3; k++)
        if (std::fabs(by[k]) > 3 * sigma[k])
            return true;
    return false;
}

OneCameraResult measureOneCamera(const OneCameraJob &job, const std::function<bool(double)> &goOn)
{
    OneCameraResult result;
    Measurer measurer(job, result, goOn);
    result.problem = inWords([&] { measurer.run(); });
    return result;
}
