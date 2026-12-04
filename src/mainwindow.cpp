#include "mainwindow.h"
#include "diskpanel.h"
#include "graph.h"
#include "logview.h"
#include "netpanel.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString fmt(double v, int decimals, const QString &unit)
{
    return std::isnan(v) ? QStringLiteral("—") : QString::number(v, 'f', decimals) + unit;
}

double maxNan(double a, double b)
{
    if (std::isnan(a)) return b;
    if (std::isnan(b)) return a;
    return std::max(a, b);
}

QString mmss(qint64 secs)
{
    return QString("%1:%2").arg(secs / 60).arg(secs % 60, 2, 10, QChar('0'));
}

QLabel *bigLabel()
{
    auto *l = new QLabel("—");
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 2.4);
    f.setBold(true);
    l->setFont(f);
    return l;
}

void setTempColor(QLabel *l, double t, double warn, double hot)
{
    const char *c = std::isnan(t) ? "" : t >= hot ? "color:#e5484d;" : t >= warn ? "color:#f5a524;" : "color:#46a758;";
    l->setStyleSheet(c);
}

QLabel *valueLabel() { auto *l = new QLabel("—"); l->setTextInteractionFlags(Qt::TextSelectableByMouse); return l; }

}  // namespace

MainWindow::MainWindow()
{
    setWindowTitle("Stresser");

    auto *central = new QWidget;
    auto *root = new QVBoxLayout(central);
    root->addWidget(buildControls());

    auto *cards = new QHBoxLayout;
    cards->addWidget(buildCpuCard(), 3);
    cards->addWidget(buildGpuCard(), 3);
    cards->addWidget(buildMemCard(), 2);
    root->addLayout(cards, 1);

    // Independent of the stress run, so they can also be used while the system is under load.
    auto *speed = new QHBoxLayout;
    speed->addWidget(new DiskPanel, 1);
    speed->addWidget(m_net = new NetPanel, 1);
    root->addLayout(speed);

    m_status = new QLabel("Ready. Choose what to stress and press Start.");
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(m_status);

    setCentralWidget(central);
    resize(1280, 710);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::tick);
    m_timer->start();
    QTimer::singleShot(250, this, &MainWindow::tick);
}

MainWindow::~MainWindow()
{
    m_cpu.stop();
    delete m_gpu;
}

QWidget *MainWindow::buildControls()
{
    auto *box = new QGroupBox("Test");
    auto *g = new QGridLayout(box);

    m_cpuOn = new QCheckBox("CPU");
    m_cpuOn->setChecked(true);
    m_threads = new QSpinBox;
    m_threads->setRange(1, std::max(1, QThread::idealThreadCount()));
    m_threads->setValue(QThread::idealThreadCount());
    m_threads->setSuffix(" threads");
    m_cpuMode = new QComboBox;
    m_cpuMode->addItem("AVX2", CpuStress::Avx2);
    m_cpuMode->addItem("Scalar", CpuStress::Scalar);
    m_cpuMode->setCurrentIndex(m_cpuMode->findData(CpuStress::Scalar));
    m_cpuMode->setEnabled(CpuStress::avx2Supported());

    m_gpuOn = new QCheckBox("GPU");
    m_gpuOn->setChecked(true);
    m_gpuLoad = new QComboBox;
    for (auto l : {GpuBurner::Light, GpuBurner::Medium, GpuBurner::Heavy, GpuBurner::Extreme})
    {
        m_gpuLoad->addItem(GpuBurner::loadName(l), l);
        m_gpuLoad->setItemData(m_gpuLoad->count() - 1, GpuBurner::loadDescription(l), Qt::ToolTipRole);
    }
    m_gpuLoad->setCurrentIndex(GpuBurner::Heavy);
    connect(m_gpuLoad, &QComboBox::currentIndexChanged, this, [this] {
        if (m_burner)
            m_burner->setLoad(GpuBurner::Load(m_gpuLoad->currentData().toInt()));
    });
    m_gpuRender = new QCheckBox("Renderer");
    m_gpuRender->setToolTip("Also show the rendering in a window, to look for artifacts (e.g. when overclocking).\n"
                            "Not needed for full load. Can be switched during a run.");
    connect(m_gpuRender, &QCheckBox::toggled, this, &MainWindow::showRenderer);

    m_memOn = new QCheckBox("RAM");
    m_memOn->setChecked(false);  // fills most of RAM, so opt-in
    m_memSize = new QSpinBox;
    {
        const Snapshot s = m_sensors.read();
        const int totalGiB = std::max(1, int(s.memTotalMiB / 1024.0));
        const int freeGiB = int((s.memTotalMiB - s.memUsedMiB) / 1024.0);
        m_memSize->setRange(1, totalGiB);
        m_memSize->setValue(std::max(1, int(freeGiB * 0.8)));
    }
    m_memSize->setSuffix(" GiB");
    m_memSize->setToolTip("How much RAM to test. Capped at start to what is free, so nothing gets swapped out.");
    m_memMode = new QComboBox;
    m_memMode->addItem("Verify patterns (find errors)", MemStress::Verify);
    m_memMode->addItem("Bandwidth (max load)", MemStress::Bandwidth);
    m_memMode->setItemData(0, "Writes test patterns and reads them back; stops on the first error", Qt::ToolTipRole);
    m_memMode->setItemData(1, "Streams through the memory as fast as possible, no checking", Qt::ToolTipRole);

    m_duration = new QComboBox;
    for (int m : {1, 5, 10, 15, 30, 60})
        m_duration->addItem(QString("%1 min").arg(m), m * 60);
    m_duration->addItem("Unlimited", 0);
    m_duration->setCurrentIndex(1);

    m_cpuLimit = new QSpinBox;
    m_cpuLimit->setRange(0, 120);
    m_cpuLimit->setValue(95);
    m_cpuLimit->setSuffix(" °C");
    m_cpuLimit->setSpecialValueText("off");
    m_gpuLimit = new QSpinBox;
    m_gpuLimit->setRange(0, 125);
    m_gpuLimit->setValue(105);
    m_gpuLimit->setSuffix(" °C");
    m_gpuLimit->setSpecialValueText("off");

    m_startBtn = new QPushButton("Start");
    m_startBtn->setMinimumWidth(140);
    m_startBtn->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);  // as tall as the row
    QFont bf = m_startBtn->font();
    bf.setBold(true);
    m_startBtn->setFont(bf);
    connect(m_startBtn, &QPushButton::clicked, this, [this] {
        if (m_running)
            stopTest("Stopped by user");
        else
            startTest();
    });

    m_timeLabel = new QLabel("—");
    m_timeLabel->setAlignment(Qt::AlignCenter);
    QFont tf = m_timeLabel->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.3);
    tf.setFamily("monospace");
    m_timeLabel->setFont(tf);

    g->addWidget(m_cpuOn, 0, 0);
    g->addWidget(m_threads, 0, 1);
    g->addWidget(m_cpuMode, 0, 2);
    g->addWidget(new QLabel("Stop if CPU ≥"), 0, 3, Qt::AlignRight);
    g->addWidget(m_cpuLimit, 0, 4);

    g->addWidget(m_gpuOn, 1, 0);
    g->addWidget(m_gpuRender, 1, 1);
    g->addWidget(m_gpuLoad, 1, 2);
    g->addWidget(new QLabel("Stop if GPU hotspot ≥"), 1, 3, Qt::AlignRight);
    g->addWidget(m_gpuLimit, 1, 4);

    g->addWidget(m_memOn, 2, 0);
    g->addWidget(m_memSize, 2, 1);
    g->addWidget(m_memMode, 2, 2);

    g->addWidget(m_timeLabel, 2, 3, 1, 2);
    g->addWidget(new QLabel("Duration:"), 2, 5, Qt::AlignRight);
    g->addWidget(m_duration, 2, 6);
    g->addWidget(m_startBtn, 2, 7);

    m_logTests = new QCheckBox("Log tests");
    m_logTests->setToolTip("Log every stress test automatically, from start to stop.\nA log you started yourself just keeps going.");
    connect(m_logTests, &QCheckBox::toggled, this, [this](bool on) {
        if (m_running)
            logTest(on);
    });
    m_logBtn = new QPushButton("Start logging");
    m_logBtn->setToolTip("Save temperatures, clocks, power and load once per second, as a CSV file in Documents/Stresser.\n"
                         "Works with or without a stress test, e.g. while gaming.");
    connect(m_logBtn, &QPushButton::clicked, this, &MainWindow::toggleLog);
    m_logLabel = new QLabel;
    connect(m_logLabel, &QLabel::linkActivated, this, &MainWindow::openLog);
    if (!RunLog::saved().isEmpty())
        m_logLabel->setText(QString("<a href=\"%1\">Open logs</a>").arg(RunLog::saved().first().toHtmlEscaped()));
    m_logLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    g->addWidget(m_logLabel, 0, 5, 1, 3);
    g->addWidget(m_logTests, 1, 5, 1, 2, Qt::AlignRight);
    g->addWidget(m_logBtn, 1, 7);
    g->setColumnStretch(2, 1);
    return box;
}

QWidget *MainWindow::buildCpuCard()
{
    auto *box = new QGroupBox("CPU — " + (m_sensors.cpuName().isEmpty() ? QString("unknown") : m_sensors.cpuName()));
    auto *v = new QVBoxLayout(box);

    auto *top = new QHBoxLayout;
    m_cpuTemp = bigLabel();
    m_cpuUsage = bigLabel();
    top->addWidget(m_cpuTemp);
    top->addStretch();
    top->addWidget(m_cpuUsage);
    v->addLayout(top);

    auto *form = new QFormLayout;
    form->addRow("Clock (avg / max):", m_cpuClock = valueLabel());
    form->addRow("Package power:", m_cpuPower = valueLabel());
    form->addRow("Sensors:", m_cpuTempsDetail = valueLabel());
    v->addLayout(form);

    m_coreBars = new CoreBars;
    v->addWidget(m_coreBars);

    m_cpuGraph = new Graph("Temperature & usage", "°C / %", 100);
    m_cpuGraph->addSeries("Temp", QColor("#e5484d"));
    m_cpuGraph->addSeries("Usage", QColor("#3e8ed0"));
    v->addWidget(m_cpuGraph, 1);
    return box;
}

QWidget *MainWindow::buildGpuCard()
{
    auto *box = new QGroupBox("GPU — " + (m_sensors.gpuName().isEmpty() ? QString("no amdgpu found") : m_sensors.gpuName()));
    auto *v = new QVBoxLayout(box);

    auto *top = new QHBoxLayout;
    m_gpuTemp = bigLabel();
    m_gpuBusy = bigLabel();
    top->addWidget(m_gpuTemp);
    top->addStretch();
    top->addWidget(m_gpuBusy);
    v->addLayout(top);

    auto *form = new QFormLayout;
    form->addRow("Edge / hotspot / mem:", m_gpuTempsDetail = valueLabel());
    form->addRow("Power:", m_gpuPower = valueLabel());
    form->addRow("Clock / fan:", m_gpuClock = valueLabel());
    form->addRow("Render:", m_gpuFps = valueLabel());
    v->addLayout(form);

    m_gpuGraph = new Graph("Temperature & load", "°C / %", 100);
    m_gpuGraph->addSeries("Hotspot", QColor("#e5484d"));
    m_gpuGraph->addSeries("Edge", QColor("#f5a524"));
    m_gpuGraph->addSeries("Busy", QColor("#3e8ed0"));
    v->addWidget(m_gpuGraph, 1);

    m_gpuPowerGraph = new Graph("Power", "W", 100);
    m_gpuPowerGraph->addSeries("Power", QColor("#8e4ec6"));
    v->addWidget(m_gpuPowerGraph, 1);
    return box;
}

QWidget *MainWindow::buildMemCard()
{
    auto *box = new QGroupBox("Memory");
    auto *v = new QVBoxLayout(box);

    auto addBar = [&](const QString &title, QLabel *&label, QProgressBar *&bar) {
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel(title));
        row->addStretch();
        row->addWidget(label = valueLabel());
        v->addLayout(row);
        bar = new QProgressBar;
        bar->setRange(0, 1000);
        bar->setTextVisible(false);
        v->addWidget(bar);
    };
    addBar("RAM", m_memLabel, m_memBar);
    addBar("Swap", m_swapLabel, m_swapBar);
    addBar("VRAM", m_vramLabel, m_vramBar);

    auto *testRow = new QHBoxLayout;
    testRow->addWidget(new QLabel("RAM test"));
    testRow->addStretch();
    testRow->addWidget(m_memTest = valueLabel());
    m_memTest->setText("idle");
    v->addLayout(testRow);

    m_memGraph = new Graph("Used & test speed", "% / GB/s", 100);
    m_memGraph->addSeries("RAM", QColor("#46a758"));
    m_memGraph->addSeries("VRAM", QColor("#8e4ec6"));
    m_memGraph->addSeries("GB/s", QColor("#3e8ed0"));
    v->addWidget(m_memGraph, 1);
    return box;
}

void MainWindow::tick()
{
    const Snapshot s = m_sensors.read();
    updateUi(s);
    if (m_log.active())
        logRow(s);  // before trackRun, so the reading that triggers a safety stop is logged too
    if (m_running)
        trackRun(s);
}

void MainWindow::updateUi(const Snapshot &s)
{
    // CPU
    m_cpuTemp->setText(fmt(s.cpuTemp, 1, " °C"));
    setTempColor(m_cpuTemp, s.cpuTemp, 75, 88);
    m_cpuUsage->setText(fmt(s.cpuUsage, 0, " %"));
    m_cpuClock->setText(fmt(s.cpuClockAvgMHz / 1000.0, 2, " GHz") + "  /  " + fmt(s.cpuClockMaxMHz / 1000.0, 2, " GHz"));
    m_cpuPower->setText(std::isnan(s.cpuPowerW) ? "— (RAPL is root-only, see README)" : fmt(s.cpuPowerW, 1, " W"));
    QStringList temps;
    for (const auto &t : s.cpuTemps)
        temps << t.first + " " + fmt(t.second, 1, "°");
    m_cpuTempsDetail->setText(temps.isEmpty() ? "—" : temps.join("   "));
    m_coreBars->setValues(s.coreUsage);
    m_cpuGraph->addSample({s.cpuTemp, s.cpuUsage});

    // GPU
    const double hot = std::isnan(s.gpuJunction) ? s.gpuEdge : s.gpuJunction;
    m_gpuTemp->setText(fmt(hot, 0, " °C"));
    setTempColor(m_gpuTemp, hot, 85, 100);
    m_gpuBusy->setText(fmt(s.gpuBusy, 0, " %"));
    m_gpuTempsDetail->setText(fmt(s.gpuEdge, 0, " °C") + "  /  " + fmt(s.gpuJunction, 0, " °C") + "  /  " +
                              fmt(s.gpuMem, 0, " °C"));
    m_gpuPower->setText(fmt(s.gpuPowerW, 0, " W") + "  of  " + fmt(s.gpuPowerCapW, 0, " W cap"));
    m_gpuClock->setText(fmt(s.gpuClockMHz, 0, " MHz") + "  /  " + fmt(s.gpuFanRpm, 0, " RPM"));
    m_gpuFps->setText(!m_burner ? QString("idle")
                                : QString("%1 passes/s (%2)").arg(m_burner->passesPerSec(), 0, 'f', 0).arg(m_gpuLoad->currentText()) +
                                      (m_gpu ? QString(", window %1 FPS").arg(m_gpu->fps(), 0, 'f', 0) : QString()));
    m_gpuGraph->addSample({s.gpuJunction, s.gpuEdge, s.gpuBusy});
    if (!std::isnan(s.gpuPowerCapW))
        m_gpuPowerGraph->setYMax(s.gpuPowerCapW);
    m_gpuPowerGraph->addSample({s.gpuPowerW});

    // Memory
    auto pct = [](double used, double total) { return total > 0 ? 100.0 * used / total : NAN; };
    auto gib = [](double mib) { return fmt(mib / 1024.0, 1, ""); };
    auto setBar = [](QProgressBar *b, double p) { b->setValue(std::isnan(p) ? 0 : int(p * 10)); };
    const double memPct = pct(s.memUsedMiB, s.memTotalMiB);
    const double vramPct = pct(s.vramUsedMiB, s.vramTotalMiB);
    m_memLabel->setText(gib(s.memUsedMiB) + " / " + gib(s.memTotalMiB) + " GiB");
    m_swapLabel->setText(gib(s.swapUsedMiB) + " / " + gib(s.swapTotalMiB) + " GiB");
    m_vramLabel->setText(gib(s.vramUsedMiB) + " / " + gib(s.vramTotalMiB) + " GiB");
    setBar(m_memBar, memPct);
    setBar(m_swapBar, pct(s.swapUsedMiB, s.swapTotalMiB));
    setBar(m_vramBar, vramPct);
    if (m_mem.running()) {
        const std::uint64_t bytes = m_mem.bytesProcessed();
        if (m_memRateClock.isValid() && m_memRateClock.elapsed() > 0)
            m_memGBs = double(bytes - m_memLastBytes) / (m_memRateClock.restart() / 1000.0) / 1e9;
        else
            m_memRateClock.start();
        m_memLastBytes = bytes;
        const std::uint64_t errs = m_mem.errors();
        m_memTest->setText(QString("%1 GiB · %2 · pass %3 · %4")
                               .arg(m_memTestGiB, 0, 'f', 1)
                               .arg(fmt(m_memGBs, 1, " GB/s"))
                               .arg(m_mem.passes(), 0, 'f', 1)
                               .arg(m_memMode->currentData().toInt() == MemStress::Verify
                                        ? QString("%1 error%2").arg(errs).arg(errs == 1 ? "" : "s")
                                        : QString("no checking")));
        m_memTest->setStyleSheet(errs ? "color:#e5484d; font-weight:bold;" : "");
    } else {
        m_memGBs = NAN;
    }
    m_memGraph->addSample({memPct, vramPct, m_memGBs});

    m_net->setTraffic(s.netDownBps, s.netUpBps);
}

// Starts or stops the automatic log of a stress test; leaves a manually started log alone.
void MainWindow::logTest(bool on)
{
    if (on && !m_log.active()) {
        toggleLog();
        m_logIsAuto = m_log.active();
    } else if (!on && m_logIsAuto) {
        toggleLog();
    }
}

void MainWindow::toggleLog()
{
    m_logIsAuto = false;
    if (m_log.active()) {
        m_log.stop();
        m_logLabel->setText(QString("Logged %1 · <a href=\"%2\">Open log</a>")
                                .arg(mmss(m_logClock.elapsed() / 1000), m_log.path().toHtmlEscaped()));
        m_logBtn->setText("Start logging");
    } else if (m_log.start()) {
        m_logClock.start();
        m_logLabel->setText("Logging 0:00");
        m_logBtn->setText("Stop logging");
    } else {
        m_logLabel->setText("Could not create the log file");
    }
}

void MainWindow::openLog(const QString &path)
{
    if (!m_logView)
        m_logView = new LogView(this);
    m_logView->open(path);
    m_logView->show();
    m_logView->raise();
    m_logView->activateWindow();
}

void MainWindow::logRow(const Snapshot &s)
{
    const qint64 el = m_logClock.elapsed() / 1000;
    m_logLabel->setText("Logging " + mmss(el));
    m_log.addRow(el, {{"stress_test", m_running ? 1 : 0},
                      {"cpu_temp_c", s.cpuTemp}, {"cpu_usage_pct", s.cpuUsage}, {"cpu_clock_avg_mhz", s.cpuClockAvgMHz},
                      {"cpu_clock_max_mhz", s.cpuClockMaxMHz}, {"cpu_power_w", s.cpuPowerW},
                      {"gpu_edge_c", s.gpuEdge}, {"gpu_hotspot_c", s.gpuJunction}, {"gpu_mem_c", s.gpuMem},
                      {"gpu_busy_pct", s.gpuBusy}, {"gpu_power_w", s.gpuPowerW}, {"gpu_clock_mhz", s.gpuClockMHz},
                      {"gpu_fan_rpm", s.gpuFanRpm}, {"gpu_passes_per_s", m_burner ? m_burner->passesPerSec() : NAN},
                      {"ram_used_mib", s.memUsedMiB}, {"swap_used_mib", s.swapUsedMiB}, {"vram_used_mib", s.vramUsedMiB},
                      {"ram_test_gb_per_s", m_memGBs}, {"ram_test_errors", m_mem.running() ? double(m_mem.errors()) : NAN},
                      {"net_down_mbit", s.netDownBps / 1e6}, {"net_up_mbit", s.netUpBps / 1e6}});
}

void MainWindow::trackRun(const Snapshot &s)
{
    auto &p = m_peaks;
    p.cpuTemp = maxNan(p.cpuTemp, s.cpuTemp);
    p.cpuPower = maxNan(p.cpuPower, s.cpuPowerW);
    p.gpuJunction = maxNan(p.gpuJunction, s.gpuJunction);
    p.gpuEdge = maxNan(p.gpuEdge, s.gpuEdge);
    p.gpuMem = maxNan(p.gpuMem, s.gpuMem);
    p.gpuPower = maxNan(p.gpuPower, s.gpuPowerW);
    if (m_cpu.running() && !std::isnan(s.cpuClockAvgMHz)) { p.cpuClockSum += s.cpuClockAvgMHz; ++p.cpuClockN; }
    if (m_burner && !std::isnan(s.gpuClockMHz)) { p.gpuClockSum += s.gpuClockMHz; ++p.gpuClockN; }
    if (m_gpu && m_gpu->fps() > 0) { p.fpsSum += m_gpu->fps(); ++p.fpsN; }
    if (m_burner && m_burner->passesPerSec() > 0) { p.passSum += m_burner->passesPerSec(); ++p.passN; }

    if (m_burner && m_burner->failed()) {
        stopTest("GPU LOAD FAILED (details in the terminal)");
        return;
    }

    if (m_runMem) {
        if (m_mem.errors() > 0) {
            stopTest("MEMORY ERROR " + m_mem.firstError());
            return;
        }
        // Swap growing during the test means the system ran short and pages are going to disk.
        if (!std::isnan(m_swapAtStartMiB) && s.swapUsedMiB - m_swapAtStartMiB > 256 && !m_swapGrew) {
            m_swapGrew = true;
            m_status->setText(m_status->text() + "  ⚠ Swap is growing: lower the RAM test size.");
        }
    }

    // Safety limits: two readings in a row above the limit, so one bad reading can't stop the test.
    const int cpuLim = m_cpuLimit->value(), gpuLim = m_gpuLimit->value();
    const double gpuHot = std::isnan(s.gpuJunction) ? s.gpuEdge : s.gpuJunction;
    m_cpuOverTicks = (cpuLim > 0 && s.cpuTemp >= cpuLim) ? m_cpuOverTicks + 1 : 0;
    m_gpuOverTicks = (gpuLim > 0 && gpuHot >= gpuLim) ? m_gpuOverTicks + 1 : 0;
    if (m_cpuOverTicks >= 2) {
        stopTest(QString("SAFETY STOP: CPU reached %1 °C (limit %2 °C)").arg(s.cpuTemp, 0, 'f', 1).arg(cpuLim));
        return;
    }
    if (m_gpuOverTicks >= 2) {
        stopTest(QString("SAFETY STOP: GPU hotspot reached %1 °C (limit %2 °C)").arg(gpuHot, 0, 'f', 0).arg(gpuLim));
        return;
    }

    const qint64 el = m_runClock.elapsed() / 1000;
    if (m_runSeconds > 0) {
        if (el >= m_runSeconds) {
            stopTest("Completed");
            return;
        }
        m_timeLabel->setText(mmss(el) + "  (" + mmss(m_runSeconds - el) + " left)");
    } else {
        m_timeLabel->setText(mmss(el) + "  (unlimited)");
    }
}

void MainWindow::startTest()
{
    const bool cpu = m_cpuOn->isChecked(), gpu = m_gpuOn->isChecked(), mem = m_memOn->isChecked();
    if (!cpu && !gpu && !mem) {
        m_status->setText("Choose CPU, GPU, RAM, or any combination.");
        return;
    }

    // RAM first: it is the part that can fail to start (not enough free memory).
    QString memNote;
    if (mem) {
        const Snapshot s = m_sensors.read();
        const double freeMiB = s.memTotalMiB - s.memUsedMiB;
        const double maxMiB = freeMiB - 1536;  // leave headroom for the desktop and other apps
        double wantMiB = m_memSize->value() * 1024.0;
        if (maxMiB < 1024) {
            m_status->setText(QString("Not enough free RAM for a memory test (%1 GiB free).").arg(freeMiB / 1024.0, 0, 'f', 1));
            return;
        }
        if (wantMiB > maxMiB) {
            wantMiB = maxMiB;
            memNote = QString(" (RAM test capped to %1 GiB, what is free)").arg(maxMiB / 1024.0, 0, 'f', 1);
        }
        QString err;
        if (!m_mem.start(std::size_t(wantMiB) * 1024 * 1024, QThread::idealThreadCount(),
                         MemStress::Mode(m_memMode->currentData().toInt()), &err)) {
            m_status->setText("RAM test could not start: " + err);
            return;
        }
        m_memTestGiB = wantMiB / 1024.0;
        m_swapAtStartMiB = s.swapUsedMiB;
        m_swapGrew = false;
        m_memLastBytes = 0;
        m_memRateClock.invalidate();
    }

    m_peaks = {};
    m_cpuOverTicks = m_gpuOverTicks = 0;
    m_runSeconds = m_duration->currentData().toInt();
    m_runCpu = cpu;
    m_runGpu = gpu;
    m_runMem = mem;
    m_runClock.start();
    m_running = true;
    logTest(m_logTests->isChecked());

    if (cpu)
        m_cpu.start(m_threads->value(), CpuStress::Mode(m_cpuMode->currentData().toInt()));
    if (gpu) {
        m_burner = std::make_unique<GpuBurner>(GpuBurner::Load(m_gpuLoad->currentData().toInt()));
        m_burner->start();
        showRenderer(m_gpuRender->isChecked());
    }

    setControlsEnabled(false);
    m_startBtn->setText("Stop");
    m_timeLabel->setText("0:00");
    QStringList what;
    if (cpu) what << QString("CPU (%1 threads, %2)").arg(m_threads->value()).arg(m_cpuMode->currentText());
    if (gpu) what << QString("GPU (%1)").arg(m_gpuLoad->currentText());
    if (mem) what << QString("RAM (%1 GiB, %2)").arg(m_memTestGiB, 0, 'f', 1).arg(m_memMode->currentText());
    m_status->setText("Running: " + what.join(" + ") +
                      (m_runSeconds ? QString(" for %1").arg(m_duration->currentText()) : QString(" until stopped")) + memNote);
}

void MainWindow::stopTest(const QString &reason)
{
    if (!m_running)
        return;
    m_running = false;
    logTest(false);
    m_cpu.stop();
    m_mem.stop();
    showRenderer(false);  // before the burner, which it reads from
    m_burner.reset();

    const qint64 el = m_runClock.elapsed() / 1000;
    const auto &p = m_peaks;
    QStringList parts;
    if (m_runCpu)
        parts << QString("CPU max %1, avg clock %2%3")
                     .arg(fmt(p.cpuTemp, 1, " °C"))
                     .arg(p.cpuClockN ? fmt(p.cpuClockSum / p.cpuClockN / 1000.0, 2, " GHz") : QString("—"))
                     .arg(std::isnan(p.cpuPower) ? QString() : ", max " + fmt(p.cpuPower, 0, " W"));
    if (m_runGpu)
        parts << QString("GPU max hotspot %1 / edge %2 / mem %3, max %4, avg clock %5, avg %6%7")
                     .arg(fmt(p.gpuJunction, 0, " °C"), fmt(p.gpuEdge, 0, " °C"), fmt(p.gpuMem, 0, " °C"),
                          fmt(p.gpuPower, 0, " W"),
                          p.gpuClockN ? fmt(p.gpuClockSum / p.gpuClockN, 0, " MHz") : QString("—"),
                          p.passN ? fmt(p.passSum / p.passN, 0, " passes/s") : QString("—"),
                          p.fpsN ? ", window " + fmt(p.fpsSum / p.fpsN, 0, " FPS") : QString());
    if (m_runMem) {
        const bool verify = m_memMode->currentData().toInt() == MemStress::Verify;
        const double secs = std::max<qint64>(1, m_runClock.elapsed()) / 1000.0;
        parts << QString("RAM %1 GiB, %2 passes, avg %3 GB/s, %4%5")
                     .arg(m_memTestGiB, 0, 'f', 1)
                     .arg(m_mem.passes(), 0, 'f', 1)
                     .arg(m_mem.bytesProcessed() / secs / 1e9, 0, 'f', 1)
                     .arg(verify ? QString("%1 errors").arg(m_mem.errors()) : QString("bandwidth only"))
                     .arg(m_swapGrew ? " (warning: swap grew during the test)" : "");
        m_memTest->setText(verify ? (m_mem.errors() ? "FAILED" : QString("passed (%1 passes)").arg(m_mem.passes(), 0, 'f', 1))
                                  : QString("done"));
    }
    m_status->setText(QString("<b>%1</b> after %2. %3").arg(reason.toHtmlEscaped(), mmss(el), parts.join(" · ").toHtmlEscaped()));
    m_timeLabel->setText(mmss(el) + "  (done)");

    setControlsEnabled(true);
    m_startBtn->setText("Start");
}

void MainWindow::showRenderer(bool on)
{
    if (!on) {
        if (m_gpu) {
            m_gpu->disconnect(this);
            delete m_gpu;
        }
    } else if (m_burner && !m_gpu) {
        m_gpu = new GpuWindow(m_burner.get());
        connect(m_gpu, &GpuWindow::closed, this, [this] {
            QTimer::singleShot(0, this, [this] { stopTest("Stopped (GPU window closed)"); });
        });
        m_gpu->show();
    }
}

void MainWindow::setControlsEnabled(bool on)
{
    for (QWidget *w : std::initializer_list<QWidget *>{m_cpuOn, m_threads, m_gpuOn, m_duration, m_memOn, m_memSize, m_memMode})
        w->setEnabled(on);
    m_cpuMode->setEnabled(on && CpuStress::avx2Supported());
    // GPU load and the safety limits can be changed during a run.
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    stopTest("Closed");
    e->accept();
}
