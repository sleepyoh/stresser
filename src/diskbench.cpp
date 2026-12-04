#include "diskbench.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStorageInfo>

#include <fcntl.h>
#include <linux/fs.h>
#include <linux/magic.h>
#include <mntent.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr std::uint64_t MiB = 1ull << 20;

inline std::uint64_t xorshift(std::uint64_t &x)
{
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

// Drive model for a block device such as /dev/nvme0n1p3 or /dev/mapper/home.
QString driveName(const QString &device)
{
    const QString node = QFileInfo(device).canonicalFilePath().section('/', -1);
    QString sys = QFileInfo("/sys/class/block/" + node).canonicalFilePath();
    if (node.isEmpty() || sys.isEmpty())
        return device;

    // LUKS/LVM: follow down to the disk underneath.
    for (int depth = 0; depth < 8; ++depth) {
        const QStringList below = QDir(sys + "/slaves").entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        if (below.isEmpty())
            break;
        sys = QFileInfo("/sys/class/block/" + below.first()).canonicalFilePath();
    }
    if (QFile::exists(sys + "/partition"))
        sys = QFileInfo(sys).path();

    QFile f(sys + "/device/model");
    QString name = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
    if (name.isEmpty())
        name = device;

    // A btrfs filesystem can span several drives.
    const QDir btrfs("/sys/fs/btrfs");
    for (const QString &fs : btrfs.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QStringList devs = QDir(btrfs.filePath(fs + "/devices")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        if (devs.size() > 1 && devs.contains(node))
            name += QString(" + %1 more").arg(devs.size() - 1);
    }
    return name;
}

}  // namespace

QVector<DiskBench::Target> DiskBench::targets()
{
    QVector<Target> out;
    QSet<QString> seen;
    auto add = [&](const QString &dir, const QString &device) {
        if (!device.startsWith("/dev/") || seen.contains(device) || !QFileInfo(dir).isDir() || access(QFile::encodeName(dir).constData(), W_OK) != 0)
            return;
        seen.insert(device);
        out.push_back({dir, driveName(device) + " — " + dir});
    };

    // The system drive's mount point is usually not writable, but these directories on it are.
    for (const QString &dir : {QDir::homePath(), QStringLiteral("/var/tmp")})
        add(dir, QString::fromUtf8(QStorageInfo(dir).device()));

    if (FILE *f = setmntent("/proc/self/mounts", "r")) {
        while (const mntent *m = getmntent(f))
            add(QFile::decodeName(m->mnt_dir), QString::fromUtf8(m->mnt_fsname));
        endmntent(f);
    }
    return out;
}

void DiskBench::start(const QString &dir, std::uint64_t size)
{
    cancel();
    join();
    m_stop = false;
    m_phase = 0;
    m_progress = 0;
    for (auto &r : m_results)
        r = NAN;
    {
        std::lock_guard lock(m_errMutex);
        m_error.clear();
    }
    m_running = true;
    m_thread = std::thread([this, dir, size] {
        run(dir, size);
        m_running = false;
    });
}

QString DiskBench::error() const
{
    std::lock_guard lock(m_errMutex);
    return m_error;
}

void DiskBench::fail(const QString &what, int err)
{
    std::lock_guard lock(m_errMutex);
    if (m_error.isEmpty())
        m_error = err ? what + ": " + QString::fromLocal8Bit(strerror(err)) : what;
    m_stop = true;
}

void DiskBench::run(const QString &dir, std::uint64_t size)
{
    const QByteArray path = QFile::encodeName(dir);

    // An unnamed file disappears by itself, even if the app crashes mid-test.
    int fd = open(path.constData(), O_TMPFILE | O_RDWR | O_DIRECT | O_CLOEXEC, 0600);
    if (fd < 0 && (errno == EOPNOTSUPP || errno == EISDIR)) {  // e.g. FAT: create, then unlink at once
        QByteArray name = path + "/.stresser-XXXXXX";
        fd = mkostemp(name.data(), O_DIRECT | O_CLOEXEC);
        if (fd >= 0)
            unlink(name.constData());
    }
    if (fd < 0) {
        fail("Could not create a test file in " + dir, errno);
        return;
    }

    struct statfs fs {};
    if (fstatfs(fd, &fs) != 0) {
        fail("Could not read free space", errno);
        close(fd);
        return;
    }
    // btrfs sends direct writes through the page cache unless checksums are off for the file.
    if (fs.f_type == BTRFS_SUPER_MAGIC) {
        int flags = 0;
        if (ioctl(fd, FS_IOC_GETFLAGS, &flags) == 0) {
            flags |= FS_NOCOW_FL;
            ioctl(fd, FS_IOC_SETFLAGS, &flags);
        }
    }

    size = size / MiB * MiB;
    const std::uint64_t avail = std::uint64_t(fs.f_bavail) * std::uint64_t(fs.f_bsize);
    if (avail < size + 512 * MiB) {  // never fill the drive completely
        fail(QString("Only %1 GB free, choose a smaller size").arg(double(avail) / 1e9, 0, 'f', 1));
        close(fd);
        return;
    }
    if (fs.f_type == MSDOS_SUPER_MAGIC && size >= 4096 * MiB) {
        fail("FAT32 can't hold files over 4 GB, choose a smaller size");
        close(fd);
        return;
    }
    // Reserve the space first, so the write test measures data and not file growth. FAT and exFAT
    // can't do that; there the file must grow in order, so a single thread writes it.
    int writers = 8;
    if (fallocate(fd, 0, 0, off_t(size)) != 0) {
        if (errno != EOPNOTSUPP) {
            fail("Could not reserve space for the test", errno);
            close(fd);
            return;
        }
        writers = 1;
    }

    const Load loads[PhaseCount] = {
        {true, false, MiB, writers, 0, size, size},  // SeqWrite: fills the file for the other phases
        {false, false, MiB, 8, 5, size, 0},          // SeqRead: the whole file, repeated if that is quick
        {false, true, 4096, 32, 5, 0, 0},            // RandRead
        {true, true, 4096, 32, 5, 0, size},          // RandWrite
    };
    for (int p = 0; p < PhaseCount && !m_stop; ++p) {
        m_progress = 0;
        m_phase = p;
        const double rate = runLoad(fd, loads[p], size);
        if (!m_stop)
            m_results[p] = rate;
    }
    close(fd);
}

double DiskBench::runLoad(int fd, const Load &l, std::uint64_t extent)
{
    using Clock = std::chrono::steady_clock;
    const std::uint64_t blocks = extent / l.block;
    std::atomic<std::uint64_t> next{0}, done{0};
    const auto t0 = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - t0).count(); };

    auto worker = [&](int id) {
        auto *buf = static_cast<std::uint64_t *>(std::aligned_alloc(4096, l.block));
        if (!buf) {
            fail("Disk test", ENOMEM);
            return;
        }
        std::uint64_t x = 0x9E3779B97F4A7C15ull * std::uint64_t(id + 1);
        for (std::size_t i = 0; i < l.block / 8; ++i)
            buf[i] = xorshift(x);  // random data, so a compressing drive can't cheat

        while (!m_stop && (elapsed() < l.secs || next * l.block < l.minBytes)) {
            const std::uint64_t n = next++;
            if (l.maxBytes && (n + 1) * l.block > l.maxBytes)
                break;
            const off_t off = off_t((l.random ? xorshift(x) % blocks : n % blocks) * l.block);
            const ssize_t r = l.write ? pwrite(fd, buf, l.block, off) : pread(fd, buf, l.block, off);
            if (r != ssize_t(l.block)) {
                fail(l.write ? "Disk write failed" : "Disk read failed", r < 0 ? errno : EIO);
                break;
            }
            done += l.block;
            if (id == 0) {  // one thread is enough, and keeps the others free of contention
                double p = 1;
                if (l.secs > 0) p = std::min(p, elapsed() / l.secs);
                if (l.minBytes) p = std::min(p, double(done) / double(l.minBytes));
                if (l.maxBytes) p = std::max(p, double(done) / double(l.maxBytes));
                m_progress = p;
            }
        }
        std::free(buf);
    };

    std::vector<std::thread> threads;
    for (int i = 0; i < l.threads; ++i)
        threads.emplace_back(worker, i);
    for (auto &t : threads)
        t.join();
    // Data still in the drive's own cache doesn't count as written.
    if (l.write && !m_stop && fdatasync(fd) != 0)
        fail("Disk write failed", errno);
    return double(done) / elapsed();
}
