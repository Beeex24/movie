#pragma once

#include <functional>

namespace destiny::render {

/// Runs fn(begin, end) over the half-open range [0, count) split into chunks
/// that run on a shared pool of worker threads (and the calling thread), and
/// returns when all are done.
///
/// Callers must make the chunks independent (e.g. image rows): the result is
/// then identical for any number of threads, so preview and export match on
/// every machine. Small ranges (< 2 * minChunk) and calls made from inside a
/// chunk run serially. Safe to call from several threads at once (preview and
/// export render at the same time). An exception thrown by fn (in any
/// thread) is rethrown here after all chunks have finished.
void parallelFor(int count, int minChunk, const std::function<void(int begin, int end)>& fn);

/// Upper bound of threads used per call (1 = serial). Default: the number
/// of hardware threads. For benchmarks and tests.
void setMaxRenderThreads(int threads);
[[nodiscard]] int maxRenderThreads();

} // namespace destiny::render
