#include "gui/Figure.h"

#include "core/FieldLayout.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace {

constexpr double kMmPerInch = 25.4;
constexpr double kPointsPerInch = 72.0;

QString say(const char *text)
{
    return QCoreApplication::translate("Figure", text);
}

QFont lettersOf(const FigureLook &look)
{
    QFont font(QStringLiteral("sans-serif"));
    font.setStyleHint(QFont::SansSerif);
    font.setPointSizeF(look.letters);
    // Or a letter's width goes by the dots of the device, and a preview breaks its lines elsewhere.
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

// Of a text in this size, mm. Measured on one fine device, so every resolution is laid out alike.
double widthOf(const QString &text, const FigureLook &look)
{
    static QImage device = [] {
        QImage one(1, 1, QImage::Format_RGB32);
        one.setDotsPerMeterX(int(1200 / kMmPerInch * 1000));
        one.setDotsPerMeterY(int(1200 / kMmPerInch * 1000));
        return one;
    }();
    return QFontMetricsF(lettersOf(look), &device).horizontalAdvance(text) * kMmPerInch / device.logicalDpiX();
}

QVector<double> barValues(const FigureContent &content)
{
    return content.twoStates ? QVector<double>{content.lowest, content.highest}
                             : fieldScaleValues(content.lowest, content.highest);
}

QString barText(const FigureContent &content, double value)
{
    if (content.twoStates)
        return QString::number(value, 'f', 0);
    const double by = std::pow(10.0, figurePowerOfTen(content.lowest, content.highest));
    QString text = QString::number(value / by, 'g', fieldScaleSignificantDigits(content.lowest, content.highest));
    return text.replace(QLatin1Char('-'), QChar(0x2212));
}

// From the upper left corner, in the dots of the device (or in mm, with a unit of 1).
struct Layout
{
    double unit = 1.0;      // dots to the millimeter
    QRectF part;            // of the photograph, px
    QRectF picture, bar;
    double em = 0.0;        // a letter's height
    QSizeF size;
};

Layout layoutOf(const FigureContent &content, const FigureLook &look, double unit = 1.0)
{
    Layout at;
    at.unit = unit;
    at.part = figurePart(content, look);
    at.em = look.letters / kPointsPerInch * kMmPerInch * unit;
    const double gap = 0.6 * at.em, thick = 1.1 * at.em, line = 1.3 * at.em;
    double beside = 0.0, below = 0.0;
    if (look.bar == FigureLook::BarRight) {
        double widest = 0.0;
        for (double value : barValues(content))
            widest = std::max(widest, unit * widthOf(barText(content, value), look));
        beside = gap + thick + 0.4 * at.em + widest + 0.4 * at.em + line;
    } else if (look.bar == FigureLook::BarBelow) {
        below = gap + thick + 0.2 * at.em + 2 * line;
    }
    const double wide = std::max(5.0 * unit, look.widthMm * unit - beside);
    at.picture = QRectF(0, 0, wide, wide * at.part.height() / at.part.width());
    at.size = QSizeF(wide + beside, at.picture.height() + below);
    // Room at its ends for half a number, and for the corner that says something lies beyond.
    const double end = std::max(0.5 * line, thick);
    if (look.bar == FigureLook::BarRight)
        at.bar = QRectF(wide + gap, end, thick, std::max(unit, at.picture.height() - 2 * end));
    else if (look.bar == FigureLook::BarBelow)
        at.bar = QRectF(0.12 * wide, at.picture.height() + gap, 0.76 * wide, thick);
    return at;
}

QRgb colorAt(const FigureContent &content, double value)
{
    const int last = int(content.colors.size()) - 1;
    if (content.twoStates)
        return content.colors.at(value > 0.5 * (content.lowest + content.highest) ? last : 0);
    if (value > content.highest && content.above)
        return content.above;
    if (value < content.lowest && content.below)
        return content.below;
    const double along = (value - content.lowest) / (content.highest - content.lowest);
    return content.colors.at(std::clamp(int(std::lround(along * last)), 0, last));
}

// The map, `fine` dots to the side of each grid cell. Clear where nothing was measured.
QImage mapOf(const FigureContent &content, bool smooth, int fine)
{
    const auto value = [&](int column, int row) {
        return column < 0 || row < 0 || column >= content.columns || row >= content.rows
                   ? std::numeric_limits<double>::quiet_NaN()
                   : double(content.values.at(row * content.columns + column));
    };
    QImage map(content.columns * fine, content.rows * fine, QImage::Format_ARGB32);
    map.fill(Qt::transparent);
    for (int y = 0; y < map.height(); y++) {
        auto *line = reinterpret_cast<QRgb *>(map.scanLine(y));
        for (int x = 0; x < map.width(); x++) {
            const double own = value(x / fine, y / fine);
            if (std::isnan(own))
                continue;
            double shown = own;
            if (smooth && !content.twoStates) {
                const double across = (x + 0.5) / fine - 0.5, down = (y + 0.5) / fine - 0.5;
                const int left = int(std::floor(across)), top = int(std::floor(down));
                const double fx = across - left, fy = down - top;
                // ⚑ Only measured points have a say, this one always among them: beside a hole nothing is made up.
                double sum = 0.0, weights = 0.0;
                for (const auto &[column, row, weight] : {std::tuple(left, top, (1 - fx) * (1 - fy)), std::tuple(left + 1, top, fx * (1 - fy)),
                                                          std::tuple(left, top + 1, (1 - fx) * fy), std::tuple(left + 1, top + 1, fx * fy)}) {
                    const double one = value(column, row);
                    if (std::isnan(one))
                        continue;
                    sum += weight * one;
                    weights += weight;
                }
                shown = sum / weights;
            }
            line[x] = colorAt(content, shown);
        }
    }
    return map;
}

void drawBar(QPainter &painter, const FigureContent &content, const FigureLook &look, const Layout &at)
{
    const bool upright = look.bar == FigureLook::BarRight;
    const int count = int(content.colors.size());
    QImage strip(upright ? 1 : count, upright ? count : 1, QImage::Format_RGB32);
    for (int i = 0; i < count; i++)
        strip.setPixel(upright ? 0 : i, upright ? count - 1 - i : 0, content.colors.at(i));
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(at.bar, strip);

    const QPen outline(Qt::black, std::max(0.06 * at.em, 1.0));
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(at.bar);
    // A corner at an end: there are values beyond it, in this color.
    const double point = 0.8 * at.bar.height() * (upright ? at.bar.width() / at.bar.height() : 1.0);
    const auto corner = [&](QRgb color, bool high) {
        if (!color)
            return;
        QPolygonF shape;
        if (upright) {
            const double y = high ? at.bar.top() : at.bar.bottom();
            shape << QPointF(at.bar.left(), y) << QPointF(at.bar.right(), y) << QPointF(at.bar.center().x(), y + (high ? -point : point));
        } else {
            const double x = high ? at.bar.right() : at.bar.left();
            shape << QPointF(x, at.bar.top()) << QPointF(x, at.bar.bottom()) << QPointF(x + (high ? point : -point), at.bar.center().y());
        }
        painter.setBrush(QColor::fromRgb(color));
        painter.drawPolygon(shape);
    };
    corner(content.above, true);
    corner(content.below, false);

    const double line = 1.3 * at.em, tick = 0.25 * at.em;
    const double span = content.highest - content.lowest;
    const QVector<double> values = barValues(content);
    // Lying down, the ends are written first and a number between only where it clears its neighbors.
    QVector<std::pair<double, double>> taken;
    QVector<int> order{0, int(values.size()) - 1};
    for (int i = 1; i + 1 < values.size(); i++)
        order << i;
    for (int i : order) {
        const double along = span > 0.0 ? (values.at(i) - content.lowest) / span : 0.5;
        const QString text = barText(content, values.at(i));
        if (upright) {
            const double y = at.bar.bottom() - along * at.bar.height();
            painter.drawLine(QPointF(at.bar.right(), y), QPointF(at.bar.right() + tick, y));
            painter.drawText(QRectF(at.bar.right() + 0.4 * at.em, y - line, at.size.width(), 2 * line), Qt::AlignLeft | Qt::AlignVCenter, text);
        } else {
            const double x = at.bar.left() + along * at.bar.width(), half = 0.5 * at.unit * widthOf(text, look);
            const bool clear = std::all_of(taken.cbegin(), taken.cend(), [&](const auto &other) {
                return x + half + 0.4 * at.em < other.first || x - half - 0.4 * at.em > other.second;
            });
            if (!clear)
                continue;
            taken.append({x - half, x + half});
            painter.drawLine(QPointF(x, at.bar.bottom()), QPointF(x, at.bar.bottom() + tick));
            painter.drawText(QRectF(x - at.size.width(), at.bar.bottom() + 0.2 * at.em, 2 * at.size.width(), line), Qt::AlignCenter, text);
        }
    }
    if (upright) {
        painter.save();
        painter.translate(at.size.width() - 0.5 * line, at.bar.center().y());
        painter.rotate(-90);
        painter.drawText(QRectF(-at.size.height(), -line, 2 * at.size.height(), 2 * line), Qt::AlignCenter, figureBarTitle(content));
        painter.restore();
    } else {
        painter.drawText(QRectF(0, at.bar.bottom() + 0.2 * at.em + line, at.size.width(), line), Qt::AlignCenter, figureBarTitle(content));
    }
}

} // namespace

QRectF figurePart(const FigureContent &content, const FigureLook &look)
{
    const QRectF whole(QPointF(0, 0), QSizeF(content.photograph.size()));
    if (look.part == FigureLook::AsZoomed && !content.zoomed.isNull())
        return content.zoomed.intersected(whole);
    if (look.part != FigureLook::AroundTheMap)
        return whole;
    int left = content.columns, right = -1, top = content.rows, bottom = -1;
    for (int i = 0; i < content.values.size(); i++) {
        if (std::isnan(content.values.at(i)))
            continue;
        left = std::min(left, i % content.columns);
        right = std::max(right, i % content.columns);
        top = std::min(top, i / content.columns);
        bottom = std::max(bottom, i / content.columns);
    }
    if (right < 0)
        return whole;
    // Pixel 0 reaches from 0 to 1 here, and a point lies in the middle of its pixel and of its cell.
    QRectF map(content.originX + 0.5 + (left - 0.5) * content.step, content.originY + 0.5 + (top - 0.5) * content.step,
               (right - left + 1) * content.step, (bottom - top + 1) * content.step);
    const double rim = 0.04 * std::max(map.width(), map.height());
    return map.adjusted(-rim, -rim, rim, rim).intersected(whole);
}

QSizeF figureSizeMm(const FigureContent &content, const FigureLook &look)
{
    return layoutOf(content, look).size;
}

void paintFigure(QPainter &painter, const FigureContent &content, const FigureLook &look)
{
    const double dotsPerInch = painter.device()->logicalDpiX();
    const Layout at = layoutOf(content, look, dotsPerInch / kMmPerInch);
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);

    painter.save();
    painter.setClipRect(at.picture);
    painter.fillRect(at.picture, Qt::white);
    const double perPixel = at.picture.width() / at.part.width();
    painter.translate(at.picture.topLeft());
    painter.scale(perPixel, perPixel);
    painter.translate(-at.part.topLeft());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (look.photograph)
        painter.drawImage(QRectF(QPointF(0, 0), QSizeF(content.photograph.size())), content.photograph);
    if (content.columns > 0 && content.rows > 0) {
        // Fine enough that no cell shows its dots at 300 to the inch, and no finer.
        const int fine = std::clamp(int(std::ceil(content.step * perPixel * 300.0 / dotsPerInch)), 1, 24);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.setOpacity(look.cover);
        painter.drawImage(QRectF(content.originX + 0.5 - 0.5 * content.step, content.originY + 0.5 - 0.5 * content.step,
                                 content.columns * content.step, content.rows * content.step),
                          mapOf(content, look.smooth, fine));
    }
    painter.restore();

    // ⚑ Only here, with no scale on the painter: under one, letters of a third of a point are laid out
    // in whole dots and run into each other.
    painter.setFont(lettersOf(look));

    if (look.lengthBar && content.mmPerPixel > 0.0) {
        const double length = figureLengthBar(at.part.width() * content.mmPerPixel);
        const double wide = length / content.mmPerPixel * perPixel;
        const QString text = length < 0.1 ? say("%1 µm").arg(length * 1000.0, 0, 'g', 3) : say("%1 mm").arg(length, 0, 'g', 6);
        const double pad = 0.4 * at.em, line = 1.3 * at.em, thick = 0.25 * at.em;
        const double box = std::max(wide, at.unit * widthOf(text, look)) + 2 * pad;
        const QRectF ground(at.picture.left() + pad, at.picture.bottom() - pad - (line + thick + 2 * pad), box, line + thick + 2 * pad);
        painter.fillRect(ground, QColor(255, 255, 255, 225));
        painter.setPen(Qt::black);
        painter.drawText(QRectF(ground.left(), ground.top() + 0.5 * pad, box, line), Qt::AlignCenter, text);
        painter.fillRect(QRectF(ground.center().x() - 0.5 * wide, ground.bottom() - pad - thick, wide, thick), Qt::black);
    }
    if (look.bar != FigureLook::NoBar)
        drawBar(painter, content, look, at);
    painter.restore();
}

QImage figureImage(const FigureContent &content, const FigureLook &look, int dotsPerInch)
{
    if (content.isEmpty())
        return {};
    const QSizeF size = figureSizeMm(content, look) * (dotsPerInch / kMmPerInch);
    QImage image(int(std::lround(size.width())), int(std::lround(size.height())), QImage::Format_RGB32);
    if (image.isNull())
        return image;
    image.setDotsPerMeterX(int(std::lround(dotsPerInch / kMmPerInch * 1000)));
    image.setDotsPerMeterY(image.dotsPerMeterX());
    image.fill(Qt::white);
    QPainter painter(&image);
    paintFigure(painter, content, look);
    return image;
}

QString saveFigure(const QString &path, const FigureContent &content, const FigureLook &look)
{
    const QString name = QFileInfo(path).fileName();
    if (content.isEmpty())
        return say("There is no map to save.");
    bool written = false;
    if (path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive)) {
        QPdfWriter pdf(path);
        pdf.setResolution(1200);
        pdf.setPageSize(QPageSize(figureSizeMm(content, look), QPageSize::Millimeter, QString(), QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF());
        pdf.setCreator(QStringLiteral("SurView DIC"));
        QPainter painter;
        if (painter.begin(&pdf)) {
            paintFigure(painter, content, look);
            written = painter.end();
        }
    } else {
        const QImage image = figureImage(content, look, look.dotsPerInch);
        if (image.isNull())
            return say("A picture that large does not fit in memory.");
        written = image.save(path, "PNG");
    }
    return written ? QString() : say("%1 could not be written.").arg(name);
}

int figurePowerOfTen(double lowest, double highest)
{
    const double most = std::max(std::abs(lowest), std::abs(highest));
    if (!(most > 0.0) || (most >= 0.01 && most < 1e5))
        return 0;
    return 3 * int(std::floor(std::log10(most) / 3.0));
}

QString figureBarTitle(const FigureContent &content)
{
    const int power = content.twoStates ? 0 : figurePowerOfTen(content.lowest, content.highest);
    QString in;
    if (power != 0) {
        static const QString raised = QString::fromUtf8("⁰¹²³⁴⁵⁶⁷⁸⁹");
        in = QStringLiteral("10") + (power < 0 ? QString::fromUtf8("⁻") : QString());
        for (QChar digit : QString::number(std::abs(power)))
            in += raised.at(digit.digitValue());
    }
    if (!content.unit.isEmpty())
        in += (in.isEmpty() ? QString() : QStringLiteral(" ")) + content.unit;
    return in.isEmpty() ? content.quantity
           : content.twoStates ? QStringLiteral("%1: %2").arg(content.quantity, in)
                               : say("%1, in %2").arg(content.quantity, in);
}

QStringList figureBarNumbers(const FigureContent &content)
{
    QStringList numbers;
    for (double value : barValues(content))
        numbers << barText(content, value);
    return numbers;
}

double figureLengthBar(double acrossMm)
{
    const double most = acrossMm / 3.0;
    const double power = std::pow(10.0, std::floor(std::log10(most)));
    for (int one : {5, 2})
        if (one * power <= most)
            return one * power;
    return power;
}
