#pragma once

#include <QLayout>
#include <QList>

// A row of controls that breaks into several where its panel is narrow.
//
// ⚑ An ordinary row asks for the width of all its controls together, and the window can then be no
// narrower: the plot's own row pushed the Point panel off a screen 1024 wide (2026-12-31).
class BreakingRow : public QLayout
{
public:
    BreakingRow() = default;
    ~BreakingRow() override;

    // These stay beside each other: a label and what it names. The last of them takes the room left over.
    void addTogether(const QList<QWidget *> &widgets, bool takesRoom);

    void addItem(QLayoutItem *item) override;
    int count() const override { return int(m_items.size()); }
    QLayoutItem *itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem *takeAt(int index) override;

    Qt::Orientations expandingDirections() const override { return Qt::Horizontal; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return place(QRect(0, 0, width, 0), false); }
    QSize minimumSize() const override;
    QSize sizeHint() const override;
    void setGeometry(const QRect &rect) override;

private:
    struct Group
    {
        QList<QLayoutItem *> items;
        bool takesRoom = false;
    };
    int gap() const { return spacing() >= 0 ? spacing() : 6; }
    int widthOf(const Group &group) const;
    int place(const QRect &rect, bool move) const; // the height it takes

    QList<QLayoutItem *> m_items;
    QList<Group> m_groups;
};
