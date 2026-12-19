/// @file
/// Where a board's items are, by layer, for finding those near a place without
/// looking at the rest.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Clearances.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Box.hpp"

namespace qicad {

    class Board;
    struct Environment;

    namespace detail {
        struct ShownText;
    }  // namespace detail

    namespace board {

        /// A box around each item of a board on each layer it is on, footprints'
        /// children being items of their own.  An item is on a layer it names, a
        /// wildcard (`*.Cu`, `*.Mask`, `F&B.Cu`) naming those of the board it
        /// matches; a via is on the copper layers it spans; a name the board does
        /// not define is a layer too, so that items on it can be found.
        ///
        /// A box is around what the item could have on the layer, whatever else
        /// is on the board, for all an exact test can then rule out:
        ///  * a via's or pad's land, though layer removal may leave it off;
        ///  * a zone's outline, which holds any fill made under it (a stored fill
        ///    can lie outside an outline since edited, so test those separately);
        ///  * text as it is drawn, its variables expanded;
        ///  * no clearance or mask margin: grow the region looked in by the
        ///    furthest that could matter.
        /// An item whose box could not be worked out could be anywhere, and is
        /// found wherever it is looked for.  What is found is always in board
        /// order, a footprint's children after the last item before it, so results
        /// do not depend on how the index came to be.
        ///
        /// An index is made for one board as it stood: it is never changed, and
        /// its references are positions on that board.  It holds what it needs
        /// itself, so may be used from any thread, and outlive the board.  An index
        /// of a later revision is made from an earlier one, reusing what still
        /// stands (see the constructors): only changed items' boxes are worked
        /// out again, and only layers where a box changed have their trees built
        /// again, the others being shared.
        class SpatialIndex {
        public:
            /// One item on one layer.
            struct Entry {
                ItemReference reference;  ///< The item.
                /// In board coordinates; NaN for an item that could be anywhere.
                geo::Box2d box;
                /// The item's net, as an index for netName(); items on one net
                /// have the same index.  0, for "", when it has none.
                std::size_t net = 0;
            };

            /// The index of nothing.
            SpatialIndex();

            /// The index of `board` as it stands, with text as `environment` shows it.
            SpatialIndex(const Board& board, const Environment& environment);

            /// The same index, built from `previous`, an index of an earlier
            /// revision of this same board or a copy of it, made under an
            /// environment that would show text the same way.
            SpatialIndex(const SpatialIndex& previous, const Board& board, const Environment& environment);

            /// For the library's jobs: as those, from `previous` if it is not null,
            /// with the board's text already expanded.
            SpatialIndex(const SpatialIndex* previous, const Board& board, const Environment& environment, const detail::ShownText& shown);

            /// The layers with a tree: the board's, then any others items name.
            [[nodiscard]] std::vector<std::string> layers() const;

            /// Every item on `layer`, in board order.
            [[nodiscard]] std::vector<Entry> entries(const std::string& layer) const;

            /// The items on `layer` whose boxes share a point with `region`, in
            /// board order.
            [[nodiscard]] std::vector<Entry> overlapping(const std::string& layer, const geo::Box2d& region) const;

            /// Each pair of items on `layer` whose boxes come within `distance`
            /// of each other along both axes, the earlier in board order first:
            /// the candidates for a check on the layer.  `visit` is called in
            /// order of the first, then of the second.
            void forEachPair(const std::string& layer, double distance, const std::function<void(const Entry&, const Entry&)>& visit) const;

            /// The drilled holes whose boxes share a point with `region`, whatever
            /// layers they pass through, in board order.
            [[nodiscard]] std::vector<Entry> overlappingHoles(const geo::Box2d& region) const;

            /// The top-level items whose boxes, around all they have on any layer,
            /// share a point with `region`, by position in board order.
            [[nodiscard]] std::vector<std::size_t> overlappingItems(const geo::Box2d& region) const;

            /// One place an item is, as placementsOf() gives it.
            struct Placement {
                /// The layer; null for a drilled hole, which is on any it goes through.
                const std::string* layer = nullptr;
                std::optional<std::size_t> child;  ///< The footprint's child, when it is one.
                geo::Box2d box;                    ///< The box around it, in board coordinates.
            };

            /// Where the item with identifier `id` was on this index's board;
            /// valid while this index is.
            [[nodiscard]] std::vector<Placement> placementsOf(ItemId id) const;

            /// The position on this index's board of the item with identifier `id`.
            [[nodiscard]] std::optional<std::size_t> positionOf(ItemId id) const;

            /// The name of a net index an Entry gives.
            [[nodiscard]] const std::string& netName(std::size_t net) const;

            /// How many of this index's layers share their tree with `other`'s.
            [[nodiscard]] std::size_t treesSharedWith(const SpatialIndex& other) const;

        private:
            struct ItemRecord;
            struct Names;
            struct Slot;
            struct Tree;

            /// Fills this index, reusing what it can of `previous`, if any.
            void build(const SpatialIndex* previous, const Board& board, const Environment& environment, const detail::ShownText& shown);

            [[nodiscard]] Entry entryOf(const Slot& slot) const;
            [[nodiscard]] const Tree* treeOf(const std::string& layer) const;
            [[nodiscard]] std::vector<Entry> found(const Tree& tree, const geo::Box2d& region) const;

            /// The revision of the board this is an index of.
            std::uint64_t _revision = 0;
            std::shared_ptr<const Names> _layers;
            std::shared_ptr<const Names> _nets;
            /// By layer, as _layers numbers them.
            std::vector<std::shared_ptr<const Tree>> _trees;
            /// By the item's position on the board.
            std::vector<std::shared_ptr<const ItemRecord>> _records;
            /// Each item's position on the board, by its identifier.
            std::vector<std::uint32_t> _positions;
        };

    }  // namespace board

}  // namespace qicad
