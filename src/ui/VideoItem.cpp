// SPDX-License-Identifier: MIT
#include "ui/VideoItem.hpp"

#include <QCborArray>
#include <QPointer>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSGSimpleTextureNode>
#include <QSGTexture>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <sys/mman.h>

namespace fezbeky
{

namespace
{

// A buffer opened on the render thread. Lives as long as the node uses it.
class OpenBuffer
{
public:
    OpenBuffer(std::shared_ptr<VideoBuffer> buffer, QQuickWindow* window)
        : buffer_(std::move(buffer))
    {
        if (buffer_->description[QStringLiteral("kind")].toString() == QLatin1String("dmabuf"))
        {
            openGpu(window);
        }
        else
        {
            openShared();
        }
    }

    ~OpenBuffer()
    {
        texture_.reset();
        if (name_)
        {
            glDeleteTextures(1, &name_);
        }
        if (memory_)
        {
            ::munmap(memory_, bytes_);
        }
    }

    OpenBuffer(const OpenBuffer&) = delete;
    OpenBuffer& operator=(const OpenBuffer&) = delete;

    const VideoBuffer& info() const
    {
        return *buffer_;
    }

    // Call once per frame: shared-memory frames have to be uploaded again.
    QSGTexture* texture(QQuickWindow* window)
    {
        if (!memory_)
        {
            return texture_.get();
        }
        if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::OpenGL)
        {
            // Software rendering, as in tests.
            const QImage image(static_cast<const uchar*>(memory_), buffer_->size.width(),
                               buffer_->size.height(), stride_, QImage::Format_RGBX8888);
            texture_.reset(window->createTextureFromImage(image, QQuickWindow::TextureIsOpaque));
            return texture_.get();
        }
        // One texture per buffer, updated in place: allocating a new one for every frame is
        // slow on some drivers.
        if (!name_)
        {
            glGenTextures(1, &name_);
            glBindTexture(GL_TEXTURE_2D, name_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, buffer_->size.width(), buffer_->size.height(),
                         0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            texture_.reset(
                QNativeInterface::QSGOpenGLTexture::fromNative(name_, window, buffer_->size));
        }
        glBindTexture(GL_TEXTURE_2D, name_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH_EXT, static_cast<GLint>(stride_ / 4));
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, buffer_->size.width(), buffer_->size.height(),
                        GL_RGBA, GL_UNSIGNED_BYTE, memory_);
        glPixelStorei(GL_UNPACK_ROW_LENGTH_EXT, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        return texture_.get();
    }

private:
    void openShared()
    {
        stride_ = buffer_->description[QStringLiteral("stride")].toInteger();
        bytes_ = static_cast<size_t>(stride_ * buffer_->size.height());
        if (buffer_->fds.empty() || stride_ < buffer_->size.width() * 4)
        {
            return;
        }
        void* mapped = ::mmap(nullptr, bytes_, PROT_READ, MAP_SHARED, buffer_->fds[0].get(), 0);
        memory_ = mapped == MAP_FAILED ? nullptr : mapped;
    }

    void openGpu(QQuickWindow* window)
    {
        const auto createImage =
            reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        const auto destroyImage =
            reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        const auto bindImage = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
            eglGetProcAddress("glEGLImageTargetTexture2DOES"));
        const QCborArray planes = buffer_->description[QStringLiteral("planes")].toArray();
        if (!createImage || !destroyImage || !bindImage ||
            static_cast<size_t>(planes.size()) != buffer_->fds.size())
        {
            return;
        }

        constexpr EGLint kFd[] = {EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE1_FD_EXT,
                                  EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE3_FD_EXT};
        constexpr EGLint kOffset[] = {EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT,
                                      EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT};
        constexpr EGLint kPitch[] = {EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
                                     EGL_DMA_BUF_PLANE2_PITCH_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT};
        constexpr EGLint kLow[] = {
            EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT,
            EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT};
        constexpr EGLint kHigh[] = {
            EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT,
            EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT};

        const auto modifier =
            static_cast<quint64>(buffer_->description[QStringLiteral("modifier")].toInteger());
        constexpr quint64 kUnknownModifier = 0x00ffffffffffffffULL;
        std::vector<EGLint> attributes{
            EGL_WIDTH,
            buffer_->size.width(),
            EGL_HEIGHT,
            buffer_->size.height(),
            EGL_LINUX_DRM_FOURCC_EXT,
            static_cast<EGLint>(buffer_->description[QStringLiteral("fourcc")].toInteger())};
        for (size_t i = 0; i < buffer_->fds.size(); ++i)
        {
            const QCborArray plane = planes[static_cast<qsizetype>(i)].toArray();
            attributes.insert(attributes.end(),
                              {kFd[i], buffer_->fds[i].get(), kOffset[i],
                               static_cast<EGLint>(plane[0].toInteger()), kPitch[i],
                               static_cast<EGLint>(plane[1].toInteger())});
            if (modifier != kUnknownModifier)
            {
                attributes.insert(attributes.end(),
                                  {kLow[i], static_cast<EGLint>(modifier & 0xffffffff), kHigh[i],
                                   static_cast<EGLint>(modifier >> 32)});
            }
        }
        attributes.push_back(EGL_NONE);

        const EGLDisplay display = eglGetCurrentDisplay();
        const EGLImageKHR image =
            createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes.data());
        if (image == EGL_NO_IMAGE_KHR)
        {
            qWarning("Cannot open a shared video frame (EGL error 0x%x)", eglGetError());
            return;
        }
        glGenTextures(1, &name_);
        glBindTexture(GL_TEXTURE_2D, name_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        bindImage(GL_TEXTURE_2D, image);
        destroyImage(display, image);
        texture_.reset(
            QNativeInterface::QSGOpenGLTexture::fromNative(name_, window, buffer_->size));
    }

    std::shared_ptr<VideoBuffer> buffer_;
    std::unique_ptr<QSGTexture> texture_;
    GLuint name_ = 0;
    void* memory_ = nullptr;
    size_t bytes_ = 0;
    qsizetype stride_ = 0;
};

class VideoNode : public QSGSimpleTextureNode
{
public:
    std::map<int, std::unique_ptr<OpenBuffer>> open;
    int generation = 0;
    int shown = -1;
};

class RenderNodeProbe
{
public:
    // Finds the graphics device Qt is using, so the player can use the same one.
    // Empty if there is none, for example with software rendering.
    static QByteArray run()
    {
        const EGLDisplay display = eglGetCurrentDisplay();
        const auto queryDisplay = reinterpret_cast<PFNEGLQUERYDISPLAYATTRIBEXTPROC>(
            eglGetProcAddress("eglQueryDisplayAttribEXT"));
        const auto queryDevice = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
            eglGetProcAddress("eglQueryDeviceStringEXT"));
        EGLAttrib device = 0;
        if (display == EGL_NO_DISPLAY || !queryDisplay || !queryDevice ||
            !queryDisplay(display, EGL_DEVICE_EXT, &device))
        {
            return {};
        }
        const char* extensions =
            queryDevice(reinterpret_cast<EGLDeviceEXT>(device), EGL_EXTENSIONS);
        if (!extensions || !QByteArrayView(extensions).contains("EGL_EXT_device_drm_render_node"))
        {
            return {};
        }
        return queryDevice(reinterpret_cast<EGLDeviceEXT>(device), EGL_DRM_RENDER_NODE_FILE_EXT);
    }
};

} // namespace

VideoItem::VideoItem(QQuickItem* parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

PlayerSupervisor* VideoItem::player() const
{
    return player_;
}

void VideoItem::setPlayer(PlayerSupervisor* player)
{
    if (player_ == player)
    {
        return;
    }
    if (player_)
    {
        player_->disconnect(this);
    }
    player_ = player;
    if (player_)
    {
        connect(player_, &PlayerSupervisor::bufferAdded, this,
                [this](const std::shared_ptr<VideoBuffer>& buffer)
                {
                    if (buffer->index == 0)
                    {
                        buffers_.clear();
                        ++generation_; // a restarted player counts from 1 again
                        pending_ = -1;
                    }
                    buffers_[buffer->index] = buffer;
                });
        connect(player_, &PlayerSupervisor::frameReady, this,
                [this](int generation, int index)
                {
                    const auto found = buffers_.find(index);
                    if (found == buffers_.end() || found->second->generation != generation)
                    {
                        return;
                    }
                    if (pending_ >= 0 && pending_ != index)
                    {
                        player_->releaseBuffer(generation,
                                               pending_); // never shown, a newer one is here
                    }
                    pending_ = index;
                    update();
                });
        updateSize();
    }
    emit playerChanged();
}

void VideoItem::updateSize()
{
    if (player_ && window())
    {
        player_->setVideoSize((size() * window()->effectiveDevicePixelRatio()).toSize());
    }
}

void VideoItem::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.size() != before.size())
    {
        updateSize();
        update();
    }
}

void VideoItem::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange || change == ItemDevicePixelRatioHasChanged)
    {
        updateSize();
        update();
    }
}

QSGNode* VideoItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    // The GUI thread is paused here, so members can be read safely.
    if (!probed_)
    {
        probed_ = true;
        const QByteArray node = RenderNodeProbe::run();
        QMetaObject::invokeMethod(
            this,
            [this, node]
            {
                emit ready(node);
            },
            Qt::QueuedConnection);
    }
    auto* node = static_cast<VideoNode*>(old);
    if (pending_ >= 0)
    {
        if (!node)
        {
            node = new VideoNode;
            node->setFiltering(QSGTexture::Linear);
        }
        const int previous = node->generation == generation_ ? node->shown : -1;
        std::map<int, std::unique_ptr<OpenBuffer>> outdated;
        if (node->generation != generation_)
        {
            outdated.swap(node->open); // closed below, once the node no longer uses its texture
            node->generation = generation_;
        }
        auto& open = node->open[pending_];
        if (!open)
        {
            open = std::make_unique<OpenBuffer>(buffers_.at(pending_), window());
        }
        QSGTexture* texture = open->texture(window());
        if (!texture)
        {
            pending_ = -1;
            delete node;
            return nullptr;
        }
        node->setTexture(texture);
        node->markDirty(QSGNode::DirtyMaterial);
        node->shown = pending_;
        pending_ = -1;
        if (previous >= 0 && previous != node->shown)
        {
            const int generation = open->info().generation;
            QMetaObject::invokeMethod(
                this,
                [this, generation, previous]
                {
                    if (player_)
                    {
                        player_->releaseBuffer(generation, previous);
                    }
                },
                Qt::QueuedConnection);
        }
    }
    if (node)
    {
        node->setRect(boundingRect());
    }
    return node;
}

} // namespace fezbeky
