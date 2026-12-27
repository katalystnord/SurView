#include "core/StereoMarks.h"

#include "core/StereoMatch.h"

#include <Eigen/Dense>

#include <QFileInfo>
#include <QObject>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <map>

using Eigen::Matrix3d;
using Eigen::Vector3d;

namespace {

constexpr double kAcross = 2.0;     // px a pair may miss each other by, before they are compared with the rest
constexpr double kLeastNoise = 0.003;   // px: nothing here is surer than that

Vector3d vec(const SpacePoint &p) { return {p.x, p.y, p.z}; }

Matrix3d spread(const SpacePoint &p)
{
    Matrix3d m;
    const double *c = p.covariance;
    m << c[0], c[1], c[2], c[1], c[3], c[4], c[2], c[4], c[5];
    return m;
}

double apart(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

double middle(std::vector<double> all)
{
    if (all.empty())
        return SpacePoint::kNone;
    std::nth_element(all.begin(), all.begin() + long(all.size() / 2), all.end());
    return all[all.size() / 2];
}

// How deep the surface is somewhere on the left photograph: 1/z, which over a plane
// is linear in the picture.
struct Depth
{
    QPointF at;
    double inverse;
};

double depthAt(QPointF at, const std::vector<Depth> &known)
{
    std::vector<std::pair<double, const Depth *>> near;
    for (const Depth &k : known)
        near.push_back({apart(k.at, at), &k});
    const size_t n = std::min<size_t>(8, near.size());
    std::partial_sort(near.begin(), near.begin() + long(n), near.end(), [](auto &a, auto &b) { return a.first < b.first; });
    // A plane through the nearest, held level where they do not say otherwise.
    double mean = 0;
    QPointF center;
    for (size_t i = 0; i < n; i++) {
        mean += near[i].second->inverse / double(n);
        center += near[i].second->at / double(n);
    }
    Eigen::Matrix2d a = Eigen::Matrix2d::Zero();
    Eigen::Vector2d b = Eigen::Vector2d::Zero();
    for (size_t i = 0; i < n; i++) {
        const QPointF d = near[i].second->at - center;
        const Eigen::Vector2d v(d.x(), d.y());
        a += v * v.transpose();
        b += v * (near[i].second->inverse - mean);
    }
    a += Eigen::Matrix2d::Identity() * (1e-3 * a.trace() + 1.0);
    const Eigen::Vector2d slope = a.ldlt().solve(b);
    const QPointF d = at - center;
    return mean + slope.x() * d.x() + slope.y() * d.y();
}

struct Candidate
{
    int right;
    double inverse, mismatch;
};

struct Pairing
{
    std::vector<int> to;    // the right dot of each left one, or -1
    // ⚑ Dots that should be there and are not count for nothing: a wrong pairing has its
    // odd one outside the picture, and would look the better for it.
    int matched = 0;
    double mismatch = 0;    // px, rms
};

// From what is known outward, always to the dot nearest to what is known by then.
Pairing grown(const std::vector<Mark> &left, const std::vector<Mark> &right, const std::vector<std::vector<Candidate>> &may,
              const std::vector<double> &room, std::vector<Depth> known, int first, const StereoSurface &surface)
{
    Pairing pairing;
    pairing.to.assign(left.size(), -1);
    std::vector<char> done(left.size(), 0), used(right.size(), 0);
    std::vector<double> reach(left.size(), 1e30);
    for (size_t i = 0; i < left.size(); i++)
        for (const Depth &k : known)
            reach[i] = std::min(reach[i], apart(left[i].at, k.at));
    if (first >= 0)
        reach[size_t(first)] = -1;
    double squares = 0;
    for (size_t round = 0; round < left.size(); round++) {
        size_t next = left.size();
        for (size_t i = 0; i < left.size(); i++)
            if (!done[i] && (next == left.size() || reach[i] < reach[next]))
                next = i;
        done[next] = 1;
        const QPointF expected = surface.across(left[next].at, depthAt(left[next].at, known));
        const Candidate *best = nullptr;
        double off = 1e30;
        for (const Candidate &c : may[next]) {
            const double d = apart(right[size_t(c.right)].at, expected);
            if (!used[size_t(c.right)] && d < room[size_t(c.right)] && d < off) {
                off = d;
                best = &c;
            }
        }
        if (!best)
            continue;
        used[size_t(best->right)] = 1;
        pairing.to[next] = best->right;
        pairing.matched++;
        squares += best->mismatch * best->mismatch;
        known.push_back({left[next].at, best->inverse});
        for (size_t i = 0; i < left.size(); i++)
            reach[i] = std::min(reach[i], apart(left[i].at, left[next].at));
    }
    pairing.mismatch = pairing.matched > 0 ? std::sqrt(squares / pairing.matched) : 0;
    return pairing;
}

// Which dot of the right photograph each of the left one is. `known`: how deep the
// code markers and patches are.
std::vector<int> pairDots(const std::vector<Mark> &left, const std::vector<Mark> &right, const std::vector<Depth> &known,
                          const StereoSurface &surface, QString *problem)
{
    std::vector<std::vector<Candidate>> may(left.size());
    for (size_t i = 0; i < left.size(); i++) {
        for (size_t j = 0; j < right.size(); j++) {
            const double ratio = right[j].radius / left[i].radius;
            if (ratio < 0.6 || ratio > 1.7)
                continue;
            const SpacePoint p = surface.locate(left[i].at, right[j].at);
            if (p.isMeasured() && p.z > 0 && p.mismatch < kAcross)
                may[i].push_back({int(j), 1 / p.z, p.mismatch});
        }
    }
    std::vector<double> room(right.size(), 1e30);
    for (size_t j = 0; j < right.size(); j++)
        for (size_t k = 0; k < right.size(); k++)
            if (k != j)
                room[j] = std::min(room[j], 0.4 * apart(right[j].at, right[k].at));

    if (!known.empty())
        return grown(left, right, may, room, known, -1, surface).to;

    // Nothing says how far away it is: every pair is taken for right in turn.
    std::vector<Pairing> ways;
    const size_t every = std::max<size_t>(1, left.size() / 40);
    for (size_t i = 0; i < left.size(); i += every) {
        for (const Candidate &c : may[i]) {
            Pairing way = grown(left, right, may, room, {{left[i].at, c.inverse}}, int(i), surface);
            if (std::none_of(ways.begin(), ways.end(), [&](const Pairing &w) { return w.to == way.to; }))
                ways.push_back(std::move(way));
        }
    }
    std::vector<int> none(left.size(), -1);
    if (ways.empty())
        return none;
    std::sort(ways.begin(), ways.end(), [](const Pairing &a, const Pairing &b) {
        return a.matched != b.matched ? a.matched > b.matched : a.mismatch < b.mismatch;
    });
    const Pairing &best = ways.front();
    for (size_t w = 1; w < ways.size() && ways[w].matched >= best.matched; w++) {
        bool other = false;     // rather than the same one with a dot more or less
        for (size_t i = 0; i < left.size(); i++)
            other = other || (ways[w].to[i] >= 0 && best.to[i] >= 0 && ways[w].to[i] != best.to[i]);
        // the cameras themselves may rule it out
        if (other && !(ways[w].mismatch > 0.3 && ways[w].mismatch > 3 * best.mismatch)) {
            *problem = QObject::tr("the dots of the two photographs fit together in more than one way; a code marker beside them, "
                                   "or a patch of pattern added as a mark, would tell which");
            return none;
        }
    }
    return best.to;
}

// Along the marks, where they lie in a line and have no plane of their own.
SpecimenAxes lineAxes(const std::vector<Vector3d> &points)
{
    SpecimenAxes axes;
    Vector3d center = Vector3d::Zero();
    for (const Vector3d &p : points)
        center += p / double(points.size());
    Matrix3d about = Matrix3d::Zero();
    for (const Vector3d &p : points)
        about += (p - center) * (p - center).transpose();
    Vector3d x = Vector3d::UnitX();
    if (points.size() >= 2) {
        x = Eigen::SelfAdjointEigenSolver<Matrix3d>(about).eigenvectors().col(2);
        // to the right, or upward when it stands more than it lies
        if ((std::abs(x.x()) >= std::abs(x.y()) ? x.x() : -x.y()) < 0)
            x = -x;
        axes.lengthDecides = true;
    }
    const Vector3d sight = -center.normalized();
    const Vector3d z = (sight - sight.dot(x) * x).normalized();
    x = (x - x.dot(z) * z).normalized();
    Eigen::Map<Vector3d>(axes.origin) = center;
    Eigen::Map<Vector3d>(axes.x) = x;
    Eigen::Map<Vector3d>(axes.z) = z;
    Eigen::Map<Vector3d>(axes.y) = z.cross(x);
    axes.lean = std::atan2(-x.y(), x.x()) * 180 / M_PI;
    return axes;
}

// Whether they lie in a line, or so nearly that a plane through them would be made of
// how badly they are measured.
bool inLine(const std::vector<Vector3d> &points)
{
    if (points.size() < 3)
        return true;
    Vector3d center = Vector3d::Zero();
    for (const Vector3d &p : points)
        center += p / double(points.size());
    Matrix3d about = Matrix3d::Zero();
    for (const Vector3d &p : points)
        about += (p - center) * (p - center).transpose();
    const Vector3d s = Eigen::SelfAdjointEigenSolver<Matrix3d>(about).eigenvalues();
    return !(s(1) > 0.05 * 0.05 * s(2));
}

SpacePoint located(const StereoSurface &surface, QPointF left, QPointF right, double leftNoise, double rightNoise)
{
    return surface.locate(left, right, std::max(kLeastNoise, leftNoise), std::max(kLeastNoise, rightNoise));
}

} // namespace

int MarkPairs::found() const
{
    return int(std::count(why.begin(), why.end(), QString()));
}

MarkPairs pairMarks(const MarkPhoto &left, const MarkPhoto &right, const QVector<Mark> &marks, const StereoCalibration &calibration)
{
    MarkPairs pairs;
    pairs.right = marks;
    pairs.place.resize(marks.size());
    pairs.why.fill(QObject::tr("it was not found in the right camera's reference photograph"), marks.size());
    for (Mark &mark : pairs.right)
        mark.at = {-1e6, -1e6};
    if (!left.isValid() || !right.isValid()) {
        pairs.problem = QObject::tr("%1 could not be read.").arg(QFileInfo((left.isValid() ? right : left).path()).fileName());
        return pairs;
    }
    if (left.size() != calibration.leftSize || right.size() != calibration.rightSize) {
        pairs.problem = QObject::tr("The photographs are not of the size the cameras were calibrated with.");
        return pairs;
    }
    const StereoSurface surface(calibration);
    std::vector<Mark> leftDots, rightDots;
    const QVector<Mark> leftAll = findMarks(left), rightAll = findMarks(right);
    for (const Mark &m : leftAll)
        if (m.kind == Mark::Dot)
            leftDots.push_back(m);
    for (const Mark &m : rightAll)
        if (m.kind == Mark::Dot)
            rightDots.push_back(m);

    // Every code marker, followed or not, says how far away its surroundings are.
    std::vector<Depth> known;
    for (const Mark &m : leftAll) {
        for (const Mark &there : rightAll) {
            if (m.kind != Mark::Code || there.kind != Mark::Code || m.number != there.number)
                continue;
            const SpacePoint p = surface.locate(m.at, there.at);
            if (p.isMeasured() && p.mismatch < kAcross)
                known.push_back({m.at, 1 / p.z});
            for (int i = 0; i < marks.size(); i++) {
                if (marks.at(i).kind == Mark::Code && marks.at(i).number == m.number) {
                    pairs.right[i].at = there.at;
                    pairs.right[i].radius = there.radius;
                    pairs.why[i].clear();
                }
            }
        }
    }
    std::map<int, QVector<int>> patches;
    for (int i = 0; i < marks.size(); i++)
        if (marks.at(i).kind == Mark::Patch)
            patches[int(marks.at(i).radius)].append(i);
    for (const auto &[radius, which] : patches) {
        QVector<QPoint> at;
        for (int i : which)
            at.append(marks.at(i).at.toPoint());
        StereoMatchSettings settings;
        settings.subsetRadius = radius;
        settings.strain = false;
        const StereoMatching matching = matchStereo(left.path(), right.path(), calibration, at, settings);
        for (int k = 0; k < which.size(); k++) {
            const int i = which.at(k);
            if (!matching.problem.isEmpty()) {
                pairs.why[i] = matching.problem;
                continue;
            }
            const StereoMatch &m = matching.points.at(k);
            if (!m.isMatched()) {
                pairs.why[i] = QObject::tr("its pattern was not found in the right camera's reference photograph");
                continue;
            }
            pairs.right[i].at = m.right;
            pairs.why[i].clear();
            known.push_back({marks.at(i).at, 1 / m.place.z});
        }
    }
    if (std::any_of(marks.begin(), marks.end(), [](const Mark &m) { return m.kind == Mark::Dot; })) {
        QString problem;
        const std::vector<int> to = pairDots(leftDots, rightDots, known, surface, &problem);
        for (int i = 0; i < marks.size(); i++) {
            if (marks.at(i).kind != Mark::Dot)
                continue;
            if (!problem.isEmpty())
                pairs.why[i] = problem;
            for (size_t k = 0; k < leftDots.size(); k++) {
                if (apart(leftDots[k].at, marks.at(i).at) < 1 && to[k] >= 0) {
                    pairs.right[i].at = rightDots[size_t(to[k])].at;
                    pairs.right[i].radius = rightDots[size_t(to[k])].radius;
                    pairs.why[i].clear();
                }
            }
        }
    }

    // How well each is placed, from the photographs read against themselves.
    const MarkFrame a = followMarks(left, marks, left), b = followMarks(right, pairs.right, right);
    std::vector<double> mismatches;
    for (int i = 0; i < marks.size(); i++) {
        if (!pairs.why.at(i).isEmpty())
            continue;
        pairs.place[i] = located(surface, marks.at(i).at, pairs.right.at(i).at, a.readings.at(i).noise, b.readings.at(i).noise);
        if (pairs.place.at(i).isMeasured())
            mismatches.push_back(pairs.place.at(i).mismatch);
    }
    pairs.mismatch = middle(mismatches);
    std::vector<Vector3d> own, all;
    QVector<SpacePoint> ownPlaces, allPlaces;
    for (int i = 0; i < marks.size(); i++) {
        if (!pairs.why.at(i).isEmpty())
            continue;
        const double noise = a.readings.at(i).noise + b.readings.at(i).noise;
        if (!pairs.place.at(i).isMeasured() || pairs.place.at(i).mismatch > std::max(0.3, 5 * pairs.mismatch) + 3 * noise) {
            pairs.why[i] = QObject::tr("the two cameras do not agree on where it is");
            pairs.right[i].at = {-1e6, -1e6};
            pairs.place[i] = {};
            continue;
        }
        all.push_back(vec(pairs.place.at(i)));
        allPlaces.append(pairs.place.at(i));
        if (!marks.at(i).still) {
            own.push_back(all.back());
            ownPlaces.append(allPlaces.last());
        }
    }
    if (all.empty()) {
        QString why;
        for (const QString &one : pairs.why)
            why = why.isEmpty() || why == one ? one : QObject::tr("see the table");
        pairs.problem = QObject::tr("No mark was found by both cameras: %1.").arg(why);
        return pairs;
    }
    const std::vector<Vector3d> &use = own.empty() ? all : own;
    if (!inLine(use))
        pairs.axes = specimenAxes(own.empty() ? allPlaces : ownPlaces);
    if (pairs.axes.isValid()) {
        pairs.axesNote = pairs.axes.lengthDecides
                             ? QObject::tr("x runs along the length of the marks, z out of the plane through them, toward the cameras")
                             : QObject::tr("x runs to the right in the left photograph, z out of the plane through the marks, toward the cameras");
    } else {
        pairs.axes = lineAxes(use);
        pairs.axesNote = use.size() > 1 ? QObject::tr("x runs along the line of the marks, z straight across it toward the cameras")
                                        : QObject::tr("x runs to the right in the left photograph, z toward the cameras");
    }
    return pairs;
}

MarkFrame followMarks(const MarkPhoto &leftReference, const MarkPhoto &rightReference, const QVector<Mark> &marks, const MarkPairs &pairs,
                      const StereoCalibration &calibration, const MarkPhoto &left, const MarkPhoto &right, const MarkFrame *before)
{
    // Each camera for itself: how the two moved is told in space.
    QVector<Mark> asRight = pairs.right;
    for (int i = 0; i < marks.size(); i++)
        asRight[i].still = marks.at(i).still;
    MarkFrame leftBefore, rightBefore;
    if (before && before->readings.size() == marks.size()) {
        leftBefore.readings.resize(marks.size());
        rightBefore.readings.resize(marks.size());
        for (int i = 0; i < marks.size(); i++) {
            const MarkReading &was = before->readings.at(i);
            leftBefore.readings[i].found = was.inLeft;
            leftBefore.readings[i].at = was.at;
            rightBefore.readings[i].found = was.inRight;
            rightBefore.readings[i].at = was.right;
        }
    }
    MarkFrame frame = followMarks(leftReference, marks, left, leftBefore.found() > 0 ? &leftBefore : nullptr, false);
    const MarkFrame other = followMarks(rightReference, asRight, right, rightBefore.found() > 0 ? &rightBefore : nullptr, false);
    frame.twoCameras = true;
    frame.rightPath = right.path();
    if (frame.problem.isEmpty())
        frame.problem = other.problem;

    const StereoSurface surface(calibration);
    std::vector<double> mismatches;
    for (int i = 0; i < marks.size(); i++) {
        MarkReading &r = frame.readings[i];
        const MarkReading &o = other.readings.at(i);
        r.inLeft = r.found;
        r.inRight = o.found;
        r.right = o.at;
        r.from = pairs.place.at(i);
        r.found = r.inLeft && r.inRight && pairs.why.at(i).isEmpty();
        if (!pairs.why.at(i).isEmpty())
            r.why = pairs.why.at(i);
        else if (r.inLeft && !r.inRight)
            r.why = QObject::tr("in the right camera's photograph: %1").arg(o.why);
        if (!r.found)
            continue;
        r.place = located(surface, r.at, r.right, r.noise, o.noise);
        r.noise = std::max(r.noise, o.noise);
        if (r.place.isMeasured())
            mismatches.push_back(r.place.mismatch);
    }
    frame.mismatch = middle(mismatches);
    std::vector<int> still;
    std::vector<Vector3d> stillAt;
    for (int i = 0; i < marks.size(); i++) {
        MarkReading &r = frame.readings[i];
        if (!r.found)
            continue;
        if (!r.place.isMeasured() || r.place.mismatch > std::max(0.3, 5 * frame.mismatch) + 6 * r.noise) {
            r.found = false;
            r.why = QObject::tr("the two cameras do not agree on where it is");
            r.place = {};
            continue;
        }
        if (marks.at(i).still) {
            still.push_back(i);
            stillAt.push_back(vec(r.from));
        }
    }

    // How the cameras moved together: the turn and shift that lay what stands still back on
    // the reference, each mark held as sure as it is, which is less toward the cameras.
    frame.stillUsed = int(still.size());
    Matrix3d turn = Matrix3d::Identity();
    Vector3d shift = Vector3d::Zero();
    Eigen::Matrix<double, 6, 6> unsure = Eigen::Matrix<double, 6, 6>::Zero();
    const auto slope = [](const Vector3d &p) {      // of the place, with the turn and the shift
        Eigen::Matrix<double, 3, 6> j;
        j << 0, p.z(), -p.y(), 1, 0, 0, -p.z(), 0, p.x(), 0, 1, 0, p.y(), -p.x(), 0, 0, 0, 1;
        return j;
    };
    if (still.size() >= 3 && !inLine(stillAt)) {
        Eigen::Matrix3Xd now(3, still.size()), was(3, still.size());
        for (size_t k = 0; k < still.size(); k++) {
            now.col(long(k)) = vec(frame.readings.at(still[k]).place);
            was.col(long(k)) = stillAt[k];
        }
        const Eigen::Matrix4d start = Eigen::umeyama(now, was, false);
        turn = start.topLeftCorner<3, 3>();
        shift = start.topRightCorner<3, 1>();
        double squares = 0;
        for (int round = 0; round < 6; round++) {
            Eigen::Matrix<double, 6, 6> a = Eigen::Matrix<double, 6, 6>::Zero();
            Eigen::Matrix<double, 6, 1> b = Eigen::Matrix<double, 6, 1>::Zero();
            squares = 0;
            for (size_t k = 0; k < still.size(); k++) {
                const MarkReading &r = frame.readings.at(still[k]);
                const Vector3d at = turn * vec(r.place) + shift, off = stillAt[k] - at;
                const Matrix3d sure = (spread(r.from) + spread(r.place)).inverse();
                const auto j = slope(at);
                a += j.transpose() * sure * j;
                b += j.transpose() * sure * off;
                squares += off.squaredNorm();
            }
            unsure = a.inverse();
            const Eigen::Matrix<double, 6, 1> by = unsure * b;
            const double angle = by.head<3>().norm();
            const Matrix3d more = angle > 0 ? Eigen::AngleAxisd(angle, Vector3d(by.head<3>() / angle)).toRotationMatrix() : Matrix3d::Identity();
            turn = more * turn;
            shift = more * shift + by.tail<3>();
        }
        frame.cameraOut = true;
        frame.cameraRms = std::sqrt(squares / std::max(1.0, 3.0 * double(still.size()) - 6));
    }
    std::vector<Vector3d> stillOnce;    // on the reference
    for (int i = 0; i < marks.size(); i++)
        if (marks.at(i).still && pairs.why.at(i).isEmpty())
            stillOnce.push_back(vec(pairs.place.at(i)));
    frame.cameraMissed = !frame.cameraOut && stillOnce.size() >= 3 && !inLine(stillOnce);
    for (int i = 0; i < marks.size(); i++) {
        MarkReading &r = frame.readings[i];
        if (!r.found)
            continue;
        if (frame.cameraOut) {
            const Vector3d as = vec(r.place), at = turn * as + shift;
            const auto j = slope(at);
            const Matrix3d c = turn * spread(r.place) * turn.transpose() + j * unsure * j.transpose();
            frame.cameraShift = std::max(frame.cameraShift, (at - as).norm());
            r.place.x = at.x(), r.place.y = at.y(), r.place.z = at.z();
            const double kept[6] = {c(0, 0), c(0, 1), c(0, 2), c(1, 1), c(1, 2), c(2, 2)};
            std::copy_n(kept, 6, r.place.covariance);
        }
        r.movement = pairs.axes.movement(r.from, r.place);
    }
    return frame;
}

QString stereoMarksReport(const QVector<Mark> &marks, const MarkPairs &pairs, const QVector<MarkFrame> &frames)
{
    if (!pairs.problem.isEmpty())
        return pairs.problem;
    QStringList said, never, lost;
    int whole = 0, still = 0, out = 0;
    double flat = 0, toward = 0, shift = 0, rms = 0, mismatch = 0, nearest = 1e30, farthest = 0;
    for (int i = 0; i < marks.size(); i++) {
        still += marks.at(i).still;
        if (!pairs.why.at(i).isEmpty()) {
            never << QObject::tr("%1: %2").arg(marks.at(i).name, pairs.why.at(i));
            continue;
        }
        nearest = std::min(nearest, pairs.place.at(i).z);
        farthest = std::max(farthest, pairs.place.at(i).z);
    }
    for (int f = 0; f < frames.size(); f++) {
        const MarkFrame &frame = frames.at(f);
        whole += frame.found() == marks.size();
        out += frame.cameraOut;
        shift = std::max(shift, frame.cameraShift);
        rms = std::max(rms, frame.cameraRms);
        mismatch = std::max(mismatch, std::isfinite(frame.mismatch) ? frame.mismatch : 0.0);
        if (frame.cameraMissed && frame.problem.isEmpty())
            lost << cameraMissedSentence(f + 1);
        QStringList names;
        QString why;
        for (int i = 0; i < marks.size(); i++) {
            const MarkReading &r = frame.readings.at(i);
            if (r.found) {
                flat = std::max({flat, r.movement.sigmaX(), r.movement.sigmaY()});
                toward = std::max(toward, r.movement.sigmaZ());
            } else if (pairs.why.at(i).isEmpty()) {
                names << marks.at(i).name;
                why = why.isEmpty() || why == r.why ? r.why : QObject::tr("see the table");
            }
        }
        if (!names.isEmpty())
            lost << QObject::tr("Frame %1: %2 not found, %3.")
                        .arg(f + 1).arg(names.size() > 6 ? QObject::tr("%1 marks").arg(names.size()) : names.join(QStringLiteral(", ")), why);
    }
    said << QObject::tr("%1 marks followed through %2 pairs of photographs; all of them in %3.").arg(marks.size()).arg(frames.size()).arg(whole);
    said << (farthest - nearest < 1 ? QObject::tr("They are %1 mm from the left camera; if that is not so, the dots were matched wrongly.").arg(nearest, 0, 'f', 0)
                                    : QObject::tr("They are %1 to %2 mm from the left camera; if that is not so, the dots were matched wrongly.")
                                          .arg(nearest, 0, 'f', 0).arg(farthest, 0, 'f', 0));
    said << QObject::tr("Movements are along the marks: %1.").arg(pairs.axesNote);
    if (toward > 0)
        said << QObject::tr("Each is known to %1 mm along x and y and to %2 mm toward the cameras, or better, by how well the marks are placed; "
                            "an error of the calibration is not in it.").arg(flat, 0, 'g', 2).arg(toward, 0, 'g', 2);
    if (std::isfinite(pairs.mismatch))
        said << (mismatch > 3 * std::max(0.05, pairs.mismatch)
                     ? QObject::tr("The two cameras agree to %1 px at first and only to %2 px later: one of them has moved against the other, "
                                   "and they need calibrating again.").arg(pairs.mismatch, 0, 'g', 2).arg(mismatch, 0, 'g', 2)
                     : QObject::tr("The two cameras agree to %1 px.").arg(std::max(mismatch, pairs.mismatch), 0, 'g', 2));
    if (out > 0) {
        said << QObject::tr("How the cameras moved together, up to %1 mm, was taken out by the marks that stand still in %2 of the pairs. "
                            "Those agree with one another to %3 mm.").arg(shift, 0, 'f', 2).arg(out).arg(rms, 0, 'g', 2);
    } else {
        said << (still > 0 ? QObject::tr("How the cameras moved together is still in the movements: taking it out needs three marks "
                                         "that stand still, not in one line.")
                           : QObject::tr("How the cameras moved together is in the movements, but not in the lengths. Three marks "
                                         "that stand still, not in one line, take it out."));
    }
    if (!never.isEmpty())
        said << QObject::tr("Not found by both cameras: %1.").arg(never.mid(0, 4).join(QStringLiteral("; ")))
             + (never.size() > 4 ? QLatin1Char(' ') + QObject::tr("And %1 more.").arg(never.size() - 4) : QString());
    said += lost.mid(0, 8);
    if (lost.size() > 8)
        said << QObject::tr("And %1 frames more with marks missing.").arg(lost.size() - 8);
    return said.join(QLatin1Char(' '));
}

QString stereoMarksCsv(const QVector<Mark> &marks, const MarkPairs &pairs, const QVector<MarkFrame> &frames, const FrameTimes &times,
                       const FrameForces &forces)
{
    QString text;
    QTextStream out(&text);
    out.setRealNumberPrecision(9);
    out << "# Marks followed by SurView with two cameras. Places and movements in millimeters: " << pairs.axesNote
        << "; y the third. Places are from the middle of the marks on the reference.\n";
    out << "# x_left to y_right are where each camera has the mark in its own photograph, px, x right, y down. The movement of the "
           "cameras is taken out of the millimeters where cameras_out is 1; they are empty where that was asked for and could not be done.\n";
    out << "frame,photograph_left,photograph_right,time_s,force_N,mark,kind,still,x_left,y_left,x_right,y_right,"
           "x_mm,y_mm,z_mm,dx_mm,dy_mm,dz_mm,sigma_dx_mm,sigma_dy_mm,sigma_dz_mm,mismatch_px,cameras_out\n";
    const auto quoted = [](QString s) { return QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"'); };
    for (int f = 0; f < frames.size(); f++) {
        const MarkFrame &frame = frames.at(f);
        for (int i = 0; i < marks.size(); i++) {
            const Mark &mark = marks.at(i);
            const MarkReading &r = frame.readings.at(i);
            out << f + 1 << ',' << quoted(QFileInfo(frame.path).fileName()) << ',' << quoted(QFileInfo(frame.rightPath).fileName()) << ',';
            if (f < times.frames.size() && times.frames.at(f).known)
                out << times.frames.at(f).seconds;
            out << ',';
            if (f < forces.frames.size() && forces.frames.at(f).known)
                out << forces.frames.at(f).newtons;
            out << ',' << quoted(mark.name) << ',' << (mark.kind == Mark::Dot ? "dot" : mark.kind == Mark::Code ? "code" : "patch") << ','
                << int(mark.still) << ',';
            if (r.inLeft)
                out << r.at.x() << ',' << r.at.y() << ',';
            else
                out << ",,";
            if (r.inRight)
                out << r.right.x() << ',' << r.right.y() << ',';
            else
                out << ",,";
            if (r.found) {
                const SpacePoint p = pairs.axes.place(r.place), &m = r.movement;
                if (frame.cameraMissed)
                    out << ",,,,,,,,," << r.place.mismatch;
                else
                    out << p.x << ',' << p.y << ',' << p.z << ',' << m.x << ',' << m.y << ',' << m.z << ',' << m.sigmaX() << ',' << m.sigmaY()
                        << ',' << m.sigmaZ() << ',' << r.place.mismatch;
            } else {
                out << ",,,,,,,,,";
            }
            out << ',' << int(frame.cameraOut) << '\n';
        }
    }
    return text;
}
