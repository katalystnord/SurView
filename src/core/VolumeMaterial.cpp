#include "core/VolumeMaterial.h"

#include "core/Correlation.h"

#include "opencorr.h"

#include <QFileInfo>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace {

using Bytes = std::vector<uint8_t>;

// Every voxel with one of `what` within `reach` along x, y and z becomes `what`.
void grow(Bytes &all, int nx, int ny, int nz, int reach, uint8_t what)
{
    if (reach < 1)
        return;
    const auto line = [&](uint8_t *first, size_t stride, int n, Bytes &row) {
        row.resize(size_t(n));
        int count = 0;
        for (int i = 0; i < std::min(reach, n); i++)
            count += first[size_t(i) * stride] == what;
        for (int i = 0; i < n; i++) {
            if (i + reach < n)
                count += first[size_t(i + reach) * stride] == what;
            if (i - reach - 1 >= 0)
                count -= first[size_t(i - reach - 1) * stride] == what;
            row[size_t(i)] = count > 0 ? what : uint8_t(!what);
        }
        for (int i = 0; i < n; i++)
            first[size_t(i) * stride] = row[size_t(i)];
    };
    uint8_t *const start = all.data();
    const size_t slice = size_t(nx) * size_t(ny);
#pragma omp parallel
    {
        Bytes row;
#pragma omp for
        for (int z = 0; z < nz; z++) {
            for (int y = 0; y < ny; y++)
                line(start + size_t(z) * slice + size_t(y) * size_t(nx), 1, nx, row);
            for (int x = 0; x < nx; x++)
                line(start + size_t(z) * slice + size_t(x), size_t(nx), ny, row);
        }
#pragma omp for
        for (int y = 0; y < ny; y++)
            for (int x = 0; x < nx; x++)
                line(start + size_t(y) * size_t(nx) + size_t(x), slice, nz, row);
    }
}

// ⚑ With a margin of nothing around the volume: without it a little air between the specimen
// and the end of the scan has no far side to be opened from again, and is taken for a gap.
void closeGaps(Bytes &all, int nx, int ny, int nz, int reach)
{
    if (reach < 1)
        return;
    const int x = nx + 2 * reach, y = ny + 2 * reach, z = nz + 2 * reach;
    Bytes wide(size_t(x) * size_t(y) * size_t(z), 0);
    const auto rows = [&](const auto &copy) {
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                copy(all.data() + (size_t(k) * size_t(ny) + size_t(j)) * size_t(nx),
                     wide.data() + (size_t(k + reach) * size_t(y) + size_t(j + reach)) * size_t(x) + reach);
    };
    rows([&](const uint8_t *from, uint8_t *to) { std::copy(from, from + nx, to); });
    grow(wide, x, y, z, reach, 1);
    grow(wide, x, y, z, reach, 0);
    rows([&](uint8_t *to, const uint8_t *from) { std::copy(from, from + nx, to); });
}

// Pieces of voxels that share a face, by runs along x, so that a volume of any size needs
// memory for its surfaces only.
struct Piece
{
    qint64 size = 0;
    bool atSide = false;        // reaches a side of the volume
};
template <typename Decide>
void eachPiece(Bytes &all, int nx, int ny, int nz, uint8_t of, uint8_t into, const Decide &goes)
{
    struct Run { int from, to; qint64 line; };
    std::vector<Run> runs;
    std::vector<size_t> starts(size_t(ny) * size_t(nz) + 1, 0);
    std::vector<size_t> parent;
    const auto root = [&](size_t i) {
        while (parent[i] != i)
            i = parent[i] = parent[parent[i]];
        return i;
    };
    for (qint64 l = 0; l < qint64(ny) * nz; l++) {
        starts[size_t(l)] = runs.size();
        const uint8_t *row = all.data() + size_t(l) * size_t(nx);
        for (int x = 0; x < nx; x++) {
            if (row[x] != of)
                continue;
            const int from = x;
            while (x + 1 < nx && row[x + 1] == of)
                x++;
            runs.push_back({from, x, l});
            parent.push_back(parent.size());
        }
        const auto touch = [&](qint64 other) {
            size_t a = starts[size_t(other)], b = starts[size_t(l)];
            const size_t aEnd = starts[size_t(other) + 1], bEnd = runs.size();
            while (a < aEnd && b < bEnd) {
                if (runs[a].from <= runs[b].to && runs[b].from <= runs[a].to)
                    parent[root(b)] = root(a);
                (runs[a].to < runs[b].to ? a : b)++;
            }
        };
        if (l % ny > 0)
            touch(l - 1);
        if (l >= ny)
            touch(l - ny);
        starts[size_t(l) + 1] = runs.size();
    }
    std::vector<Piece> pieces(runs.size());
    for (size_t i = 0; i < runs.size(); i++) {
        Piece &piece = pieces[root(i)];
        const Run &run = runs[i];
        const qint64 y = run.line % ny, z = run.line / ny;
        piece.size += run.to - run.from + 1;
        piece.atSide = piece.atSide || run.from == 0 || run.to == nx - 1 || y == 0 || y == ny - 1 || z == 0 || z == nz - 1;
    }
    qint64 largest = 0;
    for (const Piece &piece : pieces)
        largest = std::max(largest, piece.size);
    for (size_t i = 0; i < runs.size(); i++) {
        if (!goes(pieces[root(i)], largest))
            continue;
        uint8_t *row = all.data() + size_t(runs[i].line) * size_t(nx);
        std::fill(row + runs[i].from, row + runs[i].to + 1, into);
    }
}

std::vector<VolumeMark> marksIn(const Volume &file)
{
    const VolumeRecord &r = file.record();
    std::map<int, qint64> counts;
    for (int z = 0; z < r.z; z++) {
        for (int y = 0; y < r.y; y++) {
            for (int x = 0; x < r.x;) {
                const float v = file.at(x, y, z);
                int run = 1;
                while (x + run < r.x && file.at(x + run, y, z) == v)
                    run++;
                x += run;
                if (v == 0.f)
                    continue;
                if (!(std::abs(v) < 1e6f) || v != std::floor(v))
                    return {};
                counts[int(v)] += run;
                if (counts.size() > size_t(kMostMarks))
                    return {};
            }
        }
    }
    std::vector<VolumeMark> marks;
    for (const auto &[value, count] : counts)
        marks.push_back({value, count});
    return marks;
}

} // namespace

double MaterialMask::usable() const
{
    if (count == 0)
        return 0;
    qint64 clear = 0;
#pragma omp parallel for reduction(+ : clear)
    for (int k = 0; k < z; k++)
        for (int j = 0; j < y; j++)
            for (int i = 0; i < x; i++)
                clear += valid->isValid(i, j, k);
    return double(clear) / double(count);
}

QString VolumeMaterial::describe() const
{
    switch (rule) {
    case Rule::GrayValues:
        return QObject::tr("The specimen is what has gray values from %1 to %2 in the first scan, with the gaps in it up to %3 "
                           "voxels wide and whatever it encloses. The rest is left out of every cube, and %4 voxels more.")
            .arg(least, 0, 'g', 6).arg(most, 0, 'g', 6).arg(pores).arg(kMaskPullIn);
    case Rule::File:
        if (mark != 0)
            return QObject::tr("The specimen is what %1 marks with %2. The rest is left out of every cube, and %3 voxels more.")
                .arg(file.name).arg(mark).arg(kMaskPullIn);
        return QObject::tr("The specimen is what %1 marks. The rest is left out of every cube, and %2 voxels more.")
            .arg(file.name).arg(kMaskPullIn);
    case Rule::Everything:
        break;
    }
    return QObject::tr("Everything in the volume, or in the box, counts as the specimen.");
}

MaterialMask materialMask(std::vector<uint8_t> inside, int x, int y, int z)
{
    MaterialMask mask;
    mask.x = x;
    mask.y = y;
    mask.z = z;
    mask.count = std::accumulate(inside.begin(), inside.end(), qint64(0));
    mask.valid = std::make_shared<opencorr::ValidVoxelMask3D>(inside, x, y, z, kMaskPullIn);
    mask.inside = std::move(inside);
    return mask;
}

MaterialMask findMaterial(const Volume &volume, const VolumeMaterial &material)
{
    MaterialMask none;
    if (!material.isChosen())
        return none;
    const VolumeRecord &r = volume.record();
    Bytes inside(size_t(r.x) * size_t(r.y) * size_t(r.z), 0);
    const auto mark = [&](const Volume &from, const auto &is) {
#pragma omp parallel for
        for (int z = 0; z < r.z; z++)
            for (int y = 0; y < r.y; y++)
                for (int x = 0; x < r.x; x++)
                    inside[(size_t(z) * size_t(r.y) + size_t(y)) * size_t(r.x) + size_t(x)] = is(from.at(x, y, z));
    };
    if (material.rule == VolumeMaterial::Rule::File) {
        const Volume file = Volume::read(material.file.files, &none.trouble);
        if (!file.isValid())
            return none;
        const VolumeRecord &f = file.record();
        if (!material.file.sha256.isEmpty() && f.sha256 != material.file.sha256) {
            none.trouble = QObject::tr("%1, which marks the specimen, is not the file it was when it was chosen.").arg(f.name);
            return none;
        }
        if (f.x != r.x || f.y != r.y || f.z != r.z) {
            none.trouble = QObject::tr("%1 is %2 x %3 x %4 voxels and the first scan %5 x %6 x %7, so it cannot say what in "
                                       "it is the specimen.")
                               .arg(f.name).arg(f.x).arg(f.y).arg(f.z).arg(r.x).arg(r.y).arg(r.z);
            return none;
        }
        none.marks = marksIn(file);
        if (material.mark != 0) {
            mark(file, [is = float(material.mark)](float v) { return v == is; });
        } else {
            mark(file, [](float v) { return v < 0.f || v > 0.f; });
            if (std::find(inside.begin(), inside.end(), uint8_t(0)) == inside.end()) {
                none.trouble = QObject::tr("%1 is 0 nowhere, so it marks everything. Is it the scan itself? What is not the "
                                           "specimen has to be 0 in it.").arg(f.name);
                return none;
            }
        }
    } else {
        mark(volume, [&](float v) { return double(v) >= material.least && double(v) <= material.most; });
        eachPiece(inside, r.x, r.y, r.z, 1, 0, [](const Piece &p, qint64 largest) { return 100 * p.size < largest; });
        // a gap closes from both its sides
        const int reach = (material.pores + 1) / 2;
        closeGaps(inside, r.x, r.y, r.z, reach);
        eachPiece(inside, r.x, r.y, r.z, 0, 1, [](const Piece &p, qint64) { return !p.atSide; });
    }
    MaterialMask mask = materialMask(std::move(inside), r.x, r.y, r.z);
    mask.marks = std::move(none.marks);
    if (mask.count == 0) {
        none.marks = std::move(mask.marks);
        none.trouble = material.rule == VolumeMaterial::Rule::File && material.mark != 0
                           ? QObject::tr("%1 marks nothing with %2.").arg(material.file.name).arg(material.mark)
                       : material.rule == VolumeMaterial::Rule::File
                           ? QObject::tr("%1 marks nothing as the specimen.").arg(material.file.name)
                           : QObject::tr("Nothing in the first scan has gray values from %1 to %2.")
                                 .arg(material.least, 0, 'g', 6).arg(material.most, 0, 'g', 6);
        return none;
    }
    return mask;
}

double suggestedGrayLimit(const Volume &volume)
{
    const VolumeRecord &r = volume.record();
    double from = INFINITY, to = -INFINITY;
#pragma omp parallel for reduction(min : from) reduction(max : to)
    for (int z = 0; z < r.z; z++) {
        for (int y = 0; y < r.y; y++) {
            for (int x = 0; x < r.x; x++) {
                from = std::min(from, double(volume.at(x, y, z)));
                to = std::max(to, double(volume.at(x, y, z)));
            }
        }
    }
    if (!(to > from))
        return from;
    constexpr int kBins = 512;
    // ⚑ A few voxels far brighter than the rest would leave everything in one bin, so the
    // range is that of all but a thousandth of the voxels at either end.
    std::vector<qint64> bins;
    const qint64 all = qint64(r.x) * r.y * r.z;
    for (int round = 0; round < 6; round++) {
        bins.assign(kBins, 0);
        const double scale = kBins / (to - from);
        for (int z = 0; z < r.z; z++)
            for (int y = 0; y < r.y; y++)
                for (int x = 0; x < r.x; x++)
                    bins[size_t(std::clamp(int((double(volume.at(x, y, z)) - from) * scale), 0, kBins - 1))]++;
        qint64 below = 0, above = 0;
        int low = 0, high = kBins - 1;
        while (low < high && 1000 * (below + bins[size_t(low)]) <= all)
            below += bins[size_t(low++)];
        while (high > low && 1000 * (above + bins[size_t(high)]) <= all)
            above += bins[size_t(high--)];
        const double width = (to - from) / kBins;
        if (high - low > kBins / 4)
            break;
        to = from + (high + 1) * width;
        from += low * width;
    }
    double total = 0, count = 0;
    for (int i = 0; i < kBins; i++) {
        total += double(i) * double(bins[size_t(i)]);
        count += double(bins[size_t(i)]);
    }
    double under = 0, sum = 0, best = -1, first = 0, last = 0;
    for (int i = 0; i + 1 < kBins; i++) {
        under += double(bins[size_t(i)]);
        sum += double(i) * double(bins[size_t(i)]);
        if (under == 0 || under == count)
            continue;
        const double apart = sum / under - (total - sum) / (count - under);
        const double between = under * (count - under) * apart * apart;
        if (between > best * (1 + 1e-12)) {
            best = between;
            first = i;
        }
        if (between >= best * (1 - 1e-12))
            last = i;           // empty bins between the two are all as good: take their middle
    }
    return from + (0.5 * (first + last) + 1) * (to - from) / kBins;
}
