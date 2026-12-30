#include "core/ChangedMaterial.h"

#include "core/ChangedPattern.h"
#include "core/VolumePair.h"

#include "opencorr.h"

#include <algorithm>
#include <cmath>

using namespace opencorr;

namespace {

// ⚑ Stricter than for a photograph: a cube holds 15 times the voxels a square has pixels, and
// at four times the usual every cube would have one marked by chance.
constexpr double kTimesUsual = 5.0;
constexpr double kShareOfContrast = 0.2;

} // namespace

struct ChangedMaterial::Laid
{
    int n;
    std::vector<float> was, is, counts;     // 0 or 1, whether there is anything to compare
    std::vector<float> smooth, sum, many;

    explicit Laid(int side) : n(side), was(size_t(n) * n * n), is(was), counts(was), smooth(was), sum(was), many(was) {}
    // To each voxel the one before it and the one after it, `step` away.
    void addNeighbors(std::vector<float> &of, size_t step)
    {
        const size_t line = step * size_t(n);
        for (size_t start = 0; start < of.size(); start += line) {
            const float *from = &of[start];
            float *to = &smooth[start];
            for (size_t i = 0; i < step; i++)
                to[i] = from[i] + from[i + step];
            for (size_t i = step; i < line - step; i++)
                to[i] = from[i] + from[i - step] + from[i + step];
            for (size_t i = line - step; i < line; i++)
                to[i] = from[i] + from[i - step];
        }
        std::swap(of, smooth);
    }
    // The difference over 3 by 3 by 3 voxels; -1 where there is none.
    void differences(const Usual &usual)
    {
        for (size_t i = 0; i < was.size(); i++) {
            sum[i] = counts[i] * float((double(is[i]) - usual.isMean) * usual.gain - (double(was[i]) - usual.wasMean));
            many[i] = counts[i];
        }
        for (std::vector<float> *of : {&sum, &many})
            for (size_t step : {size_t(1), size_t(n), size_t(n) * size_t(n)})
                addNeighbors(*of, step);
        for (size_t i = 0; i < was.size(); i++)
            smooth[i] = counts[i] > 0.f ? std::abs(sum[i] / many[i]) : -1.f;
    }
};

ChangedMaterial::ChangedMaterial(const Volume &first, const std::vector<POI3D> &points, const std::vector<char> &measured,
                                 const VolumeGrid &grid, int radius, const ValidVoxelMask3D *specimen, const ValidVoxelMask3D *kept)
    : m_first(first), m_points(points), m_measured(measured), m_grid(grid), m_radius(radius), m_specimen(specimen), m_kept(kept),
      m_by(points.size(), -1), m_judged(points), m_usual(points.size())
{
    const VolumeRecord &size = first.record();
    m_marks.assign(size_t(size.x) * size_t(size.y) * size_t(size.z), 0);
    const auto &n = grid.count;
    const int far = std::max(1, 2 * radius / grid.step);
#pragma omp parallel for schedule(dynamic, 64)
    for (size_t i = 0; i < points.size(); i++) {
        if (!measured[i])
            continue;
        const int at[3] = {int(i % size_t(n[0])), int(i / size_t(n[0]) % size_t(n[1])), int(i / size_t(n[0]) / size_t(n[1]))};
        const float limit = (1.f - points[i].result.zncc) / kFarBetter;
        int nearest = 4 * radius * radius;
        for (int c = std::max(0, at[2] - far); c <= std::min(n[2] - 1, at[2] + far); c++)
            for (int b = std::max(0, at[1] - far); b <= std::min(n[1] - 1, at[1] + far); b++)
                for (int a = std::max(0, at[0] - far); a <= std::min(n[0] - 1, at[0] + far); a++) {
                    const size_t k = (size_t(c) * size_t(n[1]) + size_t(b)) * size_t(n[0]) + size_t(a);
                    const int away = grid.step * grid.step * ((a - at[0]) * (a - at[0]) + (b - at[1]) * (b - at[1]) + (c - at[2]) * (c - at[2]));
                    if (measured[k] && 1.f - points[k].result.zncc < limit && away <= nearest) {
                        nearest = away;
                        m_by[i] = int(k);
                    }
                }
        if (m_by[i] >= 0) {
            const POI3D &other = points[size_t(m_by[i])];
            m_judged[i].deformation = carried(other.deformation, points[i].x - other.x, points[i].y - other.y, points[i].z - other.z);
        }
    }
}

// Every voxel is judged by the nearest point that was measured, whose movement holds there best.
bool ChangedMaterial::owns(size_t point, int x, int y, int z) const
{
    const auto &n = m_grid.count;
    const int v[3] = {x, y, z};
    int cell[3];
    for (size_t d = 0; d < 3; d++)
        cell[d] = std::clamp((v[d] - m_grid.first[d] + m_grid.step / 2) / m_grid.step, 0, n[d] - 1);
    const auto index = [&](int a, int b, int c) { return (size_t(c) * size_t(n[1]) + size_t(b)) * size_t(n[0]) + size_t(a); };
    const size_t here = index(cell[0], cell[1], cell[2]);
    if (here == point)
        return true;
    if (m_measured[here])
        return false;
    // no answer there, so the nearest that has one
    const int far = m_radius / m_grid.step + 1;
    size_t best = here;
    int least = 1 << 30;
    for (int c = std::max(0, cell[2] - far); c <= std::min(n[2] - 1, cell[2] + far); c++)
        for (int b = std::max(0, cell[1] - far); b <= std::min(n[1] - 1, cell[1] + far); b++)
            for (int a = std::max(0, cell[0] - far); a <= std::min(n[0] - 1, cell[0] + far); a++) {
                const size_t k = index(a, b, c);
                if (!m_measured[k])
                    continue;
                const int to[3] = {m_grid.first[0] + a * m_grid.step - x, m_grid.first[1] + b * m_grid.step - y, m_grid.first[2] + c * m_grid.step - z};
                const int away = to[0] * to[0] + to[1] * to[1] + to[2] * to[2];
                if (away < least) {
                    least = away;
                    best = k;
                }
            }
    return best == point;
}

void ChangedMaterial::lay(const POI3D &poi, TricubicBspline &second, const std::array<int, 3> &from, Laid &laid) const
{
    const VolumeRecord &size = m_first.record();
    const DeformationVector3D &m = poi.deformation;
    const int n = laid.n, left = int(poi.x) - m_radius;
    std::fill(laid.was.begin(), laid.was.end(), 0.f);
    std::fill(laid.is.begin(), laid.is.end(), 0.f);
    std::fill(laid.counts.begin(), laid.counts.end(), 0.f);
    std::vector<float> along(static_cast<size_t>(n));
    for (int a = 0; a < n; a++)
        along[size_t(a)] = float(a - m_radius);
    size_t start = 0;
    for (int c = -m_radius; c <= m_radius; c++)
        for (int b = -m_radius; b <= m_radius; b++, start += size_t(n)) {
            const int y = int(poi.y) + b, z = int(poi.z) + c;
            if (y < 0 || z < 0 || y >= size.y || z >= size.z)
                continue;
            float *was = &laid.was[start], *is = &laid.is[start], *counts = &laid.counts[start];
            int many = 0;
            for (int a = std::max(0, -left); a < std::min(n, size.x - left); a++) {
                // ⚑ Not beside it either, or a holder that moved shows through its edge.
                if (m_specimen && !m_specimen->isValid(left + a, y, z))
                    continue;
                was[a] = m_first.at(left + a, y, z);
                counts[a] = 1;
                many++;
            }
            if (many == 0)
                continue;
            const WarpedRow row = {{float(int(poi.x) - from[0]) + m.u + m.uy * float(b) + m.uz * float(c), 1 + m.ux, 0},
                                   {float(y - from[1]) + m.v + m.vy * float(b) + m.vz * float(c), m.vx, 0},
                                   {float(z - from[2]) + m.w + m.wy * float(b) + m.wz * float(c), m.wx}};
            // a whole row at once, eight voxels at a time, unless it runs out of the scan
            if (second.sampleRow(row, along.data(), n, counts, is))
                continue;
            for (int a = 0; a < n; a++) {
                is[a] = 0;
                if (counts[a] == 0.f)
                    continue;
                Point3D there(row.x[0] + along[size_t(a)] * row.x[1], row.y[0] + along[size_t(a)] * row.y[1], row.z[0] + along[size_t(a)] * row.z[1]);
                const float value = second.compute(there);
                if (value == TricubicBspline::OUT_OF_BOUNDS)
                    was[a] = counts[a] = 0;
                else
                    is[a] = value;
            }
        }
}

void ChangedMaterial::learn(const std::vector<size_t> &which, TricubicBspline &second, std::array<int, 3> from, int threads)
{
    const int n = 2 * m_radius + 1;
#pragma omp parallel num_threads(threads)
    {
        Laid laid(n);
        std::vector<float> fair(laid.was.size()), sizes;
#pragma omp for schedule(dynamic)
        for (size_t w = 0; w < which.size(); w++) {
            const POI3D &poi = m_points[which[w]];
            lay(poi, second, from, laid);
            fair = laid.counts;
            if (m_kept) {
                size_t i = 0;
                for (int c = -m_radius; c <= m_radius; c++)
                    for (int b = -m_radius; b <= m_radius; b++)
                        for (int a = -m_radius; a <= m_radius; a++, i++)
                            if (!m_kept->isValid(int(poi.x) + a, int(poi.y) + b, int(poi.z) + c))
                                fair[i] = 0;
            }
            double many = 0, was = 0, is = 0, was2 = 0, is2 = 0;
            for (size_t i = 0; i < fair.size(); i++) {
                many += double(fair[i]);
                was += double(fair[i]) * double(laid.was[i]);
                is += double(fair[i]) * double(laid.is[i]);
            }
            if (many < 125)
                continue;
            was /= many;
            is /= many;
            for (size_t i = 0; i < fair.size(); i++) {
                const double a = double(laid.was[i]) - was, b = double(laid.is[i]) - is;
                was2 += double(fair[i]) * a * a;
                is2 += double(fair[i]) * b * b;
            }
            if (!(was2 > 0) || !(is2 > 0))
                continue;
            Usual &of = m_usual[which[w]];
            of = {was, is, std::sqrt(was2 / is2), 0};
            laid.differences(of);
            sizes.clear();
            for (size_t i = 0; i < fair.size(); i++)
                if (fair[i] > 0.f)
                    sizes.push_back(laid.smooth[i]);
            std::nth_element(sizes.begin(), sizes.begin() + qint64(sizes.size() / 2), sizes.end());
            of.limit = std::max(kTimesUsual * 1.4826 * double(sizes[sizes.size() / 2]), kShareOfContrast * std::sqrt(was2 / many));
            if (m_by[which[w]] < 0)
                markOne(which[w], laid, of.limit);
        }
    }
}

void ChangedMaterial::markOne(size_t at, const Laid &laid, double limit)
{
    const VolumeRecord &size = m_first.record();
    const POI3D &poi = m_points[at];
    qint64 seen = 0, changed = 0;
    size_t i = 0;
    for (int c = -m_radius; c <= m_radius; c++)
        for (int b = -m_radius; b <= m_radius; b++)
            for (int a = -m_radius; a <= m_radius; a++, i++) {
                const int x = int(poi.x) + a, y = int(poi.y) + b, z = int(poi.z) + c;
                if (laid.counts[i] == 0.f || !owns(at, x, y, z))
                    continue;
                // one owner each, so no two threads write the same
                const bool differs = double(laid.smooth[i]) > limit;
                seen++;
                changed += differs;
                m_marks[(size_t(z) * size_t(size.y) + size_t(y)) * size_t(size.x) + size_t(x)] = differs;
            }
    m_seen += seen;
    m_changed += changed;
}

void ChangedMaterial::mark(const std::vector<size_t> &which, TricubicBspline &second, std::array<int, 3> from, int threads)
{
#pragma omp parallel num_threads(threads)
    {
        Laid laid(2 * m_radius + 1);
#pragma omp for schedule(dynamic)
        for (size_t w = 0; w < which.size(); w++) {
            const size_t at = which[w];
            // ⚑ Where another is asked how the point moves, it is asked what is usual as well.
            const Usual &of = m_usual[size_t(m_by[at])];
            if (!(of.limit > 0))
                continue;
            lay(m_judged[at], second, from, laid);
            laid.differences(of);
            markOne(at, laid, of.limit);
        }
    }
}

std::vector<size_t> ChangedMaterial::byAnother() const
{
    std::vector<size_t> which;
    for (size_t i = 0; i < m_by.size(); i++)
        if (m_by[i] >= 0)
            which.push_back(i);
    return which;
}

std::shared_ptr<const ValidVoxelMask3D> ChangedMaterial::kept() const
{
    const VolumeRecord &size = m_first.record();
    std::vector<uint8_t> keep(m_marks.size());
#pragma omp parallel for
    for (int z = 0; z < size.z; z++)
        for (int y = 0; y < size.y; y++)
            for (int x = 0; x < size.x; x++)
                keep[(size_t(z) * size_t(size.y) + size_t(y)) * size_t(size.x) + size_t(x)] = !m_specimen || m_specimen->isValid(x, y, z);
    const int pull = kChangedPullIn;
    for (int z = 0; z < size.z; z++)
        for (int y = 0; y < size.y; y++)
            for (int x = 0; x < size.x; x++)
                if (m_marks[(size_t(z) * size_t(size.y) + size_t(y)) * size_t(size.x) + size_t(x)])
                    for (int c = std::max(0, z - pull); c <= std::min(size.z - 1, z + pull); c++)
                        for (int b = std::max(0, y - pull); b <= std::min(size.y - 1, y + pull); b++)
                            for (int a = std::max(0, x - pull); a <= std::min(size.x - 1, x + pull); a++)
                                keep[(size_t(c) * size_t(size.y) + size_t(b)) * size_t(size.x) + size_t(a)] = 0;
    return std::make_shared<ValidVoxelMask3D>(keep, size.x, size.y, size.z, 0);
}
