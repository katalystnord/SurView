#include "core/RetryReach.h"

#include "opencorr.h"

#include <cmath>
#include <limits>

using namespace opencorr;

namespace {

// One tree, and for each thread a searcher of its own over it.
std::vector<NearestNeighbor> searchers(const std::vector<POI2D> &points, const std::vector<int> &which, int threads)
{
    std::vector<Point2D> at;
    at.reserve(which.size());
    for (int i : which)
        at.push_back(points[size_t(i)]);
    std::vector<NearestNeighbor> all(static_cast<size_t>(threads));
    all[0].assignPoints(at);
    all[0].constructKdTree();
    for (size_t t = 1; t < all.size(); t++)
        all[t].shareTreeFrom(all[0]);
    return all;
}

} // namespace

std::vector<int> RetryReach::worthTrying(const std::vector<POI2D> &points, const std::vector<int> &failed, const std::vector<int> &seeds)
{
    constexpr float kFar = std::numeric_limits<float>::infinity();
    m_reach.resize(points.size(), -1.f);
    m_seed.resize(points.size(), 0);
    std::vector<int> fresh;
    for (int i : seeds) {
        if (!m_seed[size_t(i)])
            fresh.push_back(i);
        m_seed[size_t(i)] = 1;
    }
    std::vector<char> is(failed.size(), 0);
    std::vector<NearestNeighbor> newcomers, all;
    if (!fresh.empty()) {
        newcomers = searchers(points, fresh, m_threads);
        all = searchers(points, seeds, m_threads);
    }
#pragma omp parallel for num_threads(m_threads) schedule(dynamic, 64)
    for (int k = 0; k < int(failed.size()); k++) {
        const size_t i = size_t(failed[size_t(k)]);
        const size_t mine = size_t(omp_get_thread_num());
        const Point3D here(points[i].x, points[i].y, 0.f);
        float &reach = m_reach[i];
        std::vector<uint32_t> which;
        std::vector<float> squared;
        is[size_t(k)] = reach < 0.f
                        || (!fresh.empty() && newcomers[mine].knnSearch(here, 1, which, squared) == 1 && squared[0] <= reach);
        if (!is[size_t(k)])
            continue;
        const float radius = m_radius * m_radius;
        reach = kFar;
        if (!all.empty() && all[mine].knnSearch(here, m_least, which, squared) == m_least)
            reach = std::max(radius, squared.back());
    }
    std::vector<int> worth;
    for (size_t k = 0; k < failed.size(); k++)
        if (is[k])
            worth.push_back(failed[k]);
    return worth;
}
