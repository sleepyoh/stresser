#include "sensors.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <fcntl.h>
#include <unistd.h>

namespace {

// Plain POSIX read: sysfs files report a bogus size, so read until EOF.
QByteArray readSys(const QString &path)
{
    QByteArray out;
    int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return out;
    char buf[8192];
    for (;;) {
        ssize_t n = ::read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        out.append(buf, n);
        if (out.size() > (1 << 20))
            break;
    }
    ::close(fd);
    return out;
}

double readNum(const QString &path, double scale = 1.0)
{
    if (path.isEmpty())
        return NAN;
    QByteArray b = readSys(path).trimmed();
    if (b.isEmpty())
        return NAN;
    bool ok = false;
    double v = b.toDouble(&ok);
    return ok ? v * scale : NAN;
}

QString readStr(const QString &path) { return QString::fromLocal8Bit(readSys(path)).trimmed(); }

QStringList hwmonDirs()
{
    QStringList out;
    QDir d("/sys/class/hwmon");
    for (const QString &e : d.entryList({"hwmon*"}, QDir::Dirs | QDir::System | QDir::NoDotAndDotDot))
        out << d.filePath(e);
    return out;
}

// Map of label -> tempN_input path for a hwmon dir. Unlabelled temps become "tempN".
QVector<QPair<QString, QString>> tempsOf(const QString &hw)
{
    QVector<QPair<QString, QString>> out;
    QDir d(hw);
    QStringList inputs = d.entryList({"temp*_input"}, QDir::Files | QDir::System);
    std::sort(inputs.begin(), inputs.end(), [](const QString &a, const QString &b) {
        return a.mid(4).toInt() < b.mid(4).toInt();
    });
    for (const QString &in : inputs) {
        QString base = in.left(in.size() - 6);  // strip "_input"
        QString label = readStr(d.filePath(base + "_label"));
        if (label.isEmpty())
            label = base;
        out.append({label, d.filePath(in)});
    }
    return out;
}

QString findLabelled(const QString &hw, const QString &prefix, const QString &wanted)
{
    QDir d(hw);
    for (const QString &f : d.entryList({prefix + "*_label"}, QDir::Files | QDir::System)) {
        if (readStr(d.filePath(f)).compare(wanted, Qt::CaseInsensitive) == 0)
            return d.filePath(f.left(f.size() - 6) + "_input");
    }
    return {};
}

QString existing(const QString &p) { return QFileInfo::exists(p) ? p : QString(); }

}  // namespace

Sensors::Sensors()
{
    discoverCpu();
    discoverGpu();
    Snapshot dummy;
    readCpuUsage(dummy);  // prime the deltas
    readCpuPower(dummy);
}

void Sensors::discoverCpu()
{
    for (const QString &line : QString::fromLocal8Bit(readSys("/proc/cpuinfo")).split('\n')) {
        if (line.startsWith("model name")) {
            m_cpuName = line.section(':', 1).trimmed();
            break;
        }
    }

    static const QStringList cpuDrivers = {"k10temp", "zenpower", "coretemp"};
    static const QStringList mainLabels = {"Tctl", "Tdie", "Package id 0"};
    for (const QString &drv : cpuDrivers) {
        for (const QString &hw : hwmonDirs()) {
            if (readStr(hw + "/name") != drv)
                continue;
            m_cpuTempPaths = tempsOf(hw);
            for (const QString &want : mainLabels)
                for (const auto &t : m_cpuTempPaths)
                    if (m_cpuMainTemp.isEmpty() && t.first == want)
                        m_cpuMainTemp = t.second;
            if (m_cpuMainTemp.isEmpty() && !m_cpuTempPaths.isEmpty())
                m_cpuMainTemp = m_cpuTempPaths.first().second;
            break;
        }
        if (!m_cpuMainTemp.isEmpty())
            break;
    }

    // RAPL package energy: usually root-only, used only when readable.
    QString rapl = "/sys/class/powercap/intel-rapl:0/energy_uj";
    if (::access(rapl.toLocal8Bit().constData(), R_OK) == 0)
        m_raplEnergy = rapl;
}

void Sensors::discoverGpu()
{
    // Choose the amdgpu hwmon with the largest VRAM (skips an iGPU if there is one).
    double bestVram = -1;
    QString bestHw;
    for (const QString &hw : hwmonDirs()) {
        if (readStr(hw + "/name") != "amdgpu")
            continue;
        QString dev = QFileInfo(hw + "/device").canonicalFilePath();
        double vram = readNum(dev + "/mem_info_vram_total");
        if (std::isnan(vram))
            vram = 0;
        if (vram > bestVram) {
            bestVram = vram;
            bestHw = hw;
            m_gpuDev = dev;
        }
    }
    if (bestHw.isEmpty())
        return;

    m_gpuEdge = findLabelled(bestHw, "temp", "edge");
    m_gpuJunction = findLabelled(bestHw, "temp", "junction");
    m_gpuMem = findLabelled(bestHw, "temp", "mem");
    m_gpuPower = existing(bestHw + "/power1_average");
    if (m_gpuPower.isEmpty())
        m_gpuPower = existing(bestHw + "/power1_input");
    m_gpuCap = existing(bestHw + "/power1_cap");
    m_gpuFan = existing(bestHw + "/fan1_input");
    m_gpuSclk = findLabelled(bestHw, "freq", "sclk");

    QString pci = QFileInfo(m_gpuDev).fileName();
    double vramGiB = bestVram / (1024.0 * 1024 * 1024);
    m_gpuName = QString("AMD GPU %1 (%2 GiB)").arg(pci).arg(vramGiB, 0, 'f', 0);
}

void Sensors::readCpuUsage(Snapshot &s)
{
    QVector<quint64> total, idle;
    const QList<QByteArray> lines = readSys("/proc/stat").split('\n');
    for (const QByteArray &line : lines) {
        if (!line.startsWith("cpu"))
            break;
        QList<QByteArray> f = line.simplified().split(' ');
        if (f.size() < 8)
            continue;
        quint64 t = 0;
        for (int i = 1; i <= 8 && i < f.size(); ++i)  // user..steal; guest is already in user
            t += f[i].toULongLong();
        total << t;
        idle << f[4].toULongLong() + f[5].toULongLong();  // idle + iowait
    }
    if (total.isEmpty())
        return;
    m_nCpus = total.size() - 1;

    if (m_prevTotal.size() == total.size()) {
        auto pct = [&](int i) {
            double dt = double(total[i] - m_prevTotal[i]);
            double di = double(idle[i] - m_prevIdle[i]);
            return dt > 0 ? std::clamp(100.0 * (dt - di) / dt, 0.0, 100.0) : 0.0;
        };
        s.cpuUsage = pct(0);
        s.coreUsage.resize(m_nCpus);
        for (int i = 1; i < total.size(); ++i)
            s.coreUsage[i - 1] = pct(i);
    }
    m_prevTotal = total;
    m_prevIdle = idle;
}

void Sensors::readCpuClock(Snapshot &s)
{
    double sum = 0, mx = 0;
    int n = 0;
    for (int i = 0; i < m_nCpus; ++i) {
        double khz = readNum(QString("/sys/devices/system/cpu/cpu%1/cpufreq/scaling_cur_freq").arg(i));
        if (std::isnan(khz))
            continue;
        sum += khz;
        mx = std::max(mx, khz);
        ++n;
    }
    if (n) {
        s.cpuClockAvgMHz = sum / n / 1000.0;
        s.cpuClockMaxMHz = mx / 1000.0;
    }
}

void Sensors::readCpuPower(Snapshot &s)
{
    if (m_raplEnergy.isEmpty())
        return;
    static QElapsedTimer clock;
    if (!clock.isValid())
        clock.start();
    double uj = readNum(m_raplEnergy);
    qint64 ns = clock.nsecsElapsed();
    if (!std::isnan(uj) && !std::isnan(m_raplLastUj) && uj >= m_raplLastUj && ns > m_raplLastNs)
        s.cpuPowerW = (uj - m_raplLastUj) / ((ns - m_raplLastNs) / 1000.0);
    m_raplLastUj = uj;
    m_raplLastNs = ns;
}

void Sensors::readMemory(Snapshot &s)
{
    double total = NAN, avail = NAN, swTotal = NAN, swFree = NAN;
    for (const QByteArray &line : readSys("/proc/meminfo").split('\n')) {
        auto val = [&] { return line.simplified().split(' ').value(1).toDouble() / 1024.0; };
        if (line.startsWith("MemTotal:")) total = val();
        else if (line.startsWith("MemAvailable:")) avail = val();
        else if (line.startsWith("SwapTotal:")) swTotal = val();
        else if (line.startsWith("SwapFree:")) swFree = val();
    }
    s.memTotalMiB = total;
    s.memUsedMiB = total - avail;
    s.swapTotalMiB = swTotal;
    s.swapUsedMiB = swTotal - swFree;
}

void Sensors::readNetwork(Snapshot &s)
{
    const double secs = m_netClock.isValid() ? double(m_netClock.nsecsElapsed()) / 1e9 : 0;
    m_netClock.start();
    QHash<QString, QPair<double, double>> now;
    double down = 0, up = 0;
    const QString base = "/sys/class/net/";
    for (const QString &card : QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!QFileInfo::exists(base + card + "/device"))
            continue;  // loopback, VPNs and bridges would count the same traffic twice
        const double rx = readNum(base + card + "/statistics/rx_bytes"), tx = readNum(base + card + "/statistics/tx_bytes");
        now[card] = {rx, tx};
        const auto prev = m_prevNet.constFind(card);
        if (prev != m_prevNet.constEnd() && rx >= prev->first && tx >= prev->second) {
            down += rx - prev->first;
            up += tx - prev->second;
        }
    }
    if (secs > 0 && !now.isEmpty()) {
        s.netDownBps = down * 8 / secs;
        s.netUpBps = up * 8 / secs;
    }
    m_prevNet = now;
}

Snapshot Sensors::read()
{
    Snapshot s;
    readCpuUsage(s);
    readCpuClock(s);
    readCpuPower(s);
    readMemory(s);
    readNetwork(s);

    s.cpuTemp = readNum(m_cpuMainTemp, 0.001);
    for (const auto &t : m_cpuTempPaths)
        s.cpuTemps.append({t.first, readNum(t.second, 0.001)});

    if (!m_gpuDev.isEmpty()) {
        s.gpuEdge = readNum(m_gpuEdge, 0.001);
        s.gpuJunction = readNum(m_gpuJunction, 0.001);
        s.gpuMem = readNum(m_gpuMem, 0.001);
        s.gpuPowerW = readNum(m_gpuPower, 1e-6);
        s.gpuPowerCapW = readNum(m_gpuCap, 1e-6);
        s.gpuFanRpm = readNum(m_gpuFan);
        s.gpuClockMHz = readNum(m_gpuSclk, 1e-6);
        s.gpuBusy = readNum(m_gpuDev + "/gpu_busy_percent");
        s.vramUsedMiB = readNum(m_gpuDev + "/mem_info_vram_used", 1.0 / (1024 * 1024));
        s.vramTotalMiB = readNum(m_gpuDev + "/mem_info_vram_total", 1.0 / (1024 * 1024));
    }
    return s;
}
