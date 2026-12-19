#include "destiny/render/Parallel.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace destiny::render {

namespace {

thread_local bool t_insideChunk = false;

int hardwareThreads()
{
    return std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
}

std::atomic<int> g_maxThreads{0}; // 0 = hardware

/// Worker threads started on first use, stopped at program exit.
class Pool {
public:
    explicit Pool(int workers)
    {
        for (int i = 0; i < workers; ++i) {
            m_threads.emplace_back([this] { run(); });
        }
    }
    ~Pool()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        for (auto& t : m_threads) {
            t.join();
        }
    }
    void post(std::function<void()> task)
    {
        {
            const std::lock_guard lock(m_mutex);
            m_tasks.push_back(std::move(task));
        }
        m_wake.notify_one();
    }
    [[nodiscard]] int workers() const noexcept { return static_cast<int>(m_threads.size()); }

private:
    void run()
    {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stop || !m_tasks.empty(); });
                if (m_stop && m_tasks.empty()) {
                    return;
                }
                task = std::move(m_tasks.front());
                m_tasks.pop_front();
            }
            task();
        }
    }

    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::function<void()>> m_tasks;
    bool m_stop = false;
};

Pool& pool()
{
    static Pool p(std::max(0, hardwareThreads() - 1));
    return p;
}

/// One parallelFor call. Chunks are claimed through an atomic counter, so a
/// task that starts late simply finds nothing left (and never touches fn).
struct Batch {
    std::atomic<int> next{0};
    int chunks = 0;
    int count = 0;
    std::atomic<int> done{0};
    std::function<void(int, int)> fn; ///< a copy: late pool tasks never refer to the caller's stack
    std::mutex mutex;
    std::condition_variable finished;
    std::exception_ptr error; ///< first exception thrown by fn (guarded by mutex)
};

void runChunks(Batch& b)
{
    const auto& fn = b.fn;
    const bool wasInside = t_insideChunk;
    t_insideChunk = true;
    while (true) {
        const int c = b.next.fetch_add(1);
        if (c >= b.chunks) {
            break;
        }
        const int begin = static_cast<int>(static_cast<long long>(b.count) * c / b.chunks);
        const int end = static_cast<int>(static_cast<long long>(b.count) * (c + 1) / b.chunks);
        try {
            fn(begin, end);
        } catch (...) {
            // Never let an exception escape a pool thread (that would end the
            // program): keep it and rethrow it on the calling thread.
            const std::lock_guard lock(b.mutex);
            if (!b.error) {
                b.error = std::current_exception();
            }
        }
        if (b.done.fetch_add(1) + 1 == b.chunks) {
            const std::lock_guard lock(b.mutex);
            b.finished.notify_all();
        }
    }
    t_insideChunk = wasInside;
}

} // namespace

void setMaxRenderThreads(int threads)
{
    g_maxThreads = std::max(0, threads);
}

int maxRenderThreads()
{
    const int limit = g_maxThreads.load();
    return limit > 0 ? std::min(limit, hardwareThreads()) : hardwareThreads();
}

void parallelFor(int count, int minChunk, const std::function<void(int, int)>& fn)
{
    if (count <= 0) {
        return;
    }
    const int threads = std::min(maxRenderThreads(), pool().workers() + 1);
    minChunk = std::max(1, minChunk);
    if (t_insideChunk || threads <= 1 || count < 2 * minChunk) {
        fn(0, count);
        return;
    }
    auto batch = std::make_shared<Batch>();
    batch->count = count;
    batch->chunks = std::min(threads * 4, count / minChunk);
    batch->fn = fn;
    for (int i = 0; i < threads - 1; ++i) {
        pool().post([batch] { runChunks(*batch); });
    }
    runChunks(*batch);
    std::unique_lock lock(batch->mutex);
    batch->finished.wait(lock, [&] { return batch->done.load() == batch->chunks; });
    if (batch->error) {
        std::rethrow_exception(batch->error);
    }
}

} // namespace destiny::render
