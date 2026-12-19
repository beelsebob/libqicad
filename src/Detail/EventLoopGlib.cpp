/// @file
/// The event loop of GTK applications, and of most Qt ones on Linux: a thread's
/// default GMainContext.
#include "Detail/EventLoop.hpp"

#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_GLIB

#include <glib.h>

#include <memory>
#include <thread>

namespace qicad::detail {

    namespace {

        class GlibEventLoop final : public EventLoop, public std::enable_shared_from_this<GlibEventLoop> {
        public:
            /// Takes over a reference to `context`.
            explicit GlibEventLoop(GMainContext* context) : _context(context) {}

            GlibEventLoop(const GlibEventLoop&) = delete;
            GlibEventLoop& operator=(const GlibEventLoop&) = delete;

            ~GlibEventLoop() override { g_main_context_unref(_context); }

            [[nodiscard]] const GMainContext* context() const noexcept { return _context; }

        private:
            using Self = std::weak_ptr<GlibEventLoop>;

            bool wake() override {
                // An idle source, though of the priority other events have.
                GSource* source = g_idle_source_new();
                g_source_set_priority(source, G_PRIORITY_DEFAULT);
                g_source_set_callback(source, &GlibEventLoop::call, new Self(weak_from_this()), &GlibEventLoop::destroy);
                g_source_attach(source, _context);
                g_source_unref(source);
                return true;
            }

            static gboolean call(gpointer self) {
                // A thread with no context of its own is given the main thread's,
                // which is no place for its work: it has no loop to do it.
                if (const auto held = static_cast<const Self*>(self)->lock(); held && held->_thread == std::this_thread::get_id()) {
                    held->doNext();
                }
                return G_SOURCE_REMOVE;
            }

            static void destroy(gpointer self) { delete static_cast<Self*>(self); }

            GMainContext* _context;
            std::thread::id _thread = std::this_thread::get_id();
        };

    }  // namespace

    std::shared_ptr<EventLoop> EventLoop::ofThisThread() {
        thread_local std::shared_ptr<GlibEventLoop> held;
        // A thread's default may be changed.
        GMainContext* context = g_main_context_ref_thread_default();
        if (held && held->context() == context) {
            g_main_context_unref(context);
        } else {
            held = std::make_shared<GlibEventLoop>(context);
        }
        return held;
    }

}  // namespace qicad::detail

#endif
