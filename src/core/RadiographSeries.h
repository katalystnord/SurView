#pragma once

#include "core/RadiographFile.h"
#include "core/RadiographStrain.h"
#include "core/Series.h"
#include "core/Volume.h"

#include <QStringList>

#include <functional>
#include <optional>

// One scan of a specimen, and two radiographs of each later visit: strain against time, for tests in a CT
// scanner too long, or too many, to scan every time. What it is worth: docs/specs/radiograph-strain-design.md.
//
// ⚑ The scan's own radiographs are measured too, in the visits' directions, as if they were visits. They must
// read nothing; what they read instead is taken off, and how much it scatters is the uncertainty stated.

// One picture in a file.
struct RadiographPlace
{
    QString path;
    int picture = 0;
    double angle = 0;       // degrees
    QDateTime taken;
};
struct RadiographPair
{
    std::array<RadiographPlace, 2> places;
    std::optional<double> seconds, newtons;     // as for scans, the user's to give

    QString name() const;
};
// The two pictures of a visit out of the file or files it was saved in: of all pairs the one nearest a right
// angle apart. Why there is none, or empty.
QString radiographPair(const QStringList &paths, RadiographPair *pair);
// Files chosen together: one with several pictures is a visit, and two with one each are one visit together. As
// many as could be made out, and why not the others.
QVector<RadiographPair> radiographVisits(const QStringList &paths, QString *why);

// The file the scan was made from, looked into.
struct RadiographOwn
{
    QString path;
    int count = 0;
    double pixelUm = 0, from = 0, to = 0;       // the directions it covers, degrees
    QDateTime began;                            // from when the visits' times count
    QString problem;                            // why it will not do
};
RadiographOwn radiographOwn(const QString &path);

struct RadiographSeriesSettings
{
    RadiographSettings one;     // from and to in slices of the scan
    double voxelUm = 0;         // 0: that of the radiographs' pixels, as scanners make it unless told otherwise
};

struct RadiographSeriesResult
{
    QString trouble;                    // why nothing was measured
    AxisFound axis;
    double voxelUm = 0;
    RadiographSeriesSettings settings;
    QVector<RadiographPair> pairs;
    QVector<RadiographReading> visits;  // what the scan's own radiographs read taken off; heights in the scan's slices
    QVector<double> atRest;             // that reading, for each; not a number where the scan has none in those directions
    double scatter = 0;                 // of one reading at rest, as a share; 0: not known
    int restReadings = 0;
    QVector<bool> borrowedEmpty;        // whose picture without a specimen was the scan's
};

using RadiographProgress = std::function<void(double share, const QString &stage)>;

// `own`: the file the scan was made from.
RadiographSeriesResult measureRadiographSeries(const Volume &scan, const QString &own, const QVector<RadiographPair> &visits,
                                               const RadiographSeriesSettings &settings, int threads, const RadiographProgress &progress = {},
                                               const std::atomic<bool> *stop = nullptr);

// What the matter is cut to: where the material is, and a little round it.
std::array<std::array<int, 3>, 2> materialWithin(const Volume &scan);

// What a project keeps: which files, not what is in them.
struct RadiographSession
{
    VolumeRecord scan;
    QString own;
    QVector<RadiographPair> visits;
    RadiographSeriesSettings settings;

    bool isEmpty() const { return !scan.isValid() && own.isEmpty() && visits.isEmpty(); }
};
FrameTimes radiographTimes(const QVector<RadiographPair> &visits);
FrameForces radiographForces(const QVector<RadiographPair> &visits);

// How much each piece of the specimen stretched, from height to height.
struct StretchPiece { double from = 0, to = 0, strain = 0; };
QVector<StretchPiece> stretchAlong(const RadiographReading &reading);

QString radiographReport(const RadiographSeriesResult &result);
Series radiographCurve(const RadiographSeriesResult &result);       // strain by visit, for the Plot panel
QString radiographTable(const RadiographSeriesResult &result);      // the same with every height, as CSV
