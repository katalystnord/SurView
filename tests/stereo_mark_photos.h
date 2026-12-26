#pragma once

// Separate marks photographed by two cameras: a specimen with marks on it before a
// bench with marks of its own, each a surface of known place (stereo_photos.h), so
// where every mark truly is follows from where it was drawn.

#include "stereo_photos.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/objdetect/aruco_detector.hpp>

#include <QString>

#include <random>
#include <vector>

struct StereoMarkScene
{
    struct Drawn
    {
        enum Kind { Dot, Island, Code } kind = Dot;
        cv::Point2d on;         // mm, on its surface
        double size = 1.6;      // mm, a dot's radius, half a side otherwise
        int number = 1;         // a code marker's, or an island's pattern
        cv::Point2d moved{0, 0};    // mm, of its own
        bool goneLeft = false, goneRight = false;
    };

    stereo_photos::Surface specimen, bench;
    std::vector<Drawn> onSpecimen, onBench;
    cv::Size2d half{34, 60};    // mm, of the specimen
    int seed = 5;

    StereoMarkScene()
    {
        specimen.tilt = 0.12;
        specimen.middle = {0, 0, 415};
        bench.middle = {0, 0, 432};
    }

    // Both cameras moved together: everything in front of them moves the other way.
    void moveCameras(double turn, cv::Vec3d by)
    {
        for (stereo_photos::Surface *s : {&specimen, &bench}) {
            const cv::Vec3d m = s->middle;
            s->middle = cv::Vec3d(std::cos(turn) * m[0] + std::sin(turn) * m[2], m[1], -std::sin(turn) * m[0] + std::cos(turn) * m[2]) + by;
            s->tilt += turn;
        }
    }

    static cv::Mat drawing(const std::vector<Drawn> &marks, int camera)
    {
        const double k = stereo_photos::kPxPerMm;
        const int side = int(170 * k);
        cv::Mat sheet(side, side, CV_8U, cv::Scalar(225));
        for (const Drawn &m : marks) {
            if (camera == 0 ? m.goneLeft : m.goneRight)
                continue;
            const cv::Point2d at = (m.on + m.moved) * k + cv::Point2d(side / 2.0 - 0.5, side / 2.0 - 0.5);
            const auto disc = [&](cv::Point2d p, double r) {
                cv::circle(sheet, cv::Point(int(std::lround(p.x * 16)), int(std::lround(p.y * 16))), int(std::lround(r * 16)), cv::Scalar(30),
                           cv::FILLED, cv::LINE_AA, 4);
            };
            if (m.kind == Drawn::Dot) {
                disc(at, m.size * k);
            } else if (m.kind == Drawn::Island) {
                std::mt19937 any{unsigned(m.number)};
                std::uniform_real_distribution<double> u(-1, 1);
                for (int i = 0; i < int(9 * m.size * m.size); i++) {
                    const double x = u(any), y = u(any), r = 0.18 + 0.12 * std::abs(u(any));
                    disc(at + cv::Point2d(x, y) * m.size * k, r * k);
                }
            } else {
                cv::Mat bits, large;
                cv::aruco::generateImageMarker(cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_250), m.number, 6, bits);
                const int s = int(2 * m.size * k);
                cv::resize(bits, large, {s, s}, 0, 0, cv::INTER_NEAREST);
                large.setTo(30, large < 100);
                large.setTo(225, large > 100);
                // its middle lies on m.on to half a sheet pixel, 0.02 mm
                large.copyTo(sheet(cv::Rect(int(std::lround(at.x - s / 2.0 + 0.5)), int(std::lround(at.y - s / 2.0 + 0.5)), s, s)));
            }
        }
        // Each photograph samples it more coarsely than it is drawn: a hard edge would land on
        // steps of a quarter of a pixel, and a marker's corners with it.
        cv::GaussianBlur(sheet, sheet, {}, 1.5);
        return sheet;
    }

    // Written as <stem>_l.png and <stem>_r.png.
    void photograph(const stereo_photos::Rig &rig, const QString &stem) const
    {
        const double k = stereo_photos::kPxPerMm;
        cv::Mat stencil(int(170 * k), int(170 * k), CV_8U, cv::Scalar(0));
        cv::rectangle(stencil, cv::Rect(int((85 - half.width) * k), int((85 - half.height) * k), int(2 * half.width * k), int(2 * half.height * k)),
                      255, cv::FILLED);
        for (int camera = 0; camera < 2; camera++) {
            cv::Mat photo = rig.photograph(camera, bench, drawing(onBench, camera), seed * 10 + camera);
            const cv::Mat front = rig.photograph(camera, specimen, drawing(onSpecimen, camera), seed * 10 + 5 + camera);
            const cv::Mat where = rig.photograph(camera, specimen, stencil, 1);
            front.copyTo(photo, where > 150);
            cv::imwrite((stem + (camera == 0 ? "_l.png" : "_r.png")).toStdString(), photo);
        }
    }
};
