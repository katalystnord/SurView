#include "core/FieldLayout.h"

#include "core/Correlation.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

// The channel's value at one point, or not-a-number where that point holds no
// measurement of it. One place, so the layout and the range cannot disagree
// about which points count.
float valueAt(const CorrelationPoint &point, FieldChannel channel)
{
    const float nothing = std::numeric_limits<float>::quiet_NaN();

    if (fieldChannelIsStrain(channel)) {
        if (!point.strainFitted)
            return nothing;
        switch (channel) {
        case FieldChannel::StrainXX:
            return point.exx;
        case FieldChannel::StrainYY:
            return point.eyy;
        case FieldChannel::StrainXY:
            return point.exy;
        default:
            return nothing;
        }
    }

    if (!point.converged)
        return nothing;

    switch (channel) {
    case FieldChannel::NoiseFloor:
        // Zero would claim a perfect measurement, so an unmeasured one is
        // not-a-number exactly as an unsolved displacement is.
        return point.noiseFloorMeasured ? point.noiseFloor : nothing;
    case FieldChannel::ExpectedError:
        return point.expectedError >= 0.f ? point.expectedError : nothing;
    case FieldChannel::StrainExpectedError:
        return point.strainFitted && point.strainError >= 0.f ? point.strainError : nothing;
    case FieldChannel::RepeatScatter:
    case FieldChannel::MovementRepeatScatter:
        return point.repeatScatter >= 0.f ? point.repeatScatter : nothing;
    case FieldChannel::StrainFlattened:
        return point.strainFitted && point.strainFlattened >= 0.f ? point.strainFlattened : nothing;
    case FieldChannel::MatchConditioning:
        return point.conditioningMeasured ? point.conditioning : nothing;
    case FieldChannel::ClippedShare:
        // In per cent, which is how the scale and the prose state it.
        return point.clippedShareMeasured ? 100.f * point.clippedShare : nothing;
    default:
        break;
    }

    if (channel == FieldChannel::RecoveredOnSecondPass) {
        // ⚑ Reached only past the converged guard above, and that is the whole
        // point. A point that was never measured is not "not recovered", it is
        // nothing: drawn as a zero it would take the same colour as a point the
        // first solve got right, so every hole in the field would fill in with
        // the most reassuring reading available.
        return point.recovered ? 1.f : 0.f;
    }

    const SpaceReading &space = point.space;
    if (fieldChannelApplies(channel, true) && !fieldChannelApplies(channel, false) && !space.measured)
        return nothing;
    switch (channel) {
    case FieldChannel::Movement:
        return space.movement();
    case FieldChannel::MovementX:
        return space.dx;
    case FieldChannel::MovementY:
        return space.dy;
    case FieldChannel::MovementZ:
        return space.dz;
    case FieldChannel::Height:
        return space.z + space.dz;
    case FieldChannel::MovementNoiseFloor:
        // Zero would claim a perfect measurement, as for the noise floor above.
        return space.sigma() > 0.f ? space.sigma() : nothing;
    case FieldChannel::MovementExpectedError:
        return space.error() >= 0.f ? space.error() : nothing;
    case FieldChannel::CameraMismatch:
        return space.mismatch;
    case FieldChannel::DisplacementMagnitude:
        return float(std::hypot(point.u, point.v));
    case FieldChannel::DisplacementX:
        return point.u;
    case FieldChannel::DisplacementY:
        return point.v;
    default:
        return nothing;
    }
}

}  // namespace

bool fieldChannelApplies(FieldChannel channel, bool twoCameras)
{
    switch (channel) {
    case FieldChannel::DisplacementMagnitude:
    case FieldChannel::DisplacementX:
    case FieldChannel::DisplacementY:
    case FieldChannel::ExpectedError:
    case FieldChannel::RepeatScatter:
        // The movement in the left photograph says little beside the movement
        // itself, and two displacements in one list invite reading the wrong one.
        return !twoCameras;
    case FieldChannel::Movement:
    case FieldChannel::MovementX:
    case FieldChannel::MovementY:
    case FieldChannel::MovementZ:
    case FieldChannel::Height:
    case FieldChannel::MovementNoiseFloor:
    case FieldChannel::MovementExpectedError:
    case FieldChannel::CameraMismatch:
    case FieldChannel::MovementRepeatScatter:
        return twoCameras;
    default:
        return true;
    }
}

FieldChannel firstFieldChannel(bool twoCameras)
{
    return twoCameras ? FieldChannel::Movement : FieldChannel::DisplacementMagnitude;
}

QVector<FieldChannelInfo> offeredFieldChannels(bool twoCameras)
{
    QVector<FieldChannelInfo> channels;
    for (FieldChannel channel : {FieldChannel::Movement,
                                 FieldChannel::MovementX,
                                 FieldChannel::MovementY,
                                 FieldChannel::MovementZ,
                                 FieldChannel::Height,
                                 FieldChannel::DisplacementMagnitude,
                                 FieldChannel::DisplacementX,
                                 FieldChannel::DisplacementY,
                                 FieldChannel::StrainXX,
                                 FieldChannel::StrainYY,
                                 FieldChannel::StrainXY,
                                 FieldChannel::MovementExpectedError,
                                 FieldChannel::MovementNoiseFloor,
                                 FieldChannel::CameraMismatch,
                                 FieldChannel::ExpectedError,
                                 FieldChannel::StrainExpectedError,
                                 FieldChannel::StrainFlattened,
                                 FieldChannel::NoiseFloor,
                                 FieldChannel::RepeatScatter,
                                 FieldChannel::MovementRepeatScatter,
                                 FieldChannel::MatchConditioning,
                                 FieldChannel::ClippedShare,
                                 FieldChannel::RecoveredOnSecondPass}) {
        if (!fieldChannelApplies(channel, twoCameras))
            continue;
        // Asked of the same functions everything else asks, so this list
        // cannot drift from how a channel actually behaves.
        channels.append(FieldChannelInfo{
            channel,
            fieldChannelName(channel),
            fieldChannelUnit(channel),
            fieldChannelNote(channel),
            fieldChannelNeedsStrain(channel),
            fieldChannelIsCentredOnZero(channel),
        });
    }
    return channels;
}

QString fieldChannelName(FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::DisplacementMagnitude:
        return QObject::tr("Displacement magnitude");
    case FieldChannel::DisplacementX:
        return QObject::tr("Displacement u (x)");
    case FieldChannel::DisplacementY:
        return QObject::tr("Displacement v (y)");
    case FieldChannel::StrainXX:
        return QObject::tr("Strain exx");
    case FieldChannel::StrainYY:
        return QObject::tr("Strain eyy");
    case FieldChannel::StrainXY:
        return QObject::tr("Shear strain exy");
    // Named for what it is first and for what the literature calls it second,
    // so both audiences find it: a reader who has never met the symbol learns
    // that this is a floor rather than an error bar, and a reader who knows
    // DIC recognises sigma and beta on sight.
    case FieldChannel::NoiseFloor:
        return QObject::tr("Noise floor, sigma");
    case FieldChannel::ExpectedError:
        return QObject::tr("Expected error");
    case FieldChannel::StrainExpectedError:
        return QObject::tr("Expected error of strain");
    case FieldChannel::RepeatScatter:
    case FieldChannel::MovementRepeatScatter:
        return QObject::tr("Scatter between photographs");
    case FieldChannel::StrainFlattened:
        return QObject::tr("Strain lost in the fit");
    case FieldChannel::MatchConditioning:
        return QObject::tr("Match conditioning, beta");
    case FieldChannel::ClippedShare:
        return QObject::tr("Clipped share of subset");
    case FieldChannel::RecoveredOnSecondPass:
        return QObject::tr("Measured on the second pass");
    case FieldChannel::Movement:
        return QObject::tr("Movement");
    case FieldChannel::MovementX:
        return QObject::tr("Movement x");
    case FieldChannel::MovementY:
        return QObject::tr("Movement y");
    case FieldChannel::MovementZ:
        return QObject::tr("Movement z");
    case FieldChannel::Height:
        return QObject::tr("Height");
    case FieldChannel::MovementNoiseFloor:
        return QObject::tr("Movement noise");
    case FieldChannel::MovementExpectedError:
        return QObject::tr("Expected error of movement");
    case FieldChannel::CameraMismatch:
        return QObject::tr("Camera mismatch");
    }
    return QString();
}

bool fieldChannelIsInMillimeters(FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::Movement:
    case FieldChannel::MovementX:
    case FieldChannel::MovementY:
    case FieldChannel::MovementZ:
    case FieldChannel::Height:
    case FieldChannel::MovementNoiseFloor:
    case FieldChannel::MovementExpectedError:
    case FieldChannel::MovementRepeatScatter:
        return true;
    default:
        return false;
    }
}

QString fieldChannelUnit(FieldChannel channel)
{
    // A flag names its two states instead of naming a unit, so the bar's title
    // carries the whole legend and a reader never has to guess which end of a
    // two-colour scale means which.
    if (channel == FieldChannel::RecoveredOnSecondPass)
        return QObject::tr("0 = first solve, 1 = second pass");
    if (channel == FieldChannel::ClippedShare)
        return QObject::tr("%");

    if (fieldChannelIsInMillimeters(channel))
        return QObject::tr("mm");

    // Strain is a ratio and conditioning is a reciprocal slope carrying
    // arbitrary per-axis factors; neither has a unit. Saying so beats leaving
    // it blank, which reads as an oversight, and beats inventing one. The noise
    // floor is a displacement and is in pixels like the rest.
    return fieldChannelIsDimensionless(channel) ? QObject::tr("dimensionless")
                                                : QObject::tr("px");
}

bool fieldChannelIsDimensionless(FieldChannel channel)
{
    // Strain is a ratio; conditioning is a reciprocal slope carrying arbitrary
    // per-axis factors. The noise floor is a displacement and is in pixels like
    // the rest.
    return fieldChannelNeedsStrain(channel)
           || channel == FieldChannel::MatchConditioning
           || channel == FieldChannel::RecoveredOnSecondPass;
}

bool fieldChannelIsFlag(FieldChannel channel)
{
    return channel == FieldChannel::RecoveredOnSecondPass;
}

bool fieldChannelIsReliability(FieldChannel channel)
{
    return channel == FieldChannel::NoiseFloor
           || channel == FieldChannel::ExpectedError
           || channel == FieldChannel::MatchConditioning
           || channel == FieldChannel::ClippedShare
           || channel == FieldChannel::MovementNoiseFloor
           || channel == FieldChannel::MovementExpectedError
           || channel == FieldChannel::StrainExpectedError
           || channel == FieldChannel::StrainFlattened
           || channel == FieldChannel::RepeatScatter
           || channel == FieldChannel::MovementRepeatScatter
           || channel == FieldChannel::CameraMismatch;
}

QString fieldChannelNote(FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::DisplacementMagnitude:
        return QObject::tr("How far each point moved, regardless of direction. "
                           "Measured against the reference frame, so a specimen "
                           "that simply shifted reads the same as one that "
                           "deformed.");
    case FieldChannel::DisplacementX:
        return QObject::tr("Movement along x, positive to the right.");
    case FieldChannel::DisplacementY:
        return QObject::tr("Movement along y, positive DOWN the image, matching "
                           "the image's own row order.");
    case FieldChannel::StrainXX:
    case FieldChannel::StrainYY:
    case FieldChannel::StrainXY:
        return QObject::tr("Fitted from the displacements of neighbouring "
                           "points, not measured at this one, so it describes a "
                           "subregion rather than a pixel.");
    case FieldChannel::NoiseFloor:
        // The sentence this whole channel exists to be read alongside.
        return QObject::tr(
            "DIC's sigma: the finest displacement this subset's speckle can "
            "resolve against the image noise. A lower bound on error, not a "
            "total error bar - it excludes interpolation bias, out-of-plane "
            "motion and systematic error, and never examines the target image. "
            "Larger is worse.");
    case FieldChannel::ExpectedError:
        return QObject::tr(
            "How far off each point may be, one standard deviation, from how "
            "much the parts of its subset disagree about where it went. Where "
            "it is many times the noise floor, the pattern itself changed, or "
            "moved in a way the subset cannot follow. It does not see "
            "out-of-plane motion or lens distortion, and is too small where "
            "the speckles are nearly as large as the subset. Larger is worse.");
    case FieldChannel::StrainExpectedError:
        return QObject::tr(
            "How far off the least certain of the three strains may be, one "
            "standard deviation, from the expected error of the movements it was "
            "fitted to. A wider strain radius lowers it. It does not see strain "
            "that changes within that radius, which the fit flattens. Larger is "
            "worse.");
    case FieldChannel::RepeatScatter:
    case FieldChannel::MovementRepeatScatter:
        return QObject::tr(
            "How far photographs of the same visit differ here, one standard "
            "deviation of a single one: seen, not calculated. Rough at a single "
            "point where there are only a few photographs, so look for areas. "
            "Where an area stands out, something moved between the photographs: "
            "warm air, a loose edge, the camera. Larger is worse.");
    case FieldChannel::StrainFlattened:
        return QObject::tr(
            "About how much of the strain the fit flattened away at least, of "
            "the one of the three that lost most, because strain changes within "
            "the strain radius. Zero where nothing stands out of the noise, "
            "which is not a promise that nothing was lost. A smaller strain "
            "radius loses less. Larger is worse.");
    case FieldChannel::MatchConditioning:
        return QObject::tr(
            "DIC's beta: how sharply the correlation cost rises around the "
            "solution that was found. Unlike the noise floor it does judge this "
            "particular match, but it is a relative score with no absolute "
            "meaning - compare points within one run, never across runs. "
            "Larger is worse.");
    case FieldChannel::ClippedShare:
        return QObject::tr(
            "How much of each subset sits at the darkest or brightest value the "
            "reference image holds, where the camera recorded nothing and the "
            "speckle is gone - glare, or a shadow crushed to black. A subset "
            "mostly clipped has nothing to correlate, and can still converge "
            "and read as a measurement. Judged on the reference image only. "
            "Larger is worse.");
    case FieldChannel::RecoveredOnSecondPass:
        return QObject::tr(
            "Which points the first solve could not measure well and the second "
            "pass repaired. Not a measure of quality: a repaired point was "
            "solved in full and carries its own correlation, which is the "
            "channel to read for how good it is. This one says only how it was "
            "reached. Points that were never measured are blank here, not zero.");
    case FieldChannel::Movement:
        return QObject::tr("How far each point moved in space, in any direction, since the "
                           "reference. A specimen that was only carried along reads the "
                           "same as one that deformed.");
    case FieldChannel::MovementX:
        return QObject::tr("Movement along the specimen's x: along its length, or along "
                           "the reference picture's horizontal when it is not clearly longer "
                           "one way. The axes are set on the reference and kept.");
    case FieldChannel::MovementY:
        return QObject::tr("Movement along the specimen's y, square to its x and in its "
                           "plane.");
    case FieldChannel::MovementZ:
        return QObject::tr("Movement out of the specimen's plane, positive toward the "
                           "camera. The least certain of the three.");
    case FieldChannel::Height:
        return QObject::tr("How far the surface stands out, now, from the flat plane fitted "
                           "to the specimen on the reference, positive toward the camera. "
                           "Its shape and its movement together.");
    case FieldChannel::MovementNoiseFloor:
        return QObject::tr("The finest movement the pattern can resolve against the image "
                           "noise, one standard deviation, the three directions together. "
                           "A lower bound on error: with two cameras, nothing of the "
                           "calibration's is in it. Larger is worse.");
    case FieldChannel::MovementExpectedError:
        return QObject::tr("How far off each movement may be, one standard deviation, the three "
                           "directions together, from how much the parts of its subsets disagree "
                           "in all photographs. Where it is many times the movement noise, the "
                           "pattern itself changed. With two cameras, nothing of the calibration's "
                           "error is in it. Larger is worse.");
    case FieldChannel::CameraMismatch:
        return QObject::tr("How far the sights of a point miss each other, in the "
                           "photographs. With two cameras, raised everywhere it means that a "
                           "camera has moved since the calibration, and a match that slid along "
                           "the line the cameras allow gives a wrong depth and does not show "
                           "here. Larger is worse.");
    }
    return QString();
}

bool fieldChannelNeedsStrain(FieldChannel channel)
{
    return fieldChannelIsStrain(channel) || channel == FieldChannel::StrainExpectedError || channel == FieldChannel::StrainFlattened;
}

bool fieldChannelHasValues(FieldChannel channel, const CorrelationResult &result)
{
    if (fieldChannelNeedsStrain(channel) && !result.hasStrain())
        return false;
    switch (channel) {
    case FieldChannel::RecoveredOnSecondPass:
        // A run that never made the second pass would be one color all over,
        // true and not to be told from a fault.
        return result.recoveryRequested;
    case FieldChannel::StrainFlattened:
    case FieldChannel::RepeatScatter:
    case FieldChannel::MovementRepeatScatter:
        return std::any_of(result.points.begin(), result.points.end(),
                           [channel](const CorrelationPoint &point) { return !std::isnan(valueAt(point, channel)); });
    default:
        return true;
    }
}

bool fieldChannelIsStrain(FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::StrainXX:
    case FieldChannel::StrainYY:
    case FieldChannel::StrainXY:
        return true;
    case FieldChannel::DisplacementMagnitude:
    case FieldChannel::DisplacementX:
    case FieldChannel::DisplacementY:
    case FieldChannel::NoiseFloor:
    case FieldChannel::ExpectedError:
    case FieldChannel::MatchConditioning:
    case FieldChannel::ClippedShare:
    default:
        return false;
    }
}

bool fieldChannelIsCentredOnZero(FieldChannel channel)
{
    // Strain only. Displacement is measured against wherever the reference
    // frame happens to sit, so a specimen that simply translated has a large
    // displacement everywhere and no strain anywhere -- centring its scale on
    // zero would spend half the colours on values that cannot occur and flatten
    // the variation that is actually the measurement.
    return fieldChannelIsStrain(channel);
}

QVector<float> layoutField(const CorrelationResult &result, FieldChannel channel)
{
    const int cells = result.gridColumns * result.gridRows;
    if (cells <= 0)
        return {};

    QVector<float> values(cells, std::numeric_limits<float>::quiet_NaN());

    for (const CorrelationPoint &point : result.points) {
        // Placed by the cell the point recorded, never by its position in the
        // list: with a region excluding cells the two differ, and filling in
        // list order slides the whole field sideways.
        if (point.gridIndex < 0 || point.gridIndex >= cells)
            continue;
        const float value = valueAt(point, channel);
        if (!std::isnan(value))
            values[point.gridIndex] = value;
    }

    return values;
}

bool fieldValueRange(const CorrelationResult &result, FieldChannel channel,
                     double &lowest, double &highest)
{
    bool any = false;
    for (const CorrelationPoint &point : result.points) {
        const float value = valueAt(point, channel);
        if (std::isnan(value))
            continue;
        if (!any) {
            lowest = highest = value;
            any = true;
        } else {
            lowest = std::min(lowest, double(value));
            highest = std::max(highest, double(value));
        }
    }
    return any;
}

int fieldScaleSignificantDigits(double lowest, double highest)
{
    // Three is the floor: fewer cannot separate two neighbouring ticks of any
    // scale worth drawing. Nine is the ceiling: a float carries about seven
    // significant figures, so digits past this are the storage format talking
    // rather than the instrument.
    constexpr int kFewest = 3;
    constexpr int kMost = 9;

    const double span = highest - lowest;
    if (!(span > 0.0))
        return kFewest;

    const double reach = std::max(std::abs(lowest), std::abs(highest));
    if (!(reach > 0.0))
        return kFewest;

    // Against the gap between neighbouring ticks, not the span: the labels have
    // to differ from EACH OTHER, and the scale bar draws five of them. The
    // number of digits between the largest label and that gap is how many the
    // reader needs before the labels stop repeating.
    const double tickStep = span / 4.0;
    const int needed = int(std::ceil(std::log10(reach / tickStep))) + 1;
    return std::clamp(needed, kFewest, kMost);
}

namespace
{

// Every measured noise floor in the run, sorted. Shared by the two functions
// below so they cannot disagree about which points count.
QVector<double> sortedNoiseFloors(const CorrelationResult &result)
{
    QVector<double> floors;
    floors.reserve(result.points.size());
    for (const CorrelationPoint &point : result.points) {
        if (point.converged && point.noiseFloorMeasured && point.noiseFloor > 0.f)
            floors.append(double(point.noiseFloor));
    }
    std::sort(floors.begin(), floors.end());
    return floors;
}

// Nearest rank, so the answer is always a floor some point actually has rather
// than an interpolation between two of them.
double percentileOf(const QVector<double> &sorted, double fraction)
{
    const int rank = int(std::ceil(fraction * sorted.size())) - 1;
    return sorted.at(std::clamp(rank, 0, int(sorted.size()) - 1));
}

}  // namespace

bool noiseFloorSpread(const CorrelationResult &result, double &lowest,
                      double &typicalHighest)
{
    const QVector<double> floors = sortedNoiseFloors(result);
    if (floors.isEmpty())
        return false;

    lowest = floors.first();
    typicalHighest = percentileOf(floors, 0.95);
    return true;
}

bool expectedErrorSpread(const CorrelationResult &result, double &typical, double &highest, double &timesFloor)
{
    QVector<double> errors;
    for (const CorrelationPoint &point : result.points)
        if (point.converged && point.expectedError >= 0.f)
            errors.append(double(point.expectedError));
    const QVector<double> floors = sortedNoiseFloors(result);
    if (errors.isEmpty() || floors.isEmpty())
        return false;
    std::sort(errors.begin(), errors.end());
    typical = percentileOf(errors, 0.5);
    highest = percentileOf(errors, 0.95);
    timesFloor = typical / percentileOf(floors, 0.5);
    return true;
}

bool strainErrorSpread(const CorrelationResult &result, double &typical, double &highest)
{
    QVector<double> errors;
    for (const CorrelationPoint &point : result.points)
        if (point.strainFitted && point.strainError >= 0.f)
            errors.append(double(point.strainError));
    if (errors.isEmpty())
        return false;
    std::sort(errors.begin(), errors.end());
    typical = percentileOf(errors, 0.5);
    highest = percentileOf(errors, 0.95);
    return true;
}

QString noiseFloorAgainstMovement(const CorrelationResult &result)
{
    // ⚑ A PERCENTILE, not the worst point. The worst point is not the field.
    //
    // Found on real data, and only findable there: a synthetic pattern fills
    // the frame, while a photograph of a specimen leaves dark background around
    // it that the grid covers too. A subset out there carries almost no
    // gradient energy, so its noise floor is enormous -- and it correlates
    // beautifully, because flat matches flat. On the pyALDIC tension sequence
    // just 8 of 5401 solved points fell below 0.9, so no correlation threshold
    // would have excluded them, and one of them made an excellent measurement
    // report itself as "at worst one part in 3".
    const QVector<double> floors = sortedNoiseFloors(result);
    if (floors.isEmpty())
        return QString();

    // With two points the 95th percentile is the poorer of the two, which is
    // the honest reading of "95 per cent" on a sample that small.
    const double floor = percentileOf(floors, 0.95);
    if (!(floor > 0.0))
        return QString();

    double smallest = 0.0;
    double largest = 0.0;
    // In pixels, like the floor: with two cameras, the left photograph's.
    if (!fieldValueRange(result, FieldChannel::DisplacementMagnitude, smallest,
                         largest)) {
        return QString();
    }

    // A movement no larger than the floor that qualifies it is not a movement
    // this can put in proportion; saying "one part in 1" would be worse than
    // saying nothing.
    if (largest <= floor)
        return QString();

    const double ratio = largest / floor;
    return QObject::tr("For 95 per cent of measured points, one part in %1 of "
                       "the largest displacement measured, or better.")
        .arg(qRound(ratio));
}

bool fieldColourRange(const CorrelationResult &result, FieldChannel channel,
                      double &lowest, double &highest)
{
    if (!fieldValueRange(result, channel, lowest, highest))
        return false;

    // ⚑ A flag spans its two states whatever the data happens to hold. Left on
    // the observed range, a run that repaired nothing gives lowest == highest
    // == 0, and every measured point takes the extreme colour: a field painted
    // entirely in "repaired" on a run where nothing was.
    if (fieldChannelIsFlag(channel)) {
        lowest = 0.0;
        highest = 1.0;
        return true;
    }

    // ⚑ And a share spans the whole of what a share can be. Ranged over the
    // data, a clean specimen whose worst subset is 3 per cent clipped would
    // spend the full ramp on 0 to 3 and look, at a glance, exactly like glare
    // everywhere; on 0 to 100 it reads as the near-nothing it is.
    if (channel == FieldChannel::ClippedShare) {
        lowest = 0.0;
        highest = 100.0;
        return true;
    }

    // Tension and compression are opposite states, not two ends of one
    // continuum. Left on the range the data happens to occupy, a field that
    // ran from -0.001 to +0.004 would put the scale's midpoint at +0.0015 and
    // colour a compressed region the same as an unstrained one.
    if (fieldChannelIsCentredOnZero(channel)) {
        const double reach = std::max(std::abs(lowest), std::abs(highest));
        lowest = -reach;
        highest = reach;
    }

    return true;
}

QVector<double> fieldScaleValues(double lowest, double highest)
{
    if (!(highest > lowest))
        return {lowest};
    // About six steps of 1, 2 or 5 times a power of ten. Each value is made as a whole number
    // of steps, so that 3 times 0.2 is 0.6 and not 0.6000000000000001.
    const double rough = (highest - lowest) / 6.0;
    const int exponent = int(std::floor(std::log10(rough)));
    const double power = std::pow(10.0, std::abs(exponent));
    int times = 10;
    for (int one : {1, 2, 5}) {
        if ((exponent < 0 ? one / power : one * power) >= rough) {
            times = one;
            break;
        }
    }
    const auto value = [&](double k) { return exponent < 0 ? k * times / power : k * times * power; };
    const double step = value(1.0);
    QVector<double> values{lowest};
    for (double k = std::ceil(lowest / step); value(k) < highest; k += 1.0) {
        if (value(k) > lowest + 0.6 * step && value(k) < highest - 0.6 * step)
            values.append(value(k) + 0.0);      // no "-0"
    }
    values.append(highest);
    return values;
}

bool fieldChannelIsMeasurement(FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::DisplacementMagnitude:
    case FieldChannel::DisplacementX:
    case FieldChannel::DisplacementY:
    case FieldChannel::StrainXX:
    case FieldChannel::StrainYY:
    case FieldChannel::StrainXY:
    case FieldChannel::Movement:
    case FieldChannel::MovementX:
    case FieldChannel::MovementY:
    case FieldChannel::MovementZ:
    case FieldChannel::Height:
        return true;
    default:
        return false;
    }
}
