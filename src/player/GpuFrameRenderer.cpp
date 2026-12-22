// SPDX-License-Identifier: MIT
#include "player/FrameRenderer.hpp"

#include <QElapsedTimer>

#include <array>
#include <cstring>
#include <stdexcept>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <gbm.h>
#include <mpv/render_gl.h>

namespace fezbeky
{

// mpv draws with OpenGL into textures whose memory is shared with the UI as dma-bufs.
class GpuFrameRenderer : public FrameRenderer
{
public:
    GpuFrameRenderer(mpv_handle* mpv, const std::string& renderNode)
    {
        try
        {
            openDisplay(renderNode);
            createMpvContext(mpv);
        }
        catch (...)
        {
            release();
            throw;
        }
    }

    ~GpuFrameRenderer() override
    {
        release();
    }

    mpv_render_context* context() const override
    {
        return context_;
    }

    std::vector<BufferInfo> resize(QSize size) override
    {
        deleteTargets();
        size_ = size;
        std::vector<BufferInfo> result;
        for (Target& target : targets_)
        {
            glGenTextures(1, &target.texture);
            glBindTexture(GL_TEXTURE_2D, target.texture);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, size.width(), size.height());
            glGenFramebuffers(1, &target.framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   target.texture, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            {
                throw std::runtime_error("cannot create a video framebuffer");
            }
            result.push_back(exportTexture(target.texture));
        }
        return result;
    }

    PlaybackStats::Drawing render(int buffer) override
    {
        mpv_opengl_fbo target{
            static_cast<int>(targets_.at(static_cast<size_t>(buffer)).framebuffer), size_.width(),
            size_.height(), 0};
        int flip = 0;
        int dontWait = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_FLIP_Y, &flip},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &dontWait},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        QElapsedTimer timer;
        timer.start();
        markTime(0);
        mpv_render_context_render(context_, params);
        markTime(1);
        PlaybackStats::Drawing drawing;
        drawing.prepareNs = timer.nsecsElapsed();
        // The UI must never see a half-drawn frame. Waiting here only holds up this process.
        glFinish();
        drawing.finishNs = timer.nsecsElapsed() - drawing.prepareNs;
        drawing.cardNs = markedNs();
        return drawing;
    }

private:
    struct Target
    {
        GLuint texture = 0;
        GLuint framebuffer = 0;
    };

    // The card notes the time when it gets to this point of its work. Not a query of the elapsed
    // time: mpv uses those, and only one can run at once.
    void markTime(std::size_t which)
    {
        if (queryCounter_)
        {
            queryCounter_(marks_[which], GL_TIMESTAMP_EXT);
        }
    }

    // Between the two marks, or -1. Only after glFinish, or it would have to wait.
    qint64 markedNs() const
    {
        if (!queryCounter_)
        {
            return -1;
        }
        GLint disjoint = 0; // set if the card changed its clock meanwhile
        glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
        GLuint64 begin = 0;
        GLuint64 end = 0;
        queryResult_(marks_[0], GL_QUERY_RESULT, &begin);
        queryResult_(marks_[1], GL_QUERY_RESULT, &end);
        return disjoint || end < begin ? -1 : static_cast<qint64>(end - begin);
    }

    void prepareMarks()
    {
        const auto* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (!extensions || !std::strstr(extensions, "GL_EXT_disjoint_timer_query"))
        {
            return;
        }
        queryResult_ = load<PFNGLGETQUERYOBJECTUI64VEXTPROC>("glGetQueryObjectui64vEXT");
        const auto counter = load<PFNGLQUERYCOUNTEREXTPROC>("glQueryCounterEXT");
        const auto bits = load<PFNGLGETQUERYIVEXTPROC>("glGetQueryivEXT");
        GLint precision = 0;
        if (bits)
        {
            bits(GL_TIMESTAMP_EXT, GL_QUERY_COUNTER_BITS_EXT, &precision);
        }
        if (queryResult_ && counter && precision > 0)
        {
            glGenQueries(static_cast<GLsizei>(marks_.size()), marks_.data());
            queryCounter_ = counter;
        }
    }

    template <typename Function> static Function load(const char* name)
    {
        return reinterpret_cast<Function>(eglGetProcAddress(name));
    }

    void openDisplay(const std::string& renderNode)
    {
        node_.reset(::open(renderNode.c_str(), O_RDWR | O_CLOEXEC));
        decodingNode_.reset(::open(renderNode.c_str(), O_RDWR | O_CLOEXEC));
        gbm_ = node_.isValid() ? gbm_create_device(node_.get()) : nullptr;
        if (!gbm_ || !decodingNode_.isValid())
        {
            throw std::runtime_error("cannot open graphics device " + renderNode);
        }
        display_ = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, gbm_, nullptr);
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr))
        {
            throw std::runtime_error("cannot start EGL on " + renderNode);
        }
        const char* extensions = eglQueryString(display_, EGL_EXTENSIONS);
        for (const char* needed : {"EGL_MESA_image_dma_buf_export", "EGL_KHR_gl_texture_2D_image",
                                   "EGL_KHR_surfaceless_context", "EGL_KHR_no_config_context"})
        {
            if (!std::strstr(extensions, needed))
            {
                throw std::runtime_error(std::string("graphics driver lacks ") + needed);
            }
        }
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
        gl_ = eglCreateContext(display_, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
        if (gl_ == EGL_NO_CONTEXT || !eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, gl_))
        {
            throw std::runtime_error("cannot create an OpenGL ES 3 context");
        }
        createImage_ = load<PFNEGLCREATEIMAGEKHRPROC>("eglCreateImageKHR");
        destroyImage_ = load<PFNEGLDESTROYIMAGEKHRPROC>("eglDestroyImageKHR");
        queryExport_ = load<PFNEGLEXPORTDMABUFIMAGEQUERYMESAPROC>("eglExportDMABUFImageQueryMESA");
        export_ = load<PFNEGLEXPORTDMABUFIMAGEMESAPROC>("eglExportDMABUFImageMESA");
        prepareMarks();
    }

    void createMpvContext(mpv_handle* mpv)
    {
        mpv_opengl_init_params init{[](void*, const char* name)
                                    {
                                        return reinterpret_cast<void*>(eglGetProcAddress(name));
                                    },
                                    nullptr};
        // Lets mpv use the same device for hardware decoding.
        mpv_opengl_drm_params_v2 drm{-1, -1, -1, nullptr, decodingNode_.get()};
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
            {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &init},
            {MPV_RENDER_PARAM_DRM_DISPLAY_V2, &drm},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        if (const int error = mpv_render_context_create(&context_, mpv, params); error < 0)
        {
            throw std::runtime_error(std::string("OpenGL renderer: ") + mpv_error_string(error));
        }
    }

    BufferInfo exportTexture(GLuint texture)
    {
        const auto buffer = reinterpret_cast<EGLClientBuffer>(static_cast<quintptr>(texture));
        const EGLImageKHR image =
            createImage_(display_, gl_, EGL_GL_TEXTURE_2D_KHR, buffer, nullptr);
        if (image == EGL_NO_IMAGE_KHR)
        {
            throw std::runtime_error("cannot share a video texture");
        }
        int fourcc = 0;
        int planes = 0;
        EGLuint64KHR modifier = 0;
        std::array<int, MessageChannel::kMaxFds> fds{-1, -1, -1, -1};
        std::array<EGLint, MessageChannel::kMaxFds> strides{};
        std::array<EGLint, MessageChannel::kMaxFds> offsets{};
        bool ok = queryExport_(display_, image, &fourcc, &planes, &modifier) && planes >= 1 &&
                  planes <= MessageChannel::kMaxFds;
        ok = ok && export_(display_, image, fds.data(), strides.data(), offsets.data());
        destroyImage_(display_, image);
        if (!ok)
        {
            throw std::runtime_error("cannot export a video texture");
        }

        BufferInfo info;
        QCborArray layout;
        for (size_t i = 0; i < static_cast<size_t>(planes); ++i)
        {
            // Planes that live in the same memory may come back without a descriptor of their own.
            const int fd = fds[i] >= 0 ? fds[i] : ::fcntl(fds[0], F_DUPFD_CLOEXEC, 0);
            info.fds.emplace_back(fd);
            layout.append(QCborArray{offsets[i], strides[i]});
        }
        info.description = {{QStringLiteral("kind"), QStringLiteral("dmabuf")},
                            {QStringLiteral("fourcc"), fourcc},
                            {QStringLiteral("modifier"), static_cast<qint64>(modifier)},
                            {QStringLiteral("planes"), layout}};
        return info;
    }

    void deleteTargets()
    {
        for (Target& target : targets_)
        {
            glDeleteFramebuffers(1, &target.framebuffer);
            glDeleteTextures(1, &target.texture);
            target = {};
        }
    }

    void release()
    {
        if (context_)
        {
            mpv_render_context_free(context_);
        }
        if (gl_ != EGL_NO_CONTEXT)
        {
            deleteTargets();
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(display_, gl_);
        }
        if (display_ != EGL_NO_DISPLAY)
        {
            eglTerminate(display_);
        }
        if (gbm_)
        {
            gbm_device_destroy(gbm_);
        }
    }

    UniqueFd node_;
    // Opened separately for the decoding driver. The kernel numbers a card's memory per open file,
    // so with one file for both, the drawing driver could free pictures still being decoded.
    UniqueFd decodingNode_;
    gbm_device* gbm_ = nullptr;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext gl_ = EGL_NO_CONTEXT;
    mpv_render_context* context_ = nullptr;
    std::array<Target, kBufferCount> targets_{};
    QSize size_;
    std::array<GLuint, 2> marks_{};                   // freed with the context
    PFNGLQUERYCOUNTEREXTPROC queryCounter_ = nullptr; // null if the card can't tell the time
    PFNGLGETQUERYOBJECTUI64VEXTPROC queryResult_ = nullptr;
    PFNEGLCREATEIMAGEKHRPROC createImage_ = nullptr;
    PFNEGLDESTROYIMAGEKHRPROC destroyImage_ = nullptr;
    PFNEGLEXPORTDMABUFIMAGEQUERYMESAPROC queryExport_ = nullptr;
    PFNEGLEXPORTDMABUFIMAGEMESAPROC export_ = nullptr;
};

std::unique_ptr<FrameRenderer> FrameRenderer::createGpu(mpv_handle* mpv,
                                                        const std::string& renderNode)
{
    return std::make_unique<GpuFrameRenderer>(mpv, renderNode);
}

} // namespace fezbeky
