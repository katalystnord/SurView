#include "core/MarkerScale.h"

#include "core/Roi.h"

#include <QObject>

#include <algorithm>
#include <cmath>

MarkerScale markerScale(const CodeMarkers &reference, const RegionOfInterest &roi, double sideMm)
{
    MarkerScale scale;
    if (!std::isfinite(sideMm) || sideMm <= 0.0)
        return scale;
    scale.sideMm = sideMm;
    scale.family = reference.family;
    const RegionOfInterest ground = groundOf(roi);
    double sum = 0.0;
    for (const CodeMarker &marker : reference.found) {
        const bool grounded = std::any_of(
            std::begin(marker.corner), std::end(marker.corner), [&ground](const QPointF &c) {
                return regionContains(ground, qRound(c.x()), qRound(c.y()));
            });
        if (grounded || !marker.sharp)
            continue;
        for (int i = 0; i < 4; i++) {
            const QPointF along = marker.corner[(i + 1) % 4] - marker.corner[i];
            const double side = std::hypot(along.x(), along.y());
            const bool first = scale.used.isEmpty() && i == 0;
            scale.leastSide = first ? side : std::min(scale.leastSide, side);
            scale.mostSide = first ? side : std::max(scale.mostSide, side);
            sum += side;
        }
        scale.used.append(marker);
    }
    if (!scale.used.isEmpty())
        scale.meanSide = sum / (4.0 * double(scale.used.size()));
    return scale;
}

double mmPerPixel(const MarkerScale &scale)
{
    return scale.isValid() ? scale.sideMm / scale.meanSide : 0.0;
}

double scaleUncertainty(const MarkerScale &scale)
{
    return scale.isValid() ? (scale.mostSide - scale.leastSide) / (2.0 * scale.meanSide) : 0.0;
}

namespace {

QString which(const MarkerScale &scale)
{
    return scale.used.size() == 1
               ? QObject::tr("code marker %1").arg(markerNumbers(scale.used))
               : QObject::tr("code markers %1").arg(markerNumbers(scale.used));
}

QString spread(const MarkerScale &scale)
{
    return QObject::tr("The sides read from %1 to %2 px, which leaves the scale uncertain by "
                       "about %3%.")
        .arg(scale.leastSide, 0, 'f', 2)
        .arg(scale.mostSide, 0, 'f', 2)
        .arg(100.0 * scaleUncertainty(scale), 0, 'g', 2);
}

}  // namespace

QString scaleStatement(const MarkerScale &scale)
{
    if (!scale.isValid())
        return QString();
    return QObject::tr("The black square of %1 (%2) is %3 mm a side, as the user gave it, and "
                       "%4 px on the reference image, the mean of all %5 sides. %6 With one "
                       "camera it holds only in the plane the markers lie in.")
        .arg(which(scale), scale.family)
        .arg(scale.sideMm, 0, 'g', 9)
        .arg(scale.meanSide, 0, 'f', 2)
        .arg(4 * scale.used.size())
        .arg(spread(scale));
}

QString scaleNote(const MarkerScale &scale)
{
    return QObject::tr("1 px is %1 mm, from %2, %3 px a side. %4 They have to lie on the "
                       "specimen's surface, and a printer that fits the page changes their "
                       "size, so measure one. The field stays in pixels; the scale is exported "
                       "beside it.")
        .arg(mmPerPixel(scale), 0, 'g', 4)
        .arg(which(scale))
        .arg(scale.meanSide, 0, 'f', 1)
        .arg(spread(scale));
}

QString noMarkerScaleNote(const CodeMarkers &reference)
{
    if (reference.found.isEmpty()) {
        return QObject::tr("No code marker was read in the reference image, so their size "
                           "gives no scale.");
    }
    if (std::none_of(reference.found.cbegin(), reference.found.cend(),
                     [](const CodeMarker &m) { return m.sharp; })) {
        return QObject::tr("The code markers in the reference image are too small or too "
                           "blurred to measure, so their size gives no scale.");
    }
    return QObject::tr("Every code marker in the reference image is on ground, which may be "
                       "nearer the camera or farther away than the specimen, so their size "
                       "gives no scale. A sharp one on the specimen itself would.");
}
