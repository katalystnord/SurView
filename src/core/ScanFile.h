#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <functional>

// CT volumes as medical and laboratory programs save them: DICOM slices, NIfTI (.nii, .nii.gz)
// and NRRD (.nrrd, .nhdr). Only what a volume needs is read, and what is not understood is
// refused by name: a volume read with a wrong guess in it looks like any other.
//
// ⚑ THE VALUES ARE THE FILE'S OWN. Two of the formats carry a scale to turn them into
// Hounsfield units or the like. It is stated and not applied, since what matches two scans
// does not see it, except where slices of one volume each have another.
struct ScanFile
{
    int x = 0, y = 0, z = 0;
    int depth = 0;                          // as OpenCV names them: CV_8U to CV_64F
    QString valueType;                      // as stored, with the scale the file states
    std::array<double, 3> step{1, 1, 1};    // between voxels, in `unit`
    double millimeters = 0;                 // in one unit of `step`; 0: the file does not say
};

// Whether the file is one of these, by its name or, for DICOM, whose names say nothing, by
// what it holds.
bool isScanFile(const QString &path);
bool isDicom(const QString &path);
// The series a DICOM file belongs to; one of its own where the file holds many slices.
QString dicomSeries(const QString &path);

// `begin` is told the size before any value comes. Values then come a slice at a time, x fastest.
// Empty when it was read, or why not.
QString readScanFile(const QStringList &files, ScanFile *scan, const std::function<void()> &begin,
                     const std::function<void(int z, const void *values)> &slice);
