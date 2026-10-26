// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
//
// The file has no root list: a `(version N)` list is followed by zero or
// more `(rule NAME CLAUSE ...)` lists.  The conventions of board.hpp apply:
//  * Rules, their constraints, layer selectors and severities are typed.
//    Condition and assertion expressions, and constraint value expressions,
//    are kept as text: they are validated while reading but not evaluated
//    (see custom_rules::analyze_value() for value expressions).
//  * KiCad expands project text variables before it parses the file.  Given
//    ReadOptions::text_variables, the reader does the same; otherwise a rule
//    that uses one is kept as written, unvalidated (custom_rules::UnexpandedRule).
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
#include "kicad/custom_rules/constraint.hpp"
#include "kicad/custom_rules/expressions.hpp"
#include "kicad/custom_rules/rule.hpp"
#include "kicad/custom_rules/versions.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A whole `.kicad_dru` document.  Rules apply in item order: a later
    /// matching rule replaces the values supplied by an earlier one.
    class CustomRules {
    public:
        /// A document with no rules: `(version 2)`.
        CustomRules() = default;

        /// The declared version (retained; always written as custom_rules::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        /// Comments before the `(version ...)` list.
        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<custom_rules::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<custom_rules::Item>& items() noexcept { return items_; }

        void set_items(std::vector<custom_rules::Item> value) { items_ = std::move(value); }

        /// The typed rules, in order.
        [[nodiscard]] std::vector<const custom_rules::Rule*> rules() const;

        friend bool operator==(const CustomRules&, const CustomRules&) = default;

    private:
        explicit CustomRules(detail::Blank) {}

        std::int64_t version_ = custom_rules::versions::current;
        std::vector<Comment> leading_comments_;
        std::vector<custom_rules::Item> items_;

        friend struct detail::DocumentAccess;
    };

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of custom_rules::value_diagnostics() and custom_rules::ExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnose_custom_rules(const CustomRules& rules);

}  // namespace kicad
