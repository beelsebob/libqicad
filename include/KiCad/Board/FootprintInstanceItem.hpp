// Footprints placed on a board.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/Item.hpp"

namespace kicad::board {

    /// A footprint placed on a board: the board's copy of the definition, and
    /// where and how it is placed.  It is written as one
    /// `(footprint LIB-ID MEMBER ...)` record, the placement members among the
    /// definition's.
    struct FootprintInstanceItem : kicad::Item {
        FootprintContent footprint;
        /// The side of the board: "F.Cu" or "B.Cu".  A flipped footprint's
        /// contents are on the back layers too.
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        /// `(transform (translate X Y) (rotate DEGREES) (scale SX SY))`: the
        /// footprint's own frame on the board.  Read from the legacy
        /// `(at X Y [ANGLE])` placement, and written in that form.
        std::optional<FootprintTransform> transform;
        std::optional<bool> locked;
        std::optional<bool> placed;
        /// The schematic symbol the footprint belongs to, as a path of UUIDs.
        std::optional<std::string> path;
        std::optional<std::string> sheetname;
        std::optional<std::string> sheetfile;
        /// Set when the footprint was read in the legacy `at` frame with children
        /// that cannot be mapped into its own frame (text boxes, whose legacy frame
        /// is not specified, and zones with an outline record other than `xy` or
        /// `arc`): those are kept as read, expressed under this placement.  The
        /// footprint can then only be written with this same placement, not
        /// moved.
        std::optional<FootprintTransform> unresolvedFrame;

        /// The smallest axis-aligned box containing the footprint's graphics,
        /// text boxes, tables, pads, zones, reference points and visible text,
        /// moved by `transform`.  Text is measured with kicad::Text::measure
        /// (which see for the fonts looked up in `environment` and the errors).  The
        /// empty box at the placement for a footprint with none of these.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const FootprintInstanceItem&, const FootprintInstanceItem&) = default;
    };

}  // namespace kicad::board
