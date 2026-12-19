/// @file
/// Continuations given to startJob(), called by whichever event loop the library
/// was built for: when, on which thread, with what, and what they may do.
#include "QiCad/EventLoop.hpp"

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE

#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_COCOA
#include <CoreFoundation/CoreFoundation.h>
#elif QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_GLIB
#include <glib.h>
#elif QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Detail/EventLoop.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Result;
    using qicad::board::JobKind;
    using SchematicJobKind = qicad::schematic::JobKind;

    using Index = std::shared_ptr<const qicad::board::SpatialIndex>;
    using Fills = std::shared_ptr<const qicad::board::ZoneFills>;
    using Report = std::shared_ptr<const qicad::drc::Report>;

    /// Runs this thread's event loop for a moment, as an application would.
    void turnLoop() {
#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_COCOA
        // Without sources to wait for it returns at once, so is not left to wait.
        if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) == kCFRunLoopRunFinished) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
#elif QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_GLIB
        if (!g_main_context_iteration(g_main_context_get_thread_default(), FALSE)) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
#elif QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_WIN32
        MSG message;
        if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        } else {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
#endif
    }

    /// Runs the loop, and nothing else, until `done()`; false if it never is.
    template <class Done>
    bool loopUntil(const Done& done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!done()) {
            if (std::chrono::steady_clock::now() > end) {
                return false;
            }
            turnLoop();
        }
        return true;
    }

    /// Runs the loop for long enough that anything waiting would be called.
    void loopAWhile() {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
        while (std::chrono::steady_clock::now() < end) {
            turnLoop();
        }
    }

    qicad::Board board(const std::string& more = "") {
        auto parsed = qicad::Board::parse(R"((kicad_pcb (version 20260206)
            (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (25 "Edge.Cuts" user))
            (net 0 "") (net 1 "GND") (net 2 "VCC")
            (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
            (segment (start 5 15.55) (end 25 15.55) (width 0.5) (layer "F.Cu") (net "GND"))
            (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29)))))" +
                                          more + ")");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    void addTrack(qicad::Board& b, double y) {
        qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{5, y}}, "F.Cu"};
        segment.end = qicad::Vector2d{20, 0};
        segment.width = 0.2;
        segment.net = qicad::NetName{"VCC"};
        REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(segment); }));
    }

}  // namespace

TEST_CASE("event loop: work is done in order, on the loop's thread, once the loop goes round") {
    const auto loop = qicad::detail::EventLoop::ofThisThread();
    std::vector<int> done;
    bool here = true;
    const auto home = std::this_thread::get_id();
    const auto work = [&](int i) {
        return [&, i] {
            done.push_back(i);
            here = here && std::this_thread::get_id() == home;
        };
    };
    loop->post(work(0));
    CHECK(done.empty());
    std::thread([&] {
        for (int i = 1; i < 1000; ++i) {
            loop->post(work(i));
        }
    }).join();
    CHECK(done.empty());
    REQUIRE(loopUntil([&] { return done.size() == 1000; }));
    CHECK(here);
    bool ordered = true;
    for (int i = 0; i < 1000; ++i) {
        ordered = ordered && done[static_cast<std::size_t>(i)] == i;
    }
    CHECK(ordered);
}

TEST_CASE("event loop: work that runs the loop itself, as a dialog does, does not hold up the rest") {
    const auto loop = qicad::detail::EventLoop::ofThisThread();
    bool second = false;
    bool seenInside = false;
    bool finished = false;
    loop->post([&] {
        loopAWhile();
        seenInside = second;
        finished = true;
    });
    loop->post([&] { second = true; });
    REQUIRE(loopUntil([&] { return finished; }));
    CHECK(seenInside);
}

TEST_CASE("event loop: what a thread running no loop is given is done by no other") {
    std::atomic<bool> posted = false;
    std::atomic<bool> looped = false;
    std::atomic<bool> called = false;
    std::thread other([&] {
        const auto loop = qicad::detail::EventLoop::ofThisThread();
        loop->post([&] { called = true; });
        posted = true;
        while (!looped) {
            std::this_thread::yield();
        }
    });
    while (!posted) {
        std::this_thread::yield();
    }
    loopAWhile();
    CHECK(!called);
    looped = true;
    other.join();
}

TEST_CASE("event loop: posting to a thread that has ended does nothing") {
    std::shared_ptr<qicad::detail::EventLoop> loop;
    std::thread([&] { loop = qicad::detail::EventLoop::ofThisThread(); }).join();
    bool called = false;
    loop->post([&] { called = true; });
    loopAWhile();
    CHECK(!called);
}

TEST_CASE("job continuations: the loop alone brings the report, on the board's thread") {
    auto b = board();
    int calls = 0;
    std::thread::id on;
    b.startJob<JobKind::DesignRules>([&](Result<Report> report) {
        ++calls;
        on = std::this_thread::get_id();
        REQUIRE_OK(report);
        CHECK(!(*report)->violations.empty());
        CHECK(*report == b.designRuleReport());
        CHECK(b.isCurrent(**report));
    });
    CHECK(calls == 0);
    REQUIRE(loopUntil([&] { return calls > 0; }));
    CHECK(on == std::this_thread::get_id());

    // Once only, though the job runs again.
    addTrack(b, 5);
    REQUIRE_OK(b.runJob<JobKind::DesignRules>());
    loopAWhile();
    CHECK(calls == 1);
}

TEST_CASE("job continuations: a current result waits for the loop too, and waiting for jobs calls nothing") {
    auto b = board();
    const auto index = b.runJob<JobKind::SpatialIndex>();
    REQUIRE_OK(index);
    Index given;
    b.startJob<JobKind::SpatialIndex>([&](Result<Index> found) { given = found.value_or(nullptr); });
    CHECK(given == nullptr);
    b.waitForJobs();
    CHECK(given == nullptr);
    REQUIRE(loopUntil([&] { return given != nullptr; }));
    CHECK(given == *index);
}

TEST_CASE("job continuations: edits meanwhile have the job run again, with nothing asked of the board") {
    auto b = board();
    int calls = 0;
    b.startJob<JobKind::DesignRules>([&](Result<Report> report) {
        ++calls;
        REQUIRE_OK(report);
        CHECK(b.isCurrent(**report));
    });
    for (int i = 0; i < 20; ++i) {
        addTrack(b, 1 + i);
        std::this_thread::sleep_for(std::chrono::microseconds(100 * i));
    }
    REQUIRE(loopUntil([&] { return calls > 0; }));
    loopAWhile();
    CHECK(calls == 1);
}

TEST_CASE("job continuations: one that edits the board leaves the rest to wait for new results") {
    auto b = board();
    std::vector<int> order;
    Index before;
    b.startJob<JobKind::SpatialIndex>([&](Result<Index> index) {
        order.push_back(1);
        REQUIRE_OK(index);
        before = *index;
        addTrack(b, 5);
        // And may start another.
        b.startJob<JobKind::ZoneFill>([&](Result<Fills> fills) {
            order.push_back(0);
            REQUIRE_OK(fills);
            CHECK(**fills == b.zoneFills());
        });
    });
    b.startJob<JobKind::SpatialIndex>([&](Result<Index> index) {
        order.push_back(2);
        REQUIRE_OK(index);
        CHECK(*index != before);
        CHECK(*index == b.spatialIndex());
    });
    REQUIRE(loopUntil([&] { return order.size() == 3; }));
    CHECK(order.front() == 1);
}

TEST_CASE("job continuations: a failure is given, of the job or of one it needs") {
    auto b = board(R"((gr_text "${WHAT}" (at 10 40) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15)))))");
    qicad::Environment environment;
    environment.textResolvers.emplace_back([](std::string_view) -> std::optional<std::string> { throw std::runtime_error("no such luck"); });
    b.setStandardInputs(environment, nullptr);
    std::vector<std::string> errors;
    b.startJob<JobKind::DesignRules>([&](Result<Report> report) { errors.push_back(report ? "" : report.error().message); });
    b.startJob<JobKind::TextSubstitution>([&](Result<void> made) { errors.push_back(made ? "" : made.error().message); });
    REQUIRE(loopUntil([&] { return errors.size() == 2; }));
    CHECK((errors == std::vector<std::string>{"no such luck", "no such luck"}));
}

TEST_CASE("job continuations: they follow a board that moves, and go with one destroyed") {
    int calls = 0;
    const auto count = [&](Result<Index>) {
        ++calls;
    };
    auto from = board();
    from.startJob<JobKind::SpatialIndex>(count);
    const qicad::Board copy{from};
    qicad::Board moved = std::move(from);
    qicad::Board again = board();
    // What the board assigned to was waiting for goes with it.
    again.startJob<JobKind::SpatialIndex>([&](Result<Index>) { calls += 100; });
    again = std::move(moved);
    REQUIRE(loopUntil([&] { return calls > 0; }));
    loopAWhile();
    CHECK(calls == 1);
    CHECK(again.spatialIndex() != nullptr);
    {
        auto gone = board();
        gone.startJob<JobKind::SpatialIndex>(count);
    }
    loopAWhile();
    CHECK(calls == 1);
}

TEST_CASE("job continuations: one may destroy its board") {
    auto b = std::make_unique<qicad::Board>(board());
    int calls = 0;
    b->startJob<JobKind::SpatialIndex>([&](Result<Index> index) {
        ++calls;
        b.reset();
        // The result stands without it.
        CHECK(index.has_value());
        CHECK(*index != nullptr);
    });
    b->startJob<JobKind::DesignRules>([&](Result<Report>) { calls += 100; });
    REQUIRE(loopUntil([&] { return calls > 0; }));
    loopAWhile();
    CHECK(calls == 1);
}

TEST_CASE("job continuations: a board on another thread has its own called there") {
    const auto home = std::this_thread::get_id();
    std::thread::id on;
    bool called = false;
    std::thread([&] {
#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_GLIB
        GMainContext* context = g_main_context_new();
        g_main_context_push_thread_default(context);
#endif
        {
            auto b = board();
            b.startJob<JobKind::ZoneFill>([&](Result<Fills> fills) {
                on = std::this_thread::get_id();
                called = fills.has_value();
            });
            (void)loopUntil([&] { return called; });
        }
#if QICAD_EVENT_LOOP == QICAD_EVENT_LOOP_GLIB
        g_main_context_pop_thread_default(context);
        g_main_context_unref(context);
#endif
    }).join();
    CHECK(called);
    CHECK(on != home);
    CHECK(on != std::thread::id{});
}

TEST_CASE("job continuations: an empty one only starts the job") {
    auto b = board();
    const auto token = b.startJob<JobKind::SpatialIndex>(nullptr);
    CHECK(b.waitForJob(token).has_value());
    loopAWhile();
}

TEST_CASE("job continuations: a schematic's jobs give theirs") {
    auto parsed = qicad::Schematic::parse(R"((kicad_sch (version 20260306) (generator "test") (uuid "11111111-1111-4111-8111-111111111111") (paper "A4")
        (wire (pts (xy 0 0) (xy 20 0)) (stroke (width 0) (type default)) (uuid "22222222-2222-4222-8222-222222222222"))
        (label "A" (at 0 0 0) (effects (font (size 1.27 1.27))) (uuid "33333333-3333-4333-8333-333333333333"))))");
    REQUIRE_OK(parsed);
    qicad::Schematic root = std::move(*parsed);
    int calls = 0;
    root.startJob<SchematicJobKind::ElectricalRules>([&](Result<std::shared_ptr<const qicad::erc::Report>> report) {
        ++calls;
        REQUIRE_OK(report);
        CHECK(*report == root.electricalRuleReport());
        CHECK(root.isCurrent(**report));
    });
    root.startJob<SchematicJobKind::Connectivity>([&](Result<std::shared_ptr<const qicad::schematic::Connectivity>> nets) {
        ++calls;
        REQUIRE_OK(nets);
        CHECK((*nets)->net("/A") != nullptr);
    });
    REQUIRE(loopUntil([&] { return calls == 2; }));
}

#endif
