#include "gpuwindow.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QPainter>
#include <QSurfaceFormat>
#include <QVector2D>

namespace {

const char *kVert = R"(#version 330 core
void main() {
    // Fullscreen triangle generated from gl_VertexID, so no vertex buffer is needed.
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Raymarched Mandelbulb: heavy ALU + transcendental load on every pixel.
const char *kFrag = R"(#version 330 core
out vec4 fragColor;
uniform vec2  uRes;
uniform float uTime;
uniform int   uSteps;    // ray-march steps
uniform int   uSamples;  // supersamples per axis

float de(vec3 p, out float trap) {
    vec3 z = p;
    float dr = 1.0, r = 0.0;
    float power = 8.0 + 2.0 * sin(uTime * 0.15);
    trap = 1e9;
    for (int i = 0; i < 12; ++i) {
        r = max(length(z), 1e-6);
        if (r > 2.0) break;
        float theta = acos(clamp(z.z / r, -1.0, 1.0)) * power + uTime * 0.3;
        float phi   = atan(z.y, z.x) * power;
        dr = pow(r, power - 1.0) * power * dr + 1.0;
        z = pow(r, power) * vec3(sin(theta) * cos(phi), sin(phi) * sin(theta), cos(theta)) + p;
        trap = min(trap, dot(z, z));
    }
    return 0.5 * log(r) * r / dr;
}

vec3 normalAt(vec3 p) {
    float t;
    const vec2 e = vec2(0.0008, 0.0);
    return normalize(vec3(de(p + e.xyy, t) - de(p - e.xyy, t),
                          de(p + e.yxy, t) - de(p - e.yxy, t),
                          de(p + e.yyx, t) - de(p - e.yyx, t)));
}

vec3 render(vec2 frag) {
    vec2 uv = (frag - 0.5 * uRes) / uRes.y;
    float a = uTime * 0.25;
    vec3 ro = vec3(2.6 * cos(a), 0.8 * sin(uTime * 0.17), 2.6 * sin(a));
    vec3 fw = normalize(-ro);
    vec3 rt = normalize(cross(vec3(0, 1, 0), fw));
    vec3 up = cross(fw, rt);
    vec3 rd = normalize(fw * 1.6 + uv.x * rt + uv.y * up);

    float t = 0.0, trap = 0.0;
    int i;
    for (i = 0; i < uSteps; ++i) {
        float d = de(ro + rd * t, trap);
        if (d < 0.0005 * t) break;
        t += d;
        if (t > 6.0) break;
    }
    vec3 bg = mix(vec3(0.02, 0.02, 0.05), vec3(0.15, 0.05, 0.02), uv.y + 0.5);
    if (t > 6.0 || i == uSteps) return bg + 0.4 * vec3(1.0, 0.4, 0.1) * float(i) / float(uSteps);

    vec3 p = ro + rd * t;
    vec3 n = normalAt(p);
    vec3 l = normalize(vec3(0.6, 0.8, -0.4));
    float diff = max(dot(n, l), 0.0);
    float ao = 1.0 - float(i) / float(uSteps);
    vec3 base = 0.5 + 0.5 * cos(6.2831 * (vec3(0.0, 0.33, 0.67) + clamp(trap, 0.0, 1.0) + uTime * 0.05));
    vec3 col = base * (0.15 + 0.85 * diff) * ao;
    col += pow(max(dot(reflect(rd, n), l), 0.0), 24.0) * 0.6;
    return col;
}

void main() {
    vec3 col = vec3(0.0);
    for (int sy = 0; sy < uSamples; ++sy)
        for (int sx = 0; sx < uSamples; ++sx)
            col += render(gl_FragCoord.xy + (vec2(sx, sy) + 0.5) / float(uSamples) - 0.5);
    col /= float(uSamples * uSamples);
    fragColor = vec4(pow(col, vec3(0.4545)), 1.0);
}
)";

QSurfaceFormat glFormat()
{
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    return fmt;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// GpuBurner

GpuBurner::GpuBurner()
{
    // Surface and context must be created in the GUI thread, then the context moves to the worker.
    m_surface = new QOffscreenSurface;
    m_surface->setFormat(glFormat());
    m_surface->create();
    m_ctx = new QOpenGLContext;
    m_ctx->setFormat(glFormat());
    if (!m_ctx->create())
        m_failed = true;
    m_ctx->moveToThread(this);
}

GpuBurner::~GpuBurner()
{
    requestStop();
    wait();
    delete m_ctx;
    delete m_surface;
}

void GpuBurner::run()
{
    auto finish = [this] { m_ctx->moveToThread(QCoreApplication::instance()->thread()); };
    if (m_failed || !m_ctx->makeCurrent(m_surface)) {
        m_failed = true;
        qWarning("GPU burner: could not make offscreen GL context current");
        finish();
        return;
    }
    QOpenGLExtraFunctions *f = m_ctx->extraFunctions();

    {
        QOpenGLShaderProgram prog;
        if (!prog.addShaderFromSourceCode(QOpenGLShader::Vertex, kVert) ||
            !prog.addShaderFromSourceCode(QOpenGLShader::Fragment, kFrag) || !prog.link()) {
            m_failed = true;
            qWarning("GPU burner shader failed: %s", qPrintable(prog.log()));
            m_ctx->doneCurrent();
            finish();
            return;
        }

        constexpr int W = 1920, H = 1080;
        GLuint tex = 0, fbo = 0, vao = 0;
        f->glGenTextures(1, &tex);
        f->glBindTexture(GL_TEXTURE_2D, tex);
        f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        f->glGenFramebuffers(1, &fbo);
        f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        f->glGenVertexArrays(1, &vao);
        f->glBindVertexArray(vao);
        f->glViewport(0, 0, W, H);

        prog.bind();
        prog.setUniformValue("uRes", QVector2D(W, H));
        prog.setUniformValue("uSteps", 128);
        const int timeLoc = prog.uniformLocation("uTime");

        auto waitFence = [&](GLsync s) {
            while (f->glClientWaitSync(s, GL_SYNC_FLUSH_COMMANDS_BIT, 200'000'000) == GL_TIMEOUT_EXPIRED && !m_stop) {}
            f->glDeleteSync(s);
        };

        int passes = 1;
        GLsync inflight = nullptr;
        QElapsedTimer clock, rateClock;
        clock.start();
        rateClock.start();
        qint64 lastEnd = 0, ratePasses = 0;

        while (!m_stop) {
            const double duty = m_duty;
            prog.setUniformValue("uSamples", m_samples.load());
            const qint64 batchStart = clock.nsecsElapsed();
            for (int i = 0; i < passes; ++i) {
                f->glUniform1f(timeLoc, float(clock.elapsed() / 1000.0) + i * 0.0001f);
                f->glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            GLsync fence = f->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            f->glFlush();

            qint64 batchNs;
            if (duty >= 0.99) {
                // Keep one batch queued so the GPU never idles: wait only for the previous one.
                if (inflight)
                    waitFence(inflight);
                inflight = fence;
                const qint64 now = clock.nsecsElapsed();
                batchNs = now - lastEnd;  // steady state: GPU time per batch
                lastEnd = now;
            } else {
                if (inflight) { waitFence(inflight); inflight = nullptr; }
                waitFence(fence);
                const qint64 now = clock.nsecsElapsed();
                batchNs = now - batchStart;
                QThread::usleep(qMin<qint64>(200'000, qint64(batchNs * (1.0 / duty - 1.0) / 1000)));
                lastEnd = clock.nsecsElapsed();
            }

            // Aim for ~10 ms batches: long enough to keep the GPU fed, short enough that the
            // desktop compositor gets GPU time in between (no stutter, no driver timeouts).
            if (batchNs < 6'000'000 && passes < 4096)
                passes += std::max(1, passes / 2);
            else if (batchNs > 16'000'000 && passes > 1)
                passes = std::max(1, passes * 2 / 3);

            ratePasses += passes;
            if (rateClock.elapsed() >= 1000) {
                m_pps = ratePasses * 1000.0 / rateClock.restart();
                ratePasses = 0;
            }
        }
        if (inflight)
            waitFence(inflight);
        m_pps = 0;

        prog.release();
        f->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        f->glDeleteVertexArrays(1, &vao);
        f->glDeleteFramebuffers(1, &fbo);
        f->glDeleteTextures(1, &tex);
    }
    m_ctx->doneCurrent();
    finish();
}

// ---------------------------------------------------------------------------------------------
// GpuWindow

QString GpuWindow::loadName(Load l)
{
    switch (l) {
    case Light:   return "Light";
    case Medium:  return "Medium";
    case Heavy:   return "Heavy";
    case Extreme: return "Extreme";
    }
    return {};
}

QString GpuWindow::loadDescription(Load l)
{
    switch (l) {
    case Light:   return "Only the visible window, limited by vsync (partial load)";
    case Medium:  return "Background renderer at ~50 % duty cycle";
    case Heavy:   return "Background renderer at 100 %, no vsync (full load)";
    case Extreme: return "Like Heavy, with 2×2 supersampling per pixel";
    }
    return {};
}

GpuWindow::GpuWindow(Load load)
{
    setFormat(glFormat());
    setTitle("Stresser — GPU load");
    resize(1280, 720);
    setLoad(load);
}

GpuWindow::~GpuWindow()
{
    stopBurner();
    makeCurrent();
    delete m_prog;
    m_vao.destroy();
    doneCurrent();
}

void GpuWindow::stopBurner()
{
    delete m_burner;  // the destructor stops and joins the thread
    m_burner = nullptr;
}

void GpuWindow::setLoad(Load load)
{
    m_load = load;
    if (load == Light) {
        stopBurner();
        return;
    }
    if (!m_burner) {
        m_burner = new GpuBurner;
        m_burner->start();
    }
    m_burner->setDuty(load == Medium ? 0.5 : 1.0);
    m_burner->setSamples(load == Extreme ? 2 : 1);
}

void GpuWindow::initializeGL()
{
    initializeOpenGLFunctions();
    m_renderer = QString::fromLatin1(reinterpret_cast<const char *>(glGetString(GL_RENDERER)));

    m_prog = new QOpenGLShaderProgram;
    if (!m_prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVert) ||
        !m_prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kFrag) || !m_prog->link()) {
        m_failed = true;
        m_error = m_prog->log();
        qWarning("GPU shader failed: %s", qPrintable(m_error));
    }
    m_vao.create();

    // Animate continuously: queue a new frame as soon as one is presented (vsync-paced).
    connect(this, &QOpenGLWindow::frameSwapped, this, qOverload<>(&QPaintDeviceWindow::update));
    m_time.start();
    m_fpsTimer.start();
}

void GpuWindow::paintGL()
{
    const qreal dpr = devicePixelRatio();
    const int w = int(width() * dpr), h = int(height() * dpr);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_failed) {
        m_prog->bind();
        m_prog->setUniformValue("uRes", QVector2D(w, h));
        m_prog->setUniformValue("uTime", float(m_time.elapsed() / 1000.0));
        m_prog->setUniformValue("uSteps", 128);
        m_prog->setUniformValue("uSamples", m_load == Extreme ? 2 : 1);
        m_vao.bind();
        glDrawArrays(GL_TRIANGLES, 0, 3);
        m_vao.release();
        m_prog->release();
    }

    ++m_frames;
    if (m_fpsTimer.elapsed() >= 1000) {
        m_fps = m_frames * 1000.0 / m_fpsTimer.restart();
        m_frames = 0;
    }

    QString burn = m_burner ? (m_burner->failed() ? QString("background renderer FAILED (see terminal)")
                                                  : QString("background: %1 passes/s @1080p").arg(m_burner->passesPerSec(), 0, 'f', 0))
                            : QString("background: off");
    QPainter painter(this);
    QFont font = painter.font();
    font.setPointSize(11);
    font.setBold(true);
    painter.setFont(font);
    QString hud = m_failed ? "Shader error — see terminal\n" + m_error.left(300)
                           : QString("%1 FPS   %2×%3   load: %4\n%5\n%6\nF11 fullscreen · Esc stop")
                                 .arg(m_fps, 0, 'f', 1).arg(w).arg(h).arg(loadName(m_load), burn, m_renderer);
    QRect box(12, 12, 560, 88);
    painter.fillRect(box.adjusted(-6, -4, 6, 4), QColor(0, 0, 0, 140));
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, hud);
}

void GpuWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F11 || (e->key() == Qt::Key_Return && e->modifiers() & Qt::AltModifier)) {
        if (windowStates() & Qt::WindowFullScreen)
            showNormal();
        else
            showFullScreen();
    } else if (e->key() == Qt::Key_Escape) {
        close();
    } else {
        QOpenGLWindow::keyPressEvent(e);
    }
}

bool GpuWindow::event(QEvent *e)
{
    if (e->type() == QEvent::Close)
        emit closed();
    return QOpenGLWindow::event(e);
}
