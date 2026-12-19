/// @file
/// Walking the zones of a board: see ZoneIterator.hpp.
#include "QiCad/ZoneIterator.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Footprint.hpp"

#include <iterator>
#include <vector>

namespace qicad {

    static_assert(std::forward_iterator<ZoneIterator>);

    ZoneIterator::ZoneIterator(const std::vector<board::Item>& items) : _items(&items) {
        _settle();
    }

    ZoneIterator::ZoneIterator(const board::FootprintContent& footprint) : _footprint(&footprint) {
        _settle();
    }

    ZoneIterator& ZoneIterator::operator++() {
        if (_footprint) {
            ++_child;
        } else {
            ++_item;
        }
        _settle();
        return *this;
    }

    void ZoneIterator::_settle() {
        _current = nullptr;
        while (true) {
            if (_footprint) {
                for (; _child < _footprint->items.size(); ++_child) {
                    if (const auto* zone = qicad::getIf<board::ZoneItem>(&_footprint->items[_child])) {
                        _current = zone;
                        return;
                    }
                }
                if (!_items) {
                    return;
                }
                _footprint = nullptr;
                ++_item;
            }
            if (!_items) {
                return;
            }
            for (; _item < _items->size(); ++_item) {
                const auto& item = (*_items)[_item];
                if (const auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                    _current = zone;
                    return;
                }
                if (const auto* instance = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    _footprint = &instance->footprint;
                    _child = 0;
                    break;
                }
            }
            if (!_footprint) {
                return;
            }
        }
    }

    ZoneIterator Footprint::zones() const {
        return ZoneIterator(content());
    }

    ZoneIterator Board::zones() const {
        return ZoneIterator(items());
    }

}  // namespace qicad
