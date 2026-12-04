#pragma once

#include "cpustress.h"
#include "gpuwindow.h"
#include "memstress.h"
#include "runlog.h"
#include "sensors.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>

#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;
class Graph;
class CoreBars;
class LogView;
class NetPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    QWidget *buildControls();
    QWidget *buildCpuCard();
    QWidget *buildGpuCard();
    QWidget *buildMemCard();

    void tick();
    void updateUi(const Snapshot &s);
    void trackRun(const Snapshot &s);
    void startTest();
    void stopTest(const QString &reason);
    void setControlsEnabled(bool on);
    void showRenderer(bool on);
    void toggleLog();
    void openLog(const QString &path);
    void logTest(bool on);
    void logRow(const Snapshot &s);

    Sensors m_sensors;
    CpuStress m_cpu;
    MemStress m_mem;
    RunLog m_log;
    QElapsedTimer m_logClock;
    QPointer<LogView> m_logView;
    bool m_logIsAuto = false;  // started by a test, so it stops with it
    std::unique_ptr<GpuBurner> m_burner;  // the GPU load
    QPointer<GpuWindow> m_gpu;            // optional visible renderer
    QTimer *m_timer = nullptr;

    // Controls
    QCheckBox *m_cpuOn, *m_gpuOn, *m_gpuRender, *m_memOn, *m_logTests;
    QSpinBox *m_threads, *m_cpuLimit, *m_gpuLimit, *m_memSize;
    QComboBox *m_cpuMode, *m_gpuLoad, *m_duration, *m_memMode;
    QPushButton *m_startBtn, *m_logBtn;
    QLabel *m_logLabel, *m_timeLabel, *m_status;

    // CPU card
    QLabel *m_cpuTemp, *m_cpuUsage, *m_cpuClock, *m_cpuPower, *m_cpuTempsDetail;
    CoreBars *m_coreBars;
    Graph *m_cpuGraph;

    // GPU card
    QLabel *m_gpuTemp, *m_gpuTempsDetail, *m_gpuBusy, *m_gpuPower, *m_gpuClock, *m_gpuFps;
    Graph *m_gpuGraph, *m_gpuPowerGraph;

    // Memory card
    QLabel *m_memLabel, *m_swapLabel, *m_vramLabel, *m_memTest;
    QProgressBar *m_memBar, *m_swapBar, *m_vramBar;
    Graph *m_memGraph;

    NetPanel *m_net;

    // Run state
    bool m_running = false;
    QElapsedTimer m_runClock;
    int m_runSeconds = 0;  // 0 = unlimited
    bool m_runCpu = false, m_runGpu = false, m_runMem = false;
    double m_memTestGiB = 0, m_swapAtStartMiB = NAN, m_memGBs = NAN;
    bool m_swapGrew = false;
    std::uint64_t m_memLastBytes = 0;
    QElapsedTimer m_memRateClock;
    int m_cpuOverTicks = 0, m_gpuOverTicks = 0;
    struct Peaks {
        double cpuTemp = NAN, cpuPower = NAN, gpuJunction = NAN, gpuEdge = NAN, gpuMem = NAN, gpuPower = NAN;
        double cpuClockSum = 0, gpuClockSum = 0, fpsSum = 0, passSum = 0;
        int cpuClockN = 0, gpuClockN = 0, fpsN = 0, passN = 0;
    } m_peaks;
};
