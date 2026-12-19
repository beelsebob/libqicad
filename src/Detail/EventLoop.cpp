/// @file
/// The work waiting for a thread's event loop, whichever kind of loop it is.
#include "Detail/EventLoop.hpp"

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE

#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace qicad::detail {

    void EventLoop::post(std::function<void()> work) {
        const std::scoped_lock lock(_mutex);
        if (_closed) {
            return;
        }
        _work.push_back(std::move(work));
        if (!_woken) {
            _woken = wake();
        }
    }

    void EventLoop::doNext() noexcept {
        for (bool more = true; more;) {
            std::function<void()> work;
            {
                const std::scoped_lock lock(_mutex);
                _woken = false;
                if (_work.empty()) {
                    return;
                }
                work = std::move(_work.front());
                _work.pop_front();
                if (!_work.empty()) {
                    _woken = wake();
                }
                // Should the loop not be coming back, the rest is done now.
                more = !_work.empty() && !_woken;
            }
            work();
        }
    }

    void EventLoop::close() {
        std::deque<std::function<void()>> dropped;
        const std::scoped_lock lock(_mutex);
        _closed = true;
        dropped.swap(_work);
    }

}  // namespace qicad::detail

#endif
