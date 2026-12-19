/// @file
/// What design-block reading is asked for, and what it could not use.  The
/// conventions of DesignBlock.hpp apply.
#pragma once

#include <string_view>

#include "QiCad/Common.hpp"

namespace qicad::designBlock {

    /// The part of a design block a problem concerns.
    enum class Part {
        Directory,  ///< The block directory itself: it offers no payload, so it cannot be placed.
        Metadata,   ///< `NAME.json`.
        Schematic,  ///< `NAME.kicad_sch`.
        Board,      ///< `NAME.kicad_pcb`.
    };

    /// What the part is called, for a person to read.
    [[nodiscard]] std::string_view to_string(Part part) noexcept;

    /// Something best-effort reading could not use.  The message names the file.
    struct Problem {
        Part part{};  ///< The part that could not be read.
        Error error;  ///< Why it could not be read.

        friend bool operator==(const Problem&, const Problem&) = default;
    };

    /// Which payloads to read.  Metadata is always read, and the presence of every
    /// payload file is always reported.
    struct Parts {
        bool schematic = true;  ///< Whether its schematic is read.
        bool board = true;      ///< Whether its board is read.
    };

}  // namespace qicad::designBlock
