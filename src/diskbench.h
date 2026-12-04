#pragma once

#include <QString>
#include <QVector>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>

// One-shot disk speed test on an unnamed temporary file, bypassing the page cache (O_DIRECT).
// A run writes at most twice the chosen size: once in sequence, and up to as much again at random.
class DiskBench {
public:
    enum Phase { SeqWrite, SeqRead, RandRead, RandWrite, PhaseCount };

    struct Target { QString dir, label; };
    static QVector<Target> targets();  // one writable directory per mounted drive

    ~DiskBench() { cancel(); join(); }

    void start(const QString &dir, std::uint64_t size);
    void cancel() { m_stop = true; }  // returns at once; the test ends shortly after
    void join() { if (m_thread.joinable()) m_thread.join(); }

    bool running() const { return m_running; }
    bool cancelled() const { return m_stop; }
    int phase() const { return m_phase; }
    double progress() const { return m_progress; }  // 0..1 within the current phase
    double bytesPerSec(Phase p) const { return m_results[p]; }  // NaN until that phase is done
    QString error() const;

private:
    // Runs for `secs` and at least `minBytes`, but never past `maxBytes` (0 = no cap).
    struct Load { bool write, random; std::size_t block; int threads; double secs; std::uint64_t minBytes, maxBytes; };

    void run(const QString &dir, std::uint64_t size);
    double runLoad(int fd, const Load &l, std::uint64_t extent);  // bytes per second
    void fail(const QString &what, int err = 0);

    std::thread m_thread;
    std::atomic<bool> m_stop{false}, m_running{false};
    std::atomic<int> m_phase{0};
    std::atomic<double> m_progress{0};
    std::array<std::atomic<double>, PhaseCount> m_results{NAN, NAN, NAN, NAN};

    mutable std::mutex m_errMutex;
    QString m_error;
};
