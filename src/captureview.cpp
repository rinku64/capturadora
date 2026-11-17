#include "captureview.h"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QQuickWindow>
#include <QSGRenderNode>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <drm_fourcc.h>

#include <deque>
#include <map>

// From GLES2/gl2ext.h, which clashes with the GL headers Qt pulls in.
#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif
using ImageTargetTexture = void (*)(GLenum target, void *image);

namespace {

const char *kVertex = R"(#version 300 es
in vec2 position;
in vec2 coord;
uniform mat4 matrix;
out vec2 uv;
void main() {
    uv = coord;
    gl_Position = matrix * vec4(position, 0.0, 1.0);
})";

// The GPU already turns YUYV into colour when it samples the imported buffer.
const char *kDirect = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
uniform samplerExternalOES picture;
uniform float opacity;
in vec2 uv;
out vec4 colour;
void main() {
    colour = vec4(texture(picture, uv).rgb, 1.0) * opacity;
})";

// Fallback: the YUYV bytes arrive as an RGBA texture half as wide (each texel
// is Y0 U Y1 V for two pixels). BT.709, limited (TV) range, like the console sends.
const char *kUpload = R"(#version 300 es
precision highp float;
uniform sampler2D picture;
uniform float width;
uniform float opacity;
in vec2 uv;
out vec4 colour;
void main() {
    float x = uv.x * width;
    vec4 pair = texelFetch(picture, ivec2(int(x) / 2, int(uv.y * float(textureSize(picture, 0).y))), 0);
    float y = (mod(floor(x), 2.0) < 1.0 ? pair.r : pair.b) * 255.0;
    float cb = pair.g * 255.0 - 128.0, cr = pair.a * 255.0 - 128.0;
    float l = (y - 16.0) * 1.164384;
    vec3 rgb = vec3(l + 1.792741 * cr, l - 0.213249 * cb - 0.532909 * cr, l + 2.112402 * cb) / 255.0;
    colour = vec4(clamp(rgb, 0.0, 1.0), 1.0) * opacity;
})";

class VideoNode : public QSGRenderNode {
public:
    ~VideoNode() override { releaseResources(); }

    // Which way the last frame was drawn; read while the GUI thread is blocked.
    const char *path() const { return m_reported; }

    // Called with the GUI thread blocked, between frames.
    void set(std::shared_ptr<const Frame> frame, const QRectF &rect) {
        m_rect = rect;
        if (frame && frame != m_frame) {
            // Keep the last few drawn frames: the GPU may still be reading the
            // previous one when the next is queued. Older ones go back to the driver.
            if (m_frame)
                m_held.push_back(m_frame);
            while (m_held.size() > 2)
                m_held.pop_front();
            m_frame = std::move(frame);
        } else if (!frame) {
            m_frame.reset();
            m_held.clear();
        }
    }

    StateFlags changedStates() const override {
        return DepthState | StencilState | ScissorState | ColorState | BlendState | CullState | ViewportState
             | RenderTargetState;
    }
    RenderingFlags flags() const override { return BoundedRectRendering | DepthAwareRendering | OpaqueRendering; }
    QRectF rect() const override { return m_rect; }

    void releaseResources() override {
        QOpenGLContext *context = QOpenGLContext::currentContext();
        if (!context)
            return;
        dropImages();
        auto *gl = context->extraFunctions();
        if (m_uploadTexture)
            gl->glDeleteTextures(1, &m_uploadTexture);
        for (GLuint program : {m_directProgram, m_uploadProgram})
            if (program)
                gl->glDeleteProgram(program);
        if (m_buffer)
            gl->glDeleteBuffers(1, &m_buffer);
        if (m_vao)
            gl->glDeleteVertexArrays(1, &m_vao);
        m_uploadTexture = m_directProgram = m_uploadProgram = m_buffer = m_vao = 0;
    }

    void render(const RenderState *state) override {
        QOpenGLContext *context = QOpenGLContext::currentContext();
        if (!m_frame || !context)   // only OpenGL can draw this; anything else shows nothing rather than crash
            return;
        auto *gl = context->extraFunctions();
        if (!m_vao && !setUp(gl))
            return;

        GLuint program = 0;
        if (!m_directFailed && m_frame->dmabuf() >= 0 && bindDirect(gl)) {
            program = m_directProgram;
        } else {
            uploadFrame(gl);
            program = m_uploadProgram;
        }
        m_reported = program == m_directProgram ? "direct" : "upload";
        const Uniforms &u = program == m_directProgram ? m_directUniforms : m_uploadUniforms;

        const float x0 = m_rect.left(), y0 = m_rect.top(), x1 = m_rect.right(), y1 = m_rect.bottom();
        const float quad[] = {x0, y0, 0, 0, x1, y0, 1, 0, x0, y1, 0, 1, x1, y1, 1, 1};
        gl->glBindVertexArray(m_vao);
        gl->glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
        gl->glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof quad, quad);
        gl->glUseProgram(program);
        const QMatrix4x4 mvp = *state->projectionMatrix() * *matrix();
        gl->glUniformMatrix4fv(u.matrix, 1, GL_FALSE, mvp.constData());
        gl->glUniform1f(u.opacity, float(inheritedOpacity()));
        if (u.width >= 0)
            gl->glUniform1f(u.width, float(m_frame->width));
        gl->glUniform1i(u.picture, 0);
        gl->glDisable(GL_BLEND);
        gl->glDisable(GL_DEPTH_TEST);
        gl->glDisable(GL_CULL_FACE);
        gl->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        gl->glBindVertexArray(0);
    }

private:
    static GLuint compile(QOpenGLExtraFunctions *gl, const char *fragment) {
        auto shader = [gl](GLenum type, const char *source) {
            const GLuint s = gl->glCreateShader(type);
            gl->glShaderSource(s, 1, &source, nullptr);
            gl->glCompileShader(s);
            GLint ok = 0;
            gl->glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char log[1024] = {};
                gl->glGetShaderInfoLog(s, sizeof log, nullptr, log);
                qWarning("capturadora: shader: %s", log);
            }
            return ok ? s : 0u;
        };
        const GLuint vs = shader(GL_VERTEX_SHADER, kVertex), fs = shader(GL_FRAGMENT_SHADER, fragment);
        if (!vs || !fs)
            return 0;
        const GLuint program = gl->glCreateProgram();
        gl->glAttachShader(program, vs);
        gl->glAttachShader(program, fs);
        gl->glBindAttribLocation(program, 0, "position");
        gl->glBindAttribLocation(program, 1, "coord");
        gl->glLinkProgram(program);
        gl->glDeleteShader(vs);
        gl->glDeleteShader(fs);
        GLint ok = 0;
        gl->glGetProgramiv(program, GL_LINK_STATUS, &ok);
        return ok ? program : 0;
    }

    bool setUp(QOpenGLExtraFunctions *gl) {
        m_directProgram = compile(gl, kDirect);
        m_uploadProgram = compile(gl, kUpload);
        m_directFailed = !m_directProgram;
        if (!m_uploadProgram)
            return false;
        auto locate = [gl](GLuint program) {
            if (!program)
                return Uniforms{};
            return Uniforms{gl->glGetUniformLocation(program, "matrix"), gl->glGetUniformLocation(program, "opacity"),
                            gl->glGetUniformLocation(program, "width"), gl->glGetUniformLocation(program, "picture")};
        };
        m_directUniforms = locate(m_directProgram);
        m_uploadUniforms = locate(m_uploadProgram);
        gl->glGenVertexArrays(1, &m_vao);
        gl->glBindVertexArray(m_vao);
        gl->glGenBuffers(1, &m_buffer);
        gl->glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
        gl->glBufferData(GL_ARRAY_BUFFER, 16 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        gl->glEnableVertexAttribArray(0);
        gl->glEnableVertexAttribArray(1);
        gl->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
        gl->glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void *>(2 * sizeof(float)));
        gl->glBindVertexArray(0);
        return true;
    }

    // Each driver buffer becomes one EGL image and texture, made once per
    // streaming session and reused for every frame that lands in that buffer.
    bool bindDirect(QOpenGLExtraFunctions *gl) {
        static const auto createImage = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        static const auto targetTexture = reinterpret_cast<ImageTargetTexture>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
        if (!createImage || !targetTexture) {
            m_directFailed = true;
            return false;
        }
        if (m_frame->session->serial != m_imagesSerial) {
            dropImages();
            m_imagesSerial = m_frame->session->serial;
        }
        auto found = m_images.find(m_frame->index);
        if (found == m_images.end()) {
            const EGLint attributes[] = {
                EGL_WIDTH, m_frame->width, EGL_HEIGHT, m_frame->height,
                EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_YUYV,
                EGL_DMA_BUF_PLANE0_FD_EXT, m_frame->dmabuf(),
                EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                EGL_DMA_BUF_PLANE0_PITCH_EXT, m_frame->stride,
                EGL_YUV_COLOR_SPACE_HINT_EXT, EGL_ITU_REC709_EXT,
                EGL_SAMPLE_RANGE_HINT_EXT, EGL_YUV_NARROW_RANGE_EXT,
                EGL_NONE};
            const EGLDisplay display = eglGetCurrentDisplay();
            const EGLImageKHR image = createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes);
            if (image == EGL_NO_IMAGE_KHR) {
                qWarning("capturadora: the GPU can't read the capture buffer directly (EGL 0x%x); uploading instead",
                         eglGetError());
                m_directFailed = true;
                return false;
            }
            GLuint texture = 0;
            gl->glGenTextures(1, &texture);
            gl->glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
            gl->glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl->glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl->glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl->glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            targetTexture(GL_TEXTURE_EXTERNAL_OES, image);
            found = m_images.emplace(m_frame->index, Image{image, texture}).first;
        }
        gl->glActiveTexture(GL_TEXTURE0);
        gl->glBindTexture(GL_TEXTURE_EXTERNAL_OES, found->second.texture);
        return true;
    }

    void uploadFrame(QOpenGLExtraFunctions *gl) {
        const int texels = m_frame->width / 2;
        gl->glActiveTexture(GL_TEXTURE0);
        if (!m_uploadTexture || m_uploadSize != QSize(texels, m_frame->height)) {
            if (!m_uploadTexture)
                gl->glGenTextures(1, &m_uploadTexture);
            gl->glBindTexture(GL_TEXTURE_2D, m_uploadTexture);
            gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texels, m_frame->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            m_uploadSize = QSize(texels, m_frame->height);
        }
        gl->glBindTexture(GL_TEXTURE_2D, m_uploadTexture);
        if (m_uploadedStamp != m_frame->stampNs) {
            gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, m_frame->stride / 4);
            gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texels, m_frame->height, GL_RGBA, GL_UNSIGNED_BYTE, m_frame->data());
            gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            m_uploadedStamp = m_frame->stampNs;
        }
    }

    void dropImages() {
        static const auto destroyImage = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        QOpenGLContext *context = QOpenGLContext::currentContext();
        for (auto &[index, image] : m_images) {
            if (context)
                context->extraFunctions()->glDeleteTextures(1, &image.texture);
            if (destroyImage)
                destroyImage(eglGetCurrentDisplay(), image.image);
        }
        m_images.clear();
    }

    struct Image { EGLImageKHR image; GLuint texture; };
    struct Uniforms { GLint matrix = -1, opacity = -1, width = -1, picture = -1; };

    std::shared_ptr<const Frame> m_frame;
    std::deque<std::shared_ptr<const Frame>> m_held;
    QRectF m_rect;
    std::map<unsigned, Image> m_images;
    quint64 m_imagesSerial = 0;
    bool m_directFailed = false;
    GLuint m_directProgram = 0, m_uploadProgram = 0, m_vao = 0, m_buffer = 0, m_uploadTexture = 0;
    QSize m_uploadSize;
    qint64 m_uploadedStamp = 0;
    const char *m_reported = "";
    Uniforms m_directUniforms, m_uploadUniforms;
};

} // namespace

CaptureView::CaptureView(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void CaptureView::setCapture(Capture *capture) {
    if (m_capture == capture)
        return;
    if (m_capture)
        disconnect(m_capture, nullptr, this, nullptr);
    m_capture = capture;
    // A new frame only asks for a redraw; the render thread picks the newest
    // when it gets there, so frames never queue up behind each other.
    if (m_capture)
        connect(m_capture, &Capture::frameReady, this, &QQuickItem::update, Qt::QueuedConnection);
    emit captureChanged();
    update();
}

void CaptureView::setPath(const QString &path) {
    if (m_path == path)
        return;
    m_path = path;
    emit pathChanged();
}

QRectF CaptureView::fit(const QSizeF &picture, const QRectF &area) {
    if (picture.isEmpty() || area.isEmpty())
        return {};
    const QSizeF size = picture.scaled(area.size(), Qt::KeepAspectRatio);
    return QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
}

QSGNode *CaptureView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    auto *node = old ? static_cast<VideoNode *>(old) : new VideoNode;
    // Runs on the render thread with the GUI thread blocked: reading m_path is
    // safe, changing it (and notifying QML) has to happen on the GUI thread.
    if (const QString path = QString::fromLatin1(node->path()); path != m_path)
        QMetaObject::invokeMethod(this, [this, path] { setPath(path); }, Qt::QueuedConnection);
    auto frame = m_capture ? m_capture->latest() : nullptr;
    node->set(frame, frame ? fit(QSizeF(frame->width, frame->height), boundingRect()) : QRectF());
    node->markDirty(QSGNode::DirtyMaterial);
    return node;
}
