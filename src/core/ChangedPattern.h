#pragma once

#include <Eigen/Core>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace opencorr
{
class QuinticBspline;
class POI2D;
class Image2D;
class ValidPixelMask2D;
}

// Where the pattern itself is no longer what it was: paint that came off, a stain, a mark.
//
// The target is laid back over the reference by the movement just measured, brightness and
// contrast evened out around each point. A pixel that then still differs by far more than those
// around it do, and by a fair part of the pattern's own contrast, shows something else than it
// did. Left out of the subsets, it no longer pulls at them (core/Correlation.cpp).
//
// ⚑ Its neighbors are looked at together (3 by 3), since a single pixel is noise.
//
// Measured on photographs drawn from a formula, a tenth of the speckles moved elsewhere: the
// points were 0.119 px off with the changed pixels in, 0.013 without. Where nothing but the
// light, the focus or the camera's place changed, the answers stay as they were.
struct ChangedPixels
{
    Eigen::Array<uint8_t, Eigen::Dynamic, Eigen::Dynamic> at;   // height x width, 1 = changed
    int judged = 0;                                             // pixels looked at
    int changed = 0;

    // For each point the one whose word was taken for how it moves, or -1 for its own.
    //
    // ⚑ A point much of whose subset changed bends its answer until the change hardly shows,
    // and asked itself it would say that nothing did. Where one beside it correlates far
    // better, that one is asked, and the point is solved again from what it says.
    std::vector<int> judgedBy;
};

// `poi` as it would move if it went with `other`, which lies beside it.
opencorr::POI2D movedWith(const opencorr::POI2D &poi, const opencorr::POI2D &other);

// Points that matched too poorly to be believed, or never settled, where that may be for what came off.
//
// ⚑ What is left of a subset without all that differs always matches well, so such a point is
// never asked itself: the nearest one that was found says what changed and where to begin, and an
// answer that is not where that one says is no answer. Where the pattern is another one altogether,
// too little is left, and the point stays lost.
struct GivenUp
{
    std::vector<char> points;       // for each of them all; cleared for those found after all
    float least = 0.f;              // the correlation asked of them
};
// How far from where its neighbor says, px.
inline constexpr float kNearNeighbor = 1.f;

// How many times more of its pattern a point must miss than its neighbor for that.
inline constexpr float kFarBetter = 3.f;

// For each point the nearest one that correlates far better, within twice a subset's radius:
// at the edge of a painted patch the one beside it may be astray as well.
// For one given up any that was not will do.
std::vector<int> betterBeside(const std::vector<opencorr::POI2D> &points, int radius, int width, int height,
                              const std::vector<char> *givenUp, int threads);

// How much farther a mask is pulled back from a changed pixel. One, not the two of a cut
// (kMaskPullIn): the places are many and small, and a second pixel around each cost more
// pattern than it kept out (0.017 px against 0.013).
inline constexpr int kChangedPullIn = 1;

// Each round finds more, because the last one's answers lie better. Few need more than three.
inline constexpr int kChangedRounds = 4;

ChangedPixels changedPixels(const Eigen::MatrixXf &reference, opencorr::QuinticBspline &target,
                            const std::vector<opencorr::POI2D> &points, int radius, int shapeOrder,
                            const opencorr::ValidPixelMask2D *valid, int threads, const std::vector<char> *givenUp = nullptr);

// Every point measured again without what changed.
struct WithoutChanged
{
    std::unique_ptr<opencorr::ValidPixelMask2D> kept;   // null where nothing had changed
    std::vector<char> without;      // for each point, whether its answer is from what was left
    double share = 0;               // of the pixels looked at
    std::vector<char> stayed;       // too little was left, so it keeps the answer it had
    int tooMuch = 0;                // how many

    WithoutChanged();
    WithoutChanged(WithoutChanged &&) noexcept;
    WithoutChanged &operator=(WithoutChanged &&) noexcept;
    ~WithoutChanged();
};

// `solve` measures the points it is given on what the mask keeps, and returns false to stop.
// `before`, if any, marks pixels that already differed when nothing had happened yet: two
// cameras do not see a surface alike.
WithoutChanged leaveOutChanged(const opencorr::Image2D &reference, opencorr::Image2D &target, std::vector<opencorr::POI2D> &queue,
                               int radius, int shapeOrder, const opencorr::ValidPixelMask2D *cuts, const ChangedPixels *before,
                               int threads,
                               const std::function<bool(const opencorr::ValidPixelMask2D &, std::vector<opencorr::POI2D> &)> &solve,
                               GivenUp *givenUp = nullptr);
