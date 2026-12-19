/// @file
/// What a board's layers are as manufactured: its masks' openings and its
/// stencils' apertures with their margins, for Board::layerShapes(),
/// Board::layerShape() and the Gerber plots, so that all agree.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail {

    /// A part of what an item makes on a layer.
    struct LayerPart {
        board::CopperShape part;
        /// Whether it is a zone's fill, which mask healing grows with chamfered joins.
        bool zone = false;
    };

    /// The shapes on a board's layers under one set of rules.  The board and
    /// environment must outlive it.
    class LayerShapes {
    public:
        /// `rules` null for none.
        LayerShapes(const Board& board, const Environment& environment, const CustomRules* rules);

        /// What `item`, at `index` among the board's items (none if it is not
        /// one of them), makes on `layer`: see Board::layerShapes(), for
        /// `undrawn` too.
        [[nodiscard]] Result<std::vector<LayerPart>> of(const board::Item& item, std::optional<std::size_t> index, const std::string& layer,
                                                        std::vector<board::UndrawnItem>* undrawn = nullptr) const;

        /// Whether `layer` is a mask with a least web, so whose openings healed() joins.
        [[nodiscard]] bool heals(const std::string& layer) const;

        /// `openings`, all those in a mask, united, with any web between them
        /// narrower than the board's least taken out.
        [[nodiscard]] geo::BRep2d healed(std::vector<LayerPart> openings) const;

        /// Every item's shapes on `layer`, united, and healed if heals().
        [[nodiscard]] Result<geo::BRep2d> all(const std::string& layer, std::vector<board::UndrawnItem>* undrawn = nullptr) const;

    private:
        /// Adds the openings the item makes besides those it draws on `mask`: a
        /// via's, and those of copper showing through.
        [[nodiscard]] Result<void> addOpenings(const board::Item& item, std::size_t index, const std::string& mask, std::vector<LayerPart>& out,
                                               std::vector<board::UndrawnItem>* undrawn) const;

        /// `margin`, or what a rule of type `constraint` gives the item at `reference` on `layer` in
        /// its place.
        [[nodiscard]] double ruled(customRules::ConstraintType constraint, const board::ItemReference& reference, const std::string& layer, double margin) const;

        /// A pad's paste aperture, `land` its shape on the paste layer `layer`.
        [[nodiscard]] geo::BRep2d pasteShape(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const board::ItemReference& reference,
                                             const std::string& layer, geo::BRep2d land) const;

        const Board& _board;
        const Environment& _environment;
        /// Made only when there are rules that set margins, as it goes over the whole board.
        std::optional<ClearanceResolver> _rules;
    };

}  // namespace qicad::detail
