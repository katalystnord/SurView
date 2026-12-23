#pragma once

#include "core/StereoCalibration.h"

#include <opencv2/calib3d.hpp>

#include <random>

// Photographs of a board as their dots alone, calculated from two cameras whose
// every number is known, so a case about the calculation needs no pictures.
// That the dots are found in real drawings is test_calibration_board's subject.
namespace stereo_dots {

struct How
{
    int photos = 10;
    double tilt = 35.0;        // degrees, the most either way
    double noise = 0.02;       // px
    int moved = -1;            // the board shifted 0.3 mm between the two cameras
    double stretchX = 1.0;     // of the board as it came out of the printer
};

inline const cv::Matx33d kLeft(2400, 0, 618.3, 0, 2395, 505.1, 0, 0, 1);
inline const cv::Matx33d kRight(2430, 0, 607.7, 0, 2433, 520.4, 0, 0, 1);
inline const cv::Vec<double, 5> kLeftLens(-0.12, 0.08, 0.0004, -0.0003, 0.0);
inline const cv::Vec<double, 5> kRightLens(-0.10, 0.05, -0.0002, 0.0005, 0.0);
inline const cv::Vec3d kTurn(0.004, 0.29, -0.006);
inline const cv::Vec3d kShift(-118.0, 1.5, 14.0);
inline const QSize kSize(1224, 1024);

inline QVector<StereoPhoto> of(const CalibrationBoard &board, const How &how)
{
    std::mt19937 random(5);
    std::uniform_real_distribution<double> any(-1.0, 1.0);
    std::normal_distribution<double> off(0.0, how.noise);
    cv::Matx33d between;
    cv::Rodrigues(kTurn, between);
    QVector<StereoPhoto> photos;
    for (int p = 0; p < how.photos; p++) {
        const double most = how.tilt * CV_PI / 180.0 / std::sqrt(2.0);
        const cv::Vec3d turn(most * any(random), most * any(random), 0.3 * any(random));
        const cv::Vec3d place(25 * any(random), 20 * any(random), 400 + 40 * any(random));
        cv::Matx33d turned;
        cv::Rodrigues(turn, turned);
        StereoPhoto photo;
        photo.left = QStringLiteral("l%1.png").arg(p + 1);
        photo.right = QStringLiteral("r%1.png").arg(p + 1);
        std::vector<cv::Point3d> dots;
        for (int i = 0; i < board.columns * board.rows; i++) {
            photo.dots << i;
            dots.emplace_back(i % board.columns * board.spacing * how.stretchX,
                              i / board.columns * board.spacing, 0.0);
        }
        const cv::Vec3d shift = place - turned * cv::Vec3d(55, 40, 0);
        const cv::Vec3d later = shift + (p == how.moved ? cv::Vec3d(0.1, 0.3, 0.0) : cv::Vec3d());
        cv::Vec3d turnRight;
        cv::Rodrigues(between * turned, turnRight);
        std::vector<cv::Point2d> l, r;
        cv::projectPoints(dots, turn, shift, kLeft, kLeftLens, l);
        cv::projectPoints(dots, turnRight, between * later + kShift, kRight, kRightLens, r);
        for (size_t i = 0; i < l.size(); i++) {
            photo.leftDots << QPointF(l[i].x + off(random), l[i].y + off(random));
            photo.rightDots << QPointF(r[i].x + off(random), r[i].y + off(random));
        }
        photos << photo;
    }
    return photos;
}

} // namespace stereo_dots
