// What design-block reading is asked for, and what it could not use.  The
// conventions of design_block.hpp apply.
#pragma once

#include <string_view>

#include "kicad/common.hpp"

namespace kicad::design_block {

    /// The part of a design block a problem concerns.
    enum class Part {
        Directory,  ///< The block directory itself: it offers no payload, so it cannot be placed.
        Metadata,   ///< `NAME.json`.
        Schematic,  ///< `NAME.kicad_sch`.
        Board,      ///< `NAME.kicad_pcb`.
    };

    [[nodiscard]] std::string_view to_string(Part part) noexcept;

    /// Something best-effort reading could not use.  The message names the file.
    struct Problem {
        Part part{};
        Error error;

        friend bool operator==(const Problem&, const Problem&) = default;
    };

    /// Which payloads to read.  Metadata is always read, and the presence of every
    /// payload file is always reported.
    struct Parts {
        bool schematic = true;
        bool board = true;
    };

}  // namespace kicad::design_block
