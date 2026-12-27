#pragma once

#include <QString>

// VTK draws every picture here with OpenGL 3.2. On a computer that has less, such as a Windows one still without the
// driver of its graphics card, it said so as a window full of errors over an empty SurView.

// What this computer offers, asked by opening it once. Needs a QGuiApplication, and the default format set.
struct GraphicsOffered
{
    bool opened = false;
    int major = 0, minor = 0;
    QString by;                 // the driver's name for itself
};
GraphicsOffered graphicsOffered();

// Why SurView cannot be used with that; empty where it can.
QString graphicsProblem(const GraphicsOffered &offered);
