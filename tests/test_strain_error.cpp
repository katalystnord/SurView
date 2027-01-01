// How far off a fitted strain may be (core/StrainError.h), against strain known exactly.
//
// Stated against found, 2026-12-26: 1.2 to 1.5 times too large, for noise and for replaced
// speckles alike, at either order and radius.
//
// Negative checks, same day. Caught: overlapping subsets taken as separate; second order taken
// for first; the shear forgotten; a point below the correlation floor kept; an unknown error
// taken for none; the farthest column missed; a strain that was not fitted given an error; the
// sides of a voxel, or the step, left out. NOT caught: points along a line let through, which
// ends as not a number and so as unknown.
// Each side of a crack for itself, 2026-12-28: caught when the fit takes both sides (0.057 for
// none). The engine's rule and the drawing's are held to each other pixel by pixel.
// Flattening in scans, 2026-12-28: caught with a voxel's sides, the shear or the overlap of cubes forgotten, a
// quadratic instead of a cubic, or too few points let through.
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/ReferenceUpdate.h"
#include "core/RoiDetect.h"
#include "core/SameGround.h"
#include "core/SequenceRunner.h"
#include "core/StrainError.h"

#include "opencorr.h"
#include "speckle_photos.h"

#include <QTemporaryDir>
#include <QtTest>

#include <opencv2/imgcodecs.hpp>

#include <Eigen/Dense>

using namespace speckle_photos;

namespace {

constexpr double kBand = 25;

cv::Point2d banded(double x, double y)
{
    return {x + 0.02 * kBand * std::atan((x - kWidth / 2.0) / kBand), y};
}

struct Scores { double truth = 0, expected = 0, apart = 0; int n = 0, unknown = 0; };

class TestStrainError : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    CorrelationResult measure(const cv::Mat &before, const cv::Mat &after, int order, double radius, int step = 6,
                              const RegionOfInterest &region = {})
    {
        const QString a = m_dir.filePath(QStringLiteral("a.png")), b = m_dir.filePath(QStringLiteral("b.png"));
        cv::imwrite(a.toStdString(), before);
        cv::imwrite(b.toStdString(), after);
        CorrelationSettings s;
        s.leaveOutChanged = false;   // what it says of a pattern that is not left out
        s.solver = CorrelationSettings::ICGN;
        s.shapeOrder = order;
        s.subsetRadius = 12;
        s.gridStep = step;
        s.maxIterations = 20;
        s.convergence = 0.001;
        s.strainRadius = radius;
        CorrelationRunner runner(s, region, a, b);
        CorrelationResult result;
        connect(&runner, &CorrelationRunner::finished, this, [&](const CorrelationResult &r) { result = r; });
        runner.run();
        return result;
    }

    // The movement is moved()'s: exx 0.004, eyy -0.003, exy (-0.006 + 0.003) / 2.
    static void add(Scores &s, const CorrelationResult &r)
    {
        for (const CorrelationPoint &p : r.points) {
            if (!p.strainFitted)
                continue;
            s.truth += (std::pow(p.exx - 0.004, 2) + std::pow(p.eyy + 0.003, 2)) / 2;
            s.unknown += p.strainError < 0;
            s.expected += double(p.strainError) * p.strainError;
            s.n++;
        }
    }
    static Scores done(Scores s)
    {
        s.truth = std::sqrt(s.truth / s.n);
        s.expected = std::sqrt(s.expected / s.n);
        return s;
    }
    static QByteArray said(const Scores &s)
    {
        return QStringLiteral("%1 strains: %2 off, expected %3").arg(s.n).arg(s.truth).arg(s.expected).toUtf8();
    }

private slots:
    void it_is_the_error_there_is_under_noise_and_where_speckles_were_replaced()
    {
        for (int order : {1, 2}) {
            for (double radius : {15.0, 40.0}) {
                for (double share : {0.0, 0.05}) {
                    Scores s;
                    for (unsigned seed : {3u, 4u}) {
                        const auto speckles = pattern(seed);
                        add(s, measure(drawn(speckles, false, seed), drawn(replaced(speckles, share, seed + 9), true, seed + 50), order, radius));
                    }
                    s = done(s);
                    qInfo() << order << radius << share << said(s).constData();
                    QVERIFY2(s.n > 5000 && s.unknown == 0, said(s));
                    QVERIFY2(s.expected > 0.8 * s.truth && s.expected < 2.0 * s.truth, said(s));
                }
            }
        }
    }

    // Movements that go as the third power of the place: the plane says so much, and in the middle there is none.
    void it_is_told_for_each_of_the_three_strains()
    {
        const SharedPattern shared(12, 1);
        for (int which = 0; which < 3; which++) {
            QVector<StrainSupport> points;
            double fourth = 0, second = 0;
            for (int y = -30; y <= 30; y += 6)
                for (int x = -30; x <= 30; x += 6) {
                    if (std::hypot(x, y) > 31)
                        continue;
                    const double along = which == 0 ? x : y, by = 3e-6 * along * along * along;
                    points.append({QPoint(x, y), double(x), double(y), 1e-8, 4e-8, which == 1 ? 0.0 : by, which == 1 ? by : 0.0});
                    fourth += along * along * along * along;
                    second += along * along;
                }
            const double plane = 3e-6 * fourth / second;
            const StrainBend bend = strainBend(points, shared);
            QVERIFY2(std::abs(bend.lost - (which == 2 ? 0.5 : 1.0) * plane) < 1e-9, qPrintable(QString("%1: %2 of %3").arg(which).arg(bend.lost).arg(plane)));
            QVERIFY(bend.sure > 0 && bend.lost > 3 * bend.sure);
            // as few as a cubic just goes through tell nothing, nor does one whose error is not known
            QCOMPARE(strainBend(points.mid(0, 19), shared).lost, -1.0);
            points[5].varianceY = -1;
            QCOMPARE(strainBend(points, shared).lost, -1.0);
        }
    }

    // The same in a scan whose voxels are not cubes, for each of the six.
    void it_is_told_for_each_of_the_six_strains_in_a_scan()
    {
        const int reach[3] = {3, 4, 3}, step = 8;
        const double side[3] = {1.0, 0.8, 1.25};
        const auto place = [&](int d, int k) { return step * side[d] * (k - reach[d]); };
        for (int along = 0; along < 3; along++)         // of the movement
            for (int by = 0; by < 3; by++) {            // what it changes with
                std::vector<double> errors;
                std::vector<std::array<double, 3>> moved;
                double fourth = 0, second = 0;
                for (int c = 0; c <= 2 * reach[2]; c++)
                    for (int b = 0; b <= 2 * reach[1]; b++)
                        for (int a = 0; a <= 2 * reach[0]; a++) {
                            const double at[3] = {place(0, a), place(1, b), place(2, c)}, x = at[by];
                            const bool used = std::hypot(at[0], at[1], at[2]) < 26;
                            errors.push_back(used ? 0.001 * (1 + along) : -1.0);
                            moved.push_back({7, 7, 7});
                            if (!used)
                                continue;
                            moved.back() = {0, 0, 0};
                            moved.back()[size_t(along)] = 3e-6 * x * x * x / side[along];
                            fourth += x * x * x * x;
                            second += x * x;
                        }
                const double plane = 3e-6 * fourth / second;
                const StrainBend bend = volumeStrainBend(errors, moved, reach, step, side, 9);
                QVERIFY2(std::abs(bend.lost - (along == by ? 1.0 : 0.5) * plane) < 1e-9,
                         qPrintable(QString("%1 %2: %3 of %4").arg(along).arg(by).arg(bend.lost).arg(plane)));
                QVERIFY(bend.sure > 1e-6);
                // cubes with nothing in common are surer together than those that overlap
                QVERIFY(volumeStrainBend(errors, moved, reach, step, side, 2).sure < 0.9 * bend.sure);
                std::vector<double> few(errors.size(), -1.0);
                for (size_t i = 0, kept = 0; i < errors.size(); i++)
                    if (errors[i] >= 0 && kept++ % 5 == 0)
                        few[i] = errors[i];
                const auto left = std::count_if(few.begin(), few.end(), [](double e) { return e >= 0; });
                QVERIFY(left > 20 && left < 40);
                QCOMPARE(volumeStrainBend(few, moved, reach, step, side, 9).lost, -1.0);
            }
    }

    // ⚑ A shear is two halves, and where both are there they add up: a turn that bends is none.
    void both_halves_of_a_shear_that_bends_add_up()
    {
        const int reach[3] = {3, 3, 3}, step = 8;
        const double side[3] = {1, 1, 1};
        for (const auto &[one, other] : {std::pair(0, 1), std::pair(0, 2), std::pair(1, 2)}) {
            double lost[3];
            for (int which = 0; which < 3; which++) {       // one half, both, and the two against each other
                std::vector<double> errors;
                std::vector<std::array<double, 3>> moved;
                for (int c = -3; c <= 3; c++)
                    for (int b = -3; b <= 3; b++)
                        for (int a = -3; a <= 3; a++) {
                            const double at[3] = {8. * a, 8. * b, 8. * c};
                            const bool used = std::hypot(at[0], at[1], at[2]) < 26;
                            errors.push_back(used ? 0.001 : -1.0);
                            moved.push_back({0, 0, 0});
                            moved.back()[size_t(one)] = 3e-6 * std::pow(at[other], 3);
                            moved.back()[size_t(other)] = (which == 0 ? 0 : which == 1 ? 3e-6 : -3e-6) * std::pow(at[one], 3);
                        }
                lost[which] = volumeStrainBend(errors, moved, reach, step, side, 9).lost;
            }
            QVERIFY2(lost[0] > 1e-5 && std::abs(lost[1] / lost[0] - 2) < 1e-6 && lost[2] < 1e-9,
                     qPrintable(QString("%1 %2: %3 %4 %5").arg(one).arg(other).arg(lost[0]).arg(lost[1]).arg(lost[2])));
        }
    }

    // A band of strain 0.02 high and `kBand` px to half of it, against what a plane fitted to the exact movements
    // makes of it. And no more than a few false alarms where strain is the same all over.
    void where_strain_changes_within_the_radius_it_says_how_much_was_lost()
    {
        for (double radius : {25.0, 40.0}) {
            const auto speckles = pattern(5);
            const CorrelationResult r = measure(drawn(speckles, false, 5), drawn(speckles, true, 55, banded), 1, radius);
            int inBand = 0, saidThere = 0, away = 0, saidAway = 0;
            double said = 0, truth = 0;
            for (const CorrelationPoint &p : r.points) {
                if (!p.strainFitted || p.x < radius + 14 || p.x > kWidth - radius - 14 || p.y < radius + 14 || p.y > kHeight - radius - 14)
                    continue;
                const double dx = p.x - kWidth / 2.0;
                if (std::abs(dx) < 5) {
                    double top = 0, bottom = 0;     // the plane's slope, of the movement itself
                    for (int b = -int(radius); b <= radius; b += 6)
                        for (int a = -int(radius / 6) * 6; a <= radius; a += 6)
                            if (std::hypot(a, b) < radius) {
                                top += a * (banded(p.x + a, p.y).x - p.x - a);
                                bottom += a * a;
                            }
                    inBand++;
                    if (p.strainFlattened > 0) {
                        saidThere++;
                        said += p.strainFlattened;
                        truth += 0.02 / (1 + dx * dx / (kBand * kBand)) - top / bottom;
                    }
                } else if (std::abs(dx) > 110) {
                    away++;
                    saidAway += p.strainFlattened > 0;
                }
            }
            qInfo("radius %g: said at %d of %d in the band, %.5f of %.5f; at %d of %d away from it; %s", radius, saidThere, inBand,
                  said / saidThere, truth / saidThere, saidAway, away, qPrintable(flatteningReport(r)));
            QVERIFY(inBand > 30 && saidThere > 0.8 * inBand);
            QVERIFY(said / truth > 0.6 && said / truth < 1.2);
            QVERIFY(away > 100 && saidAway < 0.03 * away);
            QVERIFY(flatteningReport(r).contains("the fit flattened it"));
        }
        const auto speckles = pattern(6);
        const CorrelationResult even = measure(drawn(speckles, false, 6), drawn(speckles, true, 56), 1, 25);
        const Flattening none = flattening(even);
        qInfo("strain alike all over: %d of %d", none.points, none.looked);
        QVERIFY(none.looked > 1000 && none.points < 0.01 * none.looked);
        qInfo("%s", qPrintable(flatteningReport(even)));
        QVERIFY(flatteningReport(even).startsWith("No sign") && even.leastFlatteningSeen > 1e-4);
    }

    // The point of the whole thing: points on the same pattern do not count as separate.
    // The picture torn along y = 180, the lower part moved down by 1.7 px and neither strained.
    void each_side_of_a_crack_has_its_own_strain_and_its_own_error()
    {
        const auto torn = [](double x, double y) { return cv::Point2d(x + 0.4, y < kHeight / 2 ? y - 0.8 : y + 0.9); };
        auto speckles = pattern(5);
        // none across the tear, where a drawn one would lie on both sides
        std::erase_if(speckles, [](const Speckle &one) { return std::abs(one.y - kHeight / 2) < 3 * one.radius; });
        const cv::Mat before = drawn(speckles, false, 1), after = drawn(speckles, true, 2, torn);
        RegionOfInterest cracked;
        cracked.shapes = {{RegionShape::Rectangle, RegionShape::Add, {QPoint(0, 0), QPoint(kWidth - 1, kHeight - 1)}},
                          {RegionShape::Rectangle, RegionShape::Cut, {QPoint(-10, 177), QPoint(kWidth + 10, 183)}}};
        const CorrelationResult r = measure(before, after, 1, 25, 6, cracked);
        double worst = 0, beside = 0, away = 0;
        int nBeside = 0, nAway = 0;
        for (const CorrelationPoint &p : r.points) {
            if (!p.converged || !p.strainFitted)
                continue;
            worst = std::max(worst, double(std::abs(p.eyy)));
            const double from = std::abs(p.y - 180);
            if (from < 8) {
                beside += double(p.strainError);
                nBeside++;
            } else if (from > 60 && from < 100) {
                away += double(p.strainError);
                nAway++;
            }
        }
        QVERIFY(nBeside > 40 && nAway > 40);
        QVERIFY2(worst < 0.005, qPrintable(QString::number(worst)));
        // on half as many points, so it is less sure; taken over both sides it says it is not
        QVERIFY2(beside / nBeside > 1.6 * away / nAway, qPrintable(QStringLiteral("%1 %2").arg(beside / nBeside).arg(away / nAway)));
    }

    // The fit asks the engine, the drawing and the stated error ask core/SameGround.h.
    void the_ground_drawn_is_the_ground_the_fit_uses()
    {
        RegionOfInterest region;
        region.shapes = {{RegionShape::Rectangle, RegionShape::Add, {QPoint(-20, 10), QPoint(90, 140)}},
                         {RegionShape::Ellipse, RegionShape::Add, {QPoint(99, 30), QPoint(170, 90)}},
                         {RegionShape::Polygon, RegionShape::Cut, {QPoint(-30, 40), QPoint(60, 71), QPoint(61, 75), QPoint(-30, 45)}},
                         {RegionShape::Ellipse, RegionShape::Cut, {QPoint(40, 95), QPoint(57, 120)}}};
        const QSize size(150, 130);
        const auto engine = strainGround(region, size);
        const SameGround ours(region, QRect(QPoint(0, 0), size));
        const int reach = 14, side = 2 * reach + 1;
        int whole = 0, parted = 0;
        for (int y = 0; y < size.height(); y += 3)
            for (int x = 0; x < size.width(); x++) {
                if (!engine->isValid(x, y))
                    continue;
                Eigen::MatrixXf theirs;
                engine->fillWeight(x, y, reach, reach, theirs);
                const std::vector<char> mine = ours.around(x, y, reach);
                (mine.empty() ? whole : parted)++;
                for (int b = 0; b < side; b++)
                    for (int a = 0; a < side; a++)
                        if (QRect(QPoint(0, 0), size).contains(x - reach + a, y - reach + b))
                            QCOMPARE(mine.empty() || mine[size_t(b * side + a)], theirs(b, a) == 1.f);
            }
        QVERIFY(whole > 100 && parted > 1000);
        QVERIFY(SameGround().around(5, 5, 3).empty() && !strainGround({}, size));
    }

    void more_points_on_the_same_pattern_do_not_make_it_surer()
    {
        const auto expected = [](int step) {
            QVector<StrainSupport> all;
            for (int y = -24; y <= 24; y += step)
                for (int x = -24; x <= 24; x += step)
                    all.append({QPoint(x, y), double(x), double(y), 1e-4, 1e-4});
            return strainError(all, SharedPattern(16, 1));
        };
        const double coarse = expected(6), fine = expected(2);
        QVERIFY2(fine > 0.85 * coarse && fine < 1.15 * coarse, qPrintable(QStringLiteral("%1 %2").arg(coarse).arg(fine)));
    }

    void apart_from_each_other_it_is_the_ordinary_error_of_a_slope()
    {
        // three by two points, 100 px apart, subsets of 21 px; every sum by hand
        QVector<StrainSupport> all;
        for (int y : {0, 100})
            for (int x : {0, 100, 200})
                all.append({QPoint(x, y), double(x), double(y), 0.01 * 0.01, 0.03 * 0.03});
        // exx: 0.01 / sqrt(4 * 100^2); eyy: 0.03 / sqrt(6 * 50^2)
        const double error = strainError(all, SharedPattern(10, 1));
        QVERIFY(std::abs(error - 0.03 / std::sqrt(15000.0)) < 1e-9);
        all[2].varianceX = -1;
        QCOMPARE(strainError(all, SharedPattern(10, 1)), -1.0);
        QCOMPARE(strainError(all.first(2), SharedPattern(10, 1)), -1.0);
        const StrainSupport p{QPoint(0, 0), 0, 0, 1, 1}, q{QPoint(50, 50), 50, 50, 1, 1}, r{QPoint(90, 90), 90, 90, 1, 1};
        QCOMPARE(strainError({p, q, r}, SharedPattern(10, 1)), -1.0);
        // the shear is the least known where the movement across is
        const QVector<StrainSupport> flat{{QPoint(0, 0), 0, 0, 1, 0}, {QPoint(100, 0), 100, 0, 1, 0},
                                          {QPoint(0, 10), 0, 10, 1, 0}, {QPoint(100, 10), 100, 10, 1, 0}};
        QVERIFY(std::abs(strainError(flat, SharedPattern(2, 1)) - 0.5 / std::sqrt(100.0)) < 1e-9);
    }

    void two_subsets_share_what_they_have_in_common()
    {
        const SharedPattern first(10, 1), second(10, 2);
        QCOMPARE(first(0, 0), 1.0);
        QVERIFY(std::abs(first(7, -3) - 14.0 / 21 * 18 / 21) < 1e-12);
        QCOMPARE(first(21, 0), 0.0);
        QCOMPARE(second(0, 0), 1.0);
        QCOMPARE(second(0, 30), 0.0);
        QVERIFY(second(7, 0) < 0.7 * first(7, 0));
        QCOMPARE(second(4, 9), second(-9, 4));
    }

    void where_the_fit_had_to_leave_a_point_out_or_has_none_it_says_so()
    {
        CorrelationResult r;
        r.strainRequested = true;
        r.gridColumns = r.gridRows = 5;
        r.step = 40;
        for (int i = 0; i < 25; i++) {
            CorrelationPoint p;
            p.gridIndex = i;
            p.x = float(i % 5 * 40);
            p.y = float(i / 5 * 40);
            p.converged = p.strainFitted = true;
            p.zncc = 0.99f;
            p.expectedError = 0.01f;
            p.strainReach = std::hypot(80.f, 80.f);
            r.points.append(p);
        }
        CorrelationResult whole = r;
        stateStrainErrors(whole, 16, 1);
        const float middle = whole.points.at(12).strainError;
        // slopes over five columns of five: 0.01 / sqrt(5 * 2 * (40^2 + 80^2))
        QVERIFY(std::abs(double(middle) - 0.01 / std::sqrt(80000.0)) < 1e-9);
        QVERIFY(whole.points.at(0).strainError > 1.5f * middle);

        // a fit that reached just as far as the second column along the row
        CorrelationResult near = r;
        near.points[12].strainReach = 80.f;
        near.points[11].strainFitted = false;
        near.points[11].strainError = 0.5f;
        stateStrainErrors(near, 16, 1);
        // thirteen points: two at 80 and six at 40 off along x
        QVERIFY(std::abs(double(near.points.at(12).strainError) - 0.01 / std::sqrt(2 * 6400.0 + 6 * 1600.0)) < 1e-9);
        QCOMPARE(near.points.at(11).strainError, -1.f);

        // left out of every fit, by its correlation or because it failed: its error is not asked
        r.points[7].zncc = 0.89f;
        r.points[7].expectedError = 5.f;
        r.points[8].converged = false;
        r.points[8].strainFitted = false;
        r.points[8].expectedError = -1.f;
        stateStrainErrors(r, 16, 1);
        QVERIFY(r.points.at(12).strainError > middle && r.points.at(12).strainError < 1.2f * middle);
        QCOMPARE(r.points.at(8).strainError, -1.f);
        // one that was used and has no error of its own
        r.points[13].expectedError = -1.f;
        stateStrainErrors(r, 16, 1);
        QCOMPARE(r.points.at(12).strainError, -1.f);
        double typical = 0, highest = 0;
        QVERIFY(strainErrorSpread(whole, typical, highest) && typical <= highest && typical >= double(middle));
        r.points[12].strainFitted = false;
        r.points[12].strainError = 0.5f;
        QVERIFY(std::isnan(layoutField(r, FieldChannel::StrainExpectedError).at(12)));
    }

    void over_a_new_reference_it_holds_the_errors_of_every_step()
    {
        const auto speckles = pattern(3);
        const auto still = [](double x, double y) { return cv::Point2d(x, y); };
        QStringList paths;
        for (int i = 0; i < 3; i++) {
            paths << m_dir.filePath(QStringLiteral("s%1.png").arg(i));
            cv::imwrite(paths.last().toStdString(), drawn(speckles, true, unsigned(20 + i), still));
        }
        const auto typical = [&](bool reanchor) {
            CorrelationSettings s;
            s.gridStep = 12;
            s.strainRadius = 40;
            ReferenceUpdatePolicy policy;
            policy.enabled = reanchor;
            policy.percentile = 1.01;     // every frame
            SequenceRunner runner(s, {}, paths.first(), paths.mid(1), policy);
            CorrelationResult last;
            connect(&runner, &SequenceRunner::frameFinished, this, [&](int, const CorrelationResult &r) { last = r; });
            runner.run();
            double middle = -1, highest = 0;
            strainErrorSpread(last, middle, highest);
            return middle;
        };
        const double straight = typical(false), both = typical(true);
        const QByteArray said = QStringLiteral("%1, over two %2").arg(straight).arg(both).toUtf8();
        QVERIFY2(straight > 0 && both > 1.25 * straight && both < 1.6 * straight, said);
    }

    // Sums written out in full, against the ones taken a side at a time.
    void inside_a_specimen_it_is_the_same_sum_in_three_directions()
    {
        const int reach[3] = {2, 1, 2}, step = 5, radius = 6;
        const double side[3] = {1, 1.5, 0.8};
        std::vector<double> errors;
        struct At { Eigen::Vector4d row; int a, b, c; double error; };
        std::vector<At> all;
        std::mt19937 random(4);
        std::uniform_real_distribution<double> any(0.01, 0.05);
        for (int c = -2; c <= 2; c++)
            for (int b = -1; b <= 1; b++)
                for (int a = -2; a <= 2; a++) {
                    const bool used = (a + 2 * b + 3 * c) % 4 != 0;
                    errors.push_back(used ? any(random) : -1.0);
                    if (used)
                        all.push_back({{1, a * 5.0, b * 7.5, c * 4.0}, a, b, c, errors.back()});
                }
        Eigen::Matrix4d normal = Eigen::Matrix4d::Zero();
        for (const At &p : all)
            normal += p.row * p.row.transpose();
        const Eigen::Matrix4d back = normal.inverse();
        double slope[3] = {};
        for (int d = 0; d < 3; d++)
            for (const At &p : all)
                for (const At &q : all) {
                    double share = 1;
                    for (int off : {p.a - q.a, p.b - q.b, p.c - q.c})
                        share *= std::max(0.0, 1 - std::abs(off) * 5.0 / 13);
                    slope[d] += back.row(d + 1).dot(p.row) * back.row(d + 1).dot(q.row) * p.error * q.error * share;
                }
        double most = 0;
        for (int d = 0; d < 3; d++)
            for (int e = 0; e < 3; e++)
                most = std::max(most, d == e ? slope[d] * side[d] * side[d]
                                             : 0.25 * (slope[d] * side[e] * side[e] + slope[e] * side[d] * side[d]));
        const double found = volumeStrainError(errors, reach, step, side, radius);
        QVERIFY2(std::abs(found - std::sqrt(most)) < 1e-12, qPrintable(QStringLiteral("%1 %2").arg(found).arg(std::sqrt(most))));
        const int none[3] = {2, 1, 0};
        QCOMPARE(volumeStrainError(std::vector<double>(15, 0.1), none, step, side, radius), -1.0);
    }
};

} // namespace

QTEST_GUILESS_MAIN(TestStrainError)
#include "test_strain_error.moc"
