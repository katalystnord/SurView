#include "gui/Look.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleOptionTab>

#include <vtkRenderer.h>

QColor toneColor(Tone tone)
{
    switch (tone) {
    case Tone::Problem: return {190, 35, 35};
    case Tone::Warning: return {170, 110, 0};
    case Tone::Done: return {30, 125, 65};
    case Tone::Detail: return {118, 118, 118};
    case Tone::Normal: break;
    }
    return {};
}

LookStyle::LookStyle()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

void LookStyle::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                            const QWidget *widget) const
{
    QProxyStyle::drawControl(element, option, painter, widget);
    if (element != CE_TabBarTabShape)
        return;
    const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
    if (!tab || !(tab->state & State_Selected))
        return;
    // Along the tab's edge that faces its page.
    constexpr int kThick = 3;
    QRect line = tab->rect.adjusted(1, 0, -1, 0);
    if (tab->shape == QTabBar::RoundedSouth || tab->shape == QTabBar::TriangularSouth)
        line.setHeight(kThick);
    else
        line.setTop(line.bottom() - kThick + 1);
    painter->fillRect(line, ember);
}

void applyLook(QApplication &app)
{
    app.setStyle(new LookStyle);
    QPalette colors = app.palette();
    colors.setColor(QPalette::Highlight, emberTint);
    colors.setColor(QPalette::HighlightedText, QColor(30, 30, 32));
    app.setPalette(colors);
}

void groundOf(vtkRenderer *renderer)
{
    renderer->GradientBackgroundOn();
    renderer->SetBackground(graphiteBottom[0], graphiteBottom[1], graphiteBottom[2]);
    renderer->SetBackground2(graphiteTop[0], graphiteTop[1], graphiteTop[2]);
}

QIcon toolIcon(const QString &name)
{
    QIcon icon;
    for (int size : {16, 24, 48, 96})
        icon.addFile(QStringLiteral(":/icons/%1-%2.png").arg(name).arg(size), QSize(size, size));
    return icon;
}

QIcon markedIcon(const QIcon &base, const QColor &mark)
{
    QIcon out;
    for (int size : {16, 24, 48}) {
        QPixmap p = base.pixmap(QSize(size, size), 1.0);
        QPainter paint(&p);
        paint.setRenderHint(QPainter::Antialiasing);
        const double r = size * 0.25;
        paint.setPen(QPen(Qt::white, size / 16.0));
        paint.setBrush(mark);
        paint.drawEllipse(QPointF(size - r - 0.5, size - r - 0.5), r, r);
        paint.end();
        out.addPixmap(p);
    }
    return out;
}

QString primaryButtonStyle()
{
    return QStringLiteral("QPushButton { background: %1; color: white; border: none; padding: 9px 20px;"
                          " border-radius: 4px; font-weight: 600; }"
                          "QPushButton:hover { background: %2; }"
                          "QPushButton:disabled { background: #b9bbbe; }")
        .arg(ember.name(), ember.lighter(112).name());
}

QString barStyle()
{
    // By name, so that what lies inside keeps the window's own style.
    return QStringLiteral("QFrame#bar { background: palette(window); border: none; }");
}
