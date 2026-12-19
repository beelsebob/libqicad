/// @file
/// What Board::modifyItems() does to a placed footprint that others reuse:
/// replacing its content from a library definition, setting and removing its
/// fields, and flipping it.  Board::updateFromNetlist() builds on them.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"

namespace qicad::detail {

    /// `old`, on either side, with the content of `definition` under the
    /// library ID `id`, as Board::modifyItems() replaces it.  Pads with nets
    /// left without a counterpart, and design rule exclusions of
    /// `environment.project` naming children it does not keep, are warned of
    /// in `warnings`, the footprint called `named`.  Fails for a footprint on
    /// the back holding children read in a legacy frame.
    [[nodiscard]] Result<board::FootprintInstanceItem> replacedFootprint(Mutable<Board>& board, const Environment& environment,
                                                                         const board::FootprintInstanceItem& old, const Footprint& definition,
                                                                         const std::string& id, const std::string& named, std::vector<Error>& warnings);

    /// `warnings`, about no component, as warnings of an update between
    /// schematic and board.
    [[nodiscard]] std::vector<UpdateWarning> updateWarnings(const std::vector<Error>& warnings, const std::string& reference = {});

    /// Gives each of `warnings` about a component the position of the one
    /// footprint of `board` with its reference, if exactly one has it.
    void placeWarnings(std::vector<UpdateWarning>& warnings, const Board& board);

    /// The first field of `content` named `name`; null without one.
    [[nodiscard]] const board::FootprintProperty* footprintField(const board::FootprintContent& content, std::string_view name);

    /// The names of the fields of `content`, each once, in order.
    [[nodiscard]] std::vector<std::string> footprintFieldNames(const board::FootprintContent& content);

    /// Sets the text of `footprint`'s first field named `name` to `value`,
    /// adding a field as Board::modifyItems() adds one when there is none:
    /// hidden, at its origin, on the Fab layer of its side.
    void setFootprintField(board::FootprintInstanceItem& footprint, const std::string& name, std::string value);

    /// Removes every field of `footprint` named `name`.
    void removeFootprintField(board::FootprintInstanceItem& footprint, const std::string& name);

    /// Whether `pad` has copper on some layer.
    [[nodiscard]] bool padHasCopper(const board::PadItem& pad);

    /// What a message calls `footprint`: its reference, else its UUID.
    [[nodiscard]] std::string footprintName(const board::FootprintInstanceItem& footprint);

}  // namespace qicad::detail
