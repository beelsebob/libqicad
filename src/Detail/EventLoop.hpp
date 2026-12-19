/// @file
/// Internal: running work on a thread through the event loop it runs.  There is an
/// implementation for each kind of loop, EventLoopCocoa.cpp and its like, of which
/// `QICAD_EVENT_LOOP` chooses one.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <mutex>

#include "QiCad/EventLoop.hpp"

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE

namespace qicad::detail {

    /// The event loop of one thread, and the work waiting for it.
    class EventLoop {
    public:
        EventLoop() = default;
        EventLoop(const EventLoop&) = delete;
        EventLoop& operator=(const EventLoop&) = delete;
        virtual ~EventLoop() = default;

        /// The loop of the thread calling this, whether or not it is running yet.
        [[nodiscard]] static std::shared_ptr<EventLoop> ofThisThread();

        /// Has the loop's thread call `work` once, the next time its loop goes
        /// round, and never before this returns.  It may be called on any thread.
        /// Work is begun in the order posted, by a loop that other work is
        /// running too, such as a dialog's; or never, if the loop runs no more.
        /// `work` must not throw, as most loops are C: the program ends if it does.
        void post(std::function<void()> work);

    protected:
        /// Has the loop's thread call doNext() once, the next time its loop goes
        /// round, and never before this returns; false if it cannot.
        virtual bool wake() = 0;

        /// Does the first of the work there is, having seen to it that the loop
        /// will come back for the rest, even from within it.
        void doNext() noexcept;

        /// Drops what work there is, and all posted from now on: wake() is not
        /// called again.
        void close();

    private:
        std::mutex _mutex;
        std::deque<std::function<void()>> _work;
        /// Whether a call of doNext() is on its way that will find the work.
        bool _woken = false;
        bool _closed = false;
    };

}  // namespace qicad::detail

#endif
