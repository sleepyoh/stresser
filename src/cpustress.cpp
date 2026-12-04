#include "cpustress.h"

#include <immintrin.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

volatile double g_sink;  // keeps results alive so the compiler can't drop the loops

// Keep the UI smooth: the workers still use all free CPU time.
void lowerPriority()
{
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);
}

// 12 independent FMA chains, each with its own L1 load, fill both FMA pipes and both load ports.
// The random multipliers keep the data changing: repeating the same values would use less power.
// They stay between 0.5 and 0.99 in size, so the results never overflow or fade out.
__attribute__((target("avx2,fma"))) void avx2Worker(std::atomic<bool> &stop, int id)
{
    lowerPriority();
    constexpr int kRows = 8, kRow = 12 * 4;
    alignas(32) double buf[kRows * kRow];
    unsigned long long x = 88172645463325252ull + id;
    for (double &v : buf) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        v = (0.5 + 0.49 * double(x >> 11) / double(1ull << 53)) * ((x & 1) ? 1 : -1);
    }

    const __m256d c = _mm256_set1_pd(1.2345678901234567);
    __m256d a0 = c, a1 = c, a2 = c, a3 = c, a4 = c, a5 = c, a6 = c, a7 = c, a8 = c, a9 = c, a10 = c, a11 = c;

    while (!stop.load(std::memory_order_relaxed)) {
        for (int it = 0; it < (1 << 18); ++it) {
            const double *p = buf + (it % kRows) * kRow;
            a0 = _mm256_fmadd_pd(a0, _mm256_load_pd(p + 0), c);
            a1 = _mm256_fmadd_pd(a1, _mm256_load_pd(p + 4), c);
            a2 = _mm256_fmadd_pd(a2, _mm256_load_pd(p + 8), c);
            a3 = _mm256_fmadd_pd(a3, _mm256_load_pd(p + 12), c);
            a4 = _mm256_fmadd_pd(a4, _mm256_load_pd(p + 16), c);
            a5 = _mm256_fmadd_pd(a5, _mm256_load_pd(p + 20), c);
            a6 = _mm256_fmadd_pd(a6, _mm256_load_pd(p + 24), c);
            a7 = _mm256_fmadd_pd(a7, _mm256_load_pd(p + 28), c);
            a8 = _mm256_fmadd_pd(a8, _mm256_load_pd(p + 32), c);
            a9 = _mm256_fmadd_pd(a9, _mm256_load_pd(p + 36), c);
            a10 = _mm256_fmadd_pd(a10, _mm256_load_pd(p + 40), c);
            a11 = _mm256_fmadd_pd(a11, _mm256_load_pd(p + 44), c);
        }
    }

    __m256d s = _mm256_add_pd(_mm256_add_pd(_mm256_add_pd(a0, a1), _mm256_add_pd(a2, a3)),
                              _mm256_add_pd(_mm256_add_pd(a4, a5), _mm256_add_pd(a6, a7)));
    s = _mm256_add_pd(s, _mm256_add_pd(_mm256_add_pd(a8, a9), _mm256_add_pd(a10, a11)));
    alignas(32) double out[4];
    _mm256_store_pd(out, s);
    g_sink = out[0] + out[1] + out[2] + out[3];
}

void scalarWorker(std::atomic<bool> &stop, int id)
{
    lowerPriority();
    double a = 0.1 + id, b = 0.2 + id, c = 0.3 + id, d = 0.4 + id;
    unsigned long long x = 88172645463325252ull + id;
    while (!stop.load(std::memory_order_relaxed)) {
        for (int it = 0; it < (1 << 20); ++it) {
            a = a * 0.9999999 + 1e-7;
            b = b * 0.9999998 + 2e-7;
            c = c * 0.9999997 + 3e-7;
            d = d * 0.9999996 + 4e-7;
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;  // xorshift keeps the integer ALUs busy
        }
    }
    g_sink = a + b + c + d + double(x & 1);
}

}  // namespace

bool CpuStress::avx2Supported()
{
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
}

void CpuStress::start(int threads, Mode mode)
{
    stop();
    m_stop = false;
    const bool avx = mode == Avx2 && avx2Supported();
    for (int i = 0; i < threads; ++i) {
        if (avx)
            m_threads.emplace_back(avx2Worker, std::ref(m_stop), i);
        else
            m_threads.emplace_back(scalarWorker, std::ref(m_stop), i);
    }
}

void CpuStress::stop()
{
    m_stop = true;
    for (auto &t : m_threads)
        if (t.joinable())
            t.join();
    m_threads.clear();
}
