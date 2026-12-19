/// @file
/// The fills of a board's zones.  A zone's fill is derived from the board, so a
/// Board holds its zones' fills apart from its items: changing them is no edit,
/// and takes no part in undo.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"

namespace qicad::board {

    /// Each zone's fill, by the zone's top-level item, or the footprint holding
    /// it and its index among the footprint's items.  Copies share each zone's
    /// fill rather than copying it.
    class ZoneFills {
    public:
        /// One zone's fill, a part at a time, in the zone's frame.
        struct Zone {
            /// Whether the zone counts as filled (`fill yes`).
            bool filled = false;
            std::vector<FilledPolygon> polygons;  ///< The parts of its fill.

            friend bool operator==(const Zone&, const Zone&) = default;
        };

        /// The fill of a zone; null when it has none.
        [[nodiscard]] const Zone* find(ItemId item, std::optional<std::size_t> child = std::nullopt) const {
            const auto found = _zones.find(Key{item, child});
            return found == _zones.end() ? nullptr : found->second.get();
        }

        /// Make `zone` the fill of the zone `item`, or of child `child` of the footprint `item`.
        void set(ItemId item, std::optional<std::size_t> child, Zone zone) { _zones.insert_or_assign(Key{item, child}, std::make_shared<const Zone>(std::move(zone))); }

        /// Takes the fill `other` holds for a zone, if any.
        void takeFrom(const ZoneFills& other, ItemId item, std::optional<std::size_t> child) {
            if (const auto found = other._zones.find(Key{item, child}); found != other._zones.end()) {
                _zones.insert_or_assign(found->first, found->second);
            }
        }

        /// How many zones have a fill here.
        [[nodiscard]] std::size_t size() const noexcept { return _zones.size(); }

        /// Whether each zone's fill is the same in both.
        friend bool operator==(const ZoneFills& a, const ZoneFills& b) {
            if (a._zones.size() != b._zones.size()) {
                return false;
            }
            for (auto x = a._zones.begin(), y = b._zones.begin(); x != a._zones.end(); ++x, ++y) {
                if (x->first != y->first || (x->second != y->second && *x->second != *y->second)) {
                    return false;
                }
            }
            return true;
        }

    private:
        using Key = std::pair<ItemId, std::optional<std::size_t>>;

        std::map<Key, std::shared_ptr<const Zone>> _zones;
    };

}  // namespace qicad::board
