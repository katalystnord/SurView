#pragma once

#include "core/Correlation.h"
#include "core/FrameForce.h"
#include "core/FrameTime.h"
#include "core/Landmark.h"
#include "core/MarkerScale.h"
#include "core/ImageRecord.h"

#include <QString>

// Writing a measured field out as VTK's own unstructured-grid format, which is
// what ParaView and FreeCAD's FEM workbench open directly.
//
// This is the point at which the measurement stops being ours. Everything it
// carries has to survive without us: a value that was never measured must not
// arrive as a zero another program will colour like a result, and the file has
// to state how it was made, because a displacement field with no reference
// image, no solver and no settings is a picture rather than a measurement.

// How the field was produced, written into the file alongside it. Tenet 10:
// provenance travels with the record, and an export is the moment the record
// leaves the only place that knows any of this.
struct FieldProvenance
{
    ImageRecord reference;
    ImageRecord target;
    CorrelationSettings settings;

    // Which frame of the run this is, one-based as the run log and the results
    // list number it. Zero when the field is no frame of a sequence.
    int frame = 0;

    // Its image's place among the target images imported, from 1. Differs from
    // `frame` once a target could not be measured (core/FrameTime.h).
    int imagePlace = 0;

    // When it was taken, filled in at export rather than when the run started:
    // it is a fact about the image, not about how it was measured.
    FrameTime time;
    FrameTimeSource timeSource = FrameTimeSource::None;
    QString timeStatement;

    // The force it was taken at, likewise (core/FrameForce.h).
    FrameForce force;
    FrameForce referenceForce;   // and the reference image, from the same source
    QString forceSourceKey;
    QString forceJoinKey;
    QString forceRecord;
    QString forceStatement;

    // What ties the field to the part, at export too and for the same reason:
    // the measurement does not depend on either. See core/Landmark.h.
    KnownLength scale;
    MarkerScale markerScale;   // one of the two, or neither
    QVector<Landmark> landmarks;

    // The other camera's photographs of the same two moments and what relates
    // the cameras, for a run with two (core/TwoCameras.h).
    ImageRecord rightReference;
    ImageRecord rightTarget;
    QString calibrationPath;
    QString calibrationSha256;

    // With one camera carried around (core/CarriedCamera.h): every photograph of the first state and
    // of this one, and the board beside the specimen with its lengths as measured, mm.
    QVector<ImageRecord> referencePhotographs;
    QVector<ImageRecord> photographs;
    // The same where several of each visit were combined (core/Visits.h), and the right camera's.
    QVector<ImageRecord> rightReferencePhotographs;
    QVector<ImageRecord> rightPhotographs;
    QString boardPath;
    QString boardSha256;
    double checkLengthX = 0.0, checkLengthY = 0.0;

    QString applicationVersion;
    QString enginePin;   // the OpenCorr commit this build is pinned to
};

// Writes `result` to `path`. Returns an empty string on success, otherwise the
// reason, phrased for a user and naming the file.
//
// The file states every fact about the run twice: as a sentence for a person,
// and, for the ones a comparison has to reproduce, as a typed value for a
// program. docs/specs/field-export-v1.md section 2 is the list of the latter
// and what each means; a value the run has no answer to is absent, never a
// placeholder.
//
// Refuses a result with no points rather than writing an empty file: an empty
// export succeeds, and the emptiness is then discovered somewhere else.
QString writeFieldVtu(const QString &path, const CorrelationResult &result,
                      const FieldProvenance &provenance);

// One frame of a series, as ParaView's collection file lists it.
struct SeriesFile
{
    QString fileName;     // beside the collection, never a path
    double timestep = 0.0;
};

// All sides of a specimen measured from all round, in the first side's axes, to be seen as the one thing it is. Beside
// the file of each side and not in place of it: that one has the errors and how it was measured.
QString writeSidesVtu(const QString &path, const QVector<CorrelationResult> &sides, const FieldProvenance &provenance);

// Writes the .pvd that opens a sequence's .vtu files as one animation. `note`
// says what the timesteps are: seconds, or frame numbers and why.
QString writeSeriesPvd(const QString &path, const QVector<SeriesFile> &files,
                       const QString &note);

// The same field as a plain comma-separated table, for a reader who will open
// it in a spreadsheet rather than in ParaView.
//
// The .vtu is the right format for the ecosystem SurView sits in, and it is
// unreadable without a VTK-aware tool: binary, base64 and compressed, so even
// its provenance cannot be grepped. This is the same measurement in the format
// everything can read, with the provenance in a commented header block that
// CAN be grepped.
//
// ⚑ CSV has no not-a-number, which is the whole difficulty of the format.
// Anything that was not measured is an EMPTY cell, never a zero, and the file
// says so in its own header: a rejected point written as 0 is a perfectly good
// row that plots as a real measurement of no movement, and nothing downstream
// can tell the two apart.
//
// Returns an empty string on success, otherwise the reason, naming the file.
QString writeFieldCsv(const QString &path, const CorrelationResult &result,
                      const FieldProvenance &provenance);
