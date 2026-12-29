#include "core/Series.h"

#include <QTextStream>

#include "core/Correlation.h"

#include <QCoreApplication>

#include <cmath>
#include <limits>

namespace {

// The measured point occupying one cell of the grid, or nullptr where the cell
// is empty or its point was rejected. Asked by CELL, never by position in the
// list: a region of interest makes the list sparse, and walking it in order
// would slide the whole field sideways.
const CorrelationPoint *measuredAtCell(const CorrelationResult &field,
                                       int column, int row)
{
    if (column < 0 || row < 0
        || column >= field.gridColumns || row >= field.gridRows) {
        return nullptr;
    }

    const int wanted = row * field.gridColumns + column;
    for (const CorrelationPoint &point : field.points) {
        if (point.gridIndex != wanted)
            continue;
        return point.converged ? &point : nullptr;
    }
    return nullptr;
}

double channelValue(const CorrelationPoint &point, FieldChannel channel)
{
    switch (channel) {
    case FieldChannel::DisplacementMagnitude:
        return std::hypot(double(point.u), double(point.v));
    case FieldChannel::DisplacementX:
        return double(point.u);
    case FieldChannel::DisplacementY:
        return double(point.v);
    case FieldChannel::StrainXX:
        return double(point.exx);
    case FieldChannel::StrainYY:
        return double(point.eyy);
    case FieldChannel::StrainXY:
        return double(point.exy);
    case FieldChannel::NoiseFloor:
        return double(point.noiseFloor);
    case FieldChannel::ExpectedError:
        return double(point.expectedError);
    case FieldChannel::StrainExpectedError:
        return double(point.strainError);
    case FieldChannel::StrainFlattened:
        return double(point.strainFlattened);
    case FieldChannel::RepeatScatter:
    case FieldChannel::MovementRepeatScatter:
        return double(point.repeatScatter);
    case FieldChannel::MatchConditioning:
        return double(point.conditioning);
    case FieldChannel::ClippedShare:
        return 100.0 * double(point.clippedShare);
    case FieldChannel::RecoveredOnSecondPass:
        return point.recovered ? 1.0 : 0.0;
    case FieldChannel::Movement:
        return double(point.space.movement());
    case FieldChannel::MovementX:
        return double(point.space.dx);
    case FieldChannel::MovementY:
        return double(point.space.dy);
    case FieldChannel::MovementZ:
        return double(point.space.dz);
    case FieldChannel::Height:
        return double(point.space.z + point.space.dz);
    case FieldChannel::MovementNoiseFloor:
        return double(point.space.sigma());
    case FieldChannel::MovementExpectedError:
        return double(point.space.error());
    case FieldChannel::CameraMismatch:
        return double(point.space.mismatch);
    }
    return 0.0;
}

// Whether this point carries the channel at all, which is a different question
// from whether it converged: strain is fitted separately and declines on its
// own terms.
bool pointHasChannel(const CorrelationPoint &point, FieldChannel channel)
{
    if (!point.converged)
        return false;
    if (fieldChannelIsStrain(channel))
        return point.strainFitted;
    if (channel == FieldChannel::NoiseFloor)
        return point.noiseFloorMeasured;
    if (channel == FieldChannel::ExpectedError)
        return point.expectedError >= 0.f;
    if (channel == FieldChannel::StrainExpectedError)
        return point.strainFitted && point.strainError >= 0.f;
    if (channel == FieldChannel::RepeatScatter || channel == FieldChannel::MovementRepeatScatter)
        return point.repeatScatter >= 0.f;
    if (channel == FieldChannel::StrainFlattened)
        return point.strainFitted && point.strainFlattened >= 0.f;
    if (channel == FieldChannel::MovementExpectedError)
        return point.space.measured && point.space.error() >= 0.f;
    if (channel == FieldChannel::MatchConditioning)
        return point.conditioningMeasured;
    if (channel == FieldChannel::ClippedShare)
        return point.clippedShareMeasured;
    if (!fieldChannelApplies(channel, false))
        return point.space.measured && (channel != FieldChannel::MovementNoiseFloor || point.space.sigma() > 0.f);
    return true;
}

}  // namespace

FieldSample sampleFieldAt(const CorrelationResult &field, double x, double y)
{
    FieldSample sample;

    if (field.step <= 0 || field.gridColumns <= 0 || field.gridRows <= 0)
        return sample;

    const double cx = (x - double(field.originX)) / double(field.step);
    const double cy = (y - double(field.originY)) / double(field.step);

    if (cx < 0.0 || cy < 0.0
        || cx > double(field.gridColumns - 1) || cy > double(field.gridRows - 1)) {
        return sample;
    }

    // The cell containing the position, clamped so that a position sitting
    // exactly on the far edge belongs to the last cell rather than to one that
    // does not exist.
    int column = int(std::floor(cx));
    int row = int(std::floor(cy));
    column = std::min(column, field.gridColumns - 2 >= 0 ? field.gridColumns - 2 : 0);
    row = std::min(row, field.gridRows - 2 >= 0 ? field.gridRows - 2 : 0);

    const CorrelationPoint *p00 = measuredAtCell(field, column, row);
    const CorrelationPoint *p10 = measuredAtCell(field, column + 1, row);
    const CorrelationPoint *p01 = measuredAtCell(field, column, row + 1);
    const CorrelationPoint *p11 = measuredAtCell(field, column + 1, row + 1);

    // ⚑ All four, or nothing. See the header for why every repair is a lie.
    if (!p00 || !p10 || !p01 || !p11)
        return sample;

    const double fx = cx - double(column);
    const double fy = cy - double(row);

    const auto blend = [&](double v00, double v10, double v01, double v11) {
        return v00 * (1.0 - fx) * (1.0 - fy) + v10 * fx * (1.0 - fy)
               + v01 * (1.0 - fx) * fy + v11 * fx * fy;
    };

    sample.u = blend(p00->u, p10->u, p01->u, p11->u);
    sample.v = blend(p00->v, p10->v, p01->v, p11->v);
    if (p00->space.measured && p10->space.measured && p01->space.measured && p11->space.measured) {
        const auto of = [&](float SpaceReading::*c) {
            return blend(p00->space.*c, p10->space.*c, p01->space.*c, p11->space.*c);
        };
        sample.inSpace = true;
        sample.x = of(&SpaceReading::x);
        sample.y = of(&SpaceReading::y);
        sample.z = of(&SpaceReading::z);
        sample.dx = of(&SpaceReading::dx);
        sample.dy = of(&SpaceReading::dy);
        sample.dz = of(&SpaceReading::dz);
    }
    sample.measured = true;
    return sample;
}

bool Extensometer::isValid() const
{
    return referenceLength() > 0.0;
}

double Extensometer::referenceLength() const
{
    return std::hypot(bx - ax, by - ay);
}

ExtensometerReading readExtensometer(const Extensometer &gauge,
                                     const CorrelationResult &field)
{
    ExtensometerReading reading;
    if (!gauge.isValid())
        return reading;

    const FieldSample a = sampleFieldAt(field, gauge.ax, gauge.ay);
    const FieldSample b = sampleFieldAt(field, gauge.bx, gauge.by);
    if (!a.measured || !b.measured)
        return reading;

    if (field.twoCameras.used) {
        // In space, mm, so a specimen that turns or comes nearer has not
        // stretched. In the photograph it would have.
        if (!a.inSpace || !b.inSpace)
            return reading;
        reading.referenceLength = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
        if (!(reading.referenceLength > 0.0))
            return reading;
        reading.length = std::hypot(b.x + b.dx - a.x - a.dx, b.y + b.dy - a.y - a.dy, b.z + b.dz - a.z - a.dz);
        reading.elongation = reading.length - reading.referenceLength;
        reading.strain = reading.elongation / reading.referenceLength;
        reading.measured = true;
        return reading;
    }

    // ⚑ The distance BETWEEN the deformed anchors. Not the movement of either:
    // a specimen carried bodily across the frame has strained by nothing, and
    // reading one anchor's displacement would turn that into a large strain.
    const double axNow = gauge.ax + a.u;
    const double ayNow = gauge.ay + a.v;
    const double bxNow = gauge.bx + b.u;
    const double byNow = gauge.by + b.v;

    reading.referenceLength = gauge.referenceLength();
    reading.length = std::hypot(bxNow - axNow, byNow - ayNow);
    reading.elongation = reading.length - reading.referenceLength;
    reading.strain = reading.elongation / reading.referenceLength;
    reading.measured = true;
    return reading;
}

QString extensometerQuantityName(ExtensometerQuantity quantity)
{
    switch (quantity) {
    case ExtensometerQuantity::Strain:
        return QCoreApplication::translate("Series", "Engineering strain");
    case ExtensometerQuantity::Elongation:
        return QCoreApplication::translate("Series", "Elongation");
    case ExtensometerQuantity::Length:
        return QCoreApplication::translate("Series", "Gauge length");
    }
    return QString();
}

QString extensometerQuantityUnit(ExtensometerQuantity quantity, bool twoCameras)
{
    // Strain is a ratio. Saying "dimensionless" beats a blank, which reads as
    // an oversight, and beats inventing a unit -- the same rule the field
    // channels keep.
    return quantity == ExtensometerQuantity::Strain
               ? QCoreApplication::translate("Series", "dimensionless")
           : twoCameras ? QCoreApplication::translate("Series", "mm")
                        : QCoreApplication::translate("Series", "px");
}

int Series::measuredCount() const
{
    int measured = 0;
    for (const SeriesPoint &point : points) {
        if (point.measured)
            measured++;
    }
    return measured;
}

namespace {

// False when the point has nowhere to stand on the series' axis.
bool placeOnAxis(const SeriesPoint &point, SeriesAxis axis, double unit, QPointF &at)
{
    switch (axis) {
    case SeriesAxis::Frame:
        at = QPointF(point.frame, point.value);
        return true;
    case SeriesAxis::Distance:
        at = QPointF(point.distance, point.value);
        return true;
    case SeriesAxis::Time:
        at = QPointF(point.time.seconds / unit, point.value);
        return point.time.known;
    case SeriesAxis::LogTime:
        // Time zero has no place on a logarithmic axis.
        at = QPointF(point.time.seconds / unit, point.value);
        return point.time.known && point.time.seconds > 0.0;
    case SeriesAxis::Force:
        at = QPointF(point.value, point.force.newtons);
        return point.force.known;
    }
    return false;
}

}  // namespace

int Series::drawnCount() const
{
    int drawn = 0;
    for (const QVector<QPointF> &run : seriesRuns(*this))
        drawn += int(run.size());
    return drawn;
}

void placeSeries(Series &series, SeriesAxis axis, const FrameTimes &times,
                 const FrameForces &forces)
{
    if (series.axis == SeriesAxis::Distance)
        return;     // along a line, on one frame
    series.axis = axis;
    const qsizetype count = series.points.size();
    const bool timed = times.frames.size() == count, forced = forces.frames.size() == count;
    for (qsizetype i = 0; i < count; i++) {
        series.points[i].time = timed ? times.frames.at(i) : FrameTime();
        series.points[i].force = forced ? forces.frames.at(i) : FrameForce();
    }
    series.timeSource = timed && times.known() > 0 ? times.statement : QString();
    series.forceSource = forced && forces.known() > 0 ? forces.statement : QString();
    series.referenceForce = forced ? forces.reference : FrameForce();
}

TimeUnit timeUnit(const Series &series)
{
    double longest = 0.0;
    for (const SeriesPoint &point : series.points) {
        if (point.time.known)
            longest = std::max(longest, std::abs(point.time.seconds));
    }
    // Twice the unit, so that no axis ends before 2 of anything.
    if (longest >= 2 * 86400.0)
        return {86400.0, QCoreApplication::translate("Series", "days")};
    if (longest >= 2 * 3600.0)
        return {3600.0, QCoreApplication::translate("Series", "h")};
    if (longest >= 2 * 60.0)
        return {60.0, QCoreApplication::translate("Series", "min")};
    return {1.0, QCoreApplication::translate("Series", "s")};
}

QVector<QVector<QPointF>> seriesRuns(const Series &series)
{
    QVector<QVector<QPointF>> runs;
    bool broken = true;
    const double unit = timeUnit(series).seconds;
    for (const SeriesPoint &point : series.points) {
        QPointF at;
        if (!point.measured || !placeOnAxis(point, series.axis, unit, at)) {
            broken = true;
            continue;
        }
        if (broken)
            runs.append(QVector<QPointF>());
        broken = false;
        runs.last().append(at);
    }
    return runs;
}

namespace {

bool twoCameras(const QVector<CorrelationResult> &frames)
{
    return !frames.isEmpty() && frames.first().twoCameras.used;
}

}  // namespace

Series extensometerSeries(const Extensometer &gauge,
                          const QVector<CorrelationResult> &frames,
                          ExtensometerQuantity quantity)
{
    Series series;
    // Named for the gauge as well as the quantity, so two gauges on one chart
    // can be told apart in the legend.
    series.name = gauge.name.isEmpty()
                      ? extensometerQuantityName(quantity)
                      : QCoreApplication::translate("Series", "%1, %2")
                            .arg(gauge.name, extensometerQuantityName(quantity));
    series.quantity = extensometerQuantityName(quantity);
    series.unit = extensometerQuantityUnit(quantity, twoCameras(frames));

    for (int frame = 0; frame < frames.size(); frame++) {
        SeriesPoint point;
        point.frame = frame + 1;

        const ExtensometerReading reading = readExtensometer(gauge, frames.at(frame));
        if (reading.measured) {
            switch (quantity) {
            case ExtensometerQuantity::Strain:
                point.value = reading.strain;
                break;
            case ExtensometerQuantity::Elongation:
                point.value = reading.elongation;
                break;
            case ExtensometerQuantity::Length:
                point.value = reading.length;
                break;
            }
            point.measured = true;
        }

        // Appended whether or not it was measured, so the frames that WERE read
        // stay on the frames they belong to and the gap stays visible.
        series.points.append(point);
    }
    return series;
}

QString fieldSeriesName(FieldChannel channel, FieldAggregate aggregate)
{
    switch (aggregate) {
    // ⚑ The aggregate goes in brackets AFTER the channel's own name, never in
    // front of it. Composed the other way it read "Mean Displacement
    // magnitude", with a capital in the middle of a phrase, because the channel
    // name is a sentence-case name in its own right and cannot also serve as
    // the tail of someone else's. Bracketing sidesteps the case problem
    // entirely instead of performing surgery on the other name's first letter.
    case FieldAggregate::Mean:
        return QCoreApplication::translate("Series", "%1 (mean)")
            .arg(fieldChannelName(channel));
    case FieldAggregate::Largest:
        return QCoreApplication::translate("Series", "%1 (largest)")
            .arg(fieldChannelName(channel));
    case FieldAggregate::SolvedShare:
        // Not about any one channel: it counts points, whatever they measured.
        return QCoreApplication::translate("Series", "Points measured");
    }
    return QString();
}

QString fieldSeriesUnit(FieldChannel channel, FieldAggregate aggregate)
{
    return aggregate == FieldAggregate::SolvedShare
               ? QCoreApplication::translate("Series", "%")
               : fieldChannelUnit(channel);
}

Series fieldSeries(const QVector<CorrelationResult> &frames,
                   FieldChannel channel, FieldAggregate aggregate)
{
    Series series;
    series.name = fieldSeriesName(channel, aggregate);
    series.quantity = series.name;
    series.unit = fieldSeriesUnit(channel, aggregate);

    for (int frame = 0; frame < frames.size(); frame++) {
        const CorrelationResult &field = frames.at(frame);
        SeriesPoint point;
        point.frame = frame + 1;

        if (aggregate == FieldAggregate::SolvedShare) {
            if (field.total() > 0) {
                point.value = 100.0 * double(field.converged) / double(field.total());
                point.measured = true;
            }
            series.points.append(point);
            continue;
        }

        double sum = 0.0;
        double largest = 0.0;
        int counted = 0;
        for (const CorrelationPoint &measured : field.points) {
            // ⚑ Measured points only. A rejected point holds the solver's
            // leftover guess rather than a displacement.
            if (!pointHasChannel(measured, channel))
                continue;
            const double value = channelValue(measured, channel);
            sum += value;
            if (counted == 0 || std::abs(value) > std::abs(largest))
                largest = value;
            counted++;
        }

        if (counted > 0) {
            point.value = aggregate == FieldAggregate::Mean ? sum / counted : largest;
            point.measured = true;
        }
        // ⚑ A frame that measured nothing has NO reading. Plotted as zero it
        // reads as a specimen that stopped moving, which is a measurement.
        series.points.append(point);
    }

    return series;
}

QVector<FieldSeriesChoice> offeredFieldSeries(bool twoCameras)
{
    // ⚑ Every name comes from fieldSeriesName(), never restated here. Restated,
    // the selector said "Mean displacement magnitude" while the curve's legend
    // said "Mean Displacement magnitude", and the two were only ever read in
    // different places.
    QVector<QPair<FieldChannel, FieldAggregate>> offered{
        {firstFieldChannel(twoCameras), FieldAggregate::Mean},
        {firstFieldChannel(twoCameras), FieldAggregate::Largest},
        {FieldChannel::StrainXX, FieldAggregate::Mean},
        {FieldChannel::StrainYY, FieldAggregate::Mean},
        {FieldChannel::StrainXY, FieldAggregate::Mean},
        {firstFieldChannel(twoCameras), FieldAggregate::SolvedShare},
    };
    if (twoCameras) {
        offered.insert(2, {FieldChannel::MovementX, FieldAggregate::Mean});
        offered.insert(3, {FieldChannel::MovementY, FieldAggregate::Mean});
        offered.insert(4, {FieldChannel::MovementZ, FieldAggregate::Mean});
        // Drifting upward through a test, a camera is moving.
        offered.append({FieldChannel::CameraMismatch, FieldAggregate::Mean});
    }

    QVector<FieldSeriesChoice> choices;
    for (const auto &entry : offered) {
        choices.append(FieldSeriesChoice{
            fieldSeriesName(entry.first, entry.second), entry.first, entry.second});
    }
    return choices;
}

bool LineProbe::isValid() const
{
    return length() > 0.0;
}

double LineProbe::length() const
{
    return std::hypot(bx - ax, by - ay);
}

bool sampleChannelAt(const CorrelationResult &field, FieldChannel channel,
                     double x, double y, double &value)
{
    if (fieldChannelIsFlag(channel))
        return false;
    if (field.step <= 0 || field.gridColumns <= 0 || field.gridRows <= 0)
        return false;

    const double cx = (x - double(field.originX)) / double(field.step);
    const double cy = (y - double(field.originY)) / double(field.step);
    if (cx < 0.0 || cy < 0.0
        || cx > double(field.gridColumns - 1) || cy > double(field.gridRows - 1)) {
        return false;
    }

    // As in sampleFieldAt(): a position on the far edge belongs to the last cell.
    int column = int(std::floor(cx));
    int row = int(std::floor(cy));
    column = std::min(column, field.gridColumns - 2 >= 0 ? field.gridColumns - 2 : 0);
    row = std::min(row, field.gridRows - 2 >= 0 ? field.gridRows - 2 : 0);

    const CorrelationPoint *corner[4] = {
        measuredAtCell(field, column, row), measuredAtCell(field, column + 1, row),
        measuredAtCell(field, column, row + 1), measuredAtCell(field, column + 1, row + 1)};
    for (const CorrelationPoint *point : corner) {
        // ⚑ All four, and each carrying THIS channel. See the header.
        if (!point || !pointHasChannel(*point, channel))
            return false;
    }

    const double fx = cx - double(column);
    const double fy = cy - double(row);
    value = channelValue(*corner[0], channel) * (1.0 - fx) * (1.0 - fy)
            + channelValue(*corner[1], channel) * fx * (1.0 - fy)
            + channelValue(*corner[2], channel) * (1.0 - fx) * fy
            + channelValue(*corner[3], channel) * fx * fy;
    return true;
}

Series probeProfile(const LineProbe &probe, const CorrelationResult &field,
                    FieldChannel channel, int frame)
{
    Series series;
    series.axis = SeriesAxis::Distance;
    series.quantity = fieldChannelName(channel);
    series.unit = fieldChannelUnit(channel);
    series.name = QObject::tr("%1 along %2, frame %3")
                      .arg(series.quantity, probe.name)
                      .arg(frame);

    if (!probe.isValid() || fieldChannelIsFlag(channel) || field.step <= 0)
        return series;

    const double length = probe.length();
    const QVector<QPointF> at = probeSamplePositions(probe, field.step);
    series.points.reserve(at.size());
    for (int i = 0; i < at.size(); i++) {
        SeriesPoint point;
        point.frame = frame;
        point.distance = length * double(i) / double(at.size() - 1);
        point.measured = sampleChannelAt(field, channel, at[i].x(), at[i].y(), point.value);
        series.points.append(point);
    }
    return series;
}

QString seriesCsv(const Series &series)
{
    QString text;
    QTextStream out(&text);
    const bool along = series.axis == SeriesAxis::Distance;
    out << "# " << series.name << '\n';
    out << "# unit: " << series.unit << '\n';
    out << (along ? "# a blank value is a place on the line the field could not be read, not a zero\n"
                  : series.visits ? "# a blank value is a visit that could not be read, not a zero\n"
                  : series.scans ? "# a blank value is a scan that could not be read, not a zero\n"
                  : "# a blank value is a frame that could not be read, not a zero\n");
    // A column only where there is something to put in it. Beside the frame and
    // not instead of it, whichever the curve is drawn against.
    const bool timed = !series.timeSource.isEmpty(), forced = !series.forceSource.isEmpty();
    if (timed)
        out << "# time_s: " << series.timeSource << '\n';
    if (forced) {
        out << "# force_N: " << series.forceSource << '\n';
        out << "# force on the reference image, which every movement is counted from: "
            << (series.referenceForce.known
                    ? QString::number(series.referenceForce.newtons, 'g', 9) + QStringLiteral(" N")
                    : QStringLiteral("not known"))
            << '\n';
    }
    if (along)
        out << "distance_px,value\n";
    else
        out << (series.visits ? "visit," : series.scans ? "scan," : "frame,") << (timed ? "time_s," : "") << (forced ? "force_N," : "") << "value\n";
    for (const SeriesPoint &point : series.points) {
        if (along)
            out << QString::number(point.distance, 'g', 9);
        else
            out << point.frame;
        if (timed)
            out << ',' << (point.time.known ? QString::number(point.time.seconds, 'g', 12) : QString());
        if (forced)
            out << ',' << (point.force.known ? QString::number(point.force.newtons, 'g', 9) : QString());
        out << ',';
        if (point.measured)
            out << QString::number(point.value, 'g', 9);
        out << '\n';
    }
    return text;
}

QVector<QPointF> probeSamplePositions(const LineProbe &probe, int step)
{
    QVector<QPointF> at;
    if (!probe.isValid() || step <= 0)
        return at;
    const int intervals = std::max(1, int(std::ceil(probe.length() / double(step))));
    at.reserve(intervals + 1);
    for (int i = 0; i <= intervals; i++) {
        const double t = double(i) / double(intervals);
        at.append(QPointF(probe.ax + t * (probe.bx - probe.ax),
                          probe.ay + t * (probe.by - probe.ay)));
    }
    return at;
}
