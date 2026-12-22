// SPDX-License-Identifier: MIT
#pragma once

#include "player/PlayerSupervisor.hpp"

#include <QQuickItem>

#include <map>
#include <memory>

namespace fezbeky
{

// Shows the player process's frames in QML.
class VideoItem : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(fezbeky::PlayerSupervisor* player READ player WRITE setPlayer NOTIFY playerChanged)

public:
    explicit VideoItem(QQuickItem* parent = nullptr);

    PlayerSupervisor* player() const;
    void setPlayer(PlayerSupervisor* player);

signals:
    void playerChanged();
    // Sent once, when it is known how frames can reach this window.
    void ready(const QByteArray& renderNode);

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    void updateSize();

    PlayerSupervisor* player_ = nullptr;
    std::map<int, std::shared_ptr<VideoBuffer>> buffers_;
    int generation_ = 0;
    int pending_ = -1;
    bool probed_ = false;
};

} // namespace fezbeky
