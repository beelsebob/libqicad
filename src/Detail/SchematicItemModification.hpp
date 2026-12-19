/// @file
/// What Schematic::modifyItems() needs of the items other than placed symbols:
/// changing one as a transform says, moving one, and telling what changed.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Detail/ItemAttributes.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Modification.hpp"
#include "QiCad/Schematic/Item.hpp"
#include "QiCad/Schematic/ItemModification.hpp"

namespace qicad::detail {

    /// An item changed, and the groups whose members are to move.
    struct ChangedItem {
        schematic::Item item;
        std::vector<GroupMove> moves;
    };

    /// The item of `use` with `made` made: its attributes set in order, as
    /// Schematic/ItemModification.hpp says, then its fields.  Fails, naming
    /// the attribute or field, for a value it cannot take.
    [[nodiscard]] Result<ChangedItem> changedSchematicItem(const schematic::ItemUse& use, const modification::Assignments& made);

    /// `item` moved by `delta` on the page, its fields and pins with it.  A
    /// group, a bus alias, a net chain and what is kept as it was read are
    /// not moved (a group's members are, as items of their own).
    [[nodiscard]] schematic::Item movedSchematicItem(const schematic::Item& item, const Vector2d& delta);

    /// Each attribute (but `@type`) and field that differs between `before`
    /// and `after`, the item's before and after the change, in the order its
    /// type lists them (fields after, those added last), to `note` with the
    /// values as text (none for null or no field).
    void schematicItemChanges(const schematic::ItemUse& before, const schematic::ItemUse& after,
                              const std::function<void(const std::string& field, std::optional<std::string> was, std::optional<std::string> is)>& note);

    /// What a message and ItemChange::name call `item`.
    [[nodiscard]] std::string schematicItemName(const schematic::Item& item);

    /// Whether any expression of `predicate` or `transform` reads attribute
    /// `attribute`.
    /// Sets the attributes `made` sets of `property`, a copy of the field of
    /// `use`, as Schematic/ItemModification.hpp says.  Fails, naming the
    /// attribute, for a value it cannot take, and for a field.
    [[nodiscard]] Result<void> changeField(const schematic::FieldUse& use, schematic::Property& property, const modification::Assignments& made);

    /// Each attribute (but `@type`) that differs between `before` and
    /// `after`, a field's before and after the change, to `note`.
    void fieldChanges(const schematic::FieldUse& before, const schematic::FieldUse& after,
                      const std::function<void(const std::string& field, std::optional<std::string> was, std::optional<std::string> is)>& note);

    [[nodiscard]] bool readsAttribute(const modification::Predicate& predicate, const modification::Transform& transform, std::string_view attribute);

}  // namespace qicad::detail
