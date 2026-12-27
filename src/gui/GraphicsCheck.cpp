#include "gui/GraphicsCheck.h"

#include <QObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

GraphicsOffered graphicsOffered()
{
    GraphicsOffered offered;
    QOpenGLContext context;
    QOffscreenSurface surface;
    if (!context.create())
        return offered;
    surface.setFormat(context.format());
    surface.create();
    if (!context.makeCurrent(&surface))
        return offered;
    offered.opened = true;
    offered.major = context.format().majorVersion();
    offered.minor = context.format().minorVersion();
    if (const GLubyte *name = context.functions()->glGetString(GL_RENDERER))
        offered.by = QString::fromLatin1(reinterpret_cast<const char *>(name));
    context.doneCurrent();
    return offered;
}

QString graphicsProblem(const GraphicsOffered &offered)
{
    if (offered.opened && (offered.major > 3 || (offered.major == 3 && offered.minor >= 2)))
        return QString();
    const QString has = !offered.opened ? QObject::tr("This computer does not offer it.")
                        : offered.by.isEmpty()
                            ? QObject::tr("This computer offers %1.%2.").arg(offered.major).arg(offered.minor)
                            : QObject::tr("This computer offers %1.%2 (%3).").arg(offered.major).arg(offered.minor).arg(offered.by);
    return QObject::tr("SurView draws with OpenGL 3.2 and cannot start without it. %1\n\nInstalling the graphics card's own driver, "
                       "from its maker, usually helps.").arg(has);
}
