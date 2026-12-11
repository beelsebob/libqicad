#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Footprint.hpp"

#include <iterator>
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

}  // namespace qicad
