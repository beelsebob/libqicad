/// @file
/// A value that copies share until one of them changes it, for large values
/// that are copied often and changed seldom (see Environment::stylesheet).
#pragma once

#include <atomic>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace qicad {

    /// Holds a T as a value: changing one Shared never changes another.  But a
    /// copy of it shares the T rather than copying it, until either is changed
    /// with edit().
    ///
    /// Threads may read, copy, edit and destroy Shareds of their own at once,
    /// though they share one T, as long as reading a T from several threads is
    /// safe.  As with any value, no thread may use a Shared, even to copy it,
    /// while another changes that same one.
    ///
    /// It always holds a value: moving from one copies it, sharing its T.
    template <class T>
    class Shared {
    public:
        using value_type = T;

        /// A value-initialized T, which every Shared<T> made this way shares.
        Shared() : _held(defaultHeld()) { _held->owners.fetch_add(1, std::memory_order_relaxed); }

        /// Holds `value`.
        template <class U>
            requires std::is_same_v<std::remove_cvref_t<U>, T>
        Shared(U&& value) : _held(new Held(std::forward<U>(value))) {}  // NOLINT(google-explicit-constructor)

        /// Shares what `other` holds.  With no move operations, a move is a copy.
        Shared(const Shared& other) noexcept : _held(other._held) { _held->owners.fetch_add(1, std::memory_order_relaxed); }

        Shared& operator=(const Shared& other) noexcept {
            Shared copy(other);
            std::swap(_held, copy._held);
            return *this;
        }

        ~Shared() {
            if (_held->owners.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                delete _held;
            }
        }

        /// The value held.
        [[nodiscard]] const T& operator*() const noexcept { return _held->value; }

        /// The value held.
        [[nodiscard]] const T* operator->() const noexcept { return &_held->value; }

        /// The value, to change: this Shared's own from now on, copied first
        /// if any other shares it.
        ///
        /// References into the value taken before may be to the one it was
        /// copied from, which lasts only as long as the others that share it.
        /// The reference returned is for changing the value before this Shared
        /// is next copied: a later change through it would reach the copies
        /// too, so call edit() again instead.
        [[nodiscard]] T& edit() {
            // Acquire, with the release of an owner's going, so that what it
            // read is done being read.  No other can appear meanwhile, since
            // only copying this Shared would make one.
            if (_held->owners.load(std::memory_order_acquire) != 1) {
                Shared own(std::as_const(_held->value));
                std::swap(_held, own._held);
            }
            return _held->value;
        }

        /// Whether both hold equal values; at once when they share one.
        [[nodiscard]] friend bool operator==(const Shared& a, const Shared& b) { return a._held == b._held || *a == *b; }

    private:
        struct Held {
            template <class... Args>
            explicit Held(Args&&... args) : value(std::forward<Args>(args)...) {}

            T value;
            std::atomic<std::size_t> owners{1};
        };

        /// Never destroyed, so that it outlasts every static object.
        static Held* defaultHeld() {
            static Held* const held = new Held();
            return held;
        }

        Held* _held;
    };

}  // namespace qicad
