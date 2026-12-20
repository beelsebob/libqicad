/// @file
/// An owning pointer with value semantics, for holding a document's items by
/// pointer so that headers need only declare them (see Board/Item.hpp).
#pragma once

#include <functional>
#include <type_traits>
#include <utility>
#include <variant>

#include "QiCad/Common.hpp"

namespace qicad {

    template <class T>
    class Indirect;

    namespace detail {

        template <class T>
        struct IsIndirect : std::false_type {};

        template <class T>
        struct IsIndirect<Indirect<T>> : std::true_type {};

        template <class T>
        inline constexpr bool isIndirect = IsIndirect<std::remove_cvref_t<T>>::value;

        /// An element's own UUID: its `uuid` member, or that of the value an
        /// Indirect holds or the alternative a variant holds; nullptr when it
        /// has none.  No UUID is made up.
        template <class E>
        [[nodiscard]] const Uuid* uuidOf(const E& element);

        /// Give `element` the identifier `id`, when it holds one (Item::id), or
        /// the value an Indirect holds or the alternative a variant holds does.
        template <class E>
        void setItemId(E& element, ItemId id);

    }  // namespace detail

    /// Owns a T on the heap, like std::unique_ptr, but copies and compares as the
    /// T it holds (like C++26 std::indirect).  Making one needs T complete;
    /// copying, moving, comparing and destroying one do not, so a struct can hold
    /// Indirect<T> members and keep its defaulted operations while T is only
    /// declared.  It holds a value from construction; only a moved-from
    /// Indirect is empty, and may only be assigned to or destroyed.
    template <class T>
    class Indirect {
    public:
        using value_type = T;

        /// A value-initialized T.
        Indirect() : Indirect(T{}) {}

        /// Holds `value`.  Constrained to T itself, so that a variant of
        /// Indirects converts from each alternative's value without the other
        /// alternatives being complete.
        template <class U>
            requires std::is_same_v<std::remove_cvref_t<U>, T>
        Indirect(U&& value) : _value(new T(std::forward<U>(value))), _operations(operationsFor()) {}  // NOLINT(google-explicit-constructor)

        /// Holds a T made from `args`.
        template <class... Args>
        explicit Indirect(std::in_place_t /*tag*/, Args&&... args) : _value(new T(std::forward<Args>(args)...)), _operations(operationsFor()) {}

        Indirect(const Indirect& other) : _value(other._value ? other._operations->copy(*other._value) : nullptr), _operations(other._operations) {}

        Indirect(Indirect&& other) noexcept : _value(std::exchange(other._value, nullptr)), _operations(other._operations) {}

        Indirect& operator=(const Indirect& other) {
            if (this != &other) {
                Indirect copy(other);
                swap(copy);
            }
            return *this;
        }

        /// Take the value `other` holds.
        Indirect& operator=(Indirect&& other) noexcept {
            Indirect moved(std::move(other));
            swap(moved);
            return *this;
        }

        ~Indirect() {
            if (_value) {
                _operations->destroy(_value);
            }
        }

        /// Exchange values with `other`.
        void swap(Indirect& other) noexcept {
            std::swap(_value, other._value);
            std::swap(_operations, other._operations);
        }

        /// The value held.
        [[nodiscard]] T& operator*() noexcept { return *_value; }

        /// The value held.
        [[nodiscard]] const T& operator*() const noexcept { return *_value; }

        /// The value held.
        [[nodiscard]] T* operator->() noexcept { return _value; }

        /// The value held.
        [[nodiscard]] const T* operator->() const noexcept { return _value; }

        /// The value held, or nullptr once moved from.
        [[nodiscard]] T* get() noexcept { return _value; }

        /// The value held, or nullptr once moved from.
        [[nodiscard]] const T* get() const noexcept { return _value; }

        /// Whether it holds a value (false only once moved from).
        [[nodiscard]] explicit operator bool() const noexcept { return _value != nullptr; }

        /// Equal when both hold equal values, or both are empty.
        [[nodiscard]] friend bool operator==(const Indirect& a, const Indirect& b) {
            if (!a._value || !b._value) {
                return !a._value && !b._value;
            }
            return a._operations->equal(*a._value, *b._value);
        }

    private:
        /// What needs T complete, captured where an Indirect is first made.
        struct Operations {
            T* (*copy)(const T&);
            void (*destroy)(T*);
            bool (*equal)(const T&, const T&);
            const Uuid* (*uuid)(const T&);
            void (*setItemId)(T&, ItemId);
        };

        /// Those for T.  In a function, whose body is instantiated only where it
        /// is called: Visual C++ instantiates the initializer of a static
        /// constexpr member with the class, when T may only be declared.
        [[nodiscard]] static const Operations* operationsFor() noexcept {
            static constexpr Operations operations{
                [](const T& value) { return new T(value); },
                [](T* value) { delete value; },
                [](const T& a, const T& b) { return a == b; },
                [](const T& value) { return detail::uuidOf(value); },
                [](T& value, ItemId id) { detail::setItemId(value, id); },
            };
            return &operations;
        }

        T* _value;
        const Operations* _operations;

        template <class E>
        friend const Uuid* detail::uuidOf(const E& element);
        template <class E>
        friend void detail::setItemId(E& element, ItemId id);
    };

    namespace detail {

        template <class E>
        const Uuid* uuidOf(const E& element) {
            if constexpr (isIndirect<E>) {
                return element ? element._operations->uuid(*element._value) : nullptr;
            } else if constexpr (requires { element.uuid(); }) {
                // A positioned item holds its UUID behind an accessor.
                return element.uuid() ? &*element.uuid() : nullptr;
            } else if constexpr (requires { element.uuid; }) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(element.uuid)>, Uuid>) {
                    return &element.uuid;
                } else {
                    return element.uuid ? &*element.uuid : nullptr;
                }
            } else if constexpr (requires { std::variant_size<E>::value; }) {
                return std::visit([](const auto& alternative) { return uuidOf(alternative); }, element);
            } else {
                return nullptr;
            }
        }

        template <class E>
        void setItemId(E& element, ItemId id) {
            if constexpr (isIndirect<E>) {
                if (element) {
                    element._operations->setItemId(*element._value, id);
                }
            } else if constexpr (requires { element.id; }) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(element.id)>, ItemId>) {
                    element.id = id;
                }
            } else if constexpr (requires { std::variant_size<E>::value; }) {
                std::visit([id](auto& alternative) { setItemId(alternative, id); }, element);
            }
        }

        /// `value`, or the value it holds when it is an Indirect.
        template <class V>
        [[nodiscard]] constexpr decltype(auto) unwrap(V&& value) noexcept {
            if constexpr (isIndirect<V>) {
                if constexpr (std::is_lvalue_reference_v<V>) {
                    return *value;
                } else {
                    return std::move(*value);
                }
            } else {
                return std::forward<V>(value);
            }
        }

        template <class T, class... Alternatives>
        inline constexpr bool holdsDirectly = (std::is_same_v<T, Alternatives> || ...);

    }  // namespace detail

    // Variants of items hold some alternatives directly and others through an
    // Indirect.  These are std::visit, std::get_if, std::get and
    // std::holds_alternative, seeing through the Indirect: they work with the
    // alternative's value type either way.

    /// std::visit, calling `visitor` with the value an Indirect alternative holds.
    template <class Visitor, class Variant>
    decltype(auto) visit(Visitor&& visitor, Variant&& variant) {
        return std::visit(
            [&visitor](auto&& alternative) -> decltype(auto) { return std::invoke(visitor, detail::unwrap(std::forward<decltype(alternative)>(alternative))); },
            std::forward<Variant>(variant));
    }

    /// std::get_if, giving the value an Indirect alternative holds.
    template <class T, class... Alternatives>
    [[nodiscard]] T* getIf(std::variant<Alternatives...>* variant) noexcept {
        if constexpr (detail::holdsDirectly<T, Alternatives...>) {
            return std::get_if<T>(variant);
        } else {
            auto* indirect = std::get_if<Indirect<T>>(variant);
            return indirect ? indirect->get() : nullptr;
        }
    }

    /// std::get_if, giving the value an Indirect alternative holds.
    template <class T, class... Alternatives>
    [[nodiscard]] const T* getIf(const std::variant<Alternatives...>* variant) noexcept {
        if constexpr (detail::holdsDirectly<T, Alternatives...>) {
            return std::get_if<T>(variant);
        } else {
            const auto* indirect = std::get_if<Indirect<T>>(variant);
            return indirect ? indirect->get() : nullptr;
        }
    }

    /// std::holds_alternative, for an alternative held directly or by an Indirect.
    template <class T, class... Alternatives>
    [[nodiscard]] bool holdsAlternative(const std::variant<Alternatives...>& variant) noexcept {
        if constexpr (detail::holdsDirectly<T, Alternatives...>) {
            return std::holds_alternative<T>(variant);
        } else {
            return std::holds_alternative<Indirect<T>>(variant);
        }
    }

    /// std::get, giving the value an Indirect alternative holds.
    template <class T, class... Alternatives>
    [[nodiscard]] T& get(std::variant<Alternatives...>& variant) {
        if constexpr (detail::holdsDirectly<T, Alternatives...>) {
            return std::get<T>(variant);
        } else {
            return *std::get<Indirect<T>>(variant);
        }
    }

    /// std::get, giving the value an Indirect alternative holds.
    template <class T, class... Alternatives>
    [[nodiscard]] const T& get(const std::variant<Alternatives...>& variant) {
        if constexpr (detail::holdsDirectly<T, Alternatives...>) {
            return std::get<T>(variant);
        } else {
            return *std::get<Indirect<T>>(variant);
        }
    }

    namespace detail {
        template <class Alternative>
        struct Unwrapped {
            using type = Alternative;
        };

        template <class T>
        struct Unwrapped<Indirect<T>> {
            using type = T;
        };
    }  // namespace detail

    /// The value type of a variant alternative: T for an Indirect<T>.
    template <class Alternative>
    using Unwrapped = typename detail::Unwrapped<Alternative>::type;

}  // namespace qicad
