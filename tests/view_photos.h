#pragma once

#include "core/CalibrationBoard.h"
#include "stereo_photos.h"

#include <opencv2/objdetect/aruco_detector.hpp>

// One camera carried around a specimen with a calibration board beside it. As in stereo_photos.h
// every sample of a picture follows its own ray, so the answer is exact.
namespace view_photos {

inline const cv::Size kPhoto(1100, 800);
inline const cv::Matx33d kCamera(2400, 0, 561, 0, 2406, 392, 0, 0, 1);
inline const cv::Vec4d kLens(-0.11, 0.09, 0.0005, -0.0004);
inline constexpr double kDotPxPerMm = 20.0;

inline CalibrationBoard board()
{
    CalibrationBoard b;
    b.id = "test";
    b.columns = 9;
    b.rows = 7;
    b.spacing = 8.0;
    b.dotDiameter = 4.8;
    b.ringHole = 2.0;
    b.originRing = {2, 1};
    b.xRing = {6, 1};
    b.yRing = {2, 5};
    b.checkLengthX = 64;
    b.checkLengthY = 48;
    return b;
}

inline cv::Mat boardDrawing()
{
    const CalibrationBoard b = board();
    const auto px = [](double mm) { return int(std::lround(mm * kDotPxPerMm)); };
    cv::Mat drawing(px((b.rows + 1) * b.spacing), px((b.columns + 1) * b.spacing), CV_8U, cv::Scalar(235));
    for (int r = 0; r < b.rows; r++)
        for (int c = 0; c < b.columns; c++) {
            // px((c + 1) * spacing) is a corner between pixels, which circle() gets in sixteenths
            const cv::Point at(px((c + 1) * b.spacing) * 16 - 8, px((r + 1) * b.spacing) * 16 - 8);
            cv::circle(drawing, at, px(b.dotDiameter / 2) * 16, cv::Scalar(20), cv::FILLED, cv::LINE_AA, 4);
            const QPoint here(c, r);
            if (here == b.originRing || here == b.xRing || here == b.yRing)
                cv::circle(drawing, at, px(b.ringHole / 2) * 16, cv::Scalar(235), cv::FILLED, cv::LINE_AA, 4);
        }
    return drawing;
}

// Where the camera stands: a point p of the scene is at turn * p + shift of its own frame.
struct Place
{
    cv::Matx33d turn = cv::Matx33d::eye();
    cv::Vec3d shift;
};

// `side` and `up` in degrees around the scene's middle.
inline Place place(double side, double up, double away = 430, const cv::Vec3d &middle = {8, 0, 430})
{
    const double a = side * CV_PI / 180, b = up * CV_PI / 180;
    const cv::Vec3d stood = middle + away * cv::Vec3d(std::sin(a) * std::cos(b), std::sin(b), -std::cos(a) * std::cos(b));
    const cv::Vec3d z = cv::normalize(middle - stood), x = cv::normalize(cv::Vec3d(0, 1, 0).cross(z)), y = z.cross(x);
    Place p;
    p.turn = cv::Matx33d(x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]);
    p.shift = -(p.turn * stood);
    return p;
}

// A code marker with its white border, on what the board stands on. Not carried along with the board.
struct Marker
{
    int number = 1;
    cv::Vec3d at;               // its middle
    cv::Vec3d turn;
    double side = 12.0;         // mm, the black square's
};

struct Scene
{
    stereo_photos::Surface specimen;
    std::vector<Marker> markers;
    // Of the board: a place on it is at boardTurn * place + boardAt.
    cv::Matx33d boardTurn;
    cv::Vec3d boardAt{14, -26, 432};
    // mm. Where given, a whole column this high to either side, seen from all round: what is nearer hides what is
    // behind it, and the back of the board and of a marker shows nothing.
    double halfHeight = 0.0;

    // Half as wide as the specimen is, around its near side, mm.
    bool onSpecimen(const cv::Point2d &on) const
    {
        return halfHeight > 0 ? std::fabs(on.y) < halfHeight : std::fabs(on.x) < 36 && std::fabs(on.y) < 62;
    }

    Scene()
    {
        specimen.radius = 45;
        specimen.middle = {-36, 0, 415};
        cv::Rodrigues(cv::Vec3d(0.06, -0.10, 0.03), boardTurn);
    }
};

struct Studio
{
    cv::Mat pattern = stereo_photos::pattern(), dots = boardDrawing(), rays;

    Studio()
    {
        std::vector<cv::Point2d> samples;
        for (int y = 0; y < kPhoto.height * 2; y++)
            for (int x = 0; x < kPhoto.width * 2; x++)
                samples.push_back({(x + 0.5) / 2 - 0.5, (y + 0.5) / 2 - 0.5});
        rays = undone(samples).reshape(2, kPhoto.height * 2).clone();
    }

    static cv::Mat undone(const std::vector<cv::Point2d> &pixels)
    {
        cv::Mat out;
        cv::undistortPoints(pixels, out, kCamera, kLens, cv::noArray(), cv::noArray(),
                            cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 50, 1e-12));
        return out;
    }

    cv::Mat photograph(const Scene &scene, const Place &from, int seed, double noise = 1.5) const
    {
        cv::Mat specimenAt(rays.size(), CV_32FC2), boardAt(rays.size(), CV_32FC2);
        const cv::Matx33d back = from.turn.t(), toBoard = scene.boardTurn.t();
        const cv::Vec3d stood = -(back * from.shift), stoodB = toBoard * (stood - scene.boardAt);
        const double spacing = board().spacing;
        const bool round = scene.halfHeight > 0;
        cv::Mat deep(rays.size(), CV_32F, cv::Scalar(1e9));     // along the ray, to what is nearest
        cv::parallel_for_(cv::Range(0, rays.rows), [&](const cv::Range &rows) {
            for (int y = rows.start; y < rows.end; y++)
                for (int x = 0; x < rays.cols; x++) {
                    const cv::Vec2d ray = rays.at<cv::Vec2d>(y, x);
                    const cv::Vec3d along = back * cv::Vec3d(ray[0], ray[1], 1);
                    cv::Vec3d at;
                    cv::Point2d on;
                    cv::Point2f p(-1e6f, -1e6f), b(-1e6f, -1e6f);
                    if (scene.specimen.hit(stood, along, at, on) && scene.onSpecimen(on)) {
                        p = {float(on.x * stereo_photos::kPxPerMm + pattern.cols / 2.0 - 0.5),
                             float(on.y * stereo_photos::kPxPerMm + pattern.rows / 2.0 - 0.5)};
                        deep.at<float>(y, x) = float((at - stood).dot(along) / along.dot(along));
                    }
                    const cv::Vec3d alongB = toBoard * along;
                    const cv::Vec3d there = stoodB - stoodB[2] / alongB[2] * alongB;
                    b = {float((there[0] + spacing) * kDotPxPerMm - 0.5), float((there[1] + spacing) * kDotPxPerMm - 0.5)};
                    if (round && stoodB[2] > 0)
                        b = {-1e6f, -1e6f};
                    specimenAt.at<cv::Point2f>(y, x) = p;
                    boardAt.at<cv::Point2f>(y, x) = b;
                }
        });
        cv::Mat fine, under, photo;
        cv::remap(dots, under, boardAt, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, 90);
        cv::remap(pattern, fine, specimenAt, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, 0);
        for (const Marker &m : scene.markers) {
            cv::Mat bits, drawing(400, 400, CV_8U, cv::Scalar(235)), on;
            cv::aruco::generateImageMarker(cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_250), m.number, 6, bits);
            cv::resize(bits, bits, cv::Size(300, 300), 0, 0, cv::INTER_NEAREST);
            cv::max(bits, 20, bits);
            cv::min(bits, 235, bits);
            bits.copyTo(drawing(cv::Rect(50, 50, 300, 300)));
            cv::Matx33d turn;
            cv::Rodrigues(m.turn, turn);
            const cv::Matx33d toMarker = turn.t();
            const cv::Vec3d stoodM = toMarker * (stood - m.at);
            const double px = 300 / m.side;
            if (round && stoodM[2] > 0)
                continue;
            cv::Mat where(rays.size(), CV_32FC2);
            cv::parallel_for_(cv::Range(0, rays.rows), [&](const cv::Range &rows) {
                for (int y = rows.start; y < rows.end; y++)
                    for (int x = 0; x < rays.cols; x++) {
                        const cv::Vec2d ray = rays.at<cv::Vec2d>(y, x);
                        const cv::Vec3d along = toMarker * (back * cv::Vec3d(ray[0], ray[1], 1));
                        const cv::Vec3d there = stoodM - stoodM[2] / along[2] * along;
                        where.at<cv::Point2f>(y, x) = {float(there[0] * px + 199.5), float(there[1] * px + 199.5)};
                        const double far = -stoodM[2] / along[2];
                        if (round && (far <= 0 || far > deep.at<float>(y, x)))
                            where.at<cv::Point2f>(y, x) = {-1e6f, -1e6f};
                    }
            });
            cv::remap(drawing, on, where, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, 0);
            on.copyTo(under, on > 0);
            if (round)
                fine.setTo(0, on > 0);
        }
        under.copyTo(fine, fine == 0);
        fine.convertTo(fine, CV_32F, 170.0 / 255.0, 35.0);
        cv::resize(fine, photo, kPhoto, 0, 0, cv::INTER_AREA);
        cv::GaussianBlur(photo, photo, cv::Size(), 0.7);
        cv::Mat grain(photo.size(), CV_32F);
        cv::RNG random(uint64_t(seed) + 1);
        random.fill(grain, cv::RNG::NORMAL, 0.0, noise);
        photo += grain;
        photo.convertTo(photo, CV_8U);
        return photo;
    }

    // Where what is at a pixel of a photograph of `before` is, and is in `after`, both in the frame
    // of the camera that took it.
    bool moved(QPoint pixel, const Place &from, const Scene &before, const Scene &after, cv::Vec3d &was, cv::Vec3d &is) const
    {
        const cv::Vec2d ray = undone({{double(pixel.x()), double(pixel.y())}}).at<cv::Vec2d>(0);
        const cv::Matx33d back = from.turn.t();
        cv::Point2d on;
        cv::Vec3d at;
        if (!before.specimen.hit(-(back * from.shift), back * cv::Vec3d(ray[0], ray[1], 1), at, on) || !before.onSpecimen(on))
            return false;
        // Against the board, which is what everything is measured against.
        const cv::Vec3d now = after.specimen.where(on);
        const cv::Vec3d onBoard = after.boardTurn.t() * (now - after.boardAt);
        was = from.turn * at + from.shift;
        is = from.turn * (before.boardTurn * onBoard + before.boardAt) + from.shift;
        return true;
    }
};

} // namespace view_photos
