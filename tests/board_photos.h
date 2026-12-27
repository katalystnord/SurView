#pragma once

#include <opencv2/calib3d.hpp>
#include <opencv2/imgproc.hpp>

#include <vector>

// A board's own drawing, photographed by a camera whose every number is known:
// lens and all, two samples a pixel each way, blurred, with noise.
namespace board_photos {

inline constexpr double kPxPerMm = 600.0 / 25.4; // of the drawing
inline const cv::Size kPhoto(1224, 1024);
inline constexpr int kFine = 2;                  // samples along each side of a pixel

struct Camera
{
    cv::Mat matrix, lens;
    cv::Mat rays; // where each sample of the picture looks, lens undone

    Camera(double f, double cx, double cy, const std::vector<double> &distortion)
        : matrix(cv::Mat(cv::Matx<double, 3, 3>(f, 0, cx, 0, f, cy, 0, 0, 1))),
          lens(cv::Mat(distortion, true).reshape(1, 1))
    {
        std::vector<cv::Point2f> samples;
        for (int y = 0; y < kPhoto.height * kFine; y++)
            for (int x = 0; x < kPhoto.width * kFine; x++)
                samples.push_back({(x + 0.5f) / kFine - 0.5f, (y + 0.5f) / kFine - 0.5f});
        cv::Mat undone;
        cv::undistortPoints(samples, undone, matrix, lens);
        rays = undone.reshape(2, kPhoto.height * kFine).clone();
    }

    cv::Mat photograph(const cv::Mat &drawing, const cv::Mat &turn, const cv::Mat &shift, int seed) const
    {
        cv::Mat plane(3, 3, CV_64F);
        turn.col(0).copyTo(plane.col(0));
        turn.col(1).copyTo(plane.col(1));
        shift.copyTo(plane.col(2));
        const cv::Matx33d back = cv::Mat(plane.inv());
        cv::Mat where(rays.size(), CV_32FC2);
        for (int y = 0; y < rays.rows; y++) {
            for (int x = 0; x < rays.cols; x++) {
                const cv::Point2f ray = rays.at<cv::Point2f>(y, x);
                const cv::Vec3d mm = back * cv::Vec3d(ray.x, ray.y, 1.0);
                where.at<cv::Point2f>(y, x) = {float(mm[0] / mm[2] * kPxPerMm - 0.5),
                                               float(mm[1] / mm[2] * kPxPerMm - 0.5)};
            }
        }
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
};

} // namespace board_photos
