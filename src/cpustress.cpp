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

// 12 independent FMA chains plus L1 loads keep both FMA pipes and the load ports busy.
// a = a*m + c converges to c/(1-m) = 1.0, so values stay normal (no denormals, no inf).
__attribute__((target("avx2,fma"))) void avx2Worker(std::atomic<bool> &stop, int id)
{
    lowerPriority();
    alignas(32) double buf[256];
    for (int i = 0; i < 256; ++i)
        buf[i] = 0.9999999 + i * 1e-12;

    const __m256d c = _mm256_set1_pd(1e-7);
    __m256d a0 = _mm256_set1_pd(0.10 + id), a1 = _mm256_set1_pd(0.11 + id), a2 = _mm256_set1_pd(0.12 + id),
            a3 = _mm256_set1_pd(0.13 + id), a4 = _mm256_set1_pd(0.14 + id), a5 = _mm256_set1_pd(0.15 + id),
            a6 = _mm256_set1_pd(0.16 + id), a7 = _mm256_set1_pd(0.17 + id), a8 = _mm256_set1_pd(0.18 + id),
            a9 = _mm256_set1_pd(0.19 + id), a10 = _mm256_set1_pd(0.20 + id), a11 = _mm256_set1_pd(0.21 + id);

    while (!stop.load(std::memory_order_relaxed)) {
        for (int it = 0; it < (1 << 18); ++it) {
            const double *p = buf + ((it * 4) & 255);
            __m256d m = _mm256_load_pd(p);
            a0 = _mm256_fmadd_pd(a0, m, c);
            a1 = _mm256_fmadd_pd(a1, m, c);
            a2 = _mm256_fmadd_pd(a2, m, c);
            a3 = _mm256_fmadd_pd(a3, m, c);
            a4 = _mm256_fmadd_pd(a4, m, c);
            a5 = _mm256_fmadd_pd(a5, m, c);
            a6 = _mm256_fmadd_pd(a6, m, c);
            a7 = _mm256_fmadd_pd(a7, m, c);
            a8 = _mm256_fmadd_pd(a8, m, c);
            a9 = _mm256_fmadd_pd(a9, m, c);
            a10 = _mm256_fmadd_pd(a10, m, c);
            a11 = _mm256_fmadd_pd(a11, m, c);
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
