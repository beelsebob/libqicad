// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
//
// The file has no root list: a `(version N)` list is followed by zero or
// more `(rule NAME CLAUSE ...)` lists.  The conventions of board.hpp apply:
//  * Rules, their constraints, layer selectors and severities are typed.
//    Condition and assertion expressions, and constraint value expressions,
//    are kept as text: they are validated while reading but not evaluated
//    (see customRules::analyzeValue() for value expressions).
//  * KiCad expands project text variables before it parses the file.  Given
//    ReadOptions::textVariables, the reader does the same; otherwise a rule
//    that uses one is kept as written, unvalidated (customRules::UnexpandedRule).
//  * `CustomRules::items` keeps rules and comments in document order.  Other
//    typed objects keep comments (and, when read leniently, clauses that
//    could not be interpreted) in `extra`, written after the typed members.
//  * Deprecated spellings (`mechanical_clearance`, `mechanical_hole_clearance`,
//    `hole`) are read as their current constraint types; the current
//    spellings are always written.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/customRules/constraint.hpp"
#include "kicad/customRules/expressions.hpp"
#include "kicad/customRules/rule.hpp"
#include "kicad/customRules/versions.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A whole `.kicad_dru` document.  Rules apply in item order: a later
    /// matching rule replaces the values supplied by an earlier one.
    class CustomRules {
    public:
        /// A document with no rules: `(version 2)`.
        CustomRules() = default;

        /// The declared version (retained; always written as customRules::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// Comments before the `(version ...)` list.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        [[nodiscard]] const std::vector<customRules::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<customRules::Item>& items() noexcept { return _items; }

        void setItems(std::vector<customRules::Item> value) { _items = std::move(value); }

        /// The typed rules, in order.
        [[nodiscard]] std::vector<const customRules::Rule*> rules() const;

        friend bool operator==(const CustomRules&, const CustomRules&) = default;

    private:
        explicit CustomRules(detail::Blank) {}

        std::int64_t _version = customRules::versions::current;
        std::vector<Comment> _leadingComments;
        std::vector<customRules::Item> _items;

        friend struct detail::DocumentAccess;
    };

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of customRules::valueDiagnostics() and customRules::ExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnoseCustomRules(const CustomRules& rules);

}  // namespace kicad
