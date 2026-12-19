/// @file
/// Walking the pads of footprints: see FootprintPadIterator.hpp.
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Footprint.hpp"

#include <iterator>
#include <string_view>
#include <vector>

namespace qicad {

    static_assert(std::forward_iterator<FootprintPadIterator>);

    FootprintPadIterator::FootprintPadIterator(const board::FootprintContent& footprint)
        : FootprintPadIterator(&footprint, 1, [](const void* source, std::size_t) { return static_cast<const board::FootprintContent*>(source); }) {}

    FootprintPadIterator::FootprintPadIterator(const std::vector<Footprint>& footprints)
        : FootprintPadIterator(&footprints, footprints.size(),
                               [](const void* source, std::size_t index) { return &(*static_cast<const std::vector<Footprint>*>(source))[index].content(); }) {}

    FootprintPadIterator::FootprintPadIterator(const void* source, std::size_t count, FootprintAt footprintAt)
        : _source(source), _count(count), _footprintAt(footprintAt) {
        _enter(0);
        _settle();
    }

    void FootprintPadIterator::_enter(std::size_t index) {
        _footprint = index;
        _item = 0;
        _current = _atEnd() ? nullptr : _footprintAt(_source, index);
        _items = _current ? &_current->items : nullptr;
    }

    FootprintPadIterator Footprint::pads() const {
        return FootprintPadIterator(content());
    }

    FootprintPadIterator Board::pads() const {
        return FootprintPadIterator(items());
    }

    namespace {

        template <class Predicate>
        std::vector<const board::PadItem*> padsIf(const board::FootprintContent& footprint, const Predicate& matches) {
            std::vector<const board::PadItem*> out;
            for (const board::PadItem& pad : FootprintPadIterator(footprint)) {
                if (matches(pad)) {
                    out.push_back(&pad);
                }
            }
            return out;
        }

    }  // namespace

    std::vector<const board::PadItem*> board::FootprintInstanceItem::pads(std::string_view number) const {
        return padsIf(footprint, [&](const PadItem& pad) { return !number.empty() && pad.number == number; });
    }

    std::vector<const board::PadItem*> board::FootprintInstanceItem::padsWithFunction(std::string_view function) const {
        return padsIf(footprint, [&](const PadItem& pad) { return !function.empty() && pad.pinFunction == function; });
    }

}  // namespace qicad
