#pragma once

#include <QEvent>
#include <QScrollArea>
#include <QScrollBar>

// A column of settings that scrolls down and never sideways, and is therefore never
// narrower than what it holds.
//
// ⚑ A plain QScrollArea asks for no width at all. With the sideways bar turned off,
// whatever did not fit was cut off at the right without a trace: the ends of the
// notes and the arrows of the spin boxes, on a system whose font is a wide one.
class PanelScrollArea : public QScrollArea
{
public:
    explicit PanelScrollArea(QWidget *parent = nullptr) : QScrollArea(parent)
    {
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFrameShape(QFrame::NoFrame);
    }

    QSize minimumSizeHint() const override
    {
        QSize least = QScrollArea::minimumSizeHint();
        if (widget())
            least.setWidth(widget()->minimumSizeHint().width() + verticalScrollBar()->sizeHint().width());
        return least;
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        // A section was unfolded, or a sentence in it grew.
        if (watched == widget() && event->type() == QEvent::LayoutRequest)
            updateGeometry();
        return QScrollArea::eventFilter(watched, event);
    }
};
