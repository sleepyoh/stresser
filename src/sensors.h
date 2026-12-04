#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QString>
#include <QVector>
#include <cmath>

// Every value is NaN when the sensor is not available.
struct Snapshot {
    // CPU
    double cpuUsage = NAN;                     // %
    QVector<double> coreUsage;                 // % per logical CPU
    double cpuTemp = NAN;                      // main temp (Tctl / Package), °C
    QVector<QPair<QString, double>> cpuTemps;  // all labelled CPU temps
    double cpuClockAvgMHz = NAN;
    double cpuClockMaxMHz = NAN;
    double cpuPowerW = NAN;                    // RAPL package, only if readable

    // GPU
    double gpuEdge = NAN, gpuJunction = NAN, gpuMem = NAN;  // °C
    double gpuBusy = NAN;                                   // %
    double gpuPowerW = NAN, gpuPowerCapW = NAN;
    double gpuClockMHz = NAN;
    double gpuFanRpm = NAN;
    double vramUsedMiB = NAN, vramTotalMiB = NAN;

    // Memory (MiB)
    double memTotalMiB = NAN, memUsedMiB = NAN;
    double swapTotalMiB = NAN, swapUsedMiB = NAN;

    // Network traffic on all physical cards, bit/s
    double netDownBps = NAN, netUpBps = NAN;
};

class Sensors {
public:
    Sensors();
    Snapshot read();

    QString cpuName() const { return m_cpuName; }
    QString gpuName() const { return m_gpuName; }
    int logicalCpus() const { return m_nCpus; }

private:
    void discoverCpu();
    void discoverGpu();
    void readCpuUsage(Snapshot &s);
    void readCpuClock(Snapshot &s);
    void readCpuPower(Snapshot &s);
    void readMemory(Snapshot &s);
    void readNetwork(Snapshot &s);

    QString m_cpuName, m_gpuName;
    int m_nCpus = 0;

    QString m_cpuMainTemp;                          // path
    QVector<QPair<QString, QString>> m_cpuTempPaths;// label, path

    QString m_gpuDev;                               // .../device
    QString m_gpuEdge, m_gpuJunction, m_gpuMem, m_gpuPower, m_gpuCap, m_gpuFan, m_gpuSclk;

    QString m_raplEnergy;
    double m_raplLastUj = NAN;
    qint64 m_raplLastNs = 0;

    QHash<QString, QPair<double, double>> m_prevNet;  // card -> bytes received, sent
    QElapsedTimer m_netClock;

    QVector<quint64> m_prevTotal, m_prevIdle;       // [0] = aggregate
};
