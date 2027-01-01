#include "gui/BreakingRow.h"

#include <QWidget>

#include <algorithm>

BreakingRow::~BreakingRow()
{
    qDeleteAll(m_items);
}

void BreakingRow::addItem(QLayoutItem *item)
{
    m_items << item;
    m_groups << Group{{item}, false};
}

void BreakingRow::addTogether(const QList<QWidget *> &widgets, bool takesRoom)
{
    Group group;
    group.takesRoom = takesRoom;
    for (QWidget *widget : widgets) {
        addChildWidget(widget);
        auto *item = new QWidgetItem(widget);
        m_items << item;
        group.items << item;
    }
    m_groups << group;
    invalidate();
}

QLayoutItem *BreakingRow::takeAt(int index)
{
    if (index < 0 || index >= m_items.size())
        return nullptr;
    QLayoutItem *item = m_items.takeAt(index);
    for (Group &group : m_groups)
        group.items.removeAll(item);
    return item;
}

int BreakingRow::widthOf(const Group &group) const
{
    int width = 0;
    for (QLayoutItem *item : group.items)
        if (!item->isEmpty())
            width += (width ? gap() : 0) + item->minimumSize().width();
    return width;
}

QSize BreakingRow::minimumSize() const
{
    // ⚑ As high as it is at the width it has now. A panel asks only for this, and said to be one row high
    // when it was two, the plot's chart was pushed out at the bottom of its panel.
    QSize least;
    for (const Group &group : m_groups)
        least.setWidth(std::max(least.width(), widthOf(group)));
    for (QLayoutItem *item : m_items)
        if (!item->isEmpty())
            least.setHeight(std::max(least.height(), item->sizeHint().height()));
    if (geometry().width() > 0)
        least.setHeight(std::max(least.height(), place(QRect(0, 0, geometry().width(), 0), false)));
    return least;
}

QSize BreakingRow::sizeHint() const
{
    QSize all(0, minimumSize().height());
    for (const Group &group : m_groups)
        if (const int width = widthOf(group))
            all.rwidth() += (all.width() ? gap() : 0) + width;
    return all;
}

void BreakingRow::setGeometry(const QRect &rect)
{
    const int before = minimumSize().height();
    QLayout::setGeometry(rect);
    place(rect, true);
    if (minimumSize().height() != before)
        update();
}

int BreakingRow::place(const QRect &rect, bool move) const
{
    int y = rect.top();
    for (int from = 0; from < m_groups.size();) {
        // As many as fit, and always one.
        int to = from, used = 0, rooms = 0, height = 0;
        while (to < m_groups.size()) {
            const int width = widthOf(m_groups.at(to));
            const int with = used + (used && width ? gap() : 0) + width;
            if (to > from && used && with > rect.width())
                break;
            used = with;
            if (width) {
                rooms += m_groups.at(to).takesRoom;
                for (QLayoutItem *item : m_groups.at(to).items)
                    if (!item->isEmpty())
                        height = std::max(height, item->sizeHint().height());
            }
            to++;
        }
        if (height > 0) {
            if (y > rect.top())
                y += gap();
            int spare = std::max(0, rect.width() - used), x = rect.left();
            for (int k = from; k < to; k++) {
                const Group &group = m_groups.at(k);
                const bool shown = widthOf(group) > 0;
                const int extra = shown && group.takesRoom ? spare / rooms : 0;
                if (extra) {
                    spare -= extra;
                    rooms--;
                }
                for (int i = 0; i < group.items.size(); i++) {
                    QLayoutItem *item = group.items.at(i);
                    if (item->isEmpty())
                        continue;
                    const int width = item->minimumSize().width() + (i + 1 == group.items.size() ? extra : 0);
                    if (move) {
                        const int own = std::min(height, item->sizeHint().height());
                        item->setGeometry(QRect(x, y + (height - own) / 2, width, own));
                    }
                    x += width + gap();
                }
            }
            y += height;
        }
        from = to;
    }
    return y - rect.top();
}
