/// @file
/// What Board::modifyItems() needs of the items other than placed footprints:
/// changing one as a transform says, moving one, and telling what changed.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Detail/ItemAttributes.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/ItemModification.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Modification.hpp"

namespace qicad::detail {

    /// A board item changed, and the groups whose members are to move.
    struct ChangedBoardItem {
        board::Item item;
        std::vector<GroupMove> moves;
    };

    /// The item of `use` with `made` made: its attributes set in order, as
    /// Board/ItemModification.hpp says.  Fails, naming the attribute, for a
    /// value it cannot take, and for a field.
    [[nodiscard]] Result<ChangedBoardItem> changedBoardItem(const board::ItemUse& use, const modification::Assignments& made);

    /// `item` moved by `delta` on the board, its children with it.  A group,
    /// a generated item, a constraint and what is kept as it was read are not
    /// moved (a group's members are, as items of their own).  Fails for a
    /// footprint holding children read in a legacy frame.
    [[nodiscard]] Result<board::Item> movedBoardItem(const board::Item& item, const Vector2d& delta);

    /// Each attribute (but `@type`) that differs between `before` and
    /// `after`, the item's before and after the change, in the order its type
    /// lists them, to `note` with the values as text (none for null).
    void boardItemChanges(const board::ItemUse& before, const board::ItemUse& after,
                          const std::function<void(const std::string& field, std::optional<std::string> was, std::optional<std::string> is)>& note);

    /// Sets the attributes `made` sets of `child`, a copy of the field or
    /// text of `use`, as Board/ItemModification.hpp says.  Fails, naming the
    /// attribute, for a value it cannot take, and for a field.
    [[nodiscard]] Result<void> changeFootprintChild(const board::FootprintChildUse& use, board::FootprintItem& child, const modification::Assignments& made);

    /// As boardItemChanges(), of a footprint's field or text.
    void footprintChildChanges(const board::FootprintChildUse& before, const board::FootprintChildUse& after,
                               const std::function<void(const std::string& field, std::optional<std::string> was, std::optional<std::string> is)>& note);

    /// What ItemChange::name calls a footprint's field (its name) or text
    /// (its text), after its footprint's reference.
    [[nodiscard]] std::string footprintChildName(const board::FootprintItem& child);

    /// What a message and ItemChange::name call `item`.
    [[nodiscard]] std::string boardItemName(const board::Item& item);

}  // namespace qicad::detail
