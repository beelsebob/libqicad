// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
//
// The file has no root list: a `(version N)` list is followed by zero or
// more `(rule NAME CLAUSE ...)` lists.  The conventions of board.hpp apply:
//  * Rules, their constraints, layer selectors and severities are typed.
//    Condition and assertion expressions, and constraint value expressions,
//    are kept as text: they are validated while reading but not evaluated
//    (see analyze_drc_value() for value expressions).
//  * KiCad expands project text variables before it parses the file.  Given
//    ReadOptions::text_variables, the reader does the same; otherwise a rule
//    that uses one is kept as written, unvalidated (DrcUnexpandedRule).
//  * `CustomRules::items` keeps rules and comments in document order.  Other
//    typed objects keep comments (and, when read leniently, clauses that
//    could not be interpreted) in `extra`, written after the typed members.
//  * Deprecated spellings (`mechanical_clearance`, `mechanical_hole_clearance`,
//    `hole`) are read as their current constraint types; the current
//    spellings are always written.
#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/custom_rules/constraint.hpp"
#include "kicad/custom_rules/expressions.hpp"
#include "kicad/custom_rules/rule.hpp"
#include "kicad/custom_rules/versions.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// A rule, a rule kept unexpanded, or a node kept as it is: a comment, or
    /// (when read leniently) a top-level form or rule that could not be
    /// interpreted.
    using CustomRulesItem = std::variant<DrcRule, DrcUnexpandedRule, sexpr::Node>;

    /// A whole `.kicad_dru` document.  Rules apply in item order: a later
    /// matching rule replaces the values supplied by an earlier one.
    struct CustomRules {
        /// The declared version (retained; always written as dru_versions::current).
        std::int64_t version = dru_versions::current;
        /// Comments before the `(version ...)` list.
        std::vector<sexpr::Comment> leading_comments;
        std::vector<CustomRulesItem> items;

        /// The typed rules, in order.
        [[nodiscard]] std::vector<const DrcRule*> rules() const;

        /// A document with no rules: `(version 2)`.
        [[nodiscard]] static CustomRules make_new();

        friend bool operator==(const CustomRules&, const CustomRules&) = default;
    };

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of drc_value_diagnostics() and DrcExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnose_custom_rules(const CustomRules& rules);

}  // namespace kicad
