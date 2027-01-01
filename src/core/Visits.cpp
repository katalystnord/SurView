#include "core/Visits.h"

#include "core/Clipping.h"
#include "core/Correlation.h"
#include "core/StrainFit.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

// What is averaged, one value at a time.
struct Mean
{
    double sum = 0, squares = 0;
    int n = 0;
    void add(double value) { sum += value; squares += value * value; n++; }
    double is() const { return n > 0 ? sum / n : 0.0; }
    double spread() const { return std::max(0.0, squares - n * is() * is()); }     // summed, not divided
};

using Get = std::function<double(const CorrelationPoint &)>;

double middleOf(std::vector<double> values)
{
    if (values.empty())
        return -1.0;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

} // namespace

CorrelationResult combineVisit(const QVector<CorrelationResult> &photographs, const QVector<CorrelationResult> &reference)
{
    if (photographs.isEmpty())
        return {};
    CorrelationResult result = photographs.first();
    const bool space = result.twoCameras.used;
    result.visit.photographs = int(photographs.size());
    result.visit.ofReference = int(reference.size()) + 1;
    result.converged = result.recoveredPoints = result.maskedPoints = result.noiseFloorMeasured = 0;
    result.conditioningUnusable = result.mostlyClipped = result.strainFitted = result.belowStrainFloor = 0;
    result.changedPoints = result.changedTooMuch = result.stillUnrecovered = 0;
    result.failuresByReason.clear();
    result.secondsElapsed = 0;
    for (const CorrelationResult &one : photographs) {
        result.secondsElapsed += one.secondsElapsed;
        result.cancelled |= one.cancelled;
        result.changedPattern = std::max(result.changedPattern, one.changedPattern);
        result.changedLight = std::max(result.changedLight, one.changedLight);
        result.changedTooMuch = std::max(result.changedTooMuch, one.changedTooMuch);
        result.recoveryRounds = std::max(result.recoveryRounds, one.recoveryRounds);
        result.twoCameras.mismatch = std::max(result.twoCameras.mismatch, one.twoCameras.mismatch);
    }

    std::vector<double> scatter, fromNoise;
    for (int i = 0; i < result.points.size(); i++) {
        CorrelationPoint &point = result.points[i];
        QVector<const CorrelationPoint *> now, before;
        QString why;
        for (const CorrelationResult &one : photographs) {
            const CorrelationPoint *its = i < one.points.size() ? &one.points.at(i) : nullptr;
            if (its && its->converged)
                now.append(its);
            else if (its && why.isEmpty())
                why = its->failureReason;
        }
        for (const CorrelationResult &one : reference) {
            if (i < one.points.size() && one.points.at(i).converged)
                before.append(&one.points.at(i));
        }
        // Found in the lesser part of them, it may have been found wrongly there.
        const bool enough = 2 * now.size() > photographs.size() && 2 * (before.size() + 1) > reference.size() + 1;
        if (!enough) {
            const CorrelationPoint was = point;
            point = CorrelationPoint();
            point.gridIndex = was.gridIndex;
            point.x = was.x;
            point.y = was.y;
            point.clippedShare = was.clippedShare;
            point.clippedShareMeasured = was.clippedShareMeasured;
            point.validShare = was.validShare;
            point.masked = was.masked;
            point.space.located = was.space.located;
            point.space.x = was.space.x;
            point.space.y = was.space.y;
            point.space.z = was.space.z;
            point.zncc = was.converged ? 0.f : was.zncc;
            point.failureReason = !why.isEmpty() ? why : QObject::tr("it was not found in most photographs of the reference visit");
            result.failuresByReason[point.failureReason]++;
            result.stillUnrecovered++;
            continue;
        }

        const double m = double(now.size()), n = double(before.size() + 1);
        double off = 0, freedom = 0;
        // Averaged, less the reference visit's, where the reference itself has moved by nothing.
        const auto less = [&](const Get &get, bool repeats, bool ofStrain = false) {
            Mean later, first;
            first.add(0.0);
            for (const CorrelationPoint *one : now)
                if (!ofStrain || one->strainFitted)
                    later.add(get(*one));
            for (const CorrelationPoint *one : before)
                if (!ofStrain || one->strainFitted)
                    first.add(get(*one));
            if (repeats) {
                off += later.spread();
                freedom += m - 1;
                // The reference is a photograph of its visit like the others: its zero counts.
                off += first.spread();
                freedom += n - 1;
            }
            return float(later.is() - first.is());
        };
        const auto average = [&](const Get &get, const std::function<bool(const CorrelationPoint &)> &has, double none) {
            Mean all;
            for (const CorrelationPoint *one : now)
                if (has(*one))
                    all.add(get(*one));
            return all.n > 0 ? all.is() : none;
        };
        const auto always = [](const CorrelationPoint &) { return true; };

        const CorrelationPoint like = *now.first();
        const auto fitted = [](const QVector<const CorrelationPoint *> &all) {
            return std::count_if(all.begin(), all.end(), [](const CorrelationPoint *one) { return one->strainFitted; });
        };
        const bool strained = 2 * fitted(now) > now.size() && 2 * (fitted(before) + 1) > before.size() + 1;
        point = like;
        point.u = less([](const CorrelationPoint &p) { return double(p.u); }, !space);
        point.v = less([](const CorrelationPoint &p) { return double(p.v); }, !space);
        if (space) {
            point.space.dx = less([](const CorrelationPoint &p) { return double(p.space.dx); }, true);
            point.space.dy = less([](const CorrelationPoint &p) { return double(p.space.dy); }, true);
            point.space.dz = less([](const CorrelationPoint &p) { return double(p.space.dz); }, true);
        }
        if (strained) {
            point.exx = less([](const CorrelationPoint &p) { return double(p.exx); }, false, true);
            point.eyy = less([](const CorrelationPoint &p) { return double(p.eyy); }, false, true);
            point.strainFitted = true;
            point.strainReach = float(average([](const CorrelationPoint &p) { return double(p.strainReach); },
                                              [](const CorrelationPoint &p) { return p.strainFitted; }, 0.0));
            point.exy = less([](const CorrelationPoint &p) { return double(p.exy); }, false, true);
        } else {
            point.strainFitted = false;
            point.exx = point.eyy = point.exy = 0.f;
            point.strainReach = std::numeric_limits<float>::quiet_NaN();
            point.strainError = -1.f;
        }
        point.strainFlattened = -1.f;       // of one photograph; stateFlattening() says it for what is combined
        for (const CorrelationPoint *one : now) {
            point.zncc = std::min(point.zncc, one->zncc);
            point.recovered |= one->recovered;
            point.validShare = std::min(point.validShare, one->validShare);
            point.changedShare = std::max(point.changedShare, one->changedShare);
        }

        // A single answer's noise is one photograph's and the reference's, half of it each.
        const double less2 = 0.5 * (1.0 / m + 1.0 / n);
        const double noise = average([](const CorrelationPoint &p) { return double(p.noiseFloor); },
                                     [](const CorrelationPoint &p) { return p.noiseFloorMeasured; }, -1.0);
        point.noiseFloorMeasured = noise > 0;
        point.noiseFloor = noise > 0 ? float(noise * std::sqrt(less2)) : 0.f;
        // Of what may be off, the noise averages and the rest does not.
        const auto rest = [less2](double error, double sigma) {
            if (!(error >= 0) || !(sigma > 0))
                return error;
            return std::sqrt(std::max(0.0, error * error - sigma * sigma) + std::min(error * error, sigma * sigma) * less2);
        };
        const auto hasError = [](const CorrelationPoint &p) { return p.expectedError >= 0.f; };
        const double error = average([](const CorrelationPoint &p) { return double(p.expectedError); }, hasError, -1.0);
        point.expectedError = float(rest(error, noise));
        const double strainError = strained ? average([](const CorrelationPoint &p) { return double(p.strainError); },
                                                      [](const CorrelationPoint &p) { return p.strainError >= 0.f; }, -1.0) : -1.0;
        point.strainError = float(strainError > 0 && error > 0 ? strainError * point.expectedError / error : strainError);
        if (space) {
            using Part = float SpaceReading::*;
            const Part sigmas[3] = {&SpaceReading::sigmaX, &SpaceReading::sigmaY, &SpaceReading::sigmaZ};
            const Part errors[3] = {&SpaceReading::errorX, &SpaceReading::errorY, &SpaceReading::errorZ};
            for (int k = 0; k < 3; k++) {
                const double sigma = average([&](const CorrelationPoint &p) { return double(p.space.*sigmas[k]); }, always, 0.0);
                const double its = average([&](const CorrelationPoint &p) { return double(p.space.*errors[k]); },
                                           [&](const CorrelationPoint &p) { return p.space.*errors[k] >= 0.f; }, -1.0);
                point.space.*sigmas[k] = float(sigma * std::sqrt(less2));
                point.space.*errors[k] = float(rest(its, sigma));
            }
            point.space.mismatch = float(average([](const CorrelationPoint &p) { return double(p.space.mismatch); }, always, 0.0));
        }
        const double conditioning = average([](const CorrelationPoint &p) { return double(p.conditioning); },
                                            [](const CorrelationPoint &p) { return p.conditioningMeasured; }, -1.0);
        point.conditioningMeasured = conditioning > 0;
        point.conditioning = conditioning > 0 ? float(conditioning) : 0.f;

        if (freedom > 0) {
            point.repeatScatter = float(std::sqrt(off / freedom));
            scatter.push_back(point.repeatScatter);
            const SpaceReading &s = like.space;
            const double one = space ? std::sqrt((s.sigmaX * s.sigmaX + s.sigmaY * s.sigmaY + s.sigmaZ * s.sigmaZ) / 3.0) : noise;
            if (one > 0)
                fromNoise.push_back(one / std::sqrt(2.0));
        }
        result.converged++;
        result.recoveredPoints += point.recovered;
        result.maskedPoints += point.masked;
        result.noiseFloorMeasured += point.noiseFloorMeasured;
        result.conditioningUnusable += !point.conditioningMeasured;
        result.mostlyClipped += point.clippedShareMeasured && double(point.clippedShare) > kMostlyClipped;
        result.strainFitted += point.strainFitted;
        result.belowStrainFloor += point.zncc < kStrainFitCorrelationFloor;
        result.changedPoints += point.changedShare > 0.f;
    }
    result.visit.scatter = middleOf(scatter);
    result.visit.fromNoise = middleOf(fromNoise);
    return result;
}

QString photographsPerVisitLabel() { return QObject::tr("Photographs of each visit"); }

QString photographsPerVisitNote(int perVisit, int targets)
{
    if (perVisit <= 1)
        return QObject::tr("Every target image is a moment of its own. For a test that is visited, take several "
                           "photographs each time, the first time as well, and say here how many: they are measured one "
                           "by one and combined, and the noise falls with the square root of their number.");
    const int all = targets + 1;
    QString note = QObject::tr("The reference and the first %1 target images are the first visit, the next %2 the second, and so on.")
                       .arg(perVisit - 1).arg(perVisit);
    if (all <= perVisit)
        note += QLatin1Char(' ') + QObject::tr("There is no later visit yet.");
    else if (all % perVisit != 0)
        note += QLatin1Char(' ') + QObject::tr("With %1 images the last visit has only %2; are any missing?")
                                       .arg(all).arg(all % perVisit);
    return note;
}

QStringList visitReport(const CorrelationResult &result)
{
    const VisitRecord &visit = result.visit;
    if (!visit.isUsed())
        return {};
    QStringList lines;
    lines << QObject::tr("Combined from %1 photographs of this visit and %2 of the reference visit. What is reported is the "
                         "average of the one less that of the other.").arg(visit.photographs).arg(visit.ofReference);
    if (visit.scatter >= 0) {
        const QString unit = result.twoCameras.used ? QObject::tr("mm") : QObject::tr("px");
        QString line = QObject::tr("Photographs of one visit differ by %1 %2 at the middle point, one standard deviation of a "
                                   "single one.").arg(visit.scatter, 0, 'g', 2).arg(unit);
        if (visit.fromNoise > 0) {
            line += QLatin1Char(' ') + QObject::tr("Image noise alone would make that %1 %2.").arg(visit.fromNoise, 0, 'g', 2).arg(unit);
            if (visit.scatter > 2 * visit.fromNoise)
                line += QLatin1Char(' ') + QObject::tr("Something else moves between them: the camera, the specimen, or warm air "
                                                       "in front of it.");
        }
        lines << line;
    }
    return lines;
}
