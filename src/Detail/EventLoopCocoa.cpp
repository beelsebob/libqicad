/// @file
/// The event loop of Cocoa applications: a thread's CFRunLoop.
#include "Detail/EventLoop.hpp"

#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_COCOA

#include <CoreFoundation/CoreFoundation.h>

#include <memory>

namespace qicad::detail {

    namespace {

        class CocoaEventLoop final : public EventLoop, public std::enable_shared_from_this<CocoaEventLoop> {
        public:
            /// Keeps `loop`, so that posting is safe after its thread has ended.
            explicit CocoaEventLoop(CFRunLoopRef loop) : _loop(loop) { CFRetain(_loop); }

            CocoaEventLoop(const CocoaEventLoop&) = delete;
            CocoaEventLoop& operator=(const CocoaEventLoop&) = delete;

            ~CocoaEventLoop() override { CFRelease(_loop); }

        private:
            bool wake() override {
                const std::weak_ptr<CocoaEventLoop> self = weak_from_this();
                // The common modes, so that it is also done while a menu is open
                // or a window is being resized.
                CFRunLoopPerformBlock(_loop, kCFRunLoopCommonModes, ^{
                  if (const auto held = self.lock()) {
                      held->doNext();
                  }
                });
                CFRunLoopWakeUp(_loop);
                return true;
            }

            CFRunLoopRef _loop;
        };

    }  // namespace

    std::shared_ptr<EventLoop> EventLoop::ofThisThread() {
        thread_local const auto held = std::make_shared<CocoaEventLoop>(CFRunLoopGetCurrent());
        return held;
    }

}  // namespace qicad::detail

#endif
