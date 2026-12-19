/// @file
/// The job engine, with jobs whose running the tests control: when each runs,
/// finishes and fails, and what it sees.
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "Detail/Jobs.hpp"
#include "Detail/ThreadPool.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::detail::JobEngine;
    using qicad::detail::JobRun;
    using qicad::detail::JobTag;
    using qicad::detail::JobTraits;

    /// A job family: Source is stored by its owner, Doubled and Added need it,
    /// and Summed needs both of those, so it sees them through two paths.
    enum class Fake : std::size_t { Source, Doubled, Added, Summed, count };

    struct Number {
        int value = 0;
    };

    /// What the tests make the jobs do, and what the jobs report.
    struct Control {
        std::mutex mutex;
        std::condition_variable changed;
        /// While set, Doubled waits for it to clear, or to be told to stop.
        bool holdDoubled = false;
        bool doubledHolding = false;
        /// What each job does instead of its work.
        std::optional<qicad::Error> failDoubled;
        bool throwInAdded = false;
        std::array<int, 4> runs{};
        std::optional<int> previousDoubled;
        std::optional<JobTag> previousDoubledTag;
        bool doubledStopped = false;

        void reset() {
            const std::scoped_lock lock(mutex);
            holdDoubled = false;
            doubledHolding = false;
            failDoubled.reset();
            throwInAdded = false;
            runs = {};
            previousDoubled.reset();
            previousDoubledTag.reset();
            doubledStopped = false;
        }

        void release() {
            {
                const std::scoped_lock lock(mutex);
                holdDoubled = false;
            }
            changed.notify_all();
        }

        bool waitUntilHolding() {
            std::unique_lock lock(mutex);
            return changed.wait_for(lock, std::chrono::seconds(30), [this] { return doubledHolding; });
        }
    };

    Control control;

}  // namespace

namespace qicad::detail {

    template <>
    struct JobTraits<Fake::Source> {
        using Output = Number;
        static constexpr std::array<Fake, 0> needs{};
        static constexpr bool fromOwner = true;
    };

    template <>
    struct JobTraits<Fake::Doubled> {
        using Output = Number;
        static constexpr std::array needs{Fake::Source};

        static Result<Number> run(const JobRun<Number>& job, const Number& source) {
            std::unique_lock lock(control.mutex);
            ++control.runs[1];
            if (job.previous) {
                control.previousDoubled = job.previous->value;
            }
            control.previousDoubledTag = job.previousTag;
            control.doubledHolding = true;
            control.changed.notify_all();
            while (control.holdDoubled && !job.stopped()) {
                control.changed.wait_for(lock, std::chrono::milliseconds(1));
            }
            control.doubledHolding = false;
            if (job.stopped()) {
                control.doubledStopped = true;
            }
            control.changed.notify_all();
            if (control.failDoubled) {
                return std::unexpected(*control.failDoubled);
            }
            return Number{source.value * 2};
        }
    };

    template <>
    struct JobTraits<Fake::Added> {
        using Output = Number;
        static constexpr std::array needs{Fake::Source};

        static Result<Number> run(const JobRun<Number>& /*job*/, const Number& source) {
            const std::scoped_lock lock(control.mutex);
            ++control.runs[2];
            if (control.throwInAdded) {
                throw std::runtime_error("added went wrong");
            }
            return Number{source.value + 1};
        }
    };

    template <>
    struct JobTraits<Fake::Summed> {
        using Output = Number;
        static constexpr std::array needs{Fake::Doubled, Fake::Added};

        static Result<Number> run(const JobRun<Number>& /*job*/, const Number& doubled, const Number& added) {
            const std::scoped_lock lock(control.mutex);
            ++control.runs[3];
            return Number{doubled.value + added.value};
        }
    };

}  // namespace qicad::detail

namespace {

    /// An engine with its source's result held by the test, standing in for
    /// the document: `advance()` changes the document, and `pump()` is what
    /// its owner does each time round.
    struct Owner {
        JobEngine<Fake> engine;
        JobTag now{1, 0};
        int source = 10;

        void pump() {
            engine.commit(now);
            if (engine.wantsFresh<Fake::Source>()) {
                engine.store<Fake::Source>(now, std::make_shared<const Number>(Number{source}));
            }
            engine.startReady();
        }

        void advance(int value) {
            ++now.revision;
            source = value;
        }

        /// Pumps until nothing is left to do.
        bool settle() {
            for (;;) {
                pump();
                if (!engine.pending()) {
                    return true;
                }
                engine.waitForFinished();
            }
        }
    };

    int valueOf(const std::shared_ptr<const Number>& number) {
        REQUIRE(number != nullptr);
        return number->value;
    }

}  // namespace

TEST_CASE("jobs: a result is made from its dependencies, each run once") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    // 10 doubled and 10 + 1.
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 31);
    CHECK(owner.engine.current<Fake::Summed>());
    CHECK(control.runs[1] == 1);
    CHECK(control.runs[2] == 1);
    CHECK(control.runs[3] == 1);
}

TEST_CASE("jobs: only what is asked for runs") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Added);
    REQUIRE(owner.settle());
    CHECK(valueOf(owner.engine.slot<Fake::Added>().value) == 11);
    CHECK(control.runs[1] == 0);
    CHECK(control.runs[3] == 0);
    CHECK(owner.engine.slot<Fake::Doubled>().value == nullptr);
}

TEST_CASE("jobs: a result reaches its slot only on commit") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Doubled);
    owner.pump();
    owner.engine.waitForFinished();
    // The job has finished, but its result waits for the owner's thread.
    CHECK(owner.engine.slot<Fake::Doubled>().value == nullptr);
    CHECK(!owner.engine.current<Fake::Doubled>());
    CHECK(owner.engine.pending());
    owner.pump();
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 20);
    CHECK(!owner.engine.pending());
}

TEST_CASE("jobs: a job starts once the last it needs finishes, the owner doing nothing") {
    control.reset();
    Owner owner;
    std::mutex mutex;
    std::condition_variable changed;
    int finished = 0;
    owner.engine.setReadyHandler([&] {
        const std::scoped_lock lock(mutex);
        ++finished;
        changed.notify_all();
    });
    owner.engine.want(Fake::Summed);
    owner.pump();
    {
        std::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds(30), [&] { return finished == 3; }));
    }
    CHECK(!owner.engine.current<Fake::Summed>());
    CHECK(owner.engine.pending());
    owner.pump();
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 31);
    CHECK(!owner.engine.pending());
}

TEST_CASE("jobs: a result finished but not yet shown is made again after a change") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Doubled);
    owner.pump();
    owner.engine.waitForFinished();
    owner.advance(50);
    REQUIRE(owner.settle());
    CHECK(owner.engine.current<Fake::Doubled>());
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 100);
}

TEST_CASE("jobs: changes at any moment leave every result from the last document") {
    control.reset();
    Owner owner;
    for (int i = 1; i <= 2000; ++i) {
        owner.advance(i);
        owner.engine.want(Fake::Summed);
        owner.pump();
        // Those it waits for may all have finished by now.
        if (i % 7 == 0 && owner.engine.pending()) {
            owner.engine.waitForFinished();
        }
        if (i % 50 == 0) {
            REQUIRE(owner.settle());
            CHECK(owner.engine.current<Fake::Summed>());
            CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 3 * i + 1);
        }
    }
}

TEST_CASE("jobs: nothing runs again until the document changes") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    CHECK(control.runs[3] == 1);
    // A change alone starts nothing: jobs run when asked for.
    owner.advance(20);
    owner.pump();
    CHECK(!owner.engine.pending());
    CHECK(control.runs[3] == 1);
    CHECK(!owner.engine.current<Fake::Summed>());
    // Its last result stays readable, though no longer current.
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 31);
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 61);
    CHECK(control.runs[3] == 2);
}

TEST_CASE("jobs: a request for a job already running shares its run") {
    control.reset();
    control.holdDoubled = true;
    Owner owner;
    owner.engine.want(Fake::Doubled);
    owner.pump();
    REQUIRE(control.waitUntilHolding());
    owner.engine.want(Fake::Doubled);
    owner.pump();
    owner.pump();
    control.release();
    REQUIRE(owner.settle());
    CHECK(control.runs[1] == 1);
}

TEST_CASE("jobs: replacing an input leaves a job reading it undisturbed") {
    control.reset();
    control.holdDoubled = true;
    Owner owner;
    owner.engine.want(Fake::Doubled);
    owner.pump();
    REQUIRE(control.waitUntilHolding());
    // The owner replaces the input the job holds, again and again; nothing
    // waits for the job, and it still sees the input it began with.
    for (int i = 0; i < 100; ++i) {
        owner.engine.store<Fake::Source>(owner.now, std::make_shared<const Number>(Number{1000 + i}));
    }
    CHECK(valueOf(owner.engine.slot<Fake::Source>().value) == 1099);
    control.release();
    REQUIRE(owner.settle());
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 20);
}

TEST_CASE("jobs: a change mid-run stops the job, and it runs again on the new document") {
    control.reset();
    control.holdDoubled = true;
    Owner owner;
    owner.engine.want(Fake::Summed);
    owner.pump();
    REQUIRE(control.waitUntilHolding());
    owner.advance(50);
    owner.pump();  // Tells the running job to stop, which ends its hold.
    control.release();
    REQUIRE(owner.settle());
    CHECK(control.doubledStopped);
    CHECK(control.runs[1] == 2);
    // Everything is from the new document: nothing mixes the two.
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 100);
    CHECK(valueOf(owner.engine.slot<Fake::Added>().value) == 51);
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 151);
    CHECK(owner.engine.current<Fake::Summed>());
}

TEST_CASE("jobs: a job is offered its last result, which is no dependency") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    const JobTag first = owner.now;
    CHECK(!control.previousDoubled.has_value());
    CHECK(!control.previousDoubledTag.has_value());
    owner.advance(7);
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    REQUIRE(control.previousDoubled.has_value());
    CHECK(*control.previousDoubled == 20);
    REQUIRE(control.previousDoubledTag.has_value());
    CHECK(*control.previousDoubledTag == first);
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 14);
}

TEST_CASE("jobs: an older result cannot replace a newer one") {
    control.reset();
    control.holdDoubled = true;
    Owner owner;
    owner.engine.want(Fake::Doubled);
    owner.pump();
    REQUIRE(control.waitUntilHolding());
    // A result for a later document arrives first.
    owner.now = JobTag{5, 0};
    owner.engine.store<Fake::Doubled>(owner.now, std::make_shared<const Number>(Number{-1}));
    control.release();
    owner.engine.waitForFinished();
    owner.pump();
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == -1);
    CHECK(owner.engine.current<Fake::Doubled>());
    CHECK(!owner.engine.pending());
}

TEST_CASE("jobs: a result stored without a tag is readable, not current, and is replaced") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    owner.engine.store<Fake::Doubled>(std::nullopt, std::make_shared<const Number>(Number{-1}));
    CHECK(!owner.engine.current<Fake::Doubled>());
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == -1);
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    CHECK(valueOf(owner.engine.slot<Fake::Doubled>().value) == 20);
    // What it replaced was not one of the job's own results to build on.
    CHECK(!control.previousDoubledTag.has_value());
    CHECK(control.previousDoubled == -1);
}

TEST_CASE("jobs: a failure is passed on to what depends on it, keeping the last result") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 31);
    {
        const std::scoped_lock lock(control.mutex);
        control.failDoubled = qicad::Error{qicad::ErrorCode::InvalidValue, "no good"};
    }
    owner.advance(20);
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    // Summed never ran; it fails as Doubled did, and is finished with.
    CHECK(control.runs[3] == 1);
    const auto failed = owner.engine.errorOf(Fake::Summed);
    REQUIRE(failed.has_value());
    CHECK(failed->message == "no good");
    CHECK(owner.engine.errorOf(Fake::Doubled).has_value());
    CHECK(!owner.engine.errorOf(Fake::Added).has_value());
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 31);
    // It is tried again once the document changes.
    {
        const std::scoped_lock lock(control.mutex);
        control.failDoubled.reset();
    }
    owner.advance(30);
    owner.engine.want(Fake::Summed);
    REQUIRE(owner.settle());
    CHECK(!owner.engine.errorOf(Fake::Summed).has_value());
    CHECK(valueOf(owner.engine.slot<Fake::Summed>().value) == 91);
}

TEST_CASE("jobs: after a failure, a job's last result does not say what it was made from") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    {
        const std::scoped_lock lock(control.mutex);
        control.failDoubled = qicad::Error{qicad::ErrorCode::InvalidValue, "no good"};
    }
    owner.advance(20);
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    {
        const std::scoped_lock lock(control.mutex);
        control.failDoubled.reset();
    }
    // The slot's tag is the failed run's, but its result is from the run before.
    owner.advance(30);
    owner.engine.want(Fake::Doubled);
    REQUIRE(owner.settle());
    CHECK(control.previousDoubled == 20);
    CHECK(!control.previousDoubledTag.has_value());
}

TEST_CASE("jobs: an exception from a job is its failure") {
    control.reset();
    control.throwInAdded = true;
    Owner owner;
    owner.engine.want(Fake::Added);
    REQUIRE(owner.settle());
    const auto failed = owner.engine.errorOf(Fake::Added);
    REQUIRE(failed.has_value());
    CHECK(failed->code == qicad::ErrorCode::InvalidValue);
    CHECK(failed->message == "added went wrong");
}

TEST_CASE("jobs: the ready handler says when there is something to commit") {
    control.reset();
    std::mutex mutex;
    std::condition_variable changed;
    int ready = 0;
    Owner owner;
    owner.engine.setReadyHandler([&] {
        const std::scoped_lock lock(mutex);
        ++ready;
        changed.notify_all();
    });
    owner.engine.want(Fake::Added);
    owner.pump();
    {
        std::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds(30), [&] { return ready > 0; }));
    }
    owner.pump();
    CHECK(valueOf(owner.engine.slot<Fake::Added>().value) == 11);
    CHECK(!owner.engine.pending());
}

TEST_CASE("jobs: an engine can be destroyed with a job running") {
    control.reset();
    control.holdDoubled = true;
    {
        Owner owner;
        owner.engine.want(Fake::Doubled);
        owner.pump();
        REQUIRE(control.waitUntilHolding());
    }
    // The job was told to stop, and finishes alone with nothing to report to.
    std::unique_lock lock(control.mutex);
    CHECK(control.changed.wait_for(lock, std::chrono::seconds(30), [] { return !control.doubledHolding; }));
    CHECK(control.doubledStopped);
    control.holdDoubled = false;
}

TEST_CASE("jobs: a copy takes the results but not the running jobs") {
    control.reset();
    Owner owner;
    owner.engine.want(Fake::Added);
    REQUIRE(owner.settle());
    Owner copy;
    copy.engine.copyResults(owner.engine);
    CHECK(valueOf(copy.engine.slot<Fake::Added>().value) == 11);
    CHECK(copy.engine.current<Fake::Added>());
    CHECK(!copy.engine.pending());
}

TEST_CASE("thread pool: every index is called once, on however many threads") {
    auto& pool = qicad::detail::threadPool();
    CHECK(pool.workers() >= 2);
    std::vector<std::atomic<int>> calls(1000);
    pool.forEach(calls.size(), [&](std::size_t i) { ++calls[i]; });
    for (const auto& call : calls) {
        CHECK(call.load() == 1);
    }
    pool.forEach(0, [](std::size_t) { CHECK(false); });
}

TEST_CASE("thread pool: forEach may be called from within forEach, on every worker at once") {
    auto& pool = qicad::detail::threadPool();
    std::atomic<int> calls = 0;
    pool.forEach(pool.workers() * 4, [&](std::size_t) { pool.forEach(16, [&](std::size_t) { ++calls; }); });
    CHECK(calls.load() == static_cast<int>(pool.workers()) * 4 * 16);
}

TEST_CASE("thread pool: the first exception is rethrown once the calls begun have returned") {
    auto& pool = qicad::detail::threadPool();
    std::atomic<int> calls = 0;
    bool thrown = false;
    try {
        pool.forEach(100, [&](std::size_t i) {
            ++calls;
            if (i == 3) {
                throw std::runtime_error("index 3");
            }
        });
    } catch (const std::runtime_error& e) {
        thrown = std::string(e.what()) == "index 3";
    }
    CHECK(thrown);
    CHECK(calls.load() == 100);
}
