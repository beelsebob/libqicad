/// @file
/// Iteration over the items of a document that pass a filter.
#pragma once

#include <bitset>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Indirect.hpp"

namespace qicad {

    /// A forward iterator over the elements of a vector of item variants that
    /// `filter` accepts, in order.  `filter` maps an element to a pointer to the
    /// value to yield, or to null to skip the element.  The vector must outlive
    /// the iterator, and changing it invalidates it.  Board::items() and
    /// Schematic::items() with a type or types, and their itemsIf(), return one.
    template <class Item, class Value, class Filter>
    class ItemIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Value;
        using difference_type = std::ptrdiff_t;
        using pointer = const Value*;
        using reference = const Value&;

        /// An end iterator, equal to any iterator that has passed the last item.
        ItemIterator() = default;

        /// An iterator at the first item of `items` that `filter` accepts.
        ItemIterator(const std::vector<Item>& items, Filter filter) : _items(&items), _filter(std::move(filter)) { _settle(); }

        ItemIterator(const ItemIterator& other) : _items(other._items), _index(other._index), _current(other._current), _filter(other._filter) {}

        ItemIterator& operator=(const ItemIterator& other) {
            _items = other._items;
            _index = other._index;
            _current = other._current;
            // Filters (such as capturing lambdas) need not be assignable.
            _filter.reset();
            if (other._filter) {
                _filter.emplace(*other._filter);
            }
            return *this;
        }

        /// The item it is at.
        [[nodiscard]] reference operator*() const { return *_current; }

        /// The item it is at.
        [[nodiscard]] pointer operator->() const { return _current; }

        /// Move to the next element.
        ItemIterator& operator++() {
            ++_index;
            _settle();
            return *this;
        }

        /// Move to the next element, returning where it was.
        ItemIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const ItemIterator& a, const ItemIterator& b) noexcept { return a._current == b._current; }

        /// An iterator at the first item, for use with a range-for:
        /// `for (const auto& via : board.items<board::ItemType::via>())`.
        [[nodiscard]] ItemIterator begin() const { return *this; }

        /// Past the last item.
        [[nodiscard]] ItemIterator end() const { return {}; }

        /// Whether no item passes the filter.
        [[nodiscard]] bool empty() const noexcept { return _current == nullptr; }

        /// The number of items that pass the filter, counted by iterating.
        [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(std::distance(begin(), end())); }

        /// The items that pass the filter, as pointers.
        [[nodiscard]] std::vector<const Value*> pointers() const {
            std::vector<const Value*> result;
            for (const auto& value : *this) {
                result.push_back(&value);
            }
            return result;
        }

    private:
        const std::vector<Item>* _items = nullptr;
        std::size_t _index = 0;
        /// The value the iterator is at, or null at the end.
        const Value* _current = nullptr;
        std::optional<Filter> _filter;

        /// Move forward from `_index` to the next accepted item, or to the end.
        void _settle() {
            _current = nullptr;
            if (!_items) {
                return;
            }
            for (; _index < _items->size(); ++_index) {
                if ((_current = (*_filter)((*_items)[_index]))) {
                    return;
                }
            }
        }
    };

    namespace itemFilter {

        /// Accepts the items holding alternative `index`, yielding that
        /// alternative (the value it points to, for an Indirect).
        template <class Item, std::size_t index>
        struct OfType {
            /// The type of the alternative, or of what it points to.
            using Value = Unwrapped<std::variant_alternative_t<index, Item>>;

            /// The alternative `item` holds, or nullptr if it holds another.
            [[nodiscard]] const Value* operator()(const Item& item) const noexcept {
                const auto* alternative = std::get_if<index>(&item);
                if constexpr (detail::isIndirect<std::variant_alternative_t<index, Item>>) {
                    return alternative ? alternative->get() : nullptr;
                } else {
                    return alternative;
                }
            }
        };

        /// Accepts the items holding any of a set of alternatives.
        template <class Item>
        struct OfTypes {
            std::bitset<std::variant_size_v<Item>> types;  ///< The alternatives accepted, by index.

            /// `item`, or nullptr if it holds none of them.
            [[nodiscard]] const Item* operator()(const Item& item) const noexcept { return types.test(item.index()) ? &item : nullptr; }
        };

        /// Accepts the items holding alternative `index` whose value `predicate`
        /// returns true for, yielding that value (as OfType does).
        template <class Item, std::size_t index, class UnaryPredicate>
        struct OfTypeIf {
            /// The type of the alternative, or of what it points to.
            using Value = typename OfType<Item, index>::Value;

            UnaryPredicate predicate;  ///< What says which values are accepted.

            /// The alternative `item` holds if the predicate accepts it, else nullptr.
            [[nodiscard]] const Value* operator()(const Item& item) const {
                const Value* value = OfType<Item, index>{}(item);
                return value && predicate(*value) ? value : nullptr;
            }
        };

        /// Accepts the items for which `predicate` returns true.
        template <class Item, class UnaryPredicate>
        struct If {
            UnaryPredicate predicate;  ///< What says which items are accepted.

            /// `item` if the predicate accepts it, else nullptr.
            [[nodiscard]] const Item* operator()(const Item& item) const { return predicate(item) ? &item : nullptr; }
        };

    }  // namespace itemFilter

    /// An iterator over the items of `items` holding any of `types`.
    template <class Item, class ItemType>
    [[nodiscard]] ItemIterator<Item, Item, itemFilter::OfTypes<Item>> itemsOfTypes(const std::vector<Item>& items, const std::vector<ItemType>& types) {
        itemFilter::OfTypes<Item> filter;
        for (const auto type : types) {
            filter.types.set(static_cast<std::size_t>(type));
        }
        return {items, filter};
    }

}  // namespace qicad
