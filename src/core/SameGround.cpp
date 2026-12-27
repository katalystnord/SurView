#include "core/SameGround.h"

#include <algorithm>

SameGround::SameGround(const RegionOfInterest &roi, const QRect &area)
{
    if (!roi.isValid() || area.isEmpty())
        return;
    m_area = area;
    m_inside.resize(size_t(area.width()) * size_t(area.height()));
    for (int y = 0; y < area.height(); y++)
        for (int x = 0; x < area.width(); x++)
            m_inside[size_t(y) * size_t(area.width()) + size_t(x)] = regionContains(roi, area.x() + x, area.y() + y);
}

std::vector<char> SameGround::around(int x, int y, int reach) const
{
    if (m_inside.empty())
        return {};
    const int side = 2 * reach + 1;
    const auto inside = [&](int column, int row) {
        const int px = x - reach + column, py = y - reach + row;
        return m_area.contains(px, py)
               && m_inside[size_t(py - m_area.y()) * size_t(m_area.width()) + size_t(px - m_area.x())];
    };
    bool all = true;
    for (int row = 0; row < side && all; row++)
        for (int column = 0; column < side && all; column++)
            all = inside(column, row);
    if (all)
        return {};
    std::vector<char> reached(size_t(side) * size_t(side), 0);
    if (!inside(reach, reach))
        return reached;
    std::vector<QPoint> left{QPoint(reach, reach)};
    reached[size_t(reach) * size_t(side) + size_t(reach)] = 1;
    while (!left.empty()) {
        const QPoint at = left.back();
        left.pop_back();
        for (const QPoint next : {at + QPoint(1, 0), at - QPoint(1, 0), at + QPoint(0, 1), at - QPoint(0, 1)}) {
            if (next.x() < 0 || next.y() < 0 || next.x() >= side || next.y() >= side || !inside(next.x(), next.y()))
                continue;
            char &there = reached[size_t(next.y()) * size_t(side) + size_t(next.x())];
            if (!there) {
                there = 1;
                left.push_back(next);
            }
        }
    }
    return reached;
}
