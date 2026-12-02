#pragma once

#include <QString>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

// RAM test: fills a large block with patterns and reads it back (Verify), or just streams
// through it as fast as possible (Bandwidth). Results stay readable after stop().
class MemStress {
public:
    enum Mode { Verify, Bandwidth };

    ~MemStress() { stop(); }

    bool start(std::size_t bytes, int threads, Mode mode, QString *error);
    void stop();
    bool running() const { return !m_threads.empty(); }

    std::uint64_t bytesProcessed() const { return m_bytes; }
    double passes() const { return m_nThreads ? double(m_passSum) / m_nThreads : 0.0; }
    std::uint64_t errors() const { return m_errors; }
    QString firstError() const;

private:
    void worker(int id, std::uint64_t *base, std::size_t words, Mode mode);
    void verifyPass(int id, std::uint64_t *base, std::size_t words, std::uint64_t pass);
    void bandwidthPass(std::uint64_t *base, std::size_t words, std::uint64_t pass);
    void reportError(const std::uint64_t *addr, std::uint64_t expected, std::uint64_t got);

    std::vector<std::thread> m_threads;
    std::atomic<bool> m_stop{false};
    std::atomic<std::uint64_t> m_bytes{0}, m_passSum{0}, m_errors{0};
    int m_nThreads = 0;
    void *m_mem = nullptr;
    std::size_t m_size = 0;

    mutable std::mutex m_errMutex;
    QString m_firstError;
};
