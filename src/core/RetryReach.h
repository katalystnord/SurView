#pragma once

#include <vector>

namespace opencorr {
class POI2D;
}

// Which failed points are worth another try in the second pass (core/Recovery.h). A try begins
// from a fit to the reliable points around, so with the same ones it ends the same: only where a
// point that has become reliable since is among those the fit takes can it end differently.
//
// ⚑ Which those are is RegionFit2D's rule: all within its radius, or where there are too few the
// nearest however far off. So a newcomer beyond the radius can count as well.
class RetryReach
{
public:
    RetryReach(float radius, int least, int threads) : m_radius(radius), m_least(least), m_threads(threads) {}

    // Of `failed`, places in `points`, those worth trying with the `seeds` there are now, also
    // places in `points`. Every point never asked about before is.
    std::vector<int> worthTrying(const std::vector<opencorr::POI2D> &points, const std::vector<int> &failed,
                                 const std::vector<int> &seeds);

private:
    float m_radius;
    int m_least, m_threads;
    std::vector<float> m_reach;     // squared, to the farthest the fit took when last asked; below 0 never
    std::vector<char> m_seed;       // was one when last asked
};
