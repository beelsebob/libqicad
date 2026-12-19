/// @file
/// Generated objects: a generator's identity, settings and the objects it
/// made.  The conventions of Board.hpp apply.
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
        std::optional<Uuid> uuid = std::nullopt;  ///< Its UUID, if it has one.
        std::string type;                         ///< What generates it, such as `tuning_pattern`.
        std::optional<std::string> name;          ///< Its name.
        std::string layer;                        ///< The layer it is on.
        bool locked = false;                      ///< Whether it is locked.
        UuidList members;                         ///< The UUIDs of the items it made.
        Extra extra;                              ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const GeneratedItem&, const GeneratedItem&) = default;
    };

}  // namespace qicad::board
