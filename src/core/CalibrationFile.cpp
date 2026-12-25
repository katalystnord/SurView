#include "core/CalibrationFile.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSaveFile>

#include <cmath>
#include <limits>

namespace {

// The names of a camera's numbers, once, for writing and reading both.
struct Named
{
    const char *name;
    double CameraNumbers::*value;
};
constexpr Named kNumbers[] = {
    {"fx", &CameraNumbers::fx}, {"fy", &CameraNumbers::fy}, {"cx", &CameraNumbers::cx},
    {"cy", &CameraNumbers::cy}, {"k1", &CameraNumbers::k1}, {"k2", &CameraNumbers::k2},
    {"p1", &CameraNumbers::p1}, {"p2", &CameraNumbers::p2}, {"k3", &CameraNumbers::k3}};

// JSON has no infinity; a number that is not determined is null.
QJsonValue finite(double value) { return std::isfinite(value) ? QJsonValue(value) : QJsonValue(); }

QJsonArray three(const double (&v)[3]) { return {finite(v[0]), finite(v[1]), finite(v[2])}; }

QJsonObject cameraObject(const QString &name, QSize size, const CameraNumbers &c, const double (&turn)[3],
                         const double (&shift)[3], const CameraNumbers &u, const double (&turnU)[3],
                         const double (&shiftU)[3])
{
    QJsonObject o{{QStringLiteral("name"), name},
                  {QStringLiteral("image_size_px"), QJsonArray{size.width(), size.height()}},
                  {QStringLiteral("turn_rad"), three(turn)},
                  {QStringLiteral("shift_mm"), three(shift)}};
    QJsonObject sure{{QStringLiteral("turn_rad"), three(turnU)}, {QStringLiteral("shift_mm"), three(shiftU)}};
    for (const Named &n : kNumbers) {
        o.insert(QLatin1String(n.name), finite(c.*n.value));
        sure.insert(QLatin1String(n.name), finite(u.*n.value));
    }
    o.insert(QStringLiteral("uncertainty"), sure);
    return o;
}

QJsonArray placesOf(const QVector<QPointF> &dots)
{
    QJsonArray a;
    for (const QPointF &p : dots)
        a.append(QJsonArray{p.x(), p.y()});
    return a;
}

struct Reader
{
    QString problem;    // the first thing found missing

    double number(const QJsonValue &v, const QString &name, bool mayBeUnknown = false)
    {
        if (v.isDouble())
            return v.toDouble();
        if (mayBeUnknown && v.isNull())
            return std::numeric_limits<double>::infinity();
        if (problem.isEmpty())
            problem = QObject::tr("The calibration file does not say: %1.").arg(name);
        return 0.0;
    }

    void three(const QJsonObject &o, const char *name, double (&to)[3], bool mayBeUnknown = false)
    {
        const QJsonArray a = o.value(QLatin1String(name)).toArray();
        for (int i = 0; i < 3; i++)
            to[i] = number(i < a.size() ? a.at(i) : QJsonValue(QJsonValue::Undefined),
                           QLatin1String(name), mayBeUnknown);
    }

    QVector<QPointF> places(const QJsonArray &a)
    {
        QVector<QPointF> dots;
        for (const QJsonValue &v : a)
            dots << QPointF(number(v.toArray().at(0), QStringLiteral("places_px")),
                            number(v.toArray().at(1), QStringLiteral("places_px")));
        return dots;
    }
};

} // namespace

QString writeCalibration(const QString &path, const StereoCalibration &c, const QString &enginePin)
{
    const double none[3] = {0.0, 0.0, 0.0};
    QJsonArray photos;
    for (const StereoPhoto &p : c.photos) {
        QJsonArray dots;
        for (int dot : p.dots)
            dots.append(dot);
        photos.append(QJsonObject{
            {QStringLiteral("files"), QJsonArray{p.left, p.right}},
            {QStringLiteral("sha256"), QJsonArray{p.leftSha256, p.rightSha256}},
            {QStringLiteral("use"), p.use},
            {QStringLiteral("problem"), p.problem},
            {QStringLiteral("dots"), dots},
            {QStringLiteral("places_px"), QJsonArray{placesOf(p.leftDots), placesOf(p.rightDots)}}});
    }
    const QJsonObject o{
        {QStringLiteral("format"), QStringLiteral("camera-calibration")},
        {QStringLiteral("format_version"), 1},
        {QStringLiteral("made"), QDateTime::currentDateTime().toOffsetFromUtc(
                                     QDateTime::currentDateTime().offsetFromUtc()).toString(Qt::ISODate)},
        {QStringLiteral("engine"), enginePin},
        {QStringLiteral("board"), calibrationBoardToJson(c.board)},
        {QStringLiteral("lengths_mm"), QJsonArray{c.lengthX, c.lengthY}},
        {QStringLiteral("error_px"), c.error},
        {QStringLiteral("cameras"),
         QJsonArray{cameraObject(QStringLiteral("left"), c.leftSize, c.left, none, none,
                                 c.leftUncertainty, none, none),
                    cameraObject(QStringLiteral("right"), c.rightSize, c.right, c.turn, c.shift,
                                 c.rightUncertainty, c.turnUncertainty, c.shiftUncertainty)}},
        {QStringLiteral("photos"), photos}};

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(o).toJson()) < 0 || !file.commit())
        return QObject::tr("The calibration could not be saved: %1").arg(file.errorString());
    return {};
}

QString readCalibration(const QString &path, StereoCalibration &calibration)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QObject::tr("The calibration file could not be opened: %1").arg(file.errorString());
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    if (o.value(QLatin1String("format")).toString() != QLatin1String("camera-calibration"))
        return QObject::tr("This is not a camera calibration file.");
    if (o.value(QLatin1String("format_version")).toInt() != 1)
        return QObject::tr("This calibration file is version %1, and this SurView reads version 1.")
            .arg(o.value(QLatin1String("format_version")).toVariant().toString());

    StereoCalibration c;
    if (const QString why = calibrationBoardFromJson(o.value(QLatin1String("board")).toObject(), c.board);
        !why.isEmpty())
        return why;
    const QJsonArray cameras = o.value(QLatin1String("cameras")).toArray();
    if (cameras.size() != 2)
        return QObject::tr("This calibration file has %1 cameras, and this SurView reads two.")
            .arg(cameras.size());

    Reader read;
    const QJsonArray lengths = o.value(QLatin1String("lengths_mm")).toArray();
    c.lengthX = read.number(lengths.at(0), QStringLiteral("lengths_mm"));
    c.lengthY = read.number(lengths.at(1), QStringLiteral("lengths_mm"));
    c.error = read.number(o.value(QLatin1String("error_px")), QStringLiteral("error_px"));
    for (int k = 0; k < 2; k++) {
        const QJsonObject camera = cameras.at(k).toObject();
        const QJsonObject sure = camera.value(QLatin1String("uncertainty")).toObject();
        for (const Named &n : kNumbers) {
            const QLatin1String name(n.name);
            (k == 0 ? c.left : c.right).*n.value = read.number(camera.value(name), name);
            (k == 0 ? c.leftUncertainty : c.rightUncertainty).*n.value = read.number(sure.value(name), name, true);
        }
        const QJsonArray size = camera.value(QLatin1String("image_size_px")).toArray();
        (k == 0 ? c.leftSize : c.rightSize) = QSize(int(read.number(size.at(0), QStringLiteral("image_size_px"))),
                                                    int(read.number(size.at(1), QStringLiteral("image_size_px"))));
        if (k == 1) {
            read.three(camera, "turn_rad", c.turn);
            read.three(camera, "shift_mm", c.shift);
            read.three(sure, "turn_rad", c.turnUncertainty, true);
            read.three(sure, "shift_mm", c.shiftUncertainty, true);
        }
    }
    for (const QJsonValue &v : o.value(QLatin1String("photos")).toArray()) {
        const QJsonObject p = v.toObject();
        StereoPhoto photo;
        photo.left = p.value(QLatin1String("files")).toArray().at(0).toString();
        photo.right = p.value(QLatin1String("files")).toArray().at(1).toString();
        photo.leftSha256 = p.value(QLatin1String("sha256")).toArray().at(0).toString();
        photo.rightSha256 = p.value(QLatin1String("sha256")).toArray().at(1).toString();
        photo.use = p.value(QLatin1String("use")).toBool();
        photo.problem = p.value(QLatin1String("problem")).toString();
        for (const QJsonValue &dot : p.value(QLatin1String("dots")).toArray()) {
            // The engine would leave such a photograph out when calculating again; it
            // is the file that is damaged. -1 is also a word or a broken number.
            const int number = dot.toInt(-1);
            if (number < 0 || number >= c.board.columns * c.board.rows)
                return QObject::tr("The calibration file names a dot that is not on the board.");
            photo.dots << number;
        }
        const QJsonArray places = p.value(QLatin1String("places_px")).toArray();
        photo.leftDots = read.places(places.at(0).toArray());
        photo.rightDots = read.places(places.at(1).toArray());
        if (photo.leftDots.size() != photo.dots.size() || photo.rightDots.size() != photo.dots.size())
            return QObject::tr("The calibration file does not say where every dot is.");
        c.photos << photo;
    }
    if (!read.problem.isEmpty())
        return read.problem;
    calibration = c;
    return {};
}
