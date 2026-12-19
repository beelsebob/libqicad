/// @file
/// A board drawn as pages of painting operations, for Board::pdfData,
/// postScriptData and svgData to write out each in its own format.
#pragma once

#include "Detail/Drawing.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"

namespace qicad::detail {

    /// Refills every zone of `board` (but rule areas), under the custom `rules` when
    /// given, and writes the fills back.
    Result<void> refillAllZones(Board& board, const Environment& environment, const CustomRules* rules);

    /// `board` drawn as Board::pdfData describes.
    Result<Drawing> drawBoard(const Board& board, const Environment& environment, const CustomRules* rules, FootprintPopupStyle footprintPopups);

}  // namespace qicad::detail
