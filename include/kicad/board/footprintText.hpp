// Footprint text records and footprint properties.  The conventions of
// board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// Members shared by footprint text records and footprint properties.
    struct TextAttributes {
        std::optional<Placement> at;
        std::optional<std::string> layer;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::optional<bool> hide;
        std::optional<bool> locked;
        std::optional<bool> unlocked;  ///< Keep-upright control; not the inverse of `locked`.

        friend bool operator==(const TextAttributes&, const TextAttributes&) = default;
    };

    enum class TextRole {
        Reference,
        Value,
        User
    };

    /// `(fp_text ROLE TEXT MEMBER ...)`
    struct FootprintText {
        TextRole role = TextRole::User;
        std::string text;
        TextAttributes attributes;
        Extra extra;

        friend bool operator==(const FootprintText&, const FootprintText&) = default;
    };

    /// `(property NAME VALUE TEXT-MEMBER ...)` inside a footprint.
    struct FootprintProperty {
        std::string name;
        std::string value;
        TextAttributes attributes;
        Extra extra;

        friend bool operator==(const FootprintProperty&, const FootprintProperty&) = default;
    };

}  // namespace kicad::board
