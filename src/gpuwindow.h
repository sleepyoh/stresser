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
    GpuBurner();
    ~GpuBurner() override;

    void requestStop() { m_stop = true; }
    void setDuty(double d) { m_duty = d; }            // 0..1 share of GPU time
    void setSamples(int s) { m_samples = s; }
    double passesPerSec() const { return m_pps; }
    bool failed() const { return m_failed; }

protected:
    void run() override;

private:
    QOpenGLContext *m_ctx = nullptr;
    QOffscreenSurface *m_surface = nullptr;
    std::atomic<bool> m_stop{false}, m_failed{false};
    std::atomic<double> m_duty{1.0}, m_pps{0.0};
    std::atomic<int> m_samples{1};
};

class GpuWindow : public QOpenGLWindow, protected QOpenGLExtraFunctions {
    Q_OBJECT
public:
    enum Load { Light, Medium, Heavy, Extreme };

    explicit GpuWindow(Load load);
    ~GpuWindow() override;

    void setLoad(Load load);
    double fps() const { return m_fps; }
    // Full-screen 1080p passes per second done by the background burner (0 when idle).
    double burnRate() const { return m_burner ? m_burner->passesPerSec() : 0.0; }
    static QString loadName(Load l);
    static QString loadDescription(Load l);

signals:
    void closed();

protected:
    void initializeGL() override;
    void paintGL() override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;

private:
    void stopBurner();

    QOpenGLShaderProgram *m_prog = nullptr;
    QOpenGLVertexArrayObject m_vao;
    QElapsedTimer m_time, m_fpsTimer;
    Load m_load;
    GpuBurner *m_burner = nullptr;
    int m_frames = 0;
    double m_fps = 0;
    QString m_renderer;
    bool m_failed = false;
    QString m_error;
};
