// A board drawn as pages of painting operations, for Board::pdfData,
// postScriptData and svgData to write out each in its own format.
#pragma once

#include "Detail/Drawing.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"

namespace kicad::detail {

    /// Refills every zone of `board` (but rule areas) and writes the fills back.
    Result<void> refillAllZones(Board& board, const Environment& environment);

    /// `board` drawn as Board::pdfData describes.
    Result<Drawing> drawBoard(const Board& board, const Environment& environment, FootprintPopupStyle footprintPopups);

}  // namespace kicad::detail
