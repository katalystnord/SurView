#pragma once

#include "core/RadiographFile.h"
#include "core/RadiographStrain.h"
#include "core/Series.h"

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

QString radiographReport(const RadiographSeriesResult &result);
Series radiographCurve(const RadiographSeriesResult &result);       // strain by visit, for the Plot panel
QString radiographTable(const RadiographSeriesResult &result);      // the same with every height, as CSV
