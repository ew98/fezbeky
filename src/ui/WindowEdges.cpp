// SPDX-License-Identifier: MIT
#include "ui/WindowEdges.hpp"

#include <QCursor>
#include <QMouseEvent>
#include <QQuickWindow>

namespace fezbeky
{

namespace
{

constexpr double kThickness = 6;
constexpr double kCorner = 16; // easier to hit than where two thin edges meet

} // namespace

WindowEdges::WindowEdges(QQuickItem* parent) : QQuickItem(parent)
{
    setAcceptHoverEvents(true);
}

Qt::Edges WindowEdges::edgesAt(const QPointF& point, const QSizeF& size)
{
    const double left = point.x();
    const double right = size.width() - point.x();
    const double bottom = size.height() - point.y();
    if (left < 0 || right < 0 || bottom < 0 || point.y() < 0)
    {
        return {};
    }
    if (bottom <= kCorner && right <= kCorner)
    {
        return Qt::BottomEdge | Qt::RightEdge;
    }
    if (bottom <= kCorner && left <= kCorner)
    {
        return Qt::BottomEdge | Qt::LeftEdge;
    }
    if (bottom <= kThickness)
    {
        return Qt::BottomEdge;
    }
    if (right <= kThickness)
    {
        return Qt::RightEdge;
    }
    return left <= kThickness ? Qt::Edges(Qt::LeftEdge) : Qt::Edges();
}

bool WindowEdges::contains(const QPointF& point) const
{
    return window() != nullptr && window()->visibility() == QWindow::Windowed &&
           edgesAt(point, size()) != Qt::Edges();
}

void WindowEdges::itemChange(ItemChange change, const ItemChangeData& data)
{
    if (change == ItemSceneChange && data.window != nullptr)
    {
        data.window->installEventFilter(this);
    }
    QQuickItem::itemChange(change, data);
}

void WindowEdges::hoverEnterEvent(QHoverEvent* event)
{
    showCursor(event->position());
}

void WindowEdges::hoverMoveEvent(QHoverEvent* event)
{
    showCursor(event->position());
}

void WindowEdges::showCursor(const QPointF& point)
{
    const Qt::Edges edges = edgesAt(point, size());
    if (edges == (Qt::BottomEdge | Qt::RightEdge))
    {
        setCursor(Qt::SizeFDiagCursor);
    }
    else if (edges == (Qt::BottomEdge | Qt::LeftEdge))
    {
        setCursor(Qt::SizeBDiagCursor);
    }
    else
    {
        setCursor(edges == Qt::BottomEdge ? Qt::SizeVerCursor : Qt::SizeHorCursor);
    }
}

bool WindowEdges::eventFilter(QObject* object, QEvent* event)
{
    if (object == window() && event->type() == QEvent::MouseButtonPress)
    {
        const auto* press = static_cast<QMouseEvent*>(event);
        const QPointF point = mapFromScene(press->scenePosition());
        if (press->button() == Qt::LeftButton && contains(point))
        {
            return window()->startSystemResize(edgesAt(point, size()));
        }
    }
    return QQuickItem::eventFilter(object, event);
}

} // namespace fezbeky
