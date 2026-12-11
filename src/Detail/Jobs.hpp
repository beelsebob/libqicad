// Internal: jobs that derive results from a document in the background.
//
// A family of jobs is an enum whose last enumerator is `count`.  JobTraits ties
// each enumerator to its result, the jobs whose results it needs, and how it
// is run:
//
//     template <>
//     struct JobTraits<Family::Index> {
//         using Output = Index;
//         static constexpr std::array needs{Family::Snapshot};
//         static Result<Index> run(const JobRun<Index>& job, const Snapshot& snapshot);
//     };
//
// A job's `run` is a function of its inputs, which it receives in the order
// `needs` lists them.  It writes only to its own result, and never touches the
// document, so what it reads cannot change under it.  A job needs only jobs
// before it in the enum, so a cycle does not compile.  A job with
// `fromOwner = true` has no `run`: the owner of the engine stores its results,
// as a job that must read the document itself does.
//
// The engine and its results belong to the thread owning the document.  A job
// runs on the shared pool, holding a reference to each of its inputs, so that
// replacing a result never disturbs a job reading it; and its result comes back
// to the owner's thread, to be moved into its slot, only when the owner calls
// commit().
#pragma once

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

        JobEngine() : _inbox(std::make_shared<Inbox>()) {
            static_assert(needsOnlyEarlier(std::make_index_sequence<kinds>{}), "a job may only need jobs before it in the enum");
        }

        JobEngine(const JobEngine&) = delete;
        JobEngine& operator=(const JobEngine&) = delete;

        /// Tells running jobs to stop.  They finish alone, their results
        /// discarded, and the ready handler is not called again.
        ~JobEngine() {
            for (const auto& run : _running) {
                if (run.stop) {
                    run.stop->store(true, std::memory_order_relaxed);
                }
            }
            const std::scoped_lock lock(_inbox->mutex);
            _inbox->ready = nullptr;
        }

        /// Takes the results of `other`, but none of its running jobs.
        void copyResults(const JobEngine& other) {
            _slots = other._slots;
            _now = other._now;
        }

        /// Asks for job `kind`'s result, and through it its dependencies'.
        /// Asked for jobs are started by startReady().  A job is forgotten
        /// again once its result for the tag then current has been made.
        void want(Kind kind) { _wanted[index(kind)] = true; }

        /// Sets what is called, on a worker, when a job has finished and
        /// commit() has something to do.  It must not touch the document.
        void setReadyHandler(std::function<void()> handler) {
            const std::scoped_lock lock(_inbox->mutex);
            _inbox->ready = std::move(handler);
        }

        /// Moves every finished job's result into its slot, and tells any job
        /// still making a result for an older tag than `now` to stop.
        void commit(JobTag now) {
            _now = now;
            std::vector<std::function<void(JobEngine&)>> finished;
            {
                const std::scoped_lock lock(_inbox->mutex);
                finished.swap(_inbox->finished);
            }
            for (auto& finish : finished) {
                finish(*this);
            }
            for (const auto& run : _running) {
                if (run.stop && run.tag != _now) {
                    run.stop->store(true, std::memory_order_relaxed);
                }
            }
        }

        /// Whether job `K` is needed, and has no result for the current tag.
        template <Kind K>
        [[nodiscard]] bool wantsFresh() const {
            return neededNow()[index(K)] && !current<K>();
        }

        /// Replaces job `K`'s result with `value`.
        template <Kind K>
        void store(std::optional<JobTag> tag, std::shared_ptr<const Output<K>> value) {
            auto& held = slotToChange<K>();
            held.tag = tag;
            held.value = std::move(value);
            held.error.reset();
        }

        /// Starts every needed job that is not running, has no result for the
        /// current tag, and whose inputs all do.  A job with a failed input
        /// fails the same way, without running.
        void startReady() {
            const auto needed = neededNow();
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                (startIfReady<static_cast<Kind>(I)>(needed[I]), ...);
            }(std::make_index_sequence<kinds>{});
            for (std::size_t i = 0; i < kinds; ++i) {
                if (_wanted[i] && isCurrent(static_cast<Kind>(i))) {
                    _wanted[i] = false;
                }
            }
        }

        /// Whether a job asked for has not yet made its result, or any is running.
        [[nodiscard]] bool pending() const {
            for (std::size_t i = 0; i < kinds; ++i) {
                if (_wanted[i] || _running[i].stop) {
                    return true;
                }
            }
            return false;
        }

        /// Blocks until a job has finished that commit() has not yet taken.
        void waitForFinished() {
            std::unique_lock lock(_inbox->mutex);
            _inbox->changed.wait(lock, [this] { return !_inbox->finished.empty(); });
        }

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
        struct Inbox {
            std::mutex mutex;
            std::condition_variable changed;
            /// Each finished job, to move its result into its slot.
            std::vector<std::function<void(JobEngine&)>> finished;
            std::function<void()> ready;
        };

        /// A running job: what it is making its result from, and how to stop it.
        struct Running {
            std::shared_ptr<std::atomic<bool>> stop;
            JobTag tag;
        };

        [[nodiscard]] static constexpr std::size_t index(Kind kind) noexcept { return static_cast<std::size_t>(kind); }

        /// Calls `visit` with the enumerator `kind` as its template argument.
        template <class F>
        static constexpr void atKind(Kind kind, F&& visit) {
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                ((index(kind) == I ? visit.template operator()<static_cast<Kind>(I)>() : void()), ...);
            }(std::make_index_sequence<kinds>{});
        }

        template <Kind K>
        [[nodiscard]] static consteval bool isFromOwner() {
            if constexpr (requires { JobTraits<K>::fromOwner; }) {
                return JobTraits<K>::fromOwner;
            } else {
                return false;
            }
        }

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

        /// The jobs asked for, and all they depend on.
        [[nodiscard]] std::array<bool, kinds> neededNow() const {
            std::array<bool, kinds> needed = _wanted;
            for (std::size_t i = kinds; i-- > 0;) {
                if (needed[i]) {
                    for (const Kind need : needsOf(i)) {
                        needed[index(need)] = true;
                    }
                }
            }
            return needed;
        }

        template <Kind K>
        [[nodiscard]] Slot<K>& slotToChange() {
            return std::get<index(K)>(_slots);
        }

        /// The results job `K` needs, in the order it lists them.
        template <Kind K>
        [[nodiscard]] auto inputsOf() const {
            return [&]<std::size_t... I>(std::index_sequence<I...>) {
                return std::make_tuple(slot<JobTraits<K>::needs[I]>().value...);
            }(std::make_index_sequence<JobTraits<K>::needs.size()>{});
        }

        /// Whether job `K`'s inputs all have results for the current tag, and
        /// the error of the first that failed.
        template <Kind K>
        [[nodiscard]] std::pair<bool, std::optional<Error>> inputsReady() const {
            return [&]<std::size_t... I>(std::index_sequence<I...>) {
                bool ready = true;
                std::optional<Error> failed;
                const auto check = [&]<Kind Need>() {
                    if (!current<Need>()) {
                        ready = false;
                    } else if (!failed && slot<Need>().error) {
                        failed = slot<Need>().error;
                    }
                };
                (check.template operator()<JobTraits<K>::needs[I]>(), ...);
                return std::pair{ready, std::move(failed)};
            }(std::make_index_sequence<JobTraits<K>::needs.size()>{});
        }

        template <Kind K>
        void startIfReady(bool needed) {
            if constexpr (!isFromOwner<K>()) {
                if (!needed || current<K>() || _running[index(K)].stop) {
                    return;
                }
                auto [ready, failed] = inputsReady<K>();
                if (!ready) {
                    return;
                }
                if (failed) {
                    auto& held = slotToChange<K>();
                    held.tag = _now;
                    held.error = std::move(failed);
                    return;
                }
                start<K>();
            }
        }

        template <Kind K>
        void start() {
            auto stop = std::make_shared<std::atomic<bool>>(false);
            _running[index(K)] = {stop, _now};
            const auto& held = slot<K>();
            // After a failure the result is older than the tag, which says nothing of it.
            const std::optional<JobTag> previousTag = held.error ? std::nullopt : held.tag;
            threadPool().submit([inbox = _inbox, inputs = inputsOf<K>(), previous = held.value, previousTag, tag = _now, stop] {
                JobRun<Output<K>> job{previous.get(), previousTag, tag, stop.get()};
                Result<std::shared_ptr<const Output<K>>> result = invoke<K>(job, inputs, std::make_index_sequence<JobTraits<K>::needs.size()>{});
                const std::scoped_lock lock(inbox->mutex);
                inbox->finished.emplace_back([tag, stop, result = std::move(result)](JobEngine& engine) {
                    engine.finish<K>(tag, result, stop->load(std::memory_order_relaxed));
                });
                inbox->changed.notify_all();
                if (inbox->ready) {
                    inbox->ready();
                }
            });
        }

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

        /// Moves a finished job's result into its slot.  A result for an old
        /// tag is kept for the job to build on, but is not current.  A failure
        /// is only worth keeping for the current tag, unless the job was told
        /// to stop, when failing is what it was asked to do.
        template <Kind K>
        void finish(JobTag tag, const Result<std::shared_ptr<const Output<K>>>& result, bool stopped) {
            _running[index(K)].stop.reset();
            auto& held = slotToChange<K>();
            if (!result) {
                if (!stopped && tag == _now) {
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

        template <std::size_t... I>
        static auto slotsOf(std::index_sequence<I...>) -> std::tuple<Slot<static_cast<Kind>(I)>...>;

        decltype(slotsOf(std::make_index_sequence<kinds>{})) _slots;
        std::array<bool, kinds> _wanted{};
        std::array<Running, kinds> _running{};
        JobTag _now;
        std::shared_ptr<Inbox> _inbox;
    };

}  // namespace qicad::detail
