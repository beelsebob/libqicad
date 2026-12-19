/// @file
/// Iteration over the pads of several footprints in turn.
#pragma once

#include <cstddef>
#include <iterator>
#include <variant>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad {

    class Footprint;

    namespace board {
        struct FootprintContent;
        struct FootprintInstanceItem;
    }  // namespace board

    /// A forward iterator over every pad of a sequence of footprints: the pads of
    /// the first footprint in item order, then those of the second, and so on.
    /// Footprints without pads are skipped.  The footprints must outlive the
    /// iterator, and changing them invalidates it.  Board::pads() and
    /// Footprint::pads() return one.
    class FootprintPadIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = board::PadItem;
        using difference_type = std::ptrdiff_t;
        using pointer = const board::PadItem*;
        using reference = const board::PadItem&;

        /// An end iterator, equal to any iterator that has passed the last pad.
        FootprintPadIterator() = default;

        /// An iterator at the first pad of `footprint`.
        explicit FootprintPadIterator(const board::FootprintContent& footprint);

        /// An iterator at the first pad of `footprints`.
        explicit FootprintPadIterator(const std::vector<Footprint>& footprints);

        /// An iterator at the first pad of the footprints among `items` (a
        /// board's items), the other items being skipped.
        template <class Items>
            requires requires(const Items& items) { qicad::getIf<board::FootprintInstanceItem>(&items[0]); }
        explicit FootprintPadIterator(const Items& items) : FootprintPadIterator(&items, items.size(), &_footprintAmong<Items>) {}

        /// The pad the iterator is at.
        [[nodiscard]] reference operator*() const { return *qicad::getIf<board::PadItem>(&(*_items)[_item]); }

        /// The pad it is at.
        [[nodiscard]] pointer operator->() const { return &**this; }

        /// The footprint holding the current pad.
        [[nodiscard]] const board::FootprintContent& footprint() const { return *_current; }

        /// Move to the next element.
        FootprintPadIterator& operator++() {
            ++_item;
            _settle();
            return *this;
        }

        /// Move to the next element, returning where it was.
        FootprintPadIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const FootprintPadIterator& a, const FootprintPadIterator& b) noexcept {
            if (a._atEnd() || b._atEnd()) {
                return a._atEnd() == b._atEnd();
            }
            return a._source == b._source && a._footprint == b._footprint && a._item == b._item;
        }

        /// An iterator at the first pad, for use with a range-for:
        /// `for (const auto& pad : board.pads())`.
        [[nodiscard]] FootprintPadIterator begin() const { return *this; }

        /// Past the last pad.
        [[nodiscard]] FootprintPadIterator end() const { return {}; }

    private:
        /// The footprint at an index of the source, or null if that element is not one.
        using FootprintAt = const board::FootprintContent* (*)(const void* source, std::size_t index);

        const void* _source = nullptr;
        std::size_t _count = 0;
        FootprintAt _footprintAt = nullptr;
        std::size_t _footprint = 0;
        std::size_t _item = 0;
        const board::FootprintContent* _current = nullptr;
        /// The items of `_current`, or null.
        const std::vector<board::FootprintItem>* _items = nullptr;

        FootprintPadIterator(const void* source, std::size_t count, FootprintAt footprintAt);

        template <class Items>
        static const board::FootprintContent* _footprintAmong(const void* source, std::size_t index) {
            const auto* instance = qicad::getIf<board::FootprintInstanceItem>(&(*static_cast<const Items*>(source))[index]);
            return instance ? &instance->footprint : nullptr;
        }

        [[nodiscard]] bool _atEnd() const noexcept { return _footprint >= _count; }

        /// Make the footprint at `index` current.
        void _enter(std::size_t index);

        /// Move forward from the current position to the next pad, or to the end.
        void _settle() {
            while (!_atEnd()) {
                if (_items) {
                    for (; _item < _items->size(); ++_item) {
                        if (qicad::holdsAlternative<board::PadItem>((*_items)[_item])) {
                            return;
                        }
                    }
                }
                _enter(_footprint + 1);
            }
        }
    };

}  // namespace qicad
