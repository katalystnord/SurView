#include "core/PointReadout.h"

#include "core/Clipping.h"
#include "core/FieldLayout.h"

#include <QObject>

#include <cmath>
#include <limits>

namespace
{

// Four significant digits, which is enough to separate two neighbouring points
// in every channel this readout shows and few enough that a float's own noise
// stays out of the number. %g rather than a decimal count for the reason
// fieldScaleSignificantDigits() gives: displacement runs in whole pixels and
// strain at 1e-3 and below, and no fixed number of decimals reads well at both
// ends.
QString measured(double value)
{
    return QString::number(value, 'g', 4);
}

QString notMeasured()
{
    return QObject::tr("not measured");
}

// The share of the subset a point was measured on, for a point beside a cut.
// The pull-in stated is the one the run recorded, not the constant, so the
// readout cannot outlive a change to it.
ReadoutLine measuredShareLine(const CorrelationResult &result, const CorrelationPoint &point)
{
    const int pullIn = result.maskPullIn > 0 ? result.maskPullIn : kMaskPullIn;
    const QString where = result.maskCarried
        ? QObject::tr("Its subset reaches a cut, carried with the specimen to the "
                      "frame this one was measured against, so it was correlated "
                      "only on the ground clear of the cut, pulled back %1 px.")
              .arg(pullIn)
        : QObject::tr("Its subset reaches a cut, so it was correlated only on the "
                      "ground clear of the cut, pulled back %1 px.")
              .arg(pullIn);
    return {QObject::tr("Share of subset measured"),
            QObject::tr("%1 %").arg(qRound(100.0 * double(point.validShare))),
            where + QLatin1Char(' ')
                + QObject::tr("Fewer pixels resolve less, which the noise floor "
                              "below accounts for."),
            false};
}

}  // namespace

float pointPickRadius(const CorrelationResult &result)
{
    return std::max(1.f, float(result.step));
}

int pointNearestTo(const CorrelationResult &result, float x, float y)
{
    const float radius = pointPickRadius(result);
    const float reach = radius * radius;

    int nearest = -1;
    float nearestDistance = std::numeric_limits<float>::max();

    for (int i = 0; i < result.points.size(); i++) {
        const CorrelationPoint &point = result.points[i];
        const float dx = point.x - x;
        const float dy = point.y - y;
        const float distance = dx * dx + dy * dy;
        if (distance <= reach && distance < nearestDistance) {
            nearest = i;
            nearestDistance = distance;
        }
    }
    return nearest;
}

namespace {

// The clipped share as one readout line, warning when the subset is mostly
// clipped: then the answer above it rests on little or no recorded pattern.
ReadoutLine clippedShareLine(const CorrelationPoint &point)
{
    if (!point.clippedShareMeasured)
        return {QObject::tr("Clipped share of subset"), QObject::tr("not measured"),
                fieldChannelNote(FieldChannel::ClippedShare), false};

    const double percent = 100.0 * double(point.clippedShare);
    const bool mostly = double(point.clippedShare) > kMostlyClipped;
    const QString value = QObject::tr("%1%").arg(percent, 0, 'f', percent < 10.0 ? 1 : 0);
    const QString note =
        mostly ? QObject::tr("More than half of this subset sits where the camera "
                             "recorded nothing, so whatever it measured rests on "
                             "little or no pattern. %1")
                     .arg(fieldChannelNote(FieldChannel::ClippedShare))
               : fieldChannelNote(FieldChannel::ClippedShare);
    return {QObject::tr("Clipped share of subset"), value, note, mostly};
}

}  // namespace

bool displacementIsBelowNoiseFloor(const CorrelationPoint &point)
{
    // A point that did not converge has no displacement to compare. Its u and v
    // are zero because nothing was written there, and zero is below every
    // floor, so an unguarded comparison would report the strongest possible
    // finding about the points that measured nothing at all.
    if (!point.converged || !point.noiseFloorMeasured)
        return false;

    // Two cameras: the movement itself, which can be all toward the cameras.
    if (point.space.measured)
        return point.space.sigma() > 0.f && point.space.movement() <= point.space.sigma();

    const double magnitude = std::sqrt(double(point.u) * double(point.u)
                                       + double(point.v) * double(point.v));
    return magnitude <= double(point.noiseFloor);
}

PointReadout pointReadout(const CorrelationResult &result, int index)
{
    PointReadout readout;

    if (index < 0 || index >= result.points.size()) {
        readout.lines.append({QObject::tr("Point"),
                              QObject::tr("no point measured here"),
                              QObject::tr("The grid reaches only as far as the "
                                          "region that was measured."),
                              false});
        return readout;
    }

    const CorrelationPoint &point = result.points[index];
    readout.measured = true;
    readout.solved = point.converged;

    readout.lines.append({QObject::tr("Reference px"),
                          QStringLiteral("%1, %2")
                              .arg(QString::number(double(point.x), 'g', 6),
                                   QString::number(double(point.y), 'g', 6)),
                          QString(), false});

    if (!point.converged) {
        // ⚑ No number here, ever. The same rule the colour map and the .vtu
        // export keep: a rejected point is not a displacement of zero. A
        // readout printing "0.0 px" would be the one place in the application
        // that says otherwise, and it would be believed, because it is a
        // number beside a label.
        readout.lines.append({QObject::tr("Displacement"),
                              notMeasured(),
                              point.failureReason.isEmpty()
                                  ? QObject::tr("The solver rejected this point.")
                                  : QObject::tr("Rejected: %1.")
                                        .arg(point.failureReason),
                              true});
        // Of a rejected point too, where it is often the reason: a hole over
        // glare says why it is a hole.
        if (point.clippedShareMeasured)
            readout.lines.append(clippedShareLine(point));
        // and the share, which is the reason when the floor refused it
        if (point.masked)
            readout.lines.append(measuredShareLine(result, point));
        return readout;
    }

    // How this point reached its answer. Stated here rather than only in the
    // run report, because the place a reader asks about one point is that
    // point. It is a real measurement and the note says so -- the mark is not
    // a caveat, it is provenance.
    if (point.recovered) {
        readout.lines.append({QObject::tr("Measured on"),
                              QObject::tr("the second pass"),
                              QObject::tr("The first solve did not measure this "
                                          "point well. It was solved again from "
                                          "a displacement fitted to its reliable "
                                          "neighbours, and the correlation below "
                                          "is its own."),
                              false});
    }

    const SpaceReading &space = point.space;
    if (space.measured) {
        const auto three = [](float a, float b, float c) {
            return QObject::tr("%1, %2, %3 mm").arg(measured(double(a)), measured(double(b)), measured(double(c)));
        };
        const bool lost = displacementIsBelowNoiseFloor(point);
        readout.lines.append({QObject::tr("Movement x, y, z"), three(space.dx, space.dy, space.dz),
                              QObject::tr("Along the specimen: x along its length, z out of it toward the "
                                          "cameras. Noise floor %1 mm, a lower bound on the error.%2")
                                  .arg(QStringLiteral("%1, %2, %3")
                                           .arg(double(space.sigmaX), 0, 'g', 2)
                                           .arg(double(space.sigmaY), 0, 'g', 2)
                                           .arg(double(space.sigmaZ), 0, 'g', 2),
                                       lost ? QObject::tr(" The movement is no larger than that, so it cannot "
                                                          "be told from image noise.")
                                            : QString()),
                              lost});
        if (space.error() >= 0.f) {
            readout.lines.append({QObject::tr("Expected error x, y, z"),
                                  three(space.errorX, space.errorY, space.errorZ),
                                  fieldChannelNote(FieldChannel::MovementExpectedError), false});
        }
        readout.lines.append({QObject::tr("Movement"),
                              QObject::tr("%1 mm").arg(measured(double(space.movement()))), QString(), false});
        readout.lines.append({QObject::tr("Position x, y, z"), three(space.x, space.y, space.z),
                              QObject::tr("On the reference, from the middle of the specimen."), false});
        readout.lines.append({QObject::tr("Mismatch between the photographs"),
                              QObject::tr("%1 px").arg(measured(double(space.mismatch))),
                              QObject::tr("%1 px at this frame's middle point.")
                                  .arg(measured(result.twoCameras.mismatch)),
                              false});
    }

    readout.lines.append({space.measured ? QObject::tr("In the reference image u, v")
                                         : QObject::tr("Displacement u, v"),
                          QObject::tr("%1, %2 px")
                              .arg(measured(double(point.u)),
                                   measured(double(point.v))),
                          QString(), false});

    const double magnitude = std::sqrt(double(point.u) * double(point.u)
                                       + double(point.v) * double(point.v));
    if (!space.measured) {
        readout.lines.append({QObject::tr("Magnitude"),
                              QObject::tr("%1 px").arg(measured(magnitude)),
                              QString(), false});
    }

    readout.lines.append({QObject::tr("Correlation zncc"),
                          measured(double(point.zncc)),
                          point.zncc < double(kStrainFitCorrelationFloor)
                              ? QObject::tr("Below %1, so this point is "
                                            "excluded from every strain fit.")
                                    .arg(double(kStrainFitCorrelationFloor),
                                         0, 'g', 2)
                              : QString(),
                          false});

    if (point.masked)
        readout.lines.append(measuredShareLine(result, point));

    // --- how far this one point can be trusted ------------------------------
    if (point.noiseFloorMeasured) {
        // Said with the movement, in mm, when two cameras measured it.
        const bool belowFloor = !space.measured && displacementIsBelowNoiseFloor(point);
        QString note = fieldChannelNote(FieldChannel::NoiseFloor);
        if (belowFloor) {
            // The finding this whole readout was worth building for. Said at
            // the point, in the place somebody is already asking about it.
            note = QObject::tr("This point moved %1 px, which its own subset "
                               "could not resolve: the displacement is not "
                               "distinguishable from image noise. %2")
                       .arg(measured(magnitude), note);
        }
        readout.lines.append({QObject::tr("Noise floor, sigma"),
                              QObject::tr("%1 px").arg(measured(double(point.noiseFloor))),
                              note, belowFloor});
    } else {
        readout.lines.append({QObject::tr("Noise floor, sigma"), notMeasured(),
                              fieldChannelNote(FieldChannel::NoiseFloor), false});
    }

    // With two cameras it is said of the movement, in mm, above.
    if (!space.measured && point.expectedError >= 0.f) {
        readout.lines.append({fieldChannelName(FieldChannel::ExpectedError),
                              QObject::tr("%1 px").arg(measured(double(point.expectedError))),
                              fieldChannelNote(FieldChannel::ExpectedError), false});
    }

    if (point.repeatScatter >= 0.f) {
        const FieldChannel scatter = space.measured ? FieldChannel::MovementRepeatScatter : FieldChannel::RepeatScatter;
        readout.lines.append({fieldChannelName(scatter),
                              QStringLiteral("%1 %2").arg(measured(double(point.repeatScatter)), fieldChannelUnit(scatter)),
                              fieldChannelNote(scatter), false});
    }

    if (point.conditioningMeasured) {
        readout.lines.append({QObject::tr("Match conditioning, beta"),
                              measured(double(point.conditioning)),
                              fieldChannelNote(FieldChannel::MatchConditioning),
                              false});
    } else {
        // ⚑ At a CONVERGED point the engine's sentinel cannot mean "not
        // computed" -- that fires only for a failed or out-of-bounds point,
        // neither of which reaches here. It can only mean the probe found the
        // cost too flat to measure, which is the strongest caution this metric
        // can give, so it is stated rather than left blank.
        readout.lines.append({QObject::tr("Match conditioning, beta"),
                              QObject::tr("too flat to probe"),
                              QObject::tr("The correlation cost around this "
                                          "match was too flat for the probe to "
                                          "establish a value, which is itself a "
                                          "caution about the match."),
                              true});
    }

    readout.lines.append(clippedShareLine(point));

    // --- strain, which was fitted from the neighbours rather than measured ---
    // Absent when the run never asked for strain, rather than present and
    // empty: an empty strain row reads as a fit that failed, when in fact none
    // was ever attempted. The same distinction the .vtu export makes by
    // omitting the arrays entirely.
    if (result.strainRequested) {
        if (point.strainFitted) {
            readout.lines.append({QObject::tr("Strain exx, eyy, exy"),
                                  QStringLiteral("%1, %2, %3")
                                      .arg(measured(double(point.exx)),
                                           measured(double(point.eyy)),
                                           measured(double(point.exy))),
                                  QObject::tr("Fitted from the displacements of "
                                              "this point's neighbours, not "
                                              "measured here."),
                                  false});
            if (point.strainError >= 0.f) {
                readout.lines.append({fieldChannelName(FieldChannel::StrainExpectedError),
                                      measured(double(point.strainError)),
                                      fieldChannelNote(FieldChannel::StrainExpectedError), false});
            }
            if (point.strainFlattened > 0.f) {
                readout.lines.append({fieldChannelName(FieldChannel::StrainFlattened),
                                      QObject::tr("about %1 or more").arg(measured(double(point.strainFlattened))),
                                      QObject::tr("Strain changes within the subregion here, and the fit flattens "
                                                  "it. A smaller subregion loses less."), true});
            }
        } else {
            readout.lines.append({QObject::tr("Strain exx, eyy, exy"),
                                  QObject::tr("not fitted here"),
                                  QObject::tr("Too few neighbours cleared the "
                                              "correlation floor for a fit. Not "
                                              "a strain of zero."),
                                  true});
        }
    }

    return readout;
}
