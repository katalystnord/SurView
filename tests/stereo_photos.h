#pragma once

#include "core/StereoCalibration.h"

#include <opencv2/calib3d.hpp>
#include <opencv2/imgproc.hpp>

#include <cmath>
#include <random>

// A speckled surface of known shape, photographed by two cameras of known
// numbers. Every sample of a picture follows its own ray to the surface, so the
// answer is exact and no picture is made from another.
namespace stereo_photos {

inline const cv::Size kPhoto(800, 640);
inline constexpr double kPxPerMm = 24.0;     // of the pattern

struct Surface
{
    // Flat, or a cylinder of this radius standing upright, its nearest line at
    // `middle`; both turned by `tilt` radians about the vertical.
    double radius = 0.0;
    double tilt = 0.0;
    cv::Vec3d middle{0, 0, 420};
    // How much longer it has become along the picture, and upright.
    double stretchX = 0.0, stretchY = 0.0;
    // Torn across at height 0, the part beyond it moved on by this, mm.
    double torn = 0.0;
    // Stretched most at height 0, by `band`, and half that `kBandHalf` mm from it.
    double band = 0.0;
    static constexpr double kBandHalf = 4.3;

    // Where a place on the pattern is now.
    cv::Vec3d where(const cv::Point2d &on) const
    {
        const cv::Vec3d across(std::cos(tilt), 0, -std::sin(tilt)), out(std::sin(tilt), 0, std::cos(tilt));
        const double s = on.x * (1 + stretchX), t = on.y * (1 + stretchY) + band * kBandHalf * std::atan(on.y / kBandHalf) + (on.y > 0 ? torn : 0);
        const cv::Vec3d up = middle + cv::Vec3d(0, t, 0);
        if (radius <= 0)
            return up + s * across;
        return up + radius * std::sin(s / radius) * across + radius * (1 - std::cos(s / radius)) * out;
    }

    // Where a ray from `from` along `along` meets it, and there on the pattern.
    bool hit(const cv::Vec3d &from, const cv::Vec3d &along, cv::Vec3d &at, cv::Point2d &on) const
    {
        const cv::Vec3d across(std::cos(tilt), 0, -std::sin(tilt)), out(std::sin(tilt), 0, std::cos(tilt));
        const cv::Vec3d f = from - middle;
        double t;
        if (radius <= 0) {
            t = -f.dot(out) / along.dot(out);
        } else {
            const cv::Vec3d g = f - radius * out;       // from the cylinder's axis
            const double a = along[0] * along[0] + along[2] * along[2], b = along[0] * g[0] + along[2] * g[2];
            const double c = g[0] * g[0] + g[2] * g[2] - radius * radius, under = b * b - a * c;
            if (under < 0)
                return false;
            t = (-b - std::sqrt(under)) / a;            // the near side
        }
        if (!(t > 0))
            return false;
        at = from + t * along;
        const cv::Vec3d r = at - middle;
        on = {radius <= 0 ? r.dot(across) : radius * std::atan2(r.dot(across), radius - r.dot(out)), r[1]};
        if (on.y > 0 && on.y < torn)
            return false;
        if (on.y > 0)
            on.y -= torn;
        on.x /= 1 + stretchX;
        double was = on.y / (1 + stretchY);
        for (int k = 0; band != 0 && k < 8; k++)
            was -= (was * (1 + stretchY) + band * kBandHalf * std::atan(was / kBandHalf) - on.y)
                   / (1 + stretchY + band / (1 + was * was / (kBandHalf * kBandHalf)));
        on.y = was;
        return true;
    }
};

inline StereoCalibration cameras()
{
    StereoCalibration c;
    c.error = 0.01;
    c.leftSize = c.rightSize = QSize(kPhoto.width, kPhoto.height);
    c.left = {2400, 2405, 408.3, 315.1, -0.12, 0.08, 0.0004, -0.0003, 0.0};
    c.right = {2430, 2428, 397.7, 325.4, -0.10, 0.05, -0.0002, 0.0005, 0.0};
    const double turn[3] = {0.004, 0.29, -0.006}, shift[3] = {-118.0, 1.5, 14.0};
    std::copy_n(turn, 3, c.turn);
    std::copy_n(shift, 3, c.shift);
    return c;
}

// The cameras of the pictures the engine's authors publish, GT4 in examples/3d_dic.
inline StereoCalibration published()
{
    StereoCalibration c;
    c.error = 0.01;
    c.left = {6673.315918, 6669.302734, 872.15778, 579.95532, 0.032258954, -1.01141417, 0, 0, 29.78838921};
    c.right = {6607.618164, 6602.857422, 917.9733887, 531.6352539, 0.064598486, -4.531373978, 0, 0, 29.78838921};
    const double turn[3] = {0.00307711, -0.33278773, 0.00524556}, shift[3] = {122.24886, 1.8488892, 17.624638};
    std::copy_n(turn, 3, c.turn);
    std::copy_n(shift, 3, c.shift);
    return c;
}

// Dots at random places, dark on light; `worn` of them lost since, and as many others there.
inline cv::Mat pattern(int seed = 11, double worn = 0.0)
{
    const int side = int(170 * kPxPerMm);
    cv::Mat drawing(side, side, CV_8U, cv::Scalar(225));
    std::mt19937 any(seed);
    std::uniform_real_distribution<double> place(0, side), size(0.28, 0.5);
    std::mt19937 other(1000 + seed);
    for (int i = 0; i < 17000; i++) {
        // drawn in this order, so the pattern stays the one the cases were measured on
        const int radius = int(size(any) * kPxPerMm * 16), y = int(place(any) * 16), x = int(place(any) * 16);
        cv::Point at(x, y);
        if (std::uniform_real_distribution<double>(0, 1)(other) < worn)
            at = cv::Point(int(place(other) * 16), int(place(other) * 16));
        cv::circle(drawing, at, radius, cv::Scalar(30), cv::FILLED, cv::LINE_AA, 4);
    }
    return drawing;
}

struct Rig
{
    StereoCalibration c = cameras();
    cv::Mat rays[2];
    cv::Matx33d turn[2] = {cv::Matx33d::eye(), {}};
    cv::Vec3d shift[2] = {{0, 0, 0}, {}};

    Rig()
    {
        cv::Rodrigues(cv::Vec3d(c.turn[0], c.turn[1], c.turn[2]), turn[1]);
        shift[1] = {c.shift[0], c.shift[1], c.shift[2]};
        for (int k = 0; k < 2; k++) {
            std::vector<cv::Point2d> samples;
            for (int y = 0; y < kPhoto.height * 2; y++)
                for (int x = 0; x < kPhoto.width * 2; x++)
                    samples.push_back({(x + 0.5) / 2 - 0.5, (y + 0.5) / 2 - 0.5});
            rays[k] = undone(k, samples).reshape(2, kPhoto.height * 2).clone();
        }
    }

    cv::Mat undone(int k, const std::vector<cv::Point2d> &pixels) const
    {
        const CameraNumbers &n = k == 0 ? c.left : c.right;
        const cv::Matx33d m(n.fx, 0, n.cx, 0, n.fy, n.cy, 0, 0, 1);
        const cv::Vec<double, 5> lens(n.k1, n.k2, n.p1, n.p2, n.k3);
        cv::Mat out;
        cv::undistortPoints(pixels, out, m, lens, cv::noArray(), cv::noArray(),
                            cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 50, 1e-12));
        return out;
    }

    bool follow(int k, const cv::Vec2d &ray, const Surface &surface, cv::Vec3d &at, cv::Point2d &on) const
    {
        const cv::Matx33d back = turn[k].t();
        return surface.hit(-(back * shift[k]), back * cv::Vec3d(ray[0], ray[1], 1), at, on);
    }

    cv::Mat photograph(int k, const Surface &surface, const cv::Mat &drawing, int seed) const
    {
        cv::Mat where(rays[k].size(), CV_32FC2);
        cv::parallel_for_(cv::Range(0, where.rows), [&](const cv::Range &rows) {
            for (int y = rows.start; y < rows.end; y++)
                for (int x = 0; x < where.cols; x++) {
                    cv::Vec3d at;
                    cv::Point2d on(-1e6, -1e6);
                    follow(k, rays[k].at<cv::Vec2d>(y, x), surface, at, on);
                    where.at<cv::Point2f>(y, x) = {float(on.x * kPxPerMm + drawing.cols / 2.0 - 0.5),
                                                   float(on.y * kPxPerMm + drawing.rows / 2.0 - 0.5)};
                }
        });
        cv::Mat fine, photo;
        cv::remap(drawing, fine, where, cv::noArray(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, 90);
        fine.convertTo(fine, CV_32F, 170.0 / 255.0, 35.0);
        cv::resize(fine, photo, kPhoto, 0, 0, cv::INTER_AREA);
        cv::GaussianBlur(photo, photo, cv::Size(), 0.7);
        cv::Mat noise(photo.size(), CV_32F);
        cv::RNG random(seed);
        random.fill(noise, cv::RNG::NORMAL, 0.0, 1.5);
        photo += noise;
        photo.convertTo(photo, CV_8U);
        return photo;
    }

    // Where what is at a pixel of the left picture of `before` is in `after`.
    bool moved(QPoint pixel, const Surface &before, const Surface &after, cv::Vec3d &from, cv::Vec3d &to) const
    {
        cv::Point2d on;
        if (!follow(0, undone(0, {{double(pixel.x()), double(pixel.y())}}).at<cv::Vec2d>(0), before, from, on))
            return false;
        to = after.where(on);
        return true;
    }

    // What is truly at a pixel of the left picture.
    bool truth(QPoint pixel, const Surface &surface, cv::Vec3d &at) const
    {
        cv::Point2d on;
        return follow(0, undone(0, {{double(pixel.x()), double(pixel.y())}}).at<cv::Vec2d>(0), surface, at, on);
    }
};

} // namespace stereo_photos
