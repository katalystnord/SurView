#include "core/SideOverlap.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr int kAround = 20;         // points that carry the surface at a spot; a curved one takes six numbers
constexpr size_t kLeast = 10;

double middleOf(std::vector<double> all)
{
    if (all.empty())
        return std::numeric_limits<double>::quiet_NaN();
    std::nth_element(all.begin(), all.begin() + std::ptrdiff_t(all.size() / 2), all.end());
    return all[all.size() / 2];
}

using Six = Eigen::Matrix<double, 6, 1>;

} // namespace

std::optional<SideOverlap> overlapOf(const MeasuredSide &first, const MeasuredSide &second)
{
    if (first.places.empty() || first.places.size() != second.places.size())
        return {};
    const size_t states = first.places.size();
    const auto &mine = first.places[0], &its = second.places[0];
    std::vector<double> apart;
    std::vector<std::vector<double>> moved(states);
    for (size_t i = 0; i < mine.size(); i++) {
        if (!mine[i])
            continue;
        const Eigen::Vector3d here = *mine[i];
        std::vector<std::pair<double, size_t>> near;
        for (size_t j = 0; j < its.size(); j++)
            if (its[j])
                near.push_back({(*its[j] - here).norm(), j});
        if (near.size() < size_t(kAround))
            return {};
        std::partial_sort(near.begin(), near.begin() + kAround, near.end());
        near.resize(size_t(kAround));
        const double wide = near.back().first;
        if (!(wide > 0))
            continue;

        Eigen::Vector3d center = Eigen::Vector3d::Zero();
        for (const auto &[far, j] : near)
            center += *its[j] / kAround;
        Eigen::Matrix3d spread = Eigen::Matrix3d::Zero();
        for (const auto &[far, j] : near)
            spread += (*its[j] - center) * (*its[j] - center).transpose();
        const Eigen::Matrix3d axes = Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d>(spread).eigenvectors();
        const Eigen::Vector3d up = axes.col(0);
        // ⚑ The two faces of a thin sheet lie close together and are not one spot.
        if (up.dot(first.camera - here) * up.dot(second.camera - here) <= 0)
            continue;

        const auto row = [&](const Eigen::Vector3d &p) {
            const double x = axes.col(1).dot(p - here) / wide, y = axes.col(2).dot(p - here) / wide;
            return Six(1, x, y, x * x, x * y, y * y);
        };
        Eigen::Matrix<double, 6, 6> normal = Eigen::Matrix<double, 6, 6>::Zero();
        for (const auto &[far, j] : near)
            normal += row(*its[j]) * row(*its[j]).transpose();
        const Eigen::LDLT<Eigen::Matrix<double, 6, 6>> solver(normal);
        const Six spot = row(here), says = solver.solve(spot);
        // Beyond the last of its points the other's surface is a guess, and says less than one point would.
        if (solver.info() != Eigen::Success || !(spot.dot(says) > 0 && spot.dot(says) < 1))
            continue;
        double height = 0;
        for (const auto &[far, j] : near)
            height += says.dot(row(*its[j])) * up.dot(*its[j] - here);
        if (std::fabs(height) > 0.5 * wide)
            continue;           // another part of the specimen, behind or before this one
        apart.push_back(std::fabs(height));
        for (size_t state = 1; state < states; state++) {
            if (!first.places[state][i])
                continue;
            Eigen::Vector3d by = Eigen::Vector3d::Zero();
            bool all = true;
            for (const auto &[far, j] : near) {
                const auto &now = second.places[state][j];
                all = all && now;
                if (now)
                    by += says.dot(row(*its[j])) * (*now - *its[j]);
            }
            if (all)
                moved[state].push_back((*first.places[state][i] - here - by).norm());
        }
    }
    if (apart.size() < kLeast)
        return {};
    SideOverlap both;
    both.points = int(apart.size());
    both.apart = middleOf(apart);
    for (size_t state = 1; state < states; state++)
        both.movedApart.append(middleOf(moved[state]));
    return both;
}
