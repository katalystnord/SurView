#include "core/GraphicsCard.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QObject>

namespace {

QString testing;
int left = -1;

// Beside the program where the package put it; empty: wherever the system keeps its libraries.
QString library()
{
    const QString named = qEnvironmentVariable("OPENCORR_WGPU_NATIVE");
    if (!named.isEmpty())
        return named;
    const QDir here(QCoreApplication::applicationDirPath());
    for (const char *file : {"wgpu_native.dll", "../lib/surview/libwgpu_native.so", "../lib/libwgpu_native.so", "../Frameworks/libwgpu_native.dylib"}) {
        const QString path = QDir::cleanPath(here.filePath(QLatin1String(file)));
        if (QFileInfo::exists(path))
            return path;
    }
    return {};
}

} // namespace

std::unique_ptr<opencorr::ComputeDevice> openGraphicsCard(QString *why)
{
    std::string reason;
    auto card = opencorr::ComputeDevice::open(testing.toStdString(), reason, library().toStdString());
    if (!card)
        *why = QString::fromStdString(reason);
    return card;
}

void setGraphicsCardForTesting(const QString &name, int failAfter)
{
    testing = name;
    left = failAfter;
}

void graphicsCardWork()
{
    if (left == 0)
        throw std::string("It was told to fail.");
    left -= left > 0;
}
