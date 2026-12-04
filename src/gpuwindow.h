#pragma once

#include <QElapsedTimer>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWindow>
#include <QThread>
#include <atomic>

class QOpenGLContext;
class QOffscreenSurface;

// Background load: renders the shader into an offscreen framebuffer as fast as the GPU can,
// independent of display vsync (which Wayland enforces on the visible window).
class GpuBurner : public QThread {
public:
    enum Load { Light, Medium, Heavy, Extreme };
    static QString loadName(Load l);
    static QString loadDescription(Load l);

    explicit GpuBurner(Load load);
    ~GpuBurner() override;

    void requestStop() { m_stop = true; }
    void setLoad(Load load);
    Load load() const { return m_load; }
    double passesPerSec() const { return m_pps; }  // full-screen 1080p passes
    bool failed() const { return m_failed; }

protected:
    void run() override;

private:
    QOpenGLContext *m_ctx = nullptr;
    QOffscreenSurface *m_surface = nullptr;
    std::atomic<bool> m_stop{false}, m_failed{false};
    std::atomic<Load> m_load{Heavy};
    std::atomic<double> m_duty{1.0}, m_pps{0.0};  // duty: 0..1 share of GPU time
    std::atomic<int> m_samples{1};
};

// Optional visible renderer, for spotting artifacts. The real load is the GpuBurner, which must
// outlive this window.
class GpuWindow : public QOpenGLWindow, protected QOpenGLExtraFunctions {
    Q_OBJECT
public:
    explicit GpuWindow(const GpuBurner *burner);
    ~GpuWindow() override;

    double fps() const { return m_fps; }

signals:
    void closed();

protected:
    void initializeGL() override;
    void paintGL() override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;

private:
    QOpenGLShaderProgram *m_prog = nullptr;
    QOpenGLVertexArrayObject m_vao;
    QElapsedTimer m_time, m_fpsTimer;
    const GpuBurner *m_burner;
    int m_frames = 0;
    double m_fps = 0;
    QString m_renderer;
    bool m_failed = false;
    QString m_error;
};
