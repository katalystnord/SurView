#pragma once

#include <QString>

// Where the work stands, and the one thing to do next, as the status bar says it.
struct WorkStands
{
    bool reference = false;
    int targets = 0;        // imported and readable
    bool canRun = false;    // at least one of them can be measured
    bool region = false;
    bool drawing = false;
    bool running = false;
    int frames = 0;         // measured
    // Why nothing can be measured with two cameras, or with one carried around. Empty where
    // one camera stands still.
    QString cannot;
};

QString nextStep(const WorkStands &work);
