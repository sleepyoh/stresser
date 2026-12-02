#include "memstress.h"

#include <emmintrin.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace {

constexpr std::size_t kBlockWords = 1 << 20;  // 8 MiB: how often workers check for stop

// Stops the compiler from reusing values it just wrote instead of re-reading them from RAM.
inline void compilerBarrier() { asm volatile("" ::: "memory"); }

inline std::uint64_t xorshift(std::uint64_t &x)
{
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

volatile std::uint64_t g_sink;

}  // namespace

bool MemStress::start(std::size_t bytes, int threads, Mode mode, QString *error)
{
    stop();
    m_stop = false;
    m_bytes = 0;
    m_passSum = 0;
    m_errors = 0;
    {
        std::lock_guard lock(m_errMutex);
        m_firstError.clear();
    }

    threads = std::max(1, threads);
    const std::size_t words = bytes / 8;
    if (words < std::size_t(threads) * 512) {
        if (error) *error = "Test size is too small";
        return false;
    }

    void *p = mmap(nullptr, words * 8, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) {
        if (error) *error = QString("Could not reserve memory: %1").arg(strerror(errno));
        return false;
    }
    madvise(p, words * 8, MADV_HUGEPAGE);  // fewer TLB misses, faster sweeps
    m_mem = p;
    m_size = words * 8;
    m_nThreads = threads;

    // Each thread owns one contiguous slice (4 KiB aligned); pages are touched by their own thread.
    const std::size_t per = (words / threads) & ~std::size_t(511);
    auto *base = static_cast<std::uint64_t *>(p);
    for (int i = 0; i < threads; ++i) {
        const std::size_t off = per * i;
        const std::size_t n = (i == threads - 1) ? words - off : per;
        m_threads.emplace_back(&MemStress::worker, this, i, base + off, n, mode);
    }
    return true;
}

void MemStress::stop()
{
    m_stop = true;
    for (auto &t : m_threads)
        if (t.joinable())
            t.join();
    m_threads.clear();
    if (m_mem) {
        munmap(m_mem, m_size);
        m_mem = nullptr;
        m_size = 0;
    }
}

QString MemStress::firstError() const
{
    std::lock_guard lock(m_errMutex);
    return m_firstError;
}

void MemStress::reportError(const std::uint64_t *addr, std::uint64_t expected, std::uint64_t got)
{
    if (m_errors.fetch_add(1) > 0)
        return;
    const double offGiB = double(reinterpret_cast<const char *>(addr) - static_cast<const char *>(m_mem)) / (1 << 30);
    const std::uint64_t diff = expected ^ got;
    std::lock_guard lock(m_errMutex);
    m_firstError = QString("at %1 GiB into the test block: expected 0x%2, read 0x%3 (%4 bit%5 flipped)")
                       .arg(offGiB, 0, 'f', 3)
                       .arg(expected, 16, 16, QChar('0'))
                       .arg(got, 16, 16, QChar('0'))
                       .arg(__builtin_popcountll(diff))
                       .arg(__builtin_popcountll(diff) == 1 ? "" : "s");
}

void MemStress::worker(int id, std::uint64_t *base, std::size_t words, Mode mode)
{
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);  // keep the UI smooth
    for (std::uint64_t pass = 0; !m_stop; ++pass) {
        if (mode == Verify)
            verifyPass(id, base, words, pass);
        else
            bandwidthPass(base, words, pass);
        if (!m_stop)
            ++m_passSum;
    }
}

// One pass = write a pattern over the whole slice, then read all of it back and compare.
// The slice (GiBs) is far larger than the CPU caches, so the reads really come from RAM.
// Patterns rotate each pass: random, address-in-address, walking ones/zeros, inverted random.
void MemStress::verifyPass(int id, std::uint64_t *base, std::size_t words, std::uint64_t pass)
{
    const int kind = int(pass % 4);
    const std::uint64_t seed = (0x9E3779B97F4A7C15ull * (pass + 1)) ^ (std::uint64_t(id) << 40) ^ 0x5DEECE66Dull;

    auto value = [&](std::size_t i, std::uint64_t &x) -> std::uint64_t {
        switch (kind) {
        case 0: return xorshift(x);
        case 1: return reinterpret_cast<std::uintptr_t>(base + i) ^ seed;
        case 2: return (1ull << ((i + pass) & 63)) ^ (((i >> 6) & 1) ? ~0ull : 0ull);
        default: return ~xorshift(x);
        }
    };

    std::uint64_t x = seed | 1;
    for (std::size_t b = 0; b < words; b += kBlockWords) {
        const std::size_t end = std::min(words, b + kBlockWords);
        for (std::size_t i = b; i < end; ++i)
            base[i] = value(i, x);
        m_bytes += (end - b) * 8;
        if (m_stop) return;
    }

    compilerBarrier();

    x = seed | 1;
    for (std::size_t b = 0; b < words; b += kBlockWords) {
        const std::size_t end = std::min(words, b + kBlockWords);
        for (std::size_t i = b; i < end; ++i) {
            const std::uint64_t want = value(i, x);
            const std::uint64_t got = base[i];
            if (got != want) [[unlikely]]
                reportError(base + i, want, got);
        }
        m_bytes += (end - b) * 8;
        if (m_stop) return;
    }
}

// Pure throughput: a write sweep then a read sweep. Loads the memory controller and DIMMs.
void MemStress::bandwidthPass(std::uint64_t *base, std::size_t words, std::uint64_t pass)
{
    // Streaming (non-temporal) stores go straight to RAM without reading each cache line first,
    // so the write sweep runs at full memory bandwidth. SSE2 is part of every x86-64 CPU.
    const std::uint64_t v = 0x0123456789ABCDEFull * (pass + 1);
    for (std::size_t b = 0; b < words; b += kBlockWords) {
        const std::size_t end = std::min(words, b + kBlockWords);
        for (std::size_t i = b; i < end; i += 2)
            _mm_stream_si128(reinterpret_cast<__m128i *>(base + i),
                             _mm_set_epi64x((long long)(v ^ (i + 1)), (long long)(v ^ i)));
        m_bytes += (end - b) * 8;
        if (m_stop) { _mm_sfence(); return; }
    }
    _mm_sfence();

    compilerBarrier();

    std::uint64_t sum = 0;
    for (std::size_t b = 0; b < words; b += kBlockWords) {
        const std::size_t end = std::min(words, b + kBlockWords);
        for (std::size_t i = b; i < end; ++i)
            sum += base[i];
        m_bytes += (end - b) * 8;
        if (m_stop) break;
    }
    g_sink = sum;
}
