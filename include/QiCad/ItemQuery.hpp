/// @file
/// Finding a document's items by the text in them and by expressions together:
/// what Schematic::filterItems() and Board::filterItems() take besides a
/// TextFilter, and what itemValues() and itemFieldNames() tell of what there is
/// to find.  The conventions of Schematic.hpp and Board.hpp apply.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Modification.hpp"
#include "QiCad/TextFilter.hpp"

namespace qicad {

    /// What an item is to be to be found: a tree, tested on each item by itself.
    struct ItemQuery {
        /// What a part of a query asks.
        enum class Kind {
            Text,        ///< Some text of the item passes `text`.
            Expression,  ///< The item passes `expression`, as modifyItems() has it.
            All,         ///< It passes every one of `parts`: anything does with none.
            Any,         ///< It passes one of `parts` at least: nothing does with none.
            None,        ///< It passes none of `parts`.
        };

        Kind kind = Kind::All;               ///< What this part asks.
        TextFilter text;                     ///< For Kind::Text.
        modification::Predicate expression;  ///< For Kind::Expression, in the language of the document's items (`itemLanguage()`).
        std::vector<ItemQuery> parts;        ///< For Kind::All, Kind::Any and Kind::None.

        /// Items with some text that `filter` passes.
        [[nodiscard]] static ItemQuery holding(TextFilter filter) { return {Kind::Text, std::move(filter), {}, {}}; }

        /// Items that pass `predicate`.
        [[nodiscard]] static ItemQuery passing(modification::Predicate predicate) { return {Kind::Expression, {}, std::move(predicate), {}}; }

        /// Items that pass every one of `queries`.
        [[nodiscard]] static ItemQuery all(std::vector<ItemQuery> queries) { return {Kind::All, {}, {}, std::move(queries)}; }

        /// Items that pass one of `queries` at least.
        [[nodiscard]] static ItemQuery any(std::vector<ItemQuery> queries) { return {Kind::Any, {}, {}, std::move(queries)}; }

        /// Items that pass none of `queries`.  An expression is false for an
        /// item that lacks what it reads, which this then finds; one that is
        /// itself a negation (`!(@length > 10)`) is false for those too.
        [[nodiscard]] static ItemQuery none(std::vector<ItemQuery> queries) { return {Kind::None, {}, {}, std::move(queries)}; }
    };

    /// A value that items of a document have.
    struct ItemValue {
        std::string text;       ///< The value, as modification::textOf() writes it.
        std::size_t count = 0;  ///< How many items have it.

        friend bool operator==(const ItemValue&, const ItemValue&) = default;
    };

}  // namespace qicad
