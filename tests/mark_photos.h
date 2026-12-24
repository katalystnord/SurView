#pragma once

// Simulated photographs of separate marks: dots, islands of speckle and code markers
// on a plain ground, each with a movement of its own, seen by a camera that may have
// moved. Drawn afresh from where each thing is, never warped from another picture.

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/objdetect/aruco_detector.hpp>

#include <QString>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

struct DrawnMark
{
    enum Kind { Dot, Island, Code, Block } kind = Dot;
    cv::Point2d at;
    double size = 9;        // a dot's radius, half a side otherwise
    cv::Point2d moved{0, 0};
    double turned = 0;      // degrees, about its own middle
    int seed = 1;           // an island's pattern, a code marker's number
    bool light = false;     // a light dot on dark
    bool gone = false;
};

struct MarkScene
{
    int width = 420, height = 320;
    std::vector<DrawnMark> marks;
    cv::Matx33d camera = cv::Matx33d::eye();    // where a place on the bench is seen
    double light = 1.0, falloff = 0.0;          // brightness, and its slope across the picture
    double noise = 1.5;
    unsigned seed = 7;
};

inline cv::Point2d seenAt(const cv::Matx33d &camera, cv::Point2d p)
{
    const cv::Vec3d q = camera * cv::Vec3d(p.x, p.y, 1);
    return {q[0] / q[2], q[1] / q[2]};
}

inline cv::Mat photographOf(const MarkScene &scene)
{
    struct Speckle { double x, y, r; };
    std::vector<std::vector<Speckle>> speckle(scene.marks.size());
    std::vector<cv::Mat> bits(scene.marks.size());
    for (size_t i = 0; i < scene.marks.size(); i++) {
        const DrawnMark &m = scene.marks[i];
        if (m.kind == DrawnMark::Island) {
            std::mt19937 random(unsigned(m.seed) * 977u);
            std::uniform_real_distribution<double> u(-1, 1);
            for (int k = 0; k < int(m.size * m.size / 6); k++)
                speckle[i].push_back({u(random) * m.size, u(random) * m.size, 1.7 + 0.8 * std::abs(u(random))});
        } else if (m.kind == DrawnMark::Code) {
            cv::aruco::generateImageMarker(cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_250), m.seed, 6, bits[i]);
        }
    }
    const auto edge = [](double d) { return 0.5 * (1 - std::erf(d / (0.8 * std::sqrt(2.0)))); };
    cv::Mat out(scene.height, scene.width, CV_8U);
    std::mt19937 random(scene.seed);
    std::normal_distribution<double> noise(0, scene.noise);
    const cv::Matx33d back = scene.camera.inv();
    for (int y = 0; y < scene.height; y++) {
        for (int x = 0; x < scene.width; x++) {
            const cv::Point2d p = seenAt(back, {double(x), double(y)});
            double value = 190;
            for (size_t i = 0; i < scene.marks.size(); i++) {
                const DrawnMark &m = scene.marks[i];
                if (m.gone)
                    continue;
                const cv::Point2d off = p - m.at - m.moved;
                if (std::max(std::abs(off.x), std::abs(off.y)) > 1.6 * m.size + 6)
                    continue;
                const double c = std::cos(m.turned * CV_PI / 180), s = std::sin(m.turned * CV_PI / 180);
                const double X = c * off.x + s * off.y, Y = -s * off.x + c * off.y;
                if (m.kind == DrawnMark::Dot) {
                    value += (m.light ? 50 : -150) * edge(std::hypot(X, Y) - m.size);
                } else if (m.kind == DrawnMark::Block) {
                    value += -150 * edge(X - m.size) * edge(-X - m.size) * edge(Y - m.size) * edge(-Y - m.size);
                } else if (m.kind == DrawnMark::Island) {
                    const double in = edge(std::max(std::abs(X), std::abs(Y)) - m.size);
                    double dark = 0;
                    for (const Speckle &k : speckle[i])
                        dark = std::max(dark, edge(std::hypot(X - k.x, Y - k.y) - k.r));
                    value = value * (1 - in) + in * (215 - 175 * dark);
                } else {
                    // black border and cells, each cell's edges blurred
                    const double cell = 2 * m.size / 6;
                    double ink = 0;
                    for (int j = 0; j < 6; j++)
                        for (int k = 0; k < 6; k++)
                            if (bits[i].at<uchar>(j, k) == 0) {
                                const double x0 = -m.size + k * cell, y0 = -m.size + j * cell;
                                ink += (edge(X - x0 - cell) - edge(X - x0)) * (edge(Y - y0 - cell) - edge(Y - y0));
                            }
                    value += -170 * std::min(1.0, ink);
                }
            }
            value = value * scene.light + scene.falloff * (x - 0.5 * scene.width) + noise(random);
            out.at<uchar>(y, x) = cv::saturate_cast<uchar>(value);
        }
    }
    return out;
}

inline QString saveScene(const MarkScene &scene, const QString &path)
{
    cv::imwrite(path.toStdString(), photographOf(scene));
    return path;
}
