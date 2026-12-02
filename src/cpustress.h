#pragma once

#include <atomic>
#include <thread>
#include <vector>

class CpuStress {
public:
    enum Mode { Avx2, Scalar };

    ~CpuStress() { stop(); }

    void start(int threads, Mode mode);
    void stop();
    bool running() const { return !m_threads.empty(); }

    static bool avx2Supported();

private:
    std::vector<std::thread> m_threads;
    std::atomic<bool> m_stop{false};
};
