#pragma once

#include "oc_compute_device.h"

#include <QString>

#include <memory>

// The graphics card, for the runs that ask for it (VolumeSettings::card).
//
// ⚑ Never taken unasked: it may be busy with something else, for days.

// Null where there is none that can be used, and why.
std::unique_ptr<opencorr::ComputeDevice> openGraphicsCard(QString *why);

// Tests run on "software", Mesa's driver, and never open a card. ⚑ It must be called before anything
// opens one. `failAfter`: it gives up after so many pieces of work.
void setGraphicsCardForTesting(const QString &name, int failAfter = -1);
// Throws a std::string when that comes; does nothing otherwise.
void graphicsCardWork();
