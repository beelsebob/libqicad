/// @file
/// Internal: jobs that derive results from a document in the background.
///
/// A family of jobs is an enum whose last enumerator is `count`.  JobTraits ties
/// each enumerator to its result, the jobs whose results it needs, and how it
/// is run:
///
///     template <>
///     struct JobTraits<Family::Index> {
///         using Output = Index;
///         static constexpr std::array needs{Family::Snapshot};
///         static Result<Index> run(const JobRun<Index>& job, const Snapshot& snapshot);
///     };
///
/// A job's `run` is a function of its inputs, which it receives in the order
/// `needs` lists them.  It writes only to its own result, and never touches the
/// document, so what it reads cannot change under it.  A job needs only jobs
/// before it in the enum, so a cycle does not compile.  A job with
/// `fromOwner = true` has no `run`: the owner of the engine stores its results,
/// as a job that must read the document itself does.
///
/// The engine belongs to the thread owning the document, and so do the results it
/// shows.  A job runs on the shared pool, holding a reference to each of its
/// inputs, so that replacing a result never disturbs a job reading it.  Once it
/// finishes, the jobs waiting for it start from there, with no help from the
/// owner; but what it made is only shown when the owner calls commit().
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <compare>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/ThreadPool.hpp"
#include "QiCad/Common.hpp"

namespace qicad::detail {

    /// What a result was made from: a revision of the document, and a
    /// generation of the other things it depends on.  Each only ever grows.
    struct JobTag {
        std::uint64_t revision = 0;
        std::uint64_t inputs = 0;

        friend auto operator<=>(const JobTag&, const JobTag&) = default;
    };

    template <auto K>
    struct JobTraits;

    /// What a job's `run` knows beside its inputs.
    template <class Output>
    struct JobRun {
        /// This job's last result, if it has made one; a job may build on it
        /// instead of starting afresh.  It is no dependency: it may be from
        /// any earlier tag, or from none.
        const Output* previous = nullptr;
        /// What `previous` was made from; none when that cannot be said, as when
        /// no run of this job made it, or the job has failed since.
        std::optional<JobTag> previousTag;
        /// What this run is making its result from.
        JobTag tag;
        /// Set once the result is no longer wanted.
        const std::atomic<bool>* stop = nullptr;

        /// Whether the job should give up: it may return any error, which is
        /// ignored.
        [[nodiscard]] bool stopped() const noexcept { return stop->load(std::memory_order_relaxed); }
    };

    /// Runs a document's jobs in the background, each once what it needs is made.
    template <class Kind>
    class JobEngine {
    public:
        static constexpr std::size_t kinds = static_cast<std::size_t>(Kind::count);

        template <Kind K>
        using Output = typename JobTraits<K>::Output;

        /// The latest result of a job.
        template <Kind K>
        struct Slot {
            /// What the result was made from; none for one stored without a
            /// tag, which no job counts as current.
            std::optional<JobTag> tag;
            /// The latest result, which may be older than `tag` if the job
            /// has since failed.
            std::shared_ptr<const Output<K>> value;
            /// Why there is no result for `tag`.
            std::optional<Error> error;
        };

        JobEngine() : _state(std::make_shared<State>()) {
            static_assert(needsOnlyEarlier(std::make_index_sequence<kinds>{}), "a job may only need jobs before it in the enum");
        }

        /// Which engine of its family this is: no two have the same, and none 0.
        [[nodiscard]] std::uint64_t id() const noexcept { return _id; }

        JobEngine(const JobEngine&) = delete;
        JobEngine& operator=(const JobEngine&) = delete;

        /// Tells running jobs to stop.  They finish alone, their results
        /// discarded, starting no others, and the ready handler is not called again.
        ~JobEngine() {
            const std::scoped_lock lock(_state->mutex);
            _state->closed = true;
            _state->ready = nullptr;
            _state->wake = nullptr;
            for (const auto& run : _state->running) {
                if (run.stop) {
                    run.stop->store(true, std::memory_order_relaxed);
                }
            }
        }

        /// Takes the results `other` shows, but none of its running jobs.
        void copyResults(const JobEngine& other) {
            const std::scoped_lock lock(_state->mutex);
            _slots = other._slots;
            _now = other._now;
            _state->slots = _slots;
            _state->now = _now;
        }

        /// Asks for job `kind`'s result, and through it its dependencies'.
        /// Asked for jobs are started by startReady(), or by the last job they
        /// wait for.  A job is forgotten again once its result for the tag then
        /// current is shown.
        void want(Kind kind) {
            const std::scoped_lock lock(_state->mutex);
            _state->wanted[index(kind)] = true;
        }

        /// Sets what is called, on a worker, when a job has finished and
        /// commit() has something to do.  It must not touch the document.
        void setReadyHandler(std::function<void()> handler) {
            const std::scoped_lock lock(_state->mutex);
            _state->ready = std::move(handler);
        }

        /// Sets what else is called as the ready handler is: that is the program's,
        /// and this the library's own.
        void setWakeHandler(std::function<void()> handler) {
            const std::scoped_lock lock(_state->mutex);
            _state->wake = std::move(handler);
        }

        /// Shows every finished job's result in its slot, and tells any job
        /// still making a result for an older tag than `now` to stop.
        void commit(JobTag now) {
            const std::scoped_lock lock(_state->mutex);
            _now = now;
            _state->now = now;
            for (const auto& run : _state->running) {
                if (run.stop && run.tag != now) {
                    run.stop->store(true, std::memory_order_relaxed);
                }
            }
            show();
        }

        /// Whether job `K` is needed, and has no result for the current tag.
        template <Kind K>
        [[nodiscard]] bool wantsFresh() const {
            const std::scoped_lock lock(_state->mutex);
            return _state->neededNow()[index(K)] && !current<K>();
        }

        /// Replaces job `K`'s result with `value`.
        template <Kind K>
        void store(std::optional<JobTag> tag, std::shared_ptr<const Output<K>> value) {
            const std::scoped_lock lock(_state->mutex);
            auto& held = std::get<index(K)>(_slots);
            held.tag = tag;
            held.value = std::move(value);
            held.error.reset();
            std::get<index(K)>(_state->slots) = held;
        }

        /// Starts every needed job that is not running, has no result for the
        /// current tag, and whose inputs all do; those that wait for others
        /// start as the last of those finishes.  A job with a failed input
        /// fails the same way, without running.
        void startReady() {
            std::vector<std::function<void()>> starts;
            {
                const std::scoped_lock lock(_state->mutex);
                starts = State::takeReady(_state);
                show();
                for (std::size_t i = 0; i < kinds; ++i) {
                    if (_state->wanted[i] && isCurrent(static_cast<Kind>(i))) {
                        _state->wanted[i] = false;
                    }
                }
            }
            submit(std::move(starts));
        }

        /// Whether a job asked for has no result to show yet, any is running, or
        /// commit() has something to do.
        [[nodiscard]] bool pending() const {
            const std::scoped_lock lock(_state->mutex);
            return _state->finished || std::ranges::any_of(_state->wanted, std::identity{}) ||
                   std::ranges::any_of(_state->running, [](const Running& run) { return run.stop != nullptr; });
        }

        /// Blocks until a job has finished that commit() has not yet shown: for
        /// ever, if the engine is not pending().
        void waitForFinished() {
            std::unique_lock lock(_state->mutex);
            _state->changed.wait(lock, [this] { return _state->finished; });
        }

        /// The slot of the job `K`.
        template <Kind K>
        [[nodiscard]] const Slot<K>& slot() const {
            return std::get<index(K)>(_slots);
        }

        /// Whether job `K` has a result, or has failed, for the current tag.
        template <Kind K>
        [[nodiscard]] bool current() const {
            const auto& held = slot<K>();
            return held.tag && *held.tag == _now;
        }

        /// Whether the latest result of `kind` is for the document as it now is.
        [[nodiscard]] bool isCurrent(Kind kind) const {
            bool out = false;
            atKind(kind, [&]<Kind K>() { out = current<K>(); });
            return out;
        }

        /// What job `kind`'s result was made from, if it was made by a job.
        [[nodiscard]] std::optional<JobTag> tagOf(Kind kind) const {
            std::optional<JobTag> out;
            atKind(kind, [&]<Kind K>() { out = slot<K>().tag; });
            return out;
        }

        /// Why job `kind` has no result for the current tag, if it failed.
        [[nodiscard]] std::optional<Error> errorOf(Kind kind) const {
            std::optional<Error> out;
            atKind(kind, [&]<Kind K>() {
                if (current<K>()) {
                    out = slot<K>().error;
                }
            });
            return out;
        }

    private:
        /// The type that holds a slot for each job.
        template <std::size_t... I>
        static auto slotsOf(std::index_sequence<I...>) -> std::tuple<Slot<static_cast<Kind>(I)>...>;
        using Slots = decltype(slotsOf(std::make_index_sequence<kinds>{}));

        /// A running job: what it is making its result from, and how to stop it.
        struct Running {
            std::shared_ptr<std::atomic<bool>> stop;
            JobTag tag;
        };

        /// The place of `kind` among the jobs.
        [[nodiscard]] static constexpr std::size_t index(Kind kind) noexcept { return static_cast<std::size_t>(kind); }

        /// Calls `visit` with the enumerator `kind` as its template argument.
        template <class F>
        static constexpr void atKind(Kind kind, F&& visit) {
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                ((index(kind) == I ? visit.template operator()<static_cast<Kind>(I)>() : void()), ...);
            }(std::make_index_sequence<kinds>{});
        }

        /// Whether the job `K` is made on the owner's thread.
        template <Kind K>
        [[nodiscard]] static consteval bool isFromOwner() {
            if constexpr (requires { JobTraits<K>::fromOwner; }) {
                return JobTraits<K>::fromOwner;
            } else {
                return false;
            }
        }

        /// Whether the job `K` needs only jobs before it.
        template <std::size_t... I>
        [[nodiscard]] static consteval bool needsOnlyEarlier(std::index_sequence<I...> /*kinds*/) {
            const auto earlier = []<Kind K>() {
                for (const Kind need : JobTraits<K>::needs) {
                    if (index(need) >= index(K)) {
                        return false;
                    }
                }
                return true;
            };
            return (earlier.template operator()<static_cast<Kind>(I)>() && ...);
        }

        /// The jobs job `kind` needs.
        [[nodiscard]] static constexpr std::span<const Kind> needsOf(std::size_t kind) noexcept {
            std::span<const Kind> out;
            atKind(static_cast<Kind>(kind), [&]<Kind K>() { out = std::span<const Kind>(JobTraits<K>::needs); });
            return out;
        }

        /// What the engine shares with its running jobs, guarded by `mutex`.  Its
        /// slots are ahead of those the engine shows by what has finished since
        /// the last commit().
        struct State {
            std::mutex mutex;
            std::condition_variable changed;
            Slots slots;
            std::array<bool, kinds> wanted{};
            std::array<Running, kinds> running{};
            JobTag now;
            /// Whether anything has finished that the engine does not show.
            bool finished = false;
            /// Whether the engine has gone, so that nothing more should start.
            bool closed = false;
            std::function<void()> ready;
            std::function<void()> wake;

            /// Whether job `K` has a result, or has failed, for the current tag.
            template <Kind K>
            [[nodiscard]] bool current() const {
                const auto& held = std::get<index(K)>(slots);
                return held.tag && *held.tag == now;
            }

            /// The jobs asked for, and all they depend on.
            [[nodiscard]] std::array<bool, kinds> neededNow() const {
                std::array<bool, kinds> needed = wanted;
                for (std::size_t i = kinds; i-- > 0;) {
                    if (needed[i]) {
                        for (const Kind need : needsOf(i)) {
                            needed[index(need)] = true;
                        }
                    }
                }
                return needed;
            }

            /// Marks every job that can start as running, and returns what runs
            /// each, to submit() once the mutex is free.
            [[nodiscard]] static std::vector<std::function<void()>> takeReady(const std::shared_ptr<State>& state) {
                std::vector<std::function<void()>> starts;
                const auto needed = state->neededNow();
                [&]<std::size_t... I>(std::index_sequence<I...>) {
                    (takeIfReady<static_cast<Kind>(I)>(state, needed[I], starts), ...);
                }(std::make_index_sequence<kinds>{});
                return starts;
            }

            /// The results job `K` needs, in the order it lists them.
            template <Kind K>
            [[nodiscard]] auto inputsOf() const {
                return [&]<std::size_t... I>(std::index_sequence<I...>) {
                    return std::make_tuple(std::get<index(JobTraits<K>::needs[I])>(slots).value...);
                }(std::make_index_sequence<JobTraits<K>::needs.size()>{});
            }

            /// Whether job `K`'s inputs all have results for the current tag, and
            /// the error of the first that failed.
            template <Kind K>
            [[nodiscard]] std::pair<bool, std::optional<Error>> inputsReady() const {
                return [&]<std::size_t... I>(std::index_sequence<I...>) {
                    bool allCurrent = true;
                    std::optional<Error> failed;
                    const auto check = [&]<Kind Need>() {
                        const auto& held = std::get<index(Need)>(slots);
                        if (!current<Need>()) {
                            allCurrent = false;
                        } else if (!failed && held.error) {
                            failed = held.error;
                        }
                    };
                    (check.template operator()<JobTraits<K>::needs[I]>(), ...);
                    return std::pair{allCurrent, std::move(failed)};
                }(std::make_index_sequence<JobTraits<K>::needs.size()>{});
            }

            /// Adds what runs the job `K` to `starts`, if it is `needed` and all it
            /// needs is current.
            template <Kind K>
            static void takeIfReady(const std::shared_ptr<State>& state, bool needed, std::vector<std::function<void()>>& starts) {
                if constexpr (!isFromOwner<K>()) {
                    auto& held = std::get<index(K)>(state->slots);
                    // A result newer than the current tag would only be kept in
                    // place of what this made, when the job would start again.
                    if (!needed || (held.tag && *held.tag >= state->now) || state->running[index(K)].stop) {
                        return;
                    }
                    auto [ready, failed] = state->template inputsReady<K>();
                    if (!ready) {
                        return;
                    }
                    if (failed) {
                        held.tag = state->now;
                        held.error = std::move(failed);
                        state->finished = true;
                        return;
                    }
                    auto stop = std::make_shared<std::atomic<bool>>(false);
                    state->running[index(K)] = {stop, state->now};
                    // After a failure the result is older than the tag, which says nothing of it.
                    const std::optional<JobTag> previousTag = held.error ? std::nullopt : held.tag;
                    starts.emplace_back([state, inputs = state->template inputsOf<K>(), previous = held.value, previousTag, tag = state->now, stop] {
                        const JobRun<Output<K>> job{previous.get(), previousTag, tag, stop.get()};
                        const auto result = invoke<K>(job, inputs, std::make_index_sequence<JobTraits<K>::needs.size()>{});
                        std::vector<std::function<void()>> next;
                        {
                            const std::scoped_lock lock(state->mutex);
                            if (state->closed) {
                                return;
                            }
                            state->template finish<K>(tag, result, stop->load(std::memory_order_relaxed));
                            next = takeReady(state);
                            state->finished = true;
                            state->changed.notify_all();
                            if (state->ready) {
                                state->ready();
                            }
                            if (state->wake) {
                                state->wake();
                            }
                        }
                        submit(std::move(next));
                    });
                }
            }

            /// Moves a finished job's result into its slot.  A result for an old
            /// tag is kept for the job to build on, but is not current.  A failure
            /// is only worth keeping for the current tag, unless the job was told
            /// to stop, when failing is what it was asked to do.
            template <Kind K>
            void finish(JobTag tag, const Result<std::shared_ptr<const Output<K>>>& result, bool stopped) {
                running[index(K)].stop.reset();
                auto& held = std::get<index(K)>(slots);
                if (!result) {
                    if (!stopped && tag == now) {
                        held.tag = tag;
                        held.error = result.error();
                    }
                    return;
                }
                if (held.tag && *held.tag > tag) {
                    return;
                }
                held.tag = tag;
                held.value = *result;
                held.error.reset();
            }
        };

        /// Gives the pool what takeReady() returned.  The mutex must be free, as
        /// a pool without workers runs each at once.
        static void submit(std::vector<std::function<void()>> starts) {
            for (auto& start : starts) {
                threadPool().submit(std::move(start));
            }
        }

        /// Shows what has finished; the mutex must be held.
        void show() {
            if (_state->finished) {
                _slots = _state->slots;
                _state->finished = false;
            }
        }

        /// The result of the job `K` from `inputs`, each a result it needs.
        template <Kind K, class Inputs, std::size_t... I>
        [[nodiscard]] static Result<std::shared_ptr<const Output<K>>> invoke(const JobRun<Output<K>>& job, const Inputs& inputs,
                                                                            std::index_sequence<I...> /*needs*/) {
            try {
                auto made = JobTraits<K>::run(job, *std::get<I>(inputs)...);
                if (!made) {
                    return std::unexpected(std::move(made.error()));
                }
                return std::make_shared<const Output<K>>(std::move(*made));
            } catch (const std::exception& e) {
                return std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
            }
        }

        /// An identifier no engine of this family has had.
        [[nodiscard]] static std::uint64_t nextId() noexcept {
            static std::atomic<std::uint64_t> last = 0;
            return ++last;
        }

        std::uint64_t _id = nextId();
        /// What the engine shows: the owner's alone, so read without the mutex.
        Slots _slots;
        JobTag _now;
        std::shared_ptr<State> _state;
    };

}  // namespace qicad::detail
