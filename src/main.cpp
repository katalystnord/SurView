#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QSurfaceFormat>

#include <QVTKOpenGLNativeWidget.h>

#include "gui/GraphicsCheck.h"
#include "gui/ColorMap.h"
#include "gui/FigureWindow.h"
#include "gui/Look.h"
#include "gui/MainWindow.h"

#include <cstdio>
#include <cstring>

int main(int argc, char *argv[])
{
    // Before Qt, which stops where there is no screen.
    if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
        std::puts("SurView DIC " SURVIEW_VERSION);
        return 0;
    }

    // Must be set before any QVTKOpenGLNativeWidget is created.
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("SurView DIC"));
    QApplication::setOrganizationName(QStringLiteral("Katalyst Nord"));
    QApplication::setApplicationVersion(QStringLiteral(SURVIEW_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("SurView DIC - Digital Image Correlation workspace."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("reference"),
        QStringLiteral("Reference (undeformed) speckle image to import."));
    parser.addPositionalArgument(
        QStringLiteral("target"),
        QStringLiteral("Deformed target image(s) to import and record."),
        QStringLiteral("[target...]"));
    parser.process(app);

    if (const QString problem = graphicsProblem(graphicsOffered()); !problem.isEmpty()) {
        QMessageBox::critical(nullptr, QStringLiteral("SurView DIC"), problem);
        return 1;
    }

    applyLook(app);
    rememberColorMaps();
    rememberFigureLook();

    MainWindow window;
    window.show();

    const QStringList positional = parser.positionalArguments();
    if (!positional.isEmpty()) {
        window.openReferenceImage(positional.first());
        // Targets after the reference, so a pair or a sequence can be opened in
        // one go -- and so the import path is drivable without the file dialog.
        window.addTargetImages(positional.mid(1));
    }

    return app.exec();
}
