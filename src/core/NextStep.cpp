#include "core/NextStep.h"

#include <QObject>

QString nextStep(const WorkStands &work)
{
    if (work.running)
        return QObject::tr("Measuring. A frame can be looked at as soon as it is done.");
    if (work.drawing)
        return QObject::tr("Finish the shape being drawn; the bar on the picture says how.");
    if (work.frames > 0)
        return QObject::tr("Measured. Click a point of the map to read it, or export the results.");
    if (!work.reference)
        return QObject::tr("Next: import a reference image, taken before the specimen was loaded.");
    if (!work.canRun && !work.cannot.isEmpty())
        return work.cannot;
    if (work.targets == 0)
        return QObject::tr("Next: import the target images, taken as it was loaded.");
    if (!work.canRun)
        return QObject::tr("No target image matches the reference. The project list says why.");
    if (!work.region)
        return QObject::tr("Next: draw the region to measure, or run over the whole image.");
    return QObject::tr("Next: run the correlation.");
}
