#pragma once

#include "core/MatchError.h"
#include "core/ChangedLight.h"
#include "core/ChangedPattern.h"
#include "core/StereoMatch.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "opencorr.h"

// Finding the points of one reference photograph in others: what two cameras (core/StereoMatch.h)
// and one camera carried around (core/OneCamera.h) have in common. For those two alone; it knows the
// engine.
namespace pattern_search {

inline constexpr int kLeastAround = 6;
inline constexpr double kFeatureMismatch = 2.0; // px; a feature's place is that rough

QString tr(const char *text);

// Something known at a pixel, to be carried to the points around it: 1/z, or how
// far that pixel or the place it shows has moved. 1/z and not z, because across a plane 1/z is exactly
// linear in the picture.
struct Known
{
    opencorr::Point2D at;
    double value[3] = {0.0, 0.0, 0.0};
};

double middle(std::vector<double> values);

// value = c0 + c1 dx + c2 dy about a pixel, from what is known nearest to it. A
// wrong feature match can say anything at all, so each is judged against the
// rest, but never more finely than `least`.
std::optional<Eigen::Vector3d> fitAround(const opencorr::Point2D &at, const std::vector<Known> &known, int which,
                                         const std::vector<int> &near, double least);

// The solver's start, from where the pixels around a point are thought to go.
template <typename Shift> bool predict(opencorr::POI2D &poi, const Shift &shift, double h)
{
    const QPointF o = shift(0, 0), e = shift(h, 0), w = shift(-h, 0), s = shift(0, h), n = shift(0, -h);
    const QPointF se = shift(h, h), nw = shift(-h, -h), ne = shift(h, -h), sw = shift(-h, h);
    const auto fill = [&](double (QPointF::*c)() const, float *p) {
        p[0] = float((o.*c)());
        p[1] = float(((e.*c)() - (w.*c)()) / (2 * h));
        p[2] = float(((s.*c)() - (n.*c)()) / (2 * h));
        p[3] = float(((e.*c)() + (w.*c)() - 2 * (o.*c)()) / (h * h));
        p[4] = float(((se.*c)() + (nw.*c)() - (ne.*c)() - (sw.*c)()) / (4 * h * h));
        p[5] = float(((s.*c)() + (n.*c)() - 2 * (o.*c)()) / (h * h));
    };
    fill(&QPointF::x, poi.deformation.p);
    fill(&QPointF::y, poi.deformation.p + 6);
    return std::all_of(std::begin(poi.deformation.p), std::end(poi.deformation.p),
                       [](float value) { return std::isfinite(value); });
}

// How far a pixel (dx, dy) from the point has gone, by a solved deformation.
QPointF gone(const opencorr::POI2D &poi, double dx, double dy);

// What one photograph shows of the points of the left reference.
struct Sighting
{
    opencorr::POI2D poi{0, 0};
    QString problem;
    bool found = false;
    bool secondPass = false;
};

QPointF seenAt(const opencorr::POI2D &poi);

struct Stopped {};

// Runs the work and turns whatever stops it into words.
QString inWords(const std::function<void()> &work);

// A stretch of the whole, for a step that counts from 0 to 1 itself.
using Step = std::function<void(double)>;
Step part(const std::function<bool(double)> &goOn, double from, double to);

class PatternSearch
{
public:
    // Measures again what `seen` found, without where the pattern changed (core/ChangedPattern.h),
    // and what it gave up for matching too poorly or not settling.
    WithoutChanged leaveOut(opencorr::Image2D &on, opencorr::Image2D &target, std::vector<Sighting> &seen, const ChangedPixels *before);
    // And in the light of that photograph (core/ChangedLight.h): what they were measured on in the end.
    struct Measured
    {
        WithoutChanged rest;
        ChangedLight light;
    };
    Measured again(opencorr::Image2D &target, std::vector<Sighting> &seen, const ChangedPixels *before, bool worn);
    std::vector<opencorr::POI2D> queueOf(const std::vector<Sighting> &seen) const;

    QVector<QPoint> points;         // of the reference photograph
    StereoMatchSettings settings;
    int threads = 1;

    std::unique_ptr<opencorr::Image2D> left;    // the reference; the solver keeps looking at it
    opencorr::SiftFeatures2D leftFeatures;
    std::unique_ptr<opencorr::ICGN2D2> solver;
    std::unique_ptr<opencorr::Uncertainty2D> reliability;
    std::unique_ptr<opencorr::ValidPixelMask2D> mask;

    static std::unique_ptr<opencorr::Image2D> read(const QString &path, QSize size, const QString &otherSize);

    // Finding them costs more than all the solving, so each photograph is
    // searched once and used for every match it takes part in.
    static opencorr::SiftFeatures2D featuresOf(const opencorr::Image2D &image);
    static void matchFeatures(const opencorr::SiftFeatures2D &from, const opencorr::SiftFeatures2D &to,
                              opencorr::SIFT2D &sift);

    // Once `left` is read. The solver has to be given some target from the start.
    void prepareReference(opencorr::Image2D &target);

    using At = std::function<opencorr::Point2D(int)>;
    using Start = std::function<bool(int, const std::vector<int> &, const std::vector<Known> &, opencorr::POI2D &, int)>;
    // Looks for every point not yet found or given up on, in rounds: first from
    // the features, then from the solved neighbors of what failed. Returns how
    // many the later rounds added.
    //   at(i)              where to look among what is known
    //   start(i, near, known, poi, round)   the first guess; false if there is none
    //   learned(i)         what a found point adds to what is known
    //   review()           may take points back
    int inRounds(opencorr::Image2D &target, std::vector<Sighting> &seen, std::vector<Known> known, const At &at,
                 const Start &start, const std::function<Known(int)> &learned, const std::function<void()> &review,
                 int &rounds, const Step &step);

    // The points of the left reference in a later left photograph.
    void inLeft(opencorr::Image2D &now, const opencorr::SiftFeatures2D &features, std::vector<Sighting> &seen, int &rounds,
                const Step &step);

    // Lines the movement jumps across, by the points of `settings.lattice` found in this photograph.
    QVector<CrackLine> cracksIn(opencorr::Image2D &target, const std::vector<Sighting> &seen, const Measured *by = nullptr) const;

    // How sharply each match is fixed (the engine's beta) in the photograph
    // just searched. The noise floor comes with it, and is the reference's.
    std::vector<opencorr::POI2D> judged(opencorr::Image2D &target, const std::vector<Sighting> &seen,
                                         const Measured *by = nullptr);

    // How the parts of each subset disagree about the match in this photograph.
    std::vector<MatchPulls> pullsIn(opencorr::Image2D &target, const std::vector<Sighting> &seen,
                                    const Measured *by = nullptr) const;

    // Of how much of the patch around a point ran out of the camera's range.
    float clipped(QPoint point) const;

    // The strain of the surface, and what it may be off by. `from` is where each point lay on the
    // reference, along the specimen's axes, and `least` the poorest match its movement rests on.
    void strain(StereoFrame &frame, const QVector<SpacePoint> &from, const std::vector<float> &least) const;

private:
    double m_darkest = 0, m_brightest = 0;
};

} // namespace pattern_search
