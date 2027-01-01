#include "core/TwoCameras.h"

#include "core/CarriedCamera.h"
#include "core/ImagePairs.h"
#include "core/Sequence.h"

#include <QFileInfo>
#include <QObject>

#include <algorithm>
#include <cmath>

namespace {

QString sized(QSize size) { return QObject::tr("%1×%2").arg(size.width()).arg(size.height()); }

// Why a photograph is not one the calibration speaks for, or empty.
QString notOfThisCamera(const ImageRecord &record, QSize calibrated)
{
    if (!record.isValid())
        return QObject::tr("its pixels could not be read");
    if (!calibrated.isEmpty() && QSize(record.width, record.height) != calibrated) {
        return QObject::tr("it is %1 px and that camera was calibrated at %2 px")
            .arg(sized(QSize(record.width, record.height)), sized(calibrated));
    }
    return QString();
}

} // namespace

int TwoCameraPlan::partnerOf(int leftTarget) const
{
    const qsizetype at = order.indexOf(leftTarget);
    return at < 0 ? -1 : partner.at(at);
}

TwoCameraPlan planTwoCameras(const ImageRecord &leftReference, const QVector<ImageRecord> &leftTargets,
                             const ImageRecord &rightReference, const QVector<ImageRecord> &rightTargets,
                             const StereoCalibration &calibration)
{
    TwoCameraPlan plan;
    if (!calibration.isValid())
        plan.refusal = QObject::tr("Open a calibration of the two cameras.");
    else if (leftReference.fileName.isEmpty())
        plan.refusal = QObject::tr("Import the left camera's reference image.");
    else if (rightReference.fileName.isEmpty())
        plan.refusal = QObject::tr("Import the right camera's reference image.");
    else if (const QString why = notOfThisCamera(leftReference, calibration.leftSize); !why.isEmpty())
        plan.refusal = QObject::tr("The left reference image cannot be used: %1.").arg(why);
    else if (const QString why = notOfThisCamera(rightReference, calibration.rightSize); !why.isEmpty())
        plan.refusal = QObject::tr("The right reference image cannot be used: %1.").arg(why);
    else if (leftTargets.isEmpty())
        plan.refusal = QObject::tr("Import the left camera's target images.");
    else if (rightTargets.isEmpty())
        plan.refusal = QObject::tr("Import the right camera's target images.");
    if (!plan.refusal.isEmpty())
        return plan;

    // By place in the lists only when each camera has a single photograph, where
    // there is nothing to mistake.
    QMap<int, int> partner;
    if (leftTargets.size() == 1 && rightTargets.size() == 1) {
        partner.insert(0, 0);
    } else {
        QStringList left, right;
        for (const ImageRecord &record : leftTargets)
            left << record.filePath;
        for (const ImageRecord &record : rightTargets)
            right << record.filePath;
        const ImagePairing pairing = pairByNumber(left, right);
        if (!pairing.problem.isEmpty()) {
            plan.refusal = pairing.problem;
            return plan;
        }
        for (const auto &pair : pairing.pairs)
            partner.insert(int(left.indexOf(pair.first)), int(right.indexOf(pair.second)));
        for (const QString &path : pairing.rightAlone)
            plan.rightAlone << QFileInfo(path).fileName();
    }

    for (int i = 0; i < leftTargets.size(); i++) {
        QString why = notOfThisCamera(leftTargets.at(i), calibration.leftSize);
        if (why.isEmpty() && !partner.contains(i))
            why = QObject::tr("the right camera has no photograph with the same number");
        if (why.isEmpty()) {
            const ImageRecord &right = rightTargets.at(partner.value(i));
            why = notOfThisCamera(right, calibration.rightSize);
            if (!why.isEmpty())
                why = QObject::tr("of its partner %1, %2").arg(right.fileName, why);
        }
        if (why.isEmpty())
            plan.order.append(i);
        else
            plan.skipped.insert(i, why);
    }
    std::stable_sort(plan.order.begin(), plan.order.end(), [&](int a, int b) {
        return precedesInSequence(leftTargets.at(a).filePath, leftTargets.at(b).filePath);
    });
    for (int i : plan.order)
        plan.partner.append(partner.value(i));
    if (plan.order.isEmpty())
        plan.refusal = QObject::tr("None of the target images can be measured.");
    return plan;
}

CorrelationSettings twoCameraSettings(CorrelationSettings settings)
{
    settings.solver = CorrelationSettings::ICGN;
    settings.shapeOrder = 2;
    settings.separateSessions = false;
    settings.perspective = false;
    settings.recovery = RecoveryPolicy();
    settings.recovery.enabled = true;
    return settings;
}

QString twoCameraSettingsNote()
{
    return QObject::tr("With two cameras the solver is ICGN with a second order shape, because perspective "
                       "bends a subset, and every frame is measured from the left reference image. The second "
                       "pass always runs. Re-anchoring, separate sessions and those choices are therefore "
                       "grayed below.");
}

QString twoCamerasLabel() { return QObject::tr("Measure with two cameras"); }

QString twoCamerasNote(bool on, const TwoCameraPlan &plan)
{
    if (!on) {
        return QObject::tr("One camera measures movement in the plane of its picture, in pixels, and reads a "
                           "specimen that comes nearer as one that stretches. Two cameras seeing the same "
                           "specimen give its shape and its movement in space, in mm. That takes a calibration "
                           "of the pair (Analysis > Calibrate Two Cameras) and a photograph from each camera at "
                           "every moment.");
    }
    if (!plan.refusal.isEmpty())
        return plan.refusal;
    QStringList text;
    text << (plan.order.size() == 1 ? QObject::tr("Ready: 1 pair of target images.")
                                    : QObject::tr("Ready: %1 pairs of target images, paired by the number in "
                                                  "their names.")
                                          .arg(plan.order.size()));
    if (!plan.skipped.isEmpty())
        text << QObject::tr("%1 left target image(s) will be skipped; the project list says why.")
                    .arg(plan.skipped.size());
    if (!plan.rightAlone.isEmpty())
        text << QObject::tr("No left target image goes with %1.").arg(plan.rightAlone.join(QStringLiteral(", ")));
    text << QObject::tr("The region, gauges and landmarks are placed on the left camera's reference image. "
                        "If a camera may be moved during the test, mark ground that stands still there as well.");
    return text.join(QLatin1Char(' '));
}

QString camerasTurnedLabel() { return QObject::tr("The cameras may have turned since the reference"); }

QString camerasTurnedNote(bool on, bool ground, bool length)
{
    if (on && ground)
        return QObject::tr("Not used: the still ground marked tells more, where the cameras stand as well as how they point.");
    if (on && length)
        return QObject::tr("How they point at each other is found from the speckle in every pair, and how far apart they stand from the "
                           "known length, which is taken not to have changed. What the specimen did as a whole cannot be told from what "
                           "the cameras did, so the movement is given without it. Leave this off if they did not move.");
    if (on)
        return QObject::tr("How they point at each other is found from the speckle in every pair. They are taken to stand as far apart as "
                           "when they were calibrated: 1 % farther reads as 1 % of stretch everywhere. If that may have changed, mark a "
                           "known length on something that did not stretch. What the specimen did as a "
                           "whole cannot be told from what the cameras did, so the movement is given without it. Leave this off if they did "
                           "not move: on a narrow specimen the turn is found less surely than cameras that stand still keep it, and "
                           "the report says how surely.");
    return QObject::tr("For cameras that were knocked, where no still ground is in the picture. Where there is some, mark it instead.");
}

QString lengthInsideTurnedNote()
{
    return QObject::tr("The known length is taken as unchanged, and how far apart the cameras stand is told by it. With an end inside the "
                       "region measured, any stretch of the specimen along it is lost. Mark it on something that did not deform: a scale "
                       "bar, or a part of the grip that both cameras see.");
}

QString togetherNotKnownNote(const CorrelationResult &result)
{
    return result.twoCameras.bySpeckle() ? QObject::tr("What all points did as one is not known and not in the movement: the cameras had turned.")
                                         : QString();
}

QString twoCameraLimitation()
{
    return QObject::tr("A match that slid along the line the cameras allow, or a camera turned sideways since "
                       "the calibration, gives a wrong depth and no mismatch at all.");
}

QStringList twoCameraReport(const CorrelationResult &result)
{
    const TwoCameraRecord &two = result.twoCameras;
    if (!two.used)
        return {};
    QStringList lines;
    lines << QObject::tr("Measured with %1. Positions and movements are in mm along the specimen: x %2, "
                         "z out of it toward the camera.")
                 .arg(two.carried ? QObject::tr("one camera, carried around the specimen") : QObject::tr("two cameras"))
                 .arg(two.side > 0 ? (two.sharesX() ? QObject::tr("the same way as on side 1")
                                                    : QObject::tr("along this side's own length, and NOT the x of side 1, which it looks along"))
                      : two.axes.lengthDecides
                          ? QObject::tr("along its length, %1 degrees up from the reference picture's horizontal")
                                .arg(two.axes.lean, 0, 'f', 1)
                          : QObject::tr("along the reference picture's horizontal, the region being not clearly longer "
                                        "one way"));
    if (two.carried) {
        lines << carriedCameraReport(result);
        if (result.converged > 0)
            lines << QObject::tr("The photographs' sights of a point miss each other by %1 px at the middle point, and did by %2 px on "
                                 "the first state.")
                         .arg(two.mismatch, 0, 'f', 3).arg(two.referenceMismatch, 0, 'f', 3);
    } else if (result.converged > 0)
        lines << QObject::tr("The two cameras' sights of a point miss each other by %1 px at the middle point, and "
                         "did by %2 px on the reference. If that has grown everywhere, a camera has moved since%4. %3")
                 .arg(two.mismatch, 0, 'f', 3)
                 .arg(two.referenceMismatch, 0, 'f', 3)
                 .arg(twoCameraLimitation())
                 .arg(two.byGround() || two.bySpeckle() ? QString()
                      : QObject::tr(". Ground marked as standing still puts it back, or, where there is none, \"%1\"").arg(camerasTurnedLabel()));
    if (two.byGround() && two.cameras.isValid()) {
        const CamerasMoved &now = two.cameras;
        lines << QObject::tr("Where the cameras stood was found by the still ground, from %1 of its %2 places, which lie "
                             "%3 px off. Since the reference the left camera moved %4 mm and turned %5 degrees, the right one "
                             "%6 mm and %7 degrees; that is taken out. It leaves the movement of all points together uncertain "
                             "by %8 mm along the specimen and %9 mm out of it, which is in the figures below.")
                     .arg(now.used).arg(now.tried).arg(now.off, 0, 'f', 3).arg(now.leftBy, 0, 'f', 2)
                     .arg(now.leftTurned, 0, 'f', 3).arg(now.rightBy, 0, 'f', 2).arg(now.rightTurned, 0, 'f', 3)
                     .arg(two.camerasAlong, 0, 'g', 2).arg(two.camerasOut, 0, 'g', 2);
        if (!now.leftOut.isEmpty())
            lines << QObject::tr("%1 places on the ground did not go with the rest and were left out: they moved, or were "
                                 "covered.").arg(now.leftOut.size());
    }

    if (two.bySpeckle() && two.cameras.isValid()) {
        const CamerasMoved &now = two.cameras;
        lines << QObject::tr("How the cameras point at each other was found from the speckle, by %1 of %2 points, whose sights then miss "
                             "each other by %3 px. Against the left camera the right one turned %4 degrees since the reference; that is "
                             "taken out. It leaves strain uncertain by %5, the same everywhere%6. The movement is given without what "
                             "all points did as one.")
                     .arg(now.used).arg(now.tried).arg(now.off, 0, 'f', 3).arg(now.rightTurned, 0, 'f', 3)
                     .arg(two.stretchUncertain, 0, 'g', 2)
                     .arg(now.apart > 0 ? QString()
                                        : QObject::tr(", if the cameras stand as far apart as when they were calibrated: 1 % farther "
                                                      "would read as 0.01 of strain. A known length marked on something that did not "
                                                      "stretch tells how far apart they stand"));
        if (now.apart > 0)
            lines << QObject::tr("By the known length, taken not to have changed, they stand about %1 times as far apart as on the "
                                 "reference. That is taken out as well. How well the length's two ends were found leaves strain uncertain "
                                 "by %2, which is in the figure above.")
                         .arg(now.apart, 0, 'f', 4).arg(now.lengthSure, 0, 'g', 2);
    }

    QVector<double> along, out;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged || !point.space.measured || !(point.space.sigmaZ > 0.f))
            continue;
        along << std::max(point.space.sigmaX, point.space.sigmaY);
        out << point.space.sigmaZ;
    }
    // With one, where it stood was found from the same photographs, and is in both figures.
    const QString without = two.carried ? QObject::tr("The board's own size is not in it.")
                                        : QObject::tr("Nothing of the calibration's error is in it.");
    if (!along.isEmpty()) {
        std::sort(along.begin(), along.end());
        std::sort(out.begin(), out.end());
        lines << QObject::tr("Noise floor of the movement, one standard deviation at the middle point: %1 mm along "
                             "the specimen and %2 mm out of it. A lower bound, for image noise only. %3")
                     .arg(along.at(along.size() / 2), 0, 'g', 2)
                     .arg(out.at(out.size() / 2), 0, 'g', 2)
                     .arg(without);
    }
    QVector<double> errorAlong, errorOut;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged || !point.space.measured || !(point.space.error() >= 0.f))
            continue;
        errorAlong << std::max(point.space.errorX, point.space.errorY);
        errorOut << point.space.errorZ;
    }
    if (!errorAlong.isEmpty()) {
        std::sort(errorAlong.begin(), errorAlong.end());
        std::sort(errorOut.begin(), errorOut.end());
        lines << QObject::tr("Expected error of the movement at the middle point: %1 mm along the specimen and %2 mm out "
                             "of it, from how far the parts of the subsets disagree. %3")
                     .arg(errorAlong.at(errorAlong.size() / 2), 0, 'g', 2)
                     .arg(errorOut.at(errorOut.size() / 2), 0, 'g', 2)
                     .arg(without);
    }
    return lines;
}
