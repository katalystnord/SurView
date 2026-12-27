#pragma once

#include "core/Roi.h"

#include <QRect>

#include <vector>

// Which points a strain may be fitted over together: those connected to the point over the
// region measured, within the square around its subregion.
//
// ⚑ A plane laid over both sides of a crack, or over two specimens beside each other, shows
// the gap opening as strain: 4 per cent where there was none. Displacement is safe without
// this, being measured at each point by itself.
//
// Engine-free, for the drawing over the picture and for the stated strain error. The fit
// itself asks the engine (strainGround(), core/RoiDetect.h); a test holds the two together.
class SameGround
{
public:
    // Without a region everything is the same ground.
    SameGround() = default;
    // `area` is the part of the picture that will be asked about. Nothing outside it is ground.
    SameGround(const RegionOfInterest &roi, const QRect &area);

    // 1 where connected to the pixel, (2 * reach + 1) a side, row by row. Empty where the whole
    // square is.
    std::vector<char> around(int x, int y, int reach) const;

private:
    QRect m_area;
    std::vector<char> m_inside;
};
