/// @file
/// Walking a board's items, those in footprints included: see Board/AllItems.hpp.
#include "QiCad/Board/AllItems.hpp"

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>

#include "Detail/BoardSpace.hpp"
#include "Detail/Copper.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"

namespace qicad {

    namespace {

        static_assert(std::forward_iterator<board::AllItemsIterator>);
        static_assert(std::forward_iterator<board::AllItemsOfTypeIterator<board::ItemType::Graphic>>);

        /// The index of the alternative of board::Item that holds a T, or its
        /// number of alternatives when none does.
        template <class T, std::size_t... I>
        constexpr std::size_t boardIndexOf(std::index_sequence<I...>) {
            std::size_t out = sizeof...(I);
            ((std::is_same_v<std::variant_alternative_t<I, board::Item>, T> ? void(out = I) : void()), ...);
            return out;
        }

        template <std::size_t... I>
        constexpr auto childTypes(std::index_sequence<I...>) {
            return std::array{boardIndexOf<std::variant_alternative_t<I, board::FootprintItem>>(std::make_index_sequence<std::variant_size_v<board::Item>>{})...};
        }

        /// The ItemType, as an index, of each alternative of a footprint's
        /// child; one past the last for those with none.
        constexpr auto typeOfChild = childTypes(std::make_index_sequence<std::variant_size_v<board::FootprintItem>>{});

    }  // namespace

    std::optional<board::ItemType> board::childItemType(const FootprintItem& child) noexcept {
        const std::size_t type = typeOfChild[child.index()];
        return type < std::variant_size_v<Item> ? std::optional(static_cast<ItemType>(type)) : std::nullopt;
    }

    board::ItemType board::ItemView::type() const {
        return _item ? static_cast<ItemType>(_item->index()) : *childItemType(*_child);
    }

    board::AllItemsIterator::AllItemsIterator(const std::vector<Item>& items, const Types& types) : _items(&items), _types(types) {
        _settle();
    }

    board::AllItemsIterator& board::AllItemsIterator::operator++() {
        _settle();
        return *this;
    }

    void board::AllItemsIterator::_settle() {
        _current.reset();
        while (_items) {
            if (_children) {
                while (_child < _children->size()) {
                    const std::size_t at = _child++;
                    const auto type = childItemType((*_children)[at]);
                    if (type && _types.test(static_cast<std::size_t>(*type))) {
                        _current.emplace((*_children)[at], _item, at);
                        return;
                    }
                }
                _children = nullptr;
                ++_item;
            }
            if (_item >= _items->size()) {
                return;
            }
            const Item& item = (*_items)[_item];
            const std::size_t at = _item;
            if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
                _children = &footprint->footprint.items;
                _child = 0;
            } else {
                ++_item;
            }
            if (_types.test(item.index())) {
                _current.emplace(item, at);
                return;
            }
        }
    }

    board::AllItemsIterator Board::allItems(const std::vector<board::ItemType>& types) const {
        board::AllItemsIterator::Types wanted;
        for (const auto type : types) {
            wanted.set(static_cast<std::size_t>(type));
        }
        return {items(), wanted};
    }

    std::vector<board::DrilledHole> Board::drilledHoles() const {
        const std::vector<std::string> stack = detail::copperStack(*this);
        const std::string front = stack.empty() ? "F.Cu" : stack.front();
        const std::string back = stack.empty() ? "B.Cu" : stack.back();
        std::vector<board::DrilledHole> out;
        for (std::size_t i = 0; i < items().size(); ++i) {
            if (const auto* via = qicad::getIf<board::ViaItem>(&items()[i])) {
                const double diameter = via->drill.value_or(0.0);
                if (!(diameter > 0.0)) {
                    continue;
                }
                board::DrilledHole hole{{i, std::nullopt}, via->position().position, Vector2d{diameter, diameter}, Angled::degrees(0.0), true, front, back, via->net};
                if (via->layers) {
                    auto start = std::ranges::find(stack, via->layers->start);
                    auto end = std::ranges::find(stack, via->layers->end);
                    if (start == stack.end() || end == stack.end()) {
                        continue;  // spans no layer of this board
                    }
                    if (end < start) {
                        std::swap(start, end);
                    }
                    hole.startLayer = *start;
                    hole.endLayer = *end;
                }
                out.push_back(std::move(hole));
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items()[i])) {
                const geo::SimilarityTransform placement = detail::footprintPlacement(*footprint);
                const auto& children = footprint->footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    const auto* pad = qicad::getIf<board::PadItem>(&children[c]);
                    if (!pad || !pad->drill) {
                        continue;
                    }
                    const Vector2d size = detail::scaledDrillSize(*pad, placement.scale);
                    if (!(size.x() > 0.0) || !(size.y() > 0.0)) {
                        continue;
                    }
                    const geo::RigidTransform at = detail::boardPlacement(pad->position(), placement);
                    out.push_back({{i, c}, at.position, size, at.angle, pad->type != board::PadType::NonPlatedThroughHole, front, back, pad->net});
                }
            }
        }
        return out;
    }

}  // namespace qicad
