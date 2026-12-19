/// @file
/// The threads background work shares: see ThreadPool.hpp.
#include "Detail/ThreadPool.hpp"

#include "QiCad/Geometry/Parallel.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>

namespace qicad::detail {

    ThreadPool::ThreadPool(std::size_t workers) {
        for (std::size_t i = 0; i < workers; ++i) {
            try {
                std::thread([this] { run(); }).detach();
                ++_workers;
            } catch (const std::system_error&) {
                break;  // Fewer threads share the work.
            }
        }
    }

    void ThreadPool::submit(std::function<void()> work) {
        if (_workers == 0) {
            work();
            return;
        }
        {
            const std::scoped_lock lock(_mutex);
            _queue.push_back(std::move(work));
        }
        _changed.notify_one();
    }

    void ThreadPool::run() {
        for (;;) {
            std::function<void()> work;
            {
                std::unique_lock lock(_mutex);
                _changed.wait(lock, [this] { return !_queue.empty(); });
                work = std::move(_queue.front());
                _queue.pop_front();
            }
            work();
        }
    }

    void ThreadPool::forEach(std::size_t count, const std::function<void(std::size_t)>& work) {
        if (count == 0) {
            return;
        }
        /// What this thread and its helpers share.  A helper may start after
        /// every index has been taken, and even after forEach() has returned,
        /// so it holds this and touches `work` only for an index it has taken.
        struct Shared {
            std::atomic<std::size_t> next = 0;
            std::mutex mutex;
            std::condition_variable changed;
            std::size_t finished = 0;
            std::exception_ptr failure;
        };
        auto shared = std::make_shared<Shared>();
        const auto takeIndices = [count, &work](Shared& state) {
            for (std::size_t i = state.next++; i < count; i = state.next++) {
                std::exception_ptr failure;
                try {
                    work(i);
                } catch (...) {
                    failure = std::current_exception();
                }
                const std::scoped_lock lock(state.mutex);
                if (failure && !state.failure) {
                    state.failure = std::move(failure);
                }
                if (++state.finished == count) {
                    state.changed.notify_all();
                }
            }
        };
        const std::size_t helpers = std::min(count - 1, _workers);
        for (std::size_t i = 0; i < helpers; ++i) {
            submit([shared, takeIndices] { takeIndices(*shared); });
        }
        takeIndices(*shared);
        std::unique_lock lock(shared->mutex);
        shared->changed.wait(lock, [&] { return shared->finished == count; });
        if (shared->failure) {
            std::rethrow_exception(shared->failure);
        }
    }

    ThreadPool& threadPool() {
        static auto* const pool = new ThreadPool(std::max(2U, std::thread::hardware_concurrency()));
        return *pool;
    }

}  // namespace qicad::detail

namespace qicad::geo {

    void forEachIndex(std::size_t count, const std::function<void(std::size_t)>& work) { detail::threadPool().forEach(count, work); }

}  // namespace qicad::geo
