// The board layer table.  The conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kicad::board {

    enum class LayerType {
        Signal,
        Power,
        Mixed,
        Jumper,
        Auxiliary,
        Front,
        Back,
        User
    };

    /// `(ID NAME TYPE [hide | DISPLAY-NAME])`
    struct LayerDefinition {
        std::int64_t id = 0;
        std::string name;  ///< Canonical name: the stable identity.
        LayerType type = LayerType::Signal;
        bool hidden = false;
        std::optional<std::string> display_name;

        friend bool operator==(const LayerDefinition&, const LayerDefinition&) = default;
    };

}  // namespace kicad::board
