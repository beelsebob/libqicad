/// @file
/// Footprint text records and footprint properties.  The conventions of
/// Board.hpp apply.
#pragma once

#include <cmath>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"

namespace qicad::board {

    /// Members shared by footprint text records and footprint properties.
    /// `text` holds the text (a property's value), its effects and, in
    /// `hidden`, the sibling `hide` (see qicad::Text); the placement is the
    /// owner's `position`.
    struct TextAttributes {
        qicad::Text text;  ///< The text and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<std::string> layer;  ///< The layer it is drawn on.
        /// `knockout` after the layer name: the text is cut out of a filled area.
        bool knockout = false;
        std::optional<Uuid> uuid;      ///< Its UUID, if it has one.
        std::optional<bool> locked;    ///< Whether it is locked.
        std::optional<bool> unlocked;  ///< Keep-upright control; not the inverse of `locked`.

        friend bool operator==(const TextAttributes&, const TextAttributes&) = default;
    };

    /// Where footprint text with `attributes` at `position` (in the
    /// footprint's frame) is drawn in a footprint turned by `footprint`.
    /// Keep-upright, on unless `(unlocked yes)`, turns it a further 180° when
    /// its board-frame angle, normalized to [0°, 360°), is above 90° and at
    /// most 270°.  Justification and the stored angle are unchanged.
    [[nodiscard]] inline geo::RigidTransform drawnPlacement(const TextAttributes& attributes, const geo::RigidTransform& position, const Angled& footprint) {
        if (attributes.unlocked.value_or(false)) {
            return position;
        }
        double board = std::fmod(position.angle.degrees() + footprint.degrees(), 360.0);
        if (board < 0.0) {
            board += 360.0;
        }
        if (board <= 90.0 || board > 270.0) {
            return position;
        }
        return {position.position, Angled::degrees(position.angle.degrees() + 180.0)};
    }

    /// What a footprint's text stands for.
    enum class TextRole {
        Reference,  ///< The footprint's reference designator.
        Value,      ///< The footprint's value.
        User        ///< Text of its own.
    };

    /// `(fp_text ROLE TEXT MEMBER ...)`
    struct FootprintText {
        TextRole role = TextRole::User;  ///< What it stands for.
        /// `(at X Y [ANGLE])`: an omitted `at` is (0 0) and is written.
        geo::RigidTransform position;
        TextAttributes attributes;  ///< How it is drawn and where.
        Extra extra;                ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const FootprintText&, const FootprintText&) = default;
    };

    /// `(property NAME VALUE TEXT-MEMBER ...)` inside a footprint.
    struct FootprintProperty {
        std::string name;  ///< The field's name.
        /// `(at X Y [ANGLE])`: an omitted `at` is (0 0) and is written.
        geo::RigidTransform position;
        TextAttributes attributes;  ///< How it is drawn and where.
        Extra extra;                ///< What else it holds: comments, and members this library does not type.

        /// Whether the property is drawn at all, as a field is: not the
        /// reserved footprint filters, `ki_fp_filters`, which are the
        /// schematic's metadata, with no placement or effects of their own
        /// (docs/Schematic and Board Synchronization.md).  One that is not
        /// drawn has no box, copper or shapes on any layer, and is no text
        /// to the design rules.
        [[nodiscard]] bool drawn() const { return name != "ki_fp_filters"; }

        friend bool operator==(const FootprintProperty&, const FootprintProperty&) = default;
    };

}  // namespace qicad::board
