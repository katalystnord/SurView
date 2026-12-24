#pragma once

#include "core/SessionAlignment.h"

#include <QImage>
#include <QSize>
#include <QString>

// Photographs made ready to be LOOKED at, one laid over the other.
//
// ⚑ NEVER MEASURED ON. A photograph redrawn to fit another has every pixel made
// up from its neighbors, and measuring on one was worse in every comparison
// (ROADMAP.md, 2026-12-24). Nothing here is handed to a run, saved or exported.

// A photograph in gray, stretched so that all but the darkest and lightest half
// per cent of it fills the range: two sessions rarely share their light.
// Null when the file cannot be read.
QImage photoToLookAt(const QString &path);

// The target redrawn as the reference camera would have seen it, by the camera
// move the run found; as it is when the two share a camera. Transparent where
// the target did not reach.
QImage laidOverReference(const QImage &target, const SessionAlignmentRecord &alignment,
                         const QSize &reference);

// Reference pixel to target pixel, row by row, last element 1.
void cameraMove(const SessionAlignmentRecord &alignment, double homography[9]);

// What the window says about the picture on screen.
QString laidOverNote(const SessionAlignmentRecord &alignment);
