// Copper geometry shared between the board's copper shapes and its zone
// fills.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Matrix.hpp"

namespace kicad::detail {

    /// `shape` moved by `matrix`, circular arcs kept circular where the
    /// matrix keeps circles round.
    [[nodiscard]] geo::BRep2d placedShape(geo::BRep2d shape, const Matrix3x3d& matrix);

    /// The union of `parts`.
    [[nodiscard]] geo::BRep2d joinedShapes(std::vector<geo::BRep2d> parts);

    /// Whether copper's dashed strokes are the same under both.
    [[nodiscard]] bool sameDashRatios(const std::optional<board::Setup>& a, const std::optional<board::Setup>& b);

    /// The board's copper layers, in stack order.
    [[nodiscard]] std::vector<std::string> copperStack(const Board& board);

    /// The frame `footprint` places its children in on the board.
    [[nodiscard]] Matrix3x3d footprintFrame(const board::FootprintInstanceItem& footprint);

    /// A zone's outline in its own frame: the union of its `polygon`s, each
    /// closed.
    [[nodiscard]] geo::BRep2d zoneOutline(const board::ZoneItem& zone);

    /// The holes drilled through `item` on the copper layer `layer` of the
    /// copper layers `stack`, as Board::holeShape() finds them, one for each
    /// part: the item's own (no child), or a footprint child's.
    [[nodiscard]] std::vector<std::pair<std::optional<std::size_t>, geo::BRep2d>> drilledHoles(const board::Item& item, const std::string& layer,
                                                                                             const std::vector<std::string>& stack);

    /// The rectangles round the symbol and the visible text of the barcode
    /// `item` (or the footprint child `child` of it) on `layer`, in board
    /// coordinates, turned with it: none when it is no barcode on that
    /// layer.
    [[nodiscard]] Result<std::vector<geo::BRep2d>> barcodeHulls(const Board& board, const board::Item& item, std::optional<std::size_t> child,
                                                                const std::string& layer, const Environment& environment);

    /// One Edge.Cuts shape of a board: its edges in board coordinates (see
    /// graphicEdges()), and its stroke width.
    struct EdgeCut {
        geo::BRep2d edges;
        double width = 0.0;
        /// The shape: a top-level item, or a child of the footprint there.
        std::size_t item = 0;
        std::optional<std::size_t> child;
    };

    /// The board's own and its footprints' Edge.Cuts shapes.
    [[nodiscard]] std::vector<EdgeCut> edgeCuts(const Board& board);

    /// The region the board's outline encloses, in board coordinates: its
    /// Edge.Cuts shapes (see edgeCuts()), closed shapes as they are and the
    /// rest joined end to end into loops where their ends meet within 0.01
    /// mm, by even-odd nesting (a loop inside another cuts it out, a loop
    /// inside that adds back).  Empty when it has no Edge.Cuts shapes, or
    /// when they make no valid outline: a run that does not close, a loop
    /// crossing itself, or two loops crossing.
    [[nodiscard]] geo::BRep2d boardRegion(const Board& board);

}  // namespace kicad::detail
