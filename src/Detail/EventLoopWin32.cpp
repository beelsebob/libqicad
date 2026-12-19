/// @file
/// The event loop of Windows applications: a thread's message loop, reached through
/// a window of its own that is never shown.
#include "Detail/EventLoop.hpp"

#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <memory>

namespace qicad::detail {

    namespace {

        /// What tells the window that there is work.
        constexpr UINT workPosted = WM_APP;

        class Win32EventLoop final : public EventLoop {
        public:
            /// Makes the window, for the thread calling this to take messages for.
            Win32EventLoop() : _window(CreateWindowExW(0, windowClass(), L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, module(), nullptr)) {
                if (_window != nullptr) {
                    SetWindowLongPtrW(_window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
                }
            }

            /// Destroys the window, which only its own thread can, dropping what is
            /// still to be done.
            void end() {
                close();
                if (_window != nullptr) {
                    SetWindowLongPtrW(_window, GWLP_USERDATA, 0);
                    DestroyWindow(_window);
                }
            }

        private:
            bool wake() override { return _window != nullptr && PostMessageW(_window, workPosted, 0, 0) != 0; }

            /// The module this code is in, whether a program or a library.
            static HINSTANCE module() {
                HMODULE found = nullptr;
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&received),
                                   &found);
                return found;
            }

            /// The window's class, registered when first needed.
            static LPCWSTR windowClass() {
                static constexpr const wchar_t* name = L"QiCadEventLoop";
                [[maybe_unused]] static const ATOM registered = [] {
                    WNDCLASSEXW made{};
                    made.cbSize = sizeof made;
                    made.lpfnWndProc = &received;
                    made.hInstance = module();
                    made.lpszClassName = name;
                    return RegisterClassExW(&made);
                }();
                return name;
            }

            static LRESULT CALLBACK received(HWND window, UINT message, WPARAM wide, LPARAM longer) {
                auto* loop = reinterpret_cast<Win32EventLoop*>(GetWindowLongPtrW(window, GWLP_USERDATA));
                if (message != workPosted || loop == nullptr) {
                    return DefWindowProcW(window, message, wide, longer);
                }
                loop->doNext();
                return 0;
            }

            HWND _window;
        };

        /// A thread's loop, ended with the thread.
        struct ThreadsLoop {
            ThreadsLoop() = default;
            ThreadsLoop(const ThreadsLoop&) = delete;
            ThreadsLoop& operator=(const ThreadsLoop&) = delete;

            ~ThreadsLoop() { loop->end(); }

            std::shared_ptr<Win32EventLoop> loop = std::make_shared<Win32EventLoop>();
        };

    }  // namespace

    std::shared_ptr<EventLoop> EventLoop::ofThisThread() {
        thread_local const ThreadsLoop held;
        return held.loop;
    }

}  // namespace qicad::detail

#endif
