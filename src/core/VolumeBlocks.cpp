#include "core/VolumeBlocks.h"

#include "core/GraphicsCard.h"
#include "core/VolumeError.h"

#include <QElapsedTimer>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

using namespace opencorr;

namespace {

constexpr int kBytes = 12;              // a voxel: two volumes and the spline of one
constexpr size_t kPointsAtOnce = 512;   // between two looks at whether to stop
// Beyond the cube itself: 7 voxels for the spline, 2 for the slopes, and rounding.
constexpr int kAround = 10;
// Of a card's own memory, which it does not say how much there is of, and others use too.
constexpr qint64 kCardMemory = 3ll << 30;

} // namespace

qint64 volumeWhole(const VolumeRecord &first, const VolumeRecord &second)
{
    return 4 * (qint64(first.x) * first.y * first.z + 2 * qint64(second.x) * second.y * second.z);
}

qint64 volumeBudget(const VolumeSettings &settings)
{
    if (settings.memory > 0)
        return settings.memory;
    const qint64 left = memoryLeft();
    return left > 0 ? left * 6 / 10 : std::numeric_limits<qint64>::max();
}

VolumeSolver::VolumeSolver(const Volume &first, const Volume &second, const ValidVoxelMask3D *valid, int radius, int threads,
                           qint64 memory, bool card)
    : m_first(first), m_second(second), m_valid(valid), m_radius(radius), m_threads(threads), m_memory(memory),
      m_blocks(volumeWhole(first.record(), second.record()) > memory), m_piece(kPointsAtOnce)
{
    if (!card)
        return;
    m_card = openGraphicsCard(&m_cardTrouble);
    if (!m_card)
        return;
    // three buffers of at most the largest it takes, the volumes and the spline each in one
    m_memory = std::min({m_memory, kCardMemory, qint64(std::min<uint64_t>(m_card->largestBuffer(), uint64_t(kCardMemory)))});
    m_blocks = volumeWhole(first.record(), second.record()) > m_memory;
}

VolumeSolver::~VolumeSolver() = default;

void VolumeSolver::withoutCard(const QString &why)
{
    m_cardTrouble = why;
    m_onCard.reset();
    m_card.reset();
    m_piece = kPointsAtOnce;
}

void VolumeSolver::hand(Image3D &a, Image3D &b, const ValidVoxelMask3D *valid)
{
    m_a = &a, m_b = &b, m_ab = valid;
    if (m_card) {
        try {
            if (!m_onCard)
                m_onCard = std::make_unique<ICGN3D1Device>(m_card, m_radius, m_radius, m_radius, 0.001f, 20, m_threads);
            m_onCard->setImages(a, b);
            m_onCard->setValidVoxels(valid);
            m_onCard->prepare();
            return;
        } catch (const std::string &why) {
            withoutCard(QString::fromStdString(why));
        }
    }
    if (!m_solver)
        m_solver = std::make_unique<ICGN3D1>(m_radius, m_radius, m_radius, 0.001f, 20, m_threads);
    m_solver->setImages(a, b);
    m_solver->setValidVoxels(valid);
    m_solver->prepare();
}

void VolumeSolver::match(std::vector<POI3D> &points)
{
    if (m_onCard) {
        try {
            QElapsedTimer clock;
            clock.start();
            graphicsCardWork();
            m_onCard->compute(points);
            m_cardName = QString::fromStdString(m_card->name());
            // the more at once the better, as long as a stop is heard
            if (points.size() == m_piece && clock.elapsed() < 300)
                m_piece *= 2;
            return;
        } catch (const std::string &why) {
            withoutCard(QString::fromStdString(why));
            hand(*m_a, *m_b, m_ab);     // it left the points as they were
        }
    }
    m_solver->compute(points);
}

void VolumeSolver::prepare()
{
    if (m_search)
        return;
    m_moved.reset();
    // made once: what they work with for each thread takes longer to make than a small block to solve
    m_search = std::make_unique<FFTCC3D>(m_radius, m_radius, m_radius, m_threads);
    if (m_blocks)
        return;
    m_whole[0] = m_first.floats();
    if (!m_whole[1])
        m_whole[1] = m_second.floats();
    m_search->setImages(*m_whole[0], *m_whole[1]);
    m_search->setValidVoxels(m_valid);
    m_search->prepare();
    hand(*m_whole[0], *m_whole[1], m_valid);
}

std::vector<VolumeSolver::Block> VolumeSolver::split(const std::vector<POI3D> &points, std::vector<size_t> which) const
{
    const VolumeRecord &a = m_first.record(), &b = m_second.record();
    const std::array<int, 3> sides[2] = {{a.x, a.y, a.z}, {b.x, b.y, b.z}};
    // Where a point stands in the first volume and is thought to be in the second.
    const auto place = [&](size_t i, int volume, int d) {
        const POI3D &p = points[i];
        const float at[3] = {p.x, p.y, p.z}, by[3] = {p.deformation.u, p.deformation.v, p.deformation.w};
        const double v = double(at[d]) + (volume ? double(by[d]) : 0.0);
        return std::isfinite(v) ? std::clamp(v, 0.0, double(sides[volume][size_t(d)] - 1)) : double(at[d]);
    };
    // How far a cube reaches that is stretched and turned as this one is, and may be found
    // up to its own radius from where it was looked for.
    const auto reach = [&](size_t i, int d) {
        const auto &m = points[i].deformation;
        const float rows[3][3] = {{m.ux, m.uy, m.uz}, {m.vx, m.vy, m.vz}, {m.wx, m.wy, m.wz}};
        const float s = std::abs(rows[d][0]) + std::abs(rows[d][1]) + std::abs(rows[d][2]);
        return m_radius * (2.25 + std::min(1.f, std::isfinite(s) ? s : 0.f));
    };
    std::vector<Block> done, open;
    open.push_back({std::move(which), {}, {}});
    while (!open.empty()) {
        Block block = std::move(open.back());
        open.pop_back();
        if (block.which.empty())
            continue;
        double widest = -1;
        int along = 0, in = 0;
        std::array<double, 3> from[2], to[2];
        for (int v = 0; v < 2; v++) {
            for (int d = 0; d < 3; d++) {
                double low = INFINITY, high = -INFINITY, most = 0;
                for (size_t i : block.which) {
                    const double p = place(i, v, d);
                    low = std::min(low, p);
                    high = std::max(high, p);
                    most = std::max(most, reach(i, d));
                }
                if (high - low > widest) {
                    widest = high - low;
                    along = d;
                    in = v;
                }
                // ⚑ The same room in both: the solver takes no movement larger than the first
                // volume is wide, and here a movement counts from corner to corner.
                from[v][size_t(d)] = low - most - kAround;
                to[v][size_t(d)] = high + most + kAround;
            }
        }
        for (int v = 0; v < 2; v++) {
            Box &box = v ? block.second : block.first;
            for (size_t d = 0; d < 3; d++) {
                box.from[d] = std::clamp(int(std::floor(from[v][d])), 0, sides[v][d] - 1);
                box.size[d] = std::clamp(int(std::ceil(to[v][d])), box.from[d], sides[v][d] - 1) - box.from[d] + 1;
            }
        }
        const qint64 bytes = 4 * (block.first.voxels() + 2 * block.second.voxels());
        if (bytes <= m_memory || block.which.size() == 1 || widest <= 0) {
            done.push_back(std::move(block));
            continue;
        }
        const auto middle = block.which.begin() + qint64(block.which.size() / 2);
        std::nth_element(block.which.begin(), middle, block.which.end(), [&](size_t i, size_t j) {
            const double p = place(i, in, along), q = place(j, in, along);
            return p != q ? p < q : i < j;
        });
        open.push_back({std::vector<size_t>(middle, block.which.end()), {}, {}});
        open.push_back({std::vector<size_t>(block.which.begin(), middle), {}, {}});
    }
    return done;
}

void VolumeSolver::compute(std::vector<POI3D> &points, bool search, const QString &stage, const VolumeProgress &progress,
                           const std::atomic<bool> *stop)
{
    size_t finished = 0;
    // `which` a piece at a time, so there is progress to show and a stop is heard
    const auto solve = [&](FFTCC3D *searcher, const std::vector<size_t> &which, const std::array<float, 3> &first,
                           const std::array<float, 3> &second) {
        for (size_t start = 0; start < which.size() && !(stop && stop->load());) {
            if (progress)
                progress(qint64(finished), qint64(points.size()), stage);
            const size_t end = std::min(which.size(), start + m_piece);
            std::vector<POI3D> piece;
            for (size_t n = start; n < end; n++) {
                POI3D p = points[which[n]];
                p.x -= first[0], p.y -= first[1], p.z -= first[2];
                p.deformation.u += first[0] - second[0], p.deformation.v += first[1] - second[1], p.deformation.w += first[2] - second[2];
                piece.push_back(p);
            }
            if (searcher)
                searcher->compute(piece);
            match(piece);
            for (size_t n = start; n < end; n++) {
                POI3D &p = piece[n - start], &to = points[which[n]];
                const float x = to.x, y = to.y, z = to.z;
                to = p;
                to.x = x, to.y = y, to.z = z;
                to.deformation.u -= first[0] - second[0], to.deformation.v -= first[1] - second[1], to.deformation.w -= first[2] - second[2];
            }
            finished += end - start;
            start = end;
        }
    };
    std::vector<size_t> all(points.size());
    std::iota(all.begin(), all.end(), size_t(0));
    prepare();
    if (!m_blocks) {
        solve(search ? m_search.get() : nullptr, all, {}, {});
        return;
    }
    // what the solver is not going to look at costs no block
    std::erase_if(all, [&](size_t i) { return !search && points[i].result.zncc < 0; });
    for (const Block &block : split(points, std::move(all))) {
        if (stop && stop->load())
            return;
        if (progress)
            progress(qint64(finished), qint64(points.size()), stage);
        const auto a = m_first.floats(block.first.from, block.first.size);
        const auto b = m_second.floats(block.second.from, block.second.size);
        std::unique_ptr<ValidVoxelMask3D> valid;
        if (m_valid) {
            const auto &n = block.first.size;
            std::vector<uint8_t> inside(size_t(block.first.voxels()));
#pragma omp parallel for
            for (int z = 0; z < n[2]; z++)
                for (int y = 0; y < n[1]; y++)
                    for (int x = 0; x < n[0]; x++)
                        inside[(size_t(z) * size_t(n[1]) + size_t(y)) * size_t(n[0]) + size_t(x)] =
                            m_valid->isValid(block.first.from[0] + x, block.first.from[1] + y, block.first.from[2] + z);
            valid = std::make_unique<ValidVoxelMask3D>(inside, n[0], n[1], n[2], 0);
        }
        m_search->setImages(*a, *b);
        m_search->setValidVoxels(valid.get());
        m_search->prepare();
        hand(*a, *b, valid.get());
        const auto corner = [](const Box &box) {
            return std::array<float, 3>{float(box.from[0]), float(box.from[1]), float(box.from[2])};
        };
        solve(search ? m_search.get() : nullptr, block.which, corner(block.first), corner(block.second));
    }
}

std::vector<float> VolumeSolver::errors(const std::vector<POI3D> &points, const std::vector<char> &wanted,
                                        const VolumeProgress &progress, const std::atomic<bool> *stop)
{
    std::vector<float> errors(points.size(), -1.f);
    std::vector<size_t> all;
    for (size_t i = 0; i < points.size(); i++)
        if (wanted[i])
            all.push_back(i);
    const QString stage = QObject::tr("working out how far off each point may be");
    if (progress)
        progress(0, 0, stage);
    overSecond(points, std::move(all), stop, [&](const std::vector<size_t> &which, TricubicBspline &moved, std::array<int, 3> from) {
#pragma omp parallel for schedule(dynamic) num_threads(m_threads)
        for (size_t n = 0; n < which.size(); n++)
            if (!(stop && stop->load()))
                errors[which[n]] = float(volumeError(m_first, moved, points[which[n]], m_radius, m_valid, from));
    });
    return errors;
}

void VolumeSolver::setValid(const ValidVoxelMask3D *valid)
{
    m_valid = valid;
    m_onCard.reset();
    m_solver.reset();
    m_search.reset();
}

void VolumeSolver::overSecond(const std::vector<POI3D> &points, std::vector<size_t> which, const std::atomic<bool> *stop,
                              const SecondWork &work)
{
    // The solver keeps its spline to itself; this one takes its place, so no more memory is needed.
    m_onCard.reset();
    m_solver.reset();
    m_search.reset();
    m_whole[0].reset();
    if (!m_blocks) {
        if (!m_moved) {
            if (!m_whole[1])
                m_whole[1] = m_second.floats();
            m_moved = std::make_unique<TricubicBspline>(*m_whole[1]);
            m_moved->prepare();
        }
        work(which, *m_moved, {});
        return;
    }
    for (const Block &block : split(points, std::move(which))) {
        if (stop && stop->load())
            break;
        const auto part = m_second.floats(block.second.from, block.second.size);
        TricubicBspline moved(*part);
        moved.prepare();
        work(block.which, moved, block.second.from);
    }
}
