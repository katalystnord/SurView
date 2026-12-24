#include "core/PhotoLook.h"

#include <QCoreApplication>
#include <QFile>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("PhotoLook", text);
}

} // namespace

QImage photoToLookAt(const QString &path)
{
    const cv::Mat file = cv::imread(QFile::encodeName(path).toStdString(),
                                    cv::IMREAD_GRAYSCALE | cv::IMREAD_ANYDEPTH);
    if (file.empty())
        return QImage();
    cv::Mat values;
    file.convertTo(values, CV_32F);

    std::vector<float> sorted;
    const size_t step = std::max<size_t>(1, values.total() / 100000);
    for (size_t i = 0; i < values.total(); i += step)
        sorted.push_back(values.at<float>(int(i / size_t(values.cols)), int(i % size_t(values.cols))));
    std::sort(sorted.begin(), sorted.end());
    const float low = sorted[sorted.size() / 200];
    const float high = sorted[sorted.size() - 1 - sorted.size() / 200];
    const double scale = high > low ? 255.0 / double(high - low) : 1.0;

    QImage picture(values.cols, values.rows, QImage::Format_Grayscale8);
    cv::Mat out(picture.height(), picture.width(), CV_8U, picture.bits(), size_t(picture.bytesPerLine()));
    values.convertTo(out, CV_8U, scale, -double(low) * scale);
    return picture;
}

void cameraMove(const SessionAlignmentRecord &alignment, double homography[9])
{
    if (alignment.perspective) {
        std::copy(alignment.homography, alignment.homography + 9, homography);
        return;
    }
    const double angle = alignment.angleDegrees * M_PI / 180.0;
    const double c = alignment.scale * std::cos(angle), s = alignment.scale * std::sin(angle);
    const double move[9] = {c, -s, alignment.shiftX, s, c, alignment.shiftY, 0, 0, 1};
    std::copy(move, move + 9, homography);
}

QImage laidOverReference(const QImage &target, const SessionAlignmentRecord &alignment,
                         const QSize &reference)
{
    if (target.isNull() || reference.isEmpty())
        return QImage();
    const QImage gray = target.convertToFormat(QImage::Format_Grayscale8);
    const cv::Mat from(gray.height(), gray.width(), CV_8U, const_cast<uchar *>(gray.constBits()),
                       size_t(gray.bytesPerLine()));
    double h[9];
    cameraMove(alignment, h);
    const cv::Mat move(3, 3, CV_64F, h);
    const cv::Size size(reference.width(), reference.height());
    cv::Mat seen, reached;
    cv::warpPerspective(from, seen, move, size, cv::INTER_LINEAR | cv::WARP_INVERSE_MAP,
                        cv::BORDER_REPLICATE);
    cv::warpPerspective(cv::Mat(from.size(), CV_8U, cv::Scalar(255)), reached, move, size,
                        cv::INTER_NEAREST | cv::WARP_INVERSE_MAP, cv::BORDER_CONSTANT, cv::Scalar(0));

    QImage out(reference, QImage::Format_ARGB32);
    for (int y = 0; y < size.height; y++) {
        auto *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < size.width; x++) {
            const int v = seen.at<uchar>(y, x);
            line[x] = reached.at<uchar>(y, x) ? qRgb(v, v, v) : qRgba(0, 0, 0, 0);
        }
    }
    return out;
}

QString laidOverNote(const SessionAlignmentRecord &alignment)
{
    if (!alignment.isAligned())
        return tr("Both photographs as they were taken, by the same camera. Each is "
                  "brightened to fill the range from black to white.");
    return tr("For looking only. The target is redrawn as the reference camera would have "
              "seen it, by the camera move the run found, and each photograph is brightened "
              "to fill the range from black to white. The measurement used the target as it "
              "was taken. What stays still between the two is lined up; what jumps has "
              "moved or changed.");
}
