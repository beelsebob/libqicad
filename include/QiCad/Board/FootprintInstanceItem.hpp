/// @file
/// Footprints placed on a board.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/ComponentProperties.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Geometry/SimilarityTransform.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    struct PadItem;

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
    struct FootprintInstanceItem : PlacedItem, ParentedItem {
    public:
        /// An empty footprint placed by `transform`, on `layer`.
        explicit FootprintInstanceItem(const geo::SimilarityTransform& transform = {}, const std::string& layer = {})
        : PlacedItem(geo::RigidTransform(transform.position, transform.angle), layer)
        , scale(transform.scale)
        {}

        /// A copy of `other`, which adopts the children it brings.
        FootprintInstanceItem(const FootprintInstanceItem& other);
        /// Takes the content of `other`, adopting the children it brings.
        FootprintInstanceItem(FootprintInstanceItem&& other) noexcept;
        /// Copies `other`, adopting the children it brings.
        FootprintInstanceItem& operator=(const FootprintInstanceItem& other);
        /// Take the content of `other`, adopting the children it brings.
        FootprintInstanceItem& operator=(FootprintInstanceItem&& other) noexcept;
        ~FootprintInstanceItem() override = default;

        /// Make this the parent() of everything in `footprint.items`.  Needed
        /// only after changing those of a footprint held by hand, for its own
        /// children to know it: copies of it, and documents it is put in, see
        /// to their own.
        void adoptChildren() noexcept;

        /// The placement, scale included.
        [[nodiscard]] geo::SimilarityTransform transform() const {
            return geo::SimilarityTransform(position().position, position().angle, scale);
        }

        /// Place it by `transform`: its position, its angle and its scale.
        void setTransform(const geo::SimilarityTransform& transform) {
            setPosition(geo::RigidTransform(transform.position, transform.angle));
            scale = transform.scale;
        }

        FootprintContent footprint;  ///< What is placed: the footprint as its library has it, with its fields, pads and graphics.
        Vector2d scale{1.0, 1.0};    ///< How much larger than its definition it is drawn, across and down.
        bool placed = false;         ///< Whether it is marked as placed.
        /// The schematic symbol the footprint belongs to, as a path of UUIDs.
        std::optional<std::string> path;
        std::optional<std::string> sheetname;  ///< The name of the sheet its symbol is on.
        std::optional<std::string> sheetfile;  ///< The file of the sheet its symbol is on.
        /// Set when the footprint was read in the legacy `at` frame with children
        /// that cannot be mapped into its own frame (text boxes, whose legacy frame
        /// is not specified): those are kept as read, expressed under this placement.  The
        /// footprint can then only be written with this same placement, not
        /// moved.
        std::optional<geo::SimilarityTransform> unresolvedFrame;

        /// The value of the field called exactly `name`, with the overrides of
        /// `environment.variant`, as `environment.board`, the board it is on,
        /// shows it (Environment::forBoard()); its text variables are as stored
        /// when that is not set.  None when it has no such field.
        [[nodiscard]] std::optional<std::string> field(std::string_view name, const Environment& environment) const;

        /// Its `Reference` field, as field() gives it; empty without one.
        [[nodiscard]] std::string reference(const Environment& environment) const;

        /// The pads numbered exactly `number`, in file order: all of them, as a
        /// split pad's parts share one, and none for an empty string, so never
        /// the unnumbered pads.  A pad's toBoardSpace() is it placed on the
        /// board.  The pointers are good until the footprint changes.
        [[nodiscard]] std::vector<const PadItem*> pads(std::string_view number) const;
        /// The pads whose `pinFunction` is exactly `function`, as pads() gives
        /// them.  It is kept apart because one pad's number can be another's
        /// function.
        [[nodiscard]] std::vector<const PadItem*> padsWithFunction(std::string_view function) const;

        /// What its fields, as field() gives them, say of the component: its
        /// capacitance, rated voltage, part number and so on.
        [[nodiscard]] ComponentProperties componentProperties(const Environment& environment) const;

        /// A copy in board coordinates with no parent().  A placed
        /// footprint is only ever a top-level item, so this is a copy as it is.
        [[nodiscard]] FootprintInstanceItem toBoardSpace() const { return *this; }

        friend bool operator==(const FootprintInstanceItem&, const FootprintInstanceItem&) = default;

    private:
        /// The smallest axis-aligned box, in the footprint's own frame scaled
        /// by `scale`, containing its graphics, text boxes, tables, pads,
        /// zones, reference points and visible text.  Text is measured with
        /// qicad::Text::measure (which see for the fonts looked up in
        /// `environment` and the errors).  The empty box at the origin for a
        /// footprint with none of these.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
