// Footprints placed on a board.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/Geometry/SimilarityTransform.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    /// A footprint placed on a board: the board's copy of the definition, and
    /// where and how it is placed.  It is written as one
    /// `(footprint LIB-ID MEMBER ...)` record, the placement members among the
    /// definition's.
    ///
    /// The placement is the footprint's own frame on the board, `(transform
    /// (translate X Y) (rotate DEGREES) (scale SX SY))`: its translation and
    /// rotation are the item's position, and its scale is `scale`.  It is
    /// read from the legacy `(at X Y [ANGLE])` placement, and written in that
    /// form.  The layer is the side of the board, "F.Cu" or "B.Cu"; a flipped
    /// footprint's contents are on the back layers too.
    struct FootprintInstanceItem : PlacedItem {
    public:
        explicit FootprintInstanceItem(const geometry::SimilarityTransform& transform = {}, const std::string& layer = {})
        : PlacedItem(geometry::RigidTransform(transform.position, transform.angle), layer)
        , scale(transform.scale)
        {}

        /// The placement, scale included.
        [[nodiscard]] geometry::SimilarityTransform transform() const {
            return geometry::SimilarityTransform(position().position, position().angle, scale);
        }

        void setTransform(const geometry::SimilarityTransform& transform) {
            setPosition(geometry::RigidTransform(transform.position, transform.angle));
            scale = transform.scale;
        }

        FootprintContent footprint;
        Vector2d scale{1.0, 1.0};
        bool placed = false;
        /// The schematic symbol the footprint belongs to, as a path of UUIDs.
        std::optional<std::string> path;
        std::optional<std::string> sheetname;
        std::optional<std::string> sheetfile;
        /// Set when the footprint was read in the legacy `at` frame with children
        /// that cannot be mapped into its own frame (text boxes, whose legacy frame
        /// is not specified): those are kept as read, expressed under this placement.  The
        /// footprint can then only be written with this same placement, not
        /// moved.
        std::optional<geometry::SimilarityTransform> unresolvedFrame;

        friend bool operator==(const FootprintInstanceItem&, const FootprintInstanceItem&) = default;

    private:
        /// The smallest axis-aligned box, in the footprint's own frame scaled
        /// by `scale`, containing its graphics, text boxes, tables, pads,
        /// zones, reference points and visible text.  Text is measured with
        /// kicad::Text::measure (which see for the fonts looked up in
        /// `environment` and the errors).  The empty box at the origin for a
        /// footprint with none of these.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
