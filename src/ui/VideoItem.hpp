// SPDX-License-Identifier: MIT
#pragma once

#include "player/PlayerSupervisor.hpp"
#include "player/StartPace.hpp"
#include "ui/ShownPace.hpp"

#include <QElapsedTimer>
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
    ~VideoItem() override;

    PlayerSupervisor* player() const;
    void setPlayer(PlayerSupervisor* player);

signals:
    void playerChanged();
    // Sent once, when it is known how frames can reach this window.
    // card: names the graphics card, its driver and the system, empty if there is no card.
    void ready(const QByteArray& renderNode, const QByteArray& card);

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    void updateSize();
    // A picture is about to be shown.
    void noteStart();
    void logShown();
    void timeDrawing(QQuickWindow* window);

    PlayerSupervisor* player_ = nullptr;
    std::map<int, std::shared_ptr<VideoBuffer>> buffers_;
    int generation_ = 0;
    int pending_ = -1;
    bool probed_ = false;

    QElapsedTimer clock_;
    StartPace start_;
    bool ofThisFile_ = false; // pending_ came after the file was opened
    bool startLogged_ = false;
    ShownPace shown_;
    // How long the window took to draw itself last, until the screen had it: a slow graphics card
    // holds it up there. Written and read on the render thread.
    std::shared_ptr<qint64> drawingNs_ = std::make_shared<qint64>(0);
};

} // namespace fezbeky
