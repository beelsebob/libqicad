// Generated objects: a generator's identity, settings and the objects it
// made.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"

namespace qicad::board {

    /// `(generated (uuid U) (type TYPE) (name S) (layer L) SETTING...
    /// (members UUID...))`: the record of a generator (such as a
    /// `tuning_pattern`) and the objects it generated.  The settings depend on
    /// the generator and are kept in `extra`; the generated objects themselves
    /// are ordinary board items.  Generators of the types `via_stitch` and
    /// `via_stack` belong to later milestones and are refused by the written
    /// format.
    struct GeneratedItem {
        std::optional<Uuid> uuid = std::nullopt;
        std::string type;
        std::optional<std::string> name;
        std::string layer;
        bool locked = false;
        UuidList members;
        Extra extra;

        friend bool operator==(const GeneratedItem&, const GeneratedItem&) = default;
    };

}  // namespace qicad::board
