// SPDX-License-Identifier: MIT
#include "ui/VideoItem.hpp"

#include <QDebug>
#include <QPointer>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QSysInfo>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>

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
        if (const auto* card = std::get_if<CardMemoryLayout>(&buffer_->layout))
        {
            openGpu(*card, window);
        }
        else
        {
            openShared(std::get<SharedMemoryLayout>(buffer_->layout));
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

    // Why there is no texture, for the log.
    QString problem() const
    {
        return problem_;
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
    void openShared(const SharedMemoryLayout& layout)
    {
        // The player may have been upset by a damaged video, so what it says is checked. Reading
        // past the end of the memory would crash the window (SIGBUS). This is done once for each
        // buffer, not for each picture.
        const qint64 height = buffer_->size.height();
        struct stat file = {};
        if (buffer_->fds.empty() || buffer_->size.isEmpty() ||
            layout.stride / 4 < buffer_->size.width() ||
            ::fstat(buffer_->fds[0].get(), &file) != 0 ||
            file.st_size / height < layout.stride) // dividing can't overflow
        {
            problem_ = QStringLiteral("the window got an incomplete buffer");
            return;
        }
        const int seals = ::fcntl(buffer_->fds[0].get(), F_GET_SEALS);
        if (seals < 0 || (seals & F_SEAL_SHRINK) == 0)
        {
            problem_ = QStringLiteral("the window got memory that could still shrink");
            return;
        }
        stride_ = layout.stride;
        bytes_ = static_cast<size_t>(stride_ * height);
        void* mapped = ::mmap(nullptr, bytes_, PROT_READ, MAP_SHARED, buffer_->fds[0].get(), 0);
        if (mapped == MAP_FAILED)
        {
            problem_ = QStringLiteral("the window can't open shared memory");
            return;
        }
        memory_ = mapped;
    }

    void openGpu(const CardMemoryLayout& layout, QQuickWindow* window)
    {
        const auto createImage =
            reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        const auto destroyImage =
            reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        const auto bindImage = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
            eglGetProcAddress("glEGLImageTargetTexture2DOES"));
        if (!createImage || !destroyImage || !bindImage ||
            layout.planes.size() != buffer_->fds.size())
        {
            problem_ = QStringLiteral("the window can't use the graphics card's pictures");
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

        constexpr quint64 kUnknownModifier = 0x00ffffffffffffffULL;
        std::vector<EGLint> attributes{EGL_WIDTH,
                                       buffer_->size.width(),
                                       EGL_HEIGHT,
                                       buffer_->size.height(),
                                       EGL_LINUX_DRM_FOURCC_EXT,
                                       layout.fourcc};
        for (size_t i = 0; i < buffer_->fds.size(); ++i)
        {
            const CardMemoryLayout::Plane& plane = layout.planes[i];
            attributes.insert(attributes.end(), {kFd[i], buffer_->fds[i].get(), kOffset[i],
                                                 plane.offset, kPitch[i], plane.stride});
            if (layout.modifier != kUnknownModifier)
            {
                attributes.insert(attributes.end(),
                                  {kLow[i], static_cast<EGLint>(layout.modifier & 0xffffffff),
                                   kHigh[i], static_cast<EGLint>(layout.modifier >> 32)});
            }
        }
        attributes.push_back(EGL_NONE);

        const EGLDisplay display = eglGetCurrentDisplay();
        const EGLImageKHR image =
            createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes.data());
        if (image == EGL_NO_IMAGE_KHR)
        {
            problem_ = QStringLiteral("the window can't open the graphics card's pictures (EGL "
                                      "error 0x%1)")
                           .arg(eglGetError(), 0, 16);
            return;
        }
        glGenTextures(1, &name_);
        glBindTexture(GL_TEXTURE_2D, name_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glGetError(); // forgets an earlier one
        bindImage(GL_TEXTURE_2D, image);
        const GLenum error = glGetError();
        destroyImage(display, image);
        if (error != GL_NO_ERROR)
        {
            problem_ = QStringLiteral("the window can't show the graphics card's pictures (OpenGL "
                                      "error 0x%1)")
                           .arg(error, 0, 16);
            return;
        }
        texture_.reset(
            QNativeInterface::QSGOpenGLTexture::fromNative(name_, window, buffer_->size));
    }

    std::shared_ptr<VideoBuffer> buffer_;
    std::unique_ptr<QSGTexture> texture_;
    QString problem_;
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
    static QByteArray node()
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

    // The card and everything that decides how fast it is. Some drivers are part of the kernel.
    static QByteArray card()
    {
        QByteArray name;
        for (const GLenum part : {GL_VENDOR, GL_RENDERER, GL_VERSION})
        {
            name += QByteArray(reinterpret_cast<const char*>(glGetString(part))) + "; ";
        }
        return name + QSysInfo::kernelVersion().toUtf8();
    }
};

} // namespace

VideoItem::VideoItem(QQuickItem* parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    clock_.start();
}

VideoItem::~VideoItem()
{
    logShown();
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
                        shown_.addSkipped();
                        player_->releaseBuffer(generation,
                                               pending_); // never shown, a newer one is here
                    }
                    pending_ = index;
                    ofThisFile_ = true;
                    update();
                });
        connect(player_, &PlayerSupervisor::stopped, this,
                [this]
                {
                    // The next player counts from 1 again, and would take an answer about one of
                    // these for its own. The picture on screen stays.
                    buffers_.clear();
                    ++generation_;
                    pending_ = -1;
                });
        connect(player_, &PlayerSupervisor::loaded, this,
                [this]
                {
                    logShown();
                    shown_.begin();
                    start_.begin(clock_.nsecsElapsed());
                    ofThisFile_ = false;
                    startLogged_ = false;
                });
        connect(player_, &PlayerSupervisor::propertyChanged, this,
                [this](const QString& name, const QVariant& value)
                {
                    if (name == u"pause" && value.toBool())
                    {
                        start_.end();
                    }
                });
        updateSize();
    }
    emit playerChanged();
}

void VideoItem::noteStart()
{
    if (!ofThisFile_ || startLogged_)
    {
        return;
    }
    if (!start_.isComplete())
    {
        start_.addPicture(clock_.nsecsElapsed());
    }
    if (start_.isComplete())
    {
        startLogged_ = true;
        if (const QString text = start_.text(); !text.isEmpty())
        {
            qInfo().noquote() << "Start in the window:" << text;
        }
    }
}

void VideoItem::logShown()
{
    if (const QString text = shown_.text(); !text.isEmpty())
    {
        qInfo().noquote() << "Shown in the window:" << text;
    }
    shown_.begin();
}

void VideoItem::timeDrawing(QQuickWindow* window)
{
    // On the render thread, so the window may outlive this item.
    const auto began = std::make_shared<QElapsedTimer>();
    connect(
        window, &QQuickWindow::beforeSynchronizing, window,
        [began]
        {
            began->start();
        },
        Qt::DirectConnection);
    connect(
        window, &QQuickWindow::frameSwapped, window,
        [began, drawing = drawingNs_]
        {
            *drawing = began->isValid() ? began->nsecsElapsed() : 0;
        },
        Qt::DirectConnection);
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
    if (change == ItemSceneChange && data.window)
    {
        timeDrawing(data.window);
    }
    if (change == ItemVisibleHasChanged && !data.boolValue)
    {
        logShown(); // the user left the player
    }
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
        const QByteArray node = RenderNodeProbe::node();
        const QByteArray card = node.isEmpty() ? QByteArray() : RenderNodeProbe::card();
        QMetaObject::invokeMethod(
            this,
            [this, node, card]
            {
                emit ready(node, card);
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
        const qint64 began = clock_.nsecsElapsed();
        auto& open = node->open[pending_];
        if (!open)
        {
            open = std::make_unique<OpenBuffer>(buffers_.at(pending_), window());
        }
        QSGTexture* texture = open->texture(window());
        if (!texture)
        {
            qWarning().noquote() << "No picture:" << open->problem();
            QMetaObject::invokeMethod(
                this,
                [this, current = generation_, generation = open->info().generation,
                 reason = open->problem()]
                {
                    if (player_ && current == generation_)
                    {
                        player_->rejectBuffers(generation, reason);
                    }
                },
                Qt::QueuedConnection);
            pending_ = -1;
            delete node;
            return nullptr;
        }
        noteStart();
        if (ofThisFile_)
        {
            if (*drawingNs_ > 0)
            {
                shown_.addDrawing(*drawingNs_);
            }
            shown_.addPicture(began, clock_.nsecsElapsed() - began);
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
                [this, current = generation_, generation, previous]
                {
                    if (player_ && current == generation_)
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
