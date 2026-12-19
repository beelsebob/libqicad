/// @file
/// Iteration over every item of a board, those inside footprints included.
#pragma once

#include <bitset>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::board {

    /// One item of a board: a top-level one, or one inside a footprint, which
    /// are held in variants of their own.  It refers to the board's item, so
    /// is good for as long as that is.
    class ItemView {
    public:
        /// A view of `item`, the element `index` of a board's items.
        explicit ItemView(const Item& item, std::size_t index) : _item(&item), _reference{index, std::nullopt} {}

        /// `child`, at `childIndex` among the items of the footprint at
        /// `index`.  Its type must be an ItemType (see childItemType()).
        ItemView(const FootprintItem& child, std::size_t index, std::size_t childIndex) : _child(&child), _reference{index, childIndex} {}

        /// Which of Item's alternatives it is.
        [[nodiscard]] ItemType type() const;

        /// Where it is on the board.
        [[nodiscard]] const ItemReference& reference() const noexcept { return _reference; }

        /// The item when it is top-level, else null.
        [[nodiscard]] const Item* topLevel() const noexcept { return _item; }

        /// The item when it is inside a footprint, else null.
        [[nodiscard]] const FootprintItem* child() const noexcept { return _child; }

        /// The item as a T, or null when it is something else.
        template <class T>
        [[nodiscard]] const T* getIf() const noexcept {
            if constexpr (holds<T, Item>) {
                if (_item) {
                    return qicad::getIf<T>(_item);
                }
            }
            if constexpr (holds<T, FootprintItem>) {
                if (_child) {
                    return qicad::getIf<T>(_child);
                }
            }
            return nullptr;
        }

        /// Calls `visitor` with the item, whichever type it is, as
        /// qicad::visit does.  It must accept the types a footprint can hold
        /// too, though it is only called with those that have an ItemType.
        template <class Visitor>
        decltype(auto) visit(Visitor&& visitor) const {
            return _item ? qicad::visit(std::forward<Visitor>(visitor), *_item) : qicad::visit(std::forward<Visitor>(visitor), *_child);
        }

    private:
        template <class T, class Variant>
        struct Holds;
        template <class T, class... Alternatives>
        struct Holds<T, std::variant<Alternatives...>> : std::bool_constant<(std::is_same_v<T, Unwrapped<Alternatives>> || ...)> {};
        template <class T, class Variant>
        static constexpr bool holds = Holds<T, Variant>::value;

        const Item* _item = nullptr;
        const FootprintItem* _child = nullptr;
        ItemReference _reference;
    };

    /// The ItemType of a footprint's child, or none for one a board has no type
    /// for: pads, footprint text and properties, models, extruded bodies and
    /// variants.
    [[nodiscard]] std::optional<ItemType> childItemType(const FootprintItem& child) noexcept;

    /// An iterator over a board's items of some types, in board order: a
    /// top-level item where it stands, and a footprint's, in its item order,
    /// just after the footprint.  The items must outlive it, and changing them
    /// invalidates it.  Board::allItems() returns one.
    class AllItemsIterator {
    public:
        /// A set of item types, a bit for each of Item's alternatives.
        using Types = std::bitset<std::variant_size_v<Item>>;

        using iterator_concept = std::forward_iterator_tag;
        using iterator_category = std::input_iterator_tag;
        using value_type = ItemView;
        using difference_type = std::ptrdiff_t;
        using pointer = const ItemView*;
        using reference = ItemView;

        /// An end iterator, equal to any iterator that has passed the last item.
        AllItemsIterator() = default;

        /// An iterator at the first of `items` (a board's) of one of `types`.
        AllItemsIterator(const std::vector<Item>& items, const Types& types);

        /// The item it is at.
        [[nodiscard]] ItemView operator*() const { return *_current; }

        /// The item it is at.
        [[nodiscard]] const ItemView* operator->() const { return &*_current; }

        /// Move to the next element.
        AllItemsIterator& operator++();

        /// Move to the next element, returning where it was.
        AllItemsIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const AllItemsIterator& a, const AllItemsIterator& b) noexcept {
            return a._current.has_value() == b._current.has_value() && (!a._current || (a._items == b._items && a._current->reference() == b._current->reference()));
        }

        /// An iterator at the first item, for use with a range-for.
        [[nodiscard]] AllItemsIterator begin() const { return *this; }

        /// Past the last item.
        [[nodiscard]] AllItemsIterator end() const { return {}; }

        /// Whether there is no such item.
        [[nodiscard]] bool empty() const noexcept { return !_current; }

        /// The number of items, counted by iterating.
        [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(std::distance(begin(), end())); }

    private:
        const std::vector<Item>* _items = nullptr;
        Types _types;
        /// The next place to look: a top-level item, or with `_children`, a
        /// child of the footprint there.
        std::size_t _item = 0;
        const std::vector<FootprintItem>* _children = nullptr;
        std::size_t _child = 0;
        /// The item the iterator is at, or none at the end.
        std::optional<ItemView> _current;

        /// Move forward from the next place to look to the next item of the
        /// types, or to the end.
        void _settle();
    };

    /// An iterator over a board's items of type `type`, as AllItemsIterator
    /// goes over them, giving each as its own type.
    template <ItemType type>
    class AllItemsOfTypeIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = ItemOfType<type>;
        using difference_type = std::ptrdiff_t;
        using pointer = const value_type*;
        using reference = const value_type&;

        AllItemsOfTypeIterator() = default;

        /// The items of this type in `items`, in order.
        explicit AllItemsOfTypeIterator(const std::vector<Item>& items) : _at(items, AllItemsIterator::Types().set(static_cast<std::size_t>(type))) {}

        /// The item it is at.
        [[nodiscard]] reference operator*() const { return *_at->template getIf<value_type>(); }

        /// The item it is at.
        [[nodiscard]] pointer operator->() const { return &**this; }

        /// Where the current item is on the board.
        [[nodiscard]] const ItemReference& itemReference() const { return _at->reference(); }

        /// Move to the next element.
        AllItemsOfTypeIterator& operator++() {
            ++_at;
            return *this;
        }

        /// Move to the next element, returning where it was.
        AllItemsOfTypeIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const AllItemsOfTypeIterator&, const AllItemsOfTypeIterator&) = default;

        /// An iterator at the first item, for use with a range-for:
        /// `for (const auto& graphic : board.allItems<board::ItemType::Graphic>())`.
        [[nodiscard]] AllItemsOfTypeIterator begin() const { return *this; }

        /// Past the last item.
        [[nodiscard]] AllItemsOfTypeIterator end() const { return {}; }

        /// Whether there are none left.
        [[nodiscard]] bool empty() const noexcept { return _at.empty(); }

        /// The number of items, counted by iterating.
        [[nodiscard]] std::size_t size() const { return _at.size(); }

    private:
        AllItemsIterator _at;
    };

}  // namespace qicad::board
