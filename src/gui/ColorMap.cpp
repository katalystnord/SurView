#include "gui/ColorMap.h"

#include <QHash>
#include <QImage>
#include <QSettings>

#include <vtkColorTransferFunction.h>
#include <vtkNew.h>

#include <algorithm>

namespace {

QHash<QString, QString> &choices()
{
    static QHash<QString, QString> chosen;
    return chosen;
}

bool g_remember = false;
const QString kGroup = QStringLiteral("colorMaps");

} // namespace

const std::vector<ColorMap> &colorMaps()
{
    constexpr Rgb yellow{0.98, 0.84, 0.16}, green{0.15, 0.6, 0.35};
    static const std::vector<ColorMap> maps{
        // ParaView's default, "Cool to Warm".
        {"cool to warm", QT_TRANSLATE_NOOP("ColorMap", "Blue to red"),
         {{0.231373, 0.298039, 0.752941}, {0.865003, 0.865003, 0.865003}, {0.705882, 0.0156863, 0.14902}},
         true, yellow, green, "yellow", "green"},
        {"heat", QT_TRANSLATE_NOOP("ColorMap", "Dark red to pale yellow"),
         {{0.56, 0.08, 0.11}, {0.73, 0.14, 0.08}, {0.88, 0.29, 0.07}, {0.95, 0.48, 0.10}, {0.98, 0.70, 0.25}, {0.99, 0.87, 0.52}, {1.0, 0.97, 0.80}},
         false, {0.25, 0.80, 0.90}, {0.20, 0.35, 0.80}, "light blue", "dark blue"},
        // Viridis (S. van der Walt, N. Smith and E. Firing; CC0) from a fifth of the way up.
        {"viridis", QT_TRANSLATE_NOOP("ColorMap", "Purple to yellow (viridis)"),
         {{0.2539, 0.2653, 0.5300}, {0.2068, 0.3718, 0.5531}, {0.1636, 0.4711, 0.5581}, {0.1276, 0.5669, 0.5506}, {0.1347, 0.6586, 0.5176},
          {0.2669, 0.7488, 0.4406}, {0.4775, 0.8214, 0.3182}, {0.7414, 0.8734, 0.1496}, {0.9932, 0.9062, 0.1439}},
         false, {0.90, 0.20, 0.15}, {0.95, 0.60, 0.80}, "red", "pink"},
        {"violet", QT_TRANSLATE_NOOP("ColorMap", "Pale to violet"),
         {{0.93, 0.91, 0.97}, {0.80, 0.74, 0.91}, {0.65, 0.54, 0.83}, {0.50, 0.33, 0.73}, {0.34, 0.12, 0.56}},
         false, yellow, green, "yellow", "green"},
        {"teal", QT_TRANSLATE_NOOP("ColorMap", "Pale to teal"),
         {{0.89, 0.96, 0.94}, {0.68, 0.87, 0.83}, {0.40, 0.73, 0.69}, {0.15, 0.55, 0.52}, {0.00, 0.34, 0.33}},
         false, yellow, {0.85, 0.25, 0.20}, "yellow", "red"},
    };
    return maps;
}

const ColorMap *colorMap(const QString &key)
{
    for (const ColorMap &map : colorMaps())
        if (key == QLatin1String(map.key))
            return &map;
    return nullptr;
}

void fillColors(vtkColorTransferFunction *to, const ColorMap &map, double lo, double hi, bool zeroNeutral)
{
    const auto spread = [&map](vtkColorTransferFunction *f, double from, double upTo) {
        map.diverging ? f->SetColorSpaceToDiverging() : f->SetColorSpaceToLab();
        const size_t last = map.colors.size() - 1;
        for (size_t i = 0; i <= last; i++) {
            const Rgb &c = map.colors[i];
            f->AddRGBPoint(i == last ? upTo : from + (upTo - from) * double(i) / double(last), c[0], c[1], c[2]);
        }
    };
    to->RemoveAllPoints();
    if (!zeroNeutral || !map.diverging || lo > 0.0 || hi < 0.0) {
        spread(to, lo, hi);
        return;
    }
    // The ends stay the scale's own; the colors are those of a scale as far either side of
    // zero as the further end.
    const double most = std::max(-lo, hi);
    vtkNew<vtkColorTransferFunction> whole;
    spread(whole, -most, most);
    to->SetColorSpaceToRGB();
    constexpr int kSteps = 128;
    for (int i = 0; i <= kSteps; i++) {
        const double value = i == kSteps ? hi : lo + (hi - lo) * i / kSteps;
        double c[3];
        whole->GetColor(value, c);
        to->AddRGBPoint(value, c[0], c[1], c[2]);
    }
}

QPixmap colorStrip(const ColorMap &map, const QSize &size)
{
    vtkNew<vtkColorTransferFunction> f;
    fillColors(f, map, 0.0, 1.0, false);
    QImage strip(size, QImage::Format_RGB32);
    for (int x = 0; x < size.width(); x++) {
        double c[3];
        f->GetColor(double(x) / std::max(1, size.width() - 1), c);
        for (int y = 0; y < size.height(); y++)
            strip.setPixelColor(x, y, QColor::fromRgbF(float(c[0]), float(c[1]), float(c[2])));
    }
    return QPixmap::fromImage(strip);
}

const ColorMap &usualColorMap(bool measurement)
{
    return *colorMap(measurement ? QStringLiteral("cool to warm") : QStringLiteral("viridis"));
}

const ColorMap &colorMapOf(const QString &quantity, bool measurement)
{
    const ColorMap *chosen = colorMap(choices().value(quantity));
    return chosen ? *chosen : usualColorMap(measurement);
}

void chooseColorMap(const QString &quantity, const QString &key, bool measurement)
{
    // The usual one again is no choice kept.
    const bool usual = key == QLatin1String(usualColorMap(measurement).key) || !colorMap(key);
    if (usual)
        choices().remove(quantity);
    else
        choices().insert(quantity, key);
    if (!g_remember)
        return;
    QSettings settings;
    settings.beginGroup(kGroup);
    if (usual)
        settings.remove(quantity);
    else
        settings.setValue(quantity, key);
}

void rememberColorMaps()
{
    g_remember = true;
    QSettings settings;
    settings.beginGroup(kGroup);
    for (const QString &quantity : settings.childKeys())
        choices().insert(quantity, settings.value(quantity).toString());
}
