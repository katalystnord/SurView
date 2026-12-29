#pragma once

#include "core/CompoundFile.h"

#include <QDateTime>
#include <QString>

#include <memory>
#include <vector>

// Radiographs as a scanner saved them, with where it stood for each. Zeiss only (.txrm, .xrm); what is not
// understood is refused by name, as for scans (ScanFile.h).
//
// What strain from two radiographs needs of them: docs/specs/radiograph-strain-design.md.
struct Radiograph
{
    double angle = 0;                       // degrees, the scanner's own
    double sourceMm = 0, detectorMm = 0;    // from the axis the specimen turns on, both positive
    double shiftX = 0, shiftY = 0;          // pixels the scanner moved it by on purpose
    QDateTime taken;                        // by the scanner's clock; not valid where it does not say
};

// How much stood in each ray's way: 0 where nothing did. `empty` is the same view without a specimen.
// Empty, and why, where the two do not belong together.
std::vector<float> attenuation(const std::vector<float> &picture, const std::vector<float> &empty, QString *why);

class RadiographFile
{
public:
    // Why it cannot be used, or empty.
    QString open(const QString &path);

    int width() const { return m_width; }
    int height() const { return m_height; }
    int count() const { return int(m_all.size()); }
    const Radiograph &at(int i) const { return m_all[size_t(i)]; }
    double pixelUm() const { return m_pixelUm; }            // at the specimen; 0 where it does not say
    double magnification() const { return m_magnification; } // the lens's; the same
    double voltage() const { return m_voltage; }            // kV; the same
    // The picture without a specimen that others are divided by.
    bool hasEmpty() const { return m_hasEmpty; }

    // As stored, x fastest from the top left. Empty, and why, where it cannot be read.
    std::vector<float> picture(int i, QString *why);
    std::vector<float> empty(QString *why);

private:
    std::vector<float> pixels(const QString &name, int type, QString *why);

    CompoundFile m_file;
    int m_width = 0, m_height = 0, m_type = 0;
    double m_pixelUm = 0, m_magnification = 0, m_voltage = 0;
    bool m_hasEmpty = false;
    std::vector<Radiograph> m_all;
};
