/// @file
/// Iteration over the zones of a board, including those of its footprints.
#pragma once

#include <cstddef>
#include <iterator>
#include <optional>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/ZoneItem.hpp"

namespace qicad {

    namespace board {
        struct FootprintContent;
    }  // namespace board

    /// A forward iterator over every zone of a board's items, in item order: a
    /// top-level zone where it stands, and a footprint's zones, in its item
    /// order, where the footprint stands.  The items must outlive the
    /// iterator, and changing them invalidates it.  Board::zones() and
    /// Footprint::zones() return one.
    class ZoneIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = board::ZoneItem;
        using difference_type = std::ptrdiff_t;
        using pointer = const board::ZoneItem*;
        using reference = const board::ZoneItem&;

        /// An end iterator, equal to any iterator that has passed the last zone.
        ZoneIterator() = default;

        /// An iterator at the first zone of `items` (a board's items).
        explicit ZoneIterator(const std::vector<board::Item>& items);

        /// An iterator at the first zone of `footprint`.
        explicit ZoneIterator(const board::FootprintContent& footprint);

        /// The zone it is at.
        [[nodiscard]] reference operator*() const { return *_current; }

        /// The zone it is at.
        [[nodiscard]] pointer operator->() const { return _current; }

        /// The footprint holding the current zone, or null for a top-level zone.
        [[nodiscard]] const board::FootprintContent* footprint() const noexcept { return _footprint; }

        /// The index, among the items iterated, of the current zone or of the
        /// footprint holding it.
        [[nodiscard]] std::size_t itemIndex() const noexcept { return _item; }

        /// The index of the current zone among its footprint's items, or none
        /// for a top-level zone.
        [[nodiscard]] std::optional<std::size_t> childIndex() const noexcept { return _footprint ? std::optional(_child) : std::nullopt; }

        /// Move to the next element.
        ZoneIterator& operator++();

        /// Move to the next element, returning where it was.
        ZoneIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const ZoneIterator& a, const ZoneIterator& b) noexcept { return a._current == b._current; }

        /// An iterator at the first zone, for use with a range-for:
        /// `for (const auto& zone : board.zones())`.
        [[nodiscard]] ZoneIterator begin() const { return *this; }

        /// Past the last zone.
        [[nodiscard]] ZoneIterator end() const { return {}; }

        /// Whether there is no zone.
        [[nodiscard]] bool empty() const noexcept { return _current == nullptr; }

        /// The number of zones, counted by iterating.
        [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(std::distance(begin(), end())); }

    private:
        /// The board's items, or null when iterating one footprint.
        const std::vector<board::Item>* _items = nullptr;
        /// The index in `_items` (or 0 for a lone footprint).
        std::size_t _item = 0;
        /// The footprint being walked, or null.
        const board::FootprintContent* _footprint = nullptr;
        /// The index in `_footprint`'s items.
        std::size_t _child = 0;
        /// The zone the iterator is at, or null at the end.
        const board::ZoneItem* _current = nullptr;

        /// Move forward from the current position to the next zone, or to the end.
        void _settle();
    };

}  // namespace qicad
