/// @file
/// The footprint a board's item is in.
#pragma once

#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail {
    struct ParentAccess;
}  // namespace qicad::detail

namespace qicad::board {

    struct FootprintInstanceItem;

    /// What the items of boards and footprints share: the placed footprint
    /// holding them.
    ///
    /// The parent is where an item is, not what it is, so it is neither
    /// copied, moved nor compared: an item made from another has none, and one
    /// assigned to stays where it was.  A FootprintInstanceItem gives its
    /// children theirs whenever it is copied, moved or assigned to, and a
    /// Board when it is made, so every item in a document has the right one,
    /// after edits, undo and redo too.  It is a plain pointer, good for as long
    /// as the item itself may be referred to.
    ///
    /// Only a FootprintInstanceItem held by hand needs care: after changing its
    /// `footprint.items`, call its adoptChildren(); and children whose whole
    /// vector (or FootprintContent) is moved out of it keep pointing at it
    /// until they are put in another footprint or a document.
    class ParentedItem {
    public:
        /// The footprint on a board holding this item; null for a top-level
        /// item, or one in a footprint file.  Null too for an item that is
        /// part of another (a pad's primitive, a dimension's text), which is
        /// held in that item's frame.
        [[nodiscard]] const FootprintInstanceItem* parent() const noexcept { return _parent; }

        /// From the frame the item is held in to the board's: its footprint's
        /// placement, worked out on each call, or the identity with no parent().
        /// A scale that is not finite and positive stands as 1, as when the
        /// footprint is drawn.
        [[nodiscard]] Matrix3x3d parentTransform() const;

        /// The parent is not content.
        friend bool operator==(const ParentedItem&, const ParentedItem&) noexcept { return true; }

    protected:
        ParentedItem() noexcept = default;
        ParentedItem(const ParentedItem&) noexcept {}
        ParentedItem(ParentedItem&&) noexcept {}
        ParentedItem& operator=(const ParentedItem&) noexcept { return *this; }
        ParentedItem& operator=(ParentedItem&&) noexcept { return *this; }
        ~ParentedItem() = default;

    private:
        const FootprintInstanceItem* _parent = nullptr;

        friend struct qicad::detail::ParentAccess;
    };

}  // namespace qicad::board
