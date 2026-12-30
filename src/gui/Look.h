#pragma once

// The look SurView DIC, PatternFab and GridForge share: Qt's Fusion style, one
// accent, and a graphite ground under every picture. The three programs keep a
// copy each; a change to one belongs in all.

#include <QColor>
#include <QIcon>
#include <QProxyStyle>
#include <QString>

class QApplication;
class vtkRenderer;

// The accent: the line under a chosen tab, and the one button that goes on.
inline const QColor ember{226, 92, 29};
// What is selected: a tint of it, read with dark text.
inline const QColor emberTint{249, 220, 205};

// The picture's ground, lighter towards the top.
inline constexpr double graphiteBottom[3] = {0.180, 0.188, 0.200};
inline constexpr double graphiteTop[3] = {0.400, 0.412, 0.431};
// The same as one color, for a picture that is painted rather than rendered.
inline const QColor graphite{62, 64, 68};

// What a line of text is about.
enum class Tone { Normal, Detail, Done, Warning, Problem };
// Invalid for Normal: the text's own color.
QColor toneColor(Tone tone);

class LookStyle : public QProxyStyle
{
public:
    LookStyle();
    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override;
};

// Puts the style and its colors on the application. Once, after QApplication.
void applyLook(QApplication &app);

// The graphite ground of a rendered picture.
void groundOf(vtkRenderer *renderer);

// A tool's icon by name (resources/icons).
QIcon toolIcon(const QString &name);
// The same with a round mark in its lower right corner.
QIcon markedIcon(const QIcon &base, const QColor &mark);

// Styles for the few controls that need one, so each color is written once.
QString primaryButtonStyle();   // the one button that goes on
QString barStyle();             // a row of controls that lies along an edge of the picture
