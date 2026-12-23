#include "core/StereoCalibration.h"

#include "opencorr.h"

#include <QCryptographicHash>
#include <QFile>
#include <QObject>

#include <algorithm>
#include <cmath>

namespace {

QString sha256Of(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

CameraNumbers numbersOf(const opencorr::CameraIntrinsics &from)
{
    CameraNumbers c;
    c.fx = from.fx;
    c.fy = from.fy;
    c.cx = from.cx;
    c.cy = from.cy;
    c.k1 = from.k1;
    c.k2 = from.k2;
    c.p1 = from.p1;
    c.p2 = from.p2;
    c.k3 = from.k3;
    return c;
}

double middle(QVector<double> values)
{
    std::sort(values.begin(), values.end());
    return values.isEmpty() ? 0.0 : values.at(values.size() / 2);
}

} // namespace

double StereoCalibration::distance() const
{
    return std::sqrt(shift[0] * shift[0] + shift[1] * shift[1] + shift[2] * shift[2]);
}

double StereoCalibration::angle() const
{
    const cv::Vec3d turning(turn[0], turn[1], turn[2]);
    cv::Matx33d r;
    cv::Rodrigues(turning, r);
    return std::acos(std::clamp(r(2, 2), -1.0, 1.0)) * 180.0 / CV_PI;
}

double StereoCalibration::largestTilt() const
{
    double most = 0.0;
    for (const StereoPhoto &photo : photos)
        if (photo.use && photo.found())
            most = std::max(most, photo.tilt);
    return most;
}

int StereoCalibration::used() const
{
    return int(std::count_if(photos.begin(), photos.end(),
                             [](const StereoPhoto &p) { return p.use && p.found(); }));
}

struct StereoCalibrator::Private
{
    CalibrationBoard board;
    double lengthX = 0.0;
    double lengthY = 0.0;
    QVector<StereoPhoto> photos;
    QVector<int> pairOf;    // the engine's number for a photograph, -1 without
    opencorr::CameraCalibrator engine;

    explicit Private(const CalibrationBoard &b)
        : board(b), lengthX(b.checkLengthX), lengthY(b.checkLengthY),
          engine(b.columns, b.rows, float(b.spacing), b.originRing.x(), b.originRing.y(),
                 b.xRing.x() - b.originRing.x() + 1, b.yRing.y() - b.originRing.y() + 1)
    {
    }
};

StereoCalibrator::StereoCalibrator(const CalibrationBoard &board)
    : d(std::make_unique<Private>(board))
{
}

StereoCalibrator::~StereoCalibrator() = default;

void StereoCalibrator::setLengths(double x, double y)
{
    d->lengthX = x;
    d->lengthY = y;
}

const QVector<StereoPhoto> &StereoCalibrator::photos() const { return d->photos; }

void StereoCalibrator::addPhoto(const QString &left, const QString &right)
{
    StereoPhoto photo;
    photo.left = left;
    photo.right = right;
    int pair = -1;
    if (d->engine.addImagePair(left.toStdString(), right.toStdString())) {
        pair = d->engine.pairCount() - 1;
        photo.leftSha256 = sha256Of(left);
        photo.rightSha256 = sha256Of(right);
        const auto &indices = d->engine.pairGridIndices(pair);
        const auto &l = d->engine.leftPoints(pair);
        const auto &r = d->engine.rightPoints(pair);
        for (size_t i = 0; i < indices.size(); i++) {
            photo.dots << indices[i];
            photo.leftDots << QPointF(l[i].x, l[i].y);
            photo.rightDots << QPointF(r[i].x, r[i].y);
        }
    } else {
        photo.problem = QString::fromStdString(d->engine.lastProblem());
    }
    d->photos << photo;
    d->pairOf << pair;
}

void StereoCalibrator::addFound(const StereoPhoto &photo, QSize leftSize, QSize rightSize)
{
    StereoPhoto added = photo;
    int pair = -1;
    if (photo.found()) {
        std::vector<cv::Point2f> l, r;
        for (qsizetype i = 0; i < photo.dots.size(); i++) {
            l.emplace_back(float(photo.leftDots.value(i).x()), float(photo.leftDots.value(i).y()));
            r.emplace_back(float(photo.rightDots.value(i).x()), float(photo.rightDots.value(i).y()));
        }
        if (d->engine.addPairPoints(l, r, std::vector<int>(photo.dots.begin(), photo.dots.end()),
                                    cv::Size(leftSize.width(), leftSize.height()),
                                    cv::Size(rightSize.width(), rightSize.height())))
            pair = d->engine.pairCount() - 1;
        else
            added.problem = QString::fromStdString(d->engine.lastProblem());
    }
    d->photos << added;
    d->pairOf << pair;
}

void StereoCalibrator::pictureSizes(QSize &left, QSize &right) const
{
    const cv::Size l = d->engine.leftImageSize(), r = d->engine.rightImageSize();
    left = QSize(l.width, l.height);
    right = QSize(r.width, r.height);
}

void StereoCalibrator::setUse(int photo, bool use) { d->photos[photo].use = use; }

StereoCalibration StereoCalibrator::solve(const std::function<bool(double)> &goOn)
{
    StereoCalibration result;
    result.board = d->board;
    result.lengthX = d->lengthX;
    result.lengthY = d->lengthY;
    pictureSizes(result.leftSize, result.rightSize);

    QVector<int> inUse;
    for (qsizetype i = 0; i < d->photos.size(); i++) {
        StereoPhoto &photo = d->photos[i];
        photo.checked = photo.standsOut = false;
        photo.leftError = photo.rightError = photo.tilt = 0.0;
        photo.checkError = photo.checkSize = photo.checkShape = 0.0;
        if (d->pairOf.at(i) < 0)
            continue;
        d->engine.usePair(d->pairOf.at(i), photo.use);
        if (photo.use)
            inUse << int(i);
    }
    result.photos = d->photos;
    if (inUse.size() < 3) {
        result.problem = QObject::tr("At least three photographs with the board in both pictures "
                                     "are needed; there are %1.").arg(inUse.size());
        return result;
    }
    d->engine.setSpacing(float(d->lengthX / (d->board.columns - 1)),
                         float(d->lengthY / (d->board.rows - 1)));

    const auto check = [&](int i) {
        const opencorr::PairResult &p = d->engine.pairResult(d->pairOf.at(i));
        StereoPhoto &photo = d->photos[i];
        photo.checked = true;
        photo.checkError = std::sqrt((double(p.left_error) * p.left_error
                                      + double(p.right_error) * p.right_error) / 2.0);
        photo.checkSize = double(p.board_scale) - 1.0;
        photo.checkShape = p.board_error;
    };

    try {
        opencorr::Calibration left, right;
        opencorr::CameraExtrinsics between{};
        result.error = d->engine.calibrateStereo(left, right, between);
        const opencorr::StereoUncertainty sure = d->engine.uncertainty();
        result.left = numbersOf(left.intrinsics);
        result.right = numbersOf(right.intrinsics);
        result.leftUncertainty = numbersOf(sure.left);
        result.rightUncertainty = numbersOf(sure.right);
        const auto &b = between;
        const auto &u = sure.right_extrinsics;
        std::copy_n(std::initializer_list<double>{b.rx, b.ry, b.rz}.begin(), 3, result.turn);
        std::copy_n(std::initializer_list<double>{b.tx, b.ty, b.tz}.begin(), 3, result.shift);
        std::copy_n(std::initializer_list<double>{u.rx, u.ry, u.rz}.begin(), 3, result.turnUncertainty);
        std::copy_n(std::initializer_list<double>{u.tx, u.ty, u.tz}.begin(), 3, result.shiftUncertainty);

        for (qsizetype i = 0; i < d->photos.size(); i++) {
            if (d->pairOf.at(i) < 0)
                continue;
            const opencorr::PairResult &p = d->engine.pairResult(d->pairOf.at(i));
            StereoPhoto &photo = d->photos[i];
            photo.leftError = p.left_error;
            photo.rightError = p.right_error;
            cv::Matx33d turned;
            cv::Rodrigues(p.turn, turned);
            photo.tilt = std::acos(std::clamp(std::fabs(turned(2, 2)), 0.0, 1.0)) * 180.0 / CV_PI;
            if (!photo.use)
                check(int(i));   // these cameras never saw it
        }

        // Every other one by cameras made without it, so that no photograph has
        // to be given up to have a check.
        for (qsizetype k = 0; k < inUse.size() && inUse.size() > 3; k++) {
            if (goOn && !goOn(double(k + 1) / double(inUse.size() + 1))) {
                result.problem = QObject::tr("Stopped.");
                break;
            }
            const int pair = d->pairOf.at(inUse.at(k));
            d->engine.usePair(pair, false);
            opencorr::Calibration otherLeft, otherRight;
            opencorr::CameraExtrinsics otherBetween{};
            d->engine.calibrateStereo(otherLeft, otherRight, otherBetween);
            d->engine.usePair(pair, true);
            check(inUse.at(k));
        }
    } catch (const std::string &why) {
        result.problem = QString::fromStdString(why);
    } catch (const std::exception &why) {
        result.problem = QString::fromLatin1(why.what());
    }

    // Only the worst of those in use: one bad photograph pulls the cameras, and
    // with them the checks of good ones. Without it the others are asked anew.
    QVector<double> checks;
    int worst = -1;
    for (int i : inUse) {
        checks << d->photos.at(i).checkError;
        if (worst < 0 || checks.last() > d->photos.at(worst).checkError)
            worst = i;
    }
    const double usual = middle(checks);
    for (qsizetype i = 0; i < d->photos.size(); i++) {
        StereoPhoto &photo = d->photos[i];
        photo.standsOut = photo.checked && (i == worst || !photo.use) && usual > 0.0
                          && photo.checkError > 3.0 * usual;
    }

    result.photos = d->photos;
    if (!result.problem.isEmpty())
        return result;
    const double f = result.leftUncertainty.fx;
    const double tilt = result.largestTilt();
    if (!std::isfinite(f) || !std::isfinite(result.shiftUncertainty[2]))
        result.problem = QObject::tr("These photographs do not determine the cameras: the board was "
                                     "tilted by at most %1 degrees. Tilt it by 20 to 40 degrees, "
                                     "toward each of its sides in turn.").arg(tilt, 0, 'f', 1);
    else if (tilt < 15.0)
        result.note = QObject::tr("The board was tilted by at most %1 degrees, which leaves the focal "
                                  "length uncertain by %2 px. Photographs with the board tilted 20 to "
                                  "40 degrees, toward each of its sides in turn, make it many times "
                                  "surer.").arg(tilt, 0, 'f', 1).arg(f, 0, 'g', 2);
    return result;
}
