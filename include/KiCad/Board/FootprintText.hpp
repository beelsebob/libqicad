// Footprint text records and footprint properties.  The conventions of
// Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    /// Members shared by footprint text records and footprint properties.
    /// `text` holds the text (a property's value), its placement (an omitted
    /// `at` is (0 0) and is written), its effects and, in `hidden`, the sibling
    /// `hide` (see kicad::Text).
    struct TextAttributes {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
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
        TextAttributes attributes;
        Extra extra;

        friend bool operator==(const FootprintText&, const FootprintText&) = default;
    };

    /// `(property NAME VALUE TEXT-MEMBER ...)` inside a footprint.
    struct FootprintProperty {
        std::string name;
        TextAttributes attributes;
        Extra extra;

        friend bool operator==(const FootprintProperty&, const FootprintProperty&) = default;
    };

}  // namespace kicad::board
