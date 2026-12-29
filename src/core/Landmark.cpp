#include "core/Landmark.h"

#include <QObject>

#include <algorithm>
#include <cmath>

namespace {

template <typename One>
QString firstFreeName(const QVector<One> &landmarks)
{
    for (int n = 1;; n++) {
        const QString name = QObject::tr("L%1").arg(n);
        const bool taken =
            std::any_of(landmarks.cbegin(), landmarks.cend(), [&name](const One &mark) {
                return mark.name.compare(name, Qt::CaseInsensitive) == 0;
            });
        if (!taken)
            return name;
    }
}

template <typename One>
QString nameProblem(const QVector<One> &landmarks, int index, const QString &name)
{
    if (name.isEmpty())
        return QObject::tr("A landmark needs a name: another program finds it by that.");
    for (int i = 0; i < landmarks.size(); i++) {
        if (i != index
            && landmarks.at(i).name.simplified().compare(name, Qt::CaseInsensitive) == 0) {
            return QObject::tr("There is already a landmark named %1, and another program "
                               "could not tell the two apart.").arg(landmarks.at(i).name);
        }
    }
    return QString();
}

}  // namespace

QString nextLandmarkName(const QVector<Landmark> &landmarks) { return firstFreeName(landmarks); }
QString nextLandmarkName(const QVector<VolumeLandmark> &landmarks) { return firstFreeName(landmarks); }

QString landmarkProblem(const QVector<VolumeLandmark> &landmarks, int index, const VolumeLandmark &candidate,
                        const std::array<int, 3> &size)
{
    const QString name = candidate.name.simplified();
    if (const QString why = nameProblem(landmarks, index, name); !why.isEmpty())
        return why;
    for (size_t d = 0; d < 3; d++) {
        if (!(candidate.at[d] >= 0.0 && candidate.at[d] <= size[d] - 1.0)) {
            return QObject::tr("%1 has to be in the volume: x from 0 to %2, y from 0 to %3, z from 0 to %4.")
                .arg(name).arg(size[0] - 1).arg(size[1] - 1).arg(size[2] - 1);
        }
    }
    return QString();
}

QString landmarkProblem(const QVector<Landmark> &landmarks, int index,
                        const Landmark &candidate, const QSize &image)
{
    const QString name = candidate.name.simplified();
    if (const QString why = nameProblem(landmarks, index, name); !why.isEmpty())
        return why;
    // Written so that a not-a-number is refused as well.
    const bool inside = candidate.x >= 0.0 && candidate.x <= image.width() - 1.0
                        && candidate.y >= 0.0 && candidate.y <= image.height() - 1.0;
    if (!inside) {
        return QObject::tr("%1 has to be on the image: x from 0 to %2, y from 0 to %3.")
            .arg(name).arg(image.width() - 1).arg(image.height() - 1);
    }
    return QString();
}

QString landmarksNote(int marked)
{
    if (marked == 0) {
        return QObject::tr("Mark places you can also find on the part, such as a hole's "
                           "center or a corner. They are exported by name, so another "
                           "program can lay the field over a model of the part. They "
                           "change nothing that is measured.");
    }
    const QString edit = QObject::tr("Double-click a name or a coordinate to change it; a "
                                     "hole's center can be typed to a fraction of a pixel.");
    return marked == 1
               ? QObject::tr("One landmark does not say which way the part is turned: mark "
                             "at least two, far apart. %1").arg(edit)
               : QObject::tr("%1 landmarks, exported by name. %2").arg(marked).arg(edit);
}

double mmPerPixel(const KnownLength &known)
{
    if (!known.isValid() || !std::isfinite(known.millimeters) || known.millimeters <= 0.0)
        return 0.0;
    return known.millimeters / known.length();
}

namespace {

// Each end is marked to the whole pixel, so up to half a pixel off at each, or
// one in the length.
QString resolution(const KnownLength &known)
{
    return QObject::tr("Its ends are marked to the whole pixel, which leaves the scale "
                       "uncertain by about %1%.")
        .arg(100.0 / known.length(), 0, 'g', 2);
}

}  // namespace

QString scaleStatement(const KnownLength &known)
{
    if (mmPerPixel(known) <= 0.0)
        return QString();
    return QObject::tr("A length of %1 mm, as the user gave it, marked on the reference image "
                       "from (%2, %3) to (%4, %5), %6 px. %7 With one camera it holds only in "
                       "the plane the length was marked in.")
        .arg(known.millimeters, 0, 'g', 9)
        .arg(known.a.x()).arg(known.a.y()).arg(known.b.x()).arg(known.b.y())
        .arg(known.length(), 0, 'f', 2)
        .arg(resolution(known));
}

QString scaleNote(const KnownLength &known)
{
    if (!known.isValid()) {
        return QObject::tr("Lengths are in pixels. To export a scale as well, mark something "
                           "of known length on the reference image, on the specimen's own "
                           "surface, and type its real length.");
    }
    if (mmPerPixel(known) <= 0.0) {
        return QObject::tr("A length of %1 px is marked. Type its real length to give the "
                           "exported file a scale.").arg(known.length(), 0, 'f', 1);
    }
    return QObject::tr("1 px is %1 mm, from the %2 px marked. %3 It holds in the plane of the "
                       "length marked, so that has to be the specimen's surface. The field "
                       "stays in pixels; the scale is exported beside it.")
        .arg(mmPerPixel(known), 0, 'g', 4)
        .arg(known.length(), 0, 'f', 1)
        .arg(resolution(known));
}
