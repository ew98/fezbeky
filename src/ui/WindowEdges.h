// SPDX-License-Identifier: MIT
#pragma once

#include <QQuickItem>

namespace fezbeky
{

// Lets the window be resized from just inside its left, right and bottom edges. On Wayland the app
// draws its own frame, and the one of Qt is only 3 pixels wide. To be placed over everything else.
class WindowEdges : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

public:
    explicit WindowEdges(QQuickItem* parent = nullptr);

    // Only the edges, so that everything else gets the mouse as usual.
    bool contains(const QPointF& point) const override;

    static Qt::Edges edgesAt(const QPointF& point, const QSizeF& size);

protected:
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    // Presses are taken before any item sees them. The desktop has the mouse from then on and the
    // release never arrives, so an item would wait for it and ignore the next press.
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void showCursor(const QPointF& point);
};

} // namespace fezbeky
