/// @file
/// Internal: footprints' 3D models as components of a board's STEP assembly
/// (Board::stepData), as docs/STEP Export.md describes them.
#pragma once

#include <string_view>
#include <vector>

#include "Detail/Step.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail {

    /// Whether the wildcard `pattern` (`*`, `?`) matches the whole of `text`, case and all.
    [[nodiscard]] bool wildcard(std::string_view pattern, std::string_view text);

    /// How far a model's origin stands off the copper (docs/STEP Export.md).
    inline constexpr double modelStandoff = 0.05;

    /// Where the models of a board's footprints go.
    struct StepFrame {
        /// Board points to the model's x and y, in millimetres.
        Matrix3x3d board;
        /// The outer faces of the front and back copper foils.
        double front = 0.0;
        double back = 0.0;
    };

    /// Whether `options` select `footprint`'s models: its reference matches
    /// the component filter, and it is not left out as unspecified or not
    /// populated.  Whether models are exported at all is not asked.
    [[nodiscard]] bool footprintSelected(const board::FootprintInstanceItem& footprint, const board::StepOptions& options);

    /// The models of `board`'s footprints that `options` selects, each STEP
    /// file read once and placed at each footprint using it.  Models that
    /// cannot be used are left out, each saying why in `warnings` (when
    /// given) once for each model path and reason.
    [[nodiscard]] std::vector<step::Component> stepComponents(const Board& board, const Environment& environment, const board::StepOptions& options,
                                                              const StepFrame& frame, std::vector<board::StepWarning>* warnings);

}  // namespace qicad::detail
