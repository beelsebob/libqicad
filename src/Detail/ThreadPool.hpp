/// @file
/// Internal: the threads the library's background work shares, so that work
/// started together does not ask for more threads than there are cores.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace qicad::detail {

    /// Threads that wait for work.
    class ThreadPool {
    public:
        /// A pool of `workers` threads, or as many of them as can be made.
        explicit ThreadPool(std::size_t workers);

        ThreadPool(const ThreadPool&) = delete;
        ThreadPool& operator=(const ThreadPool&) = delete;

        /// Runs `work` on a worker once one is free; on this thread at once
        /// when no worker could be made.  `work` must not throw.
        void submit(std::function<void()> work);

        /// Calls `work` with each index below `count`, in no particular order,
        /// on this thread and on whichever workers are free, returning once
        /// every call has returned.  This thread takes indices itself rather
        /// than waiting for workers to come free, so it may be a worker, and
        /// this may be called from within `work`.  The first exception thrown
        /// is rethrown here, once the calls begun have returned.
        void forEach(std::size_t count, const std::function<void(std::size_t)>& work);

        /// The number of workers.
        [[nodiscard]] std::size_t workers() const noexcept { return _workers; }

    private:
        /// What each worker does: take work and run it, until the pool ends.
        void run();

        std::mutex _mutex;
        std::condition_variable _changed;
        std::deque<std::function<void()>> _queue;
        std::size_t _workers = 0;
    };

    /// The library's pool: a worker for each core, and at least two so that a
    /// job's completion waiting on another's cannot hold everything up.  It is
    /// never destroyed, as work may be running when the program exits.
    [[nodiscard]] ThreadPool& threadPool();

}  // namespace qicad::detail
