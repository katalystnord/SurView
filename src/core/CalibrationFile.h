#pragma once

#include "core/StereoCalibration.h"

// A calibration on disk: docs/specs/camera-calibration-v1.md. It holds the dots
// that were found and not only the numbers they gave, so one opened later can be
// calculated again, a photograph left out or taken back in, with no pictures.

// The engine commit is the build's to say (`enginePin`). Empty on success,
// otherwise the reason.
QString writeCalibration(const QString &path, const StereoCalibration &calibration,
                         const QString &enginePin);

// `calibration` is left as it was when there is a reason.
QString readCalibration(const QString &path, StereoCalibration &calibration);
