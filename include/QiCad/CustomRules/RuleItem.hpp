/// @file
/// Design rules: layer selectors, severities and rules.  The conventions of
/// CustomRules.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/CustomRules/Item.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::customRules {

    /// Which copper layers a rule's layer selector is for.
    enum class LayerKind {
        Outer,  ///< `(layer outer)`: the two outer copper layers.
        Inner,  ///< `(layer inner)`: every internal copper layer.
        Named,  ///< `(layer "NAME")`: one named board layer.
    };

    /// A rule's `(layer ...)` selector.  `name` is used only by Named.  An
    /// unquoted `outer`/`inner` is the keyword; a quoted one is a layer name.
    struct LayerSelector {
        LayerKind kind = LayerKind::Named;  ///< Which layers it is for.
        std::string name;                   ///< The layer's name, for LayerKind::Named.

        friend bool operator==(const LayerSelector&, const LayerSelector&) = default;
    };

    /// How much breaking a rule matters.
    enum class Severity {
        Error,     ///< `error`.
        Warning,   ///< `warning`.
        Ignore,    ///< `ignore`: not reported.
        Exclusion  ///< `exclusion`: reported as excluded.
    };
    /// The keyword a rule spells it with.
    [[nodiscard]] std::string_view to_string(Severity value) noexcept;

    /// `(rule NAME CLAUSE ...)`.  The name is a diagnostic label, not an
    /// identifier (duplicates are allowed).  A missing condition means the rule
    /// is unconditional, a missing layer means all layers and a missing severity
    /// means error.  An empty condition is unconditional and is not written.
    /// When a file repeats `condition`, the last one applies (all are validated)
    /// and only it is kept.
    /// Comments before a constraint belong to that constraint; other comments in
    /// the rule are kept in `extra`.
    struct RuleItem {
        std::string name;                      ///< Its name, which need not be unique.
        std::optional<std::string> condition;  ///< The items it is for, as an expression.
        std::optional<LayerSelector> layer;    ///< The layers it applies on.
        std::optional<Severity> severity;      ///< How much breaking it matters.
        /// At most one constraint of each type.
        std::vector<Constraint> constraints;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const RuleItem&, const RuleItem&) = default;
    };

    /// A rule that uses project text variables (`${NAME}`; the `${Class:name}`
    /// component-class selector does not count).  KiCad expands them before it
    /// parses the rules, so the rule cannot be validated without them: it is kept
    /// exactly as written and written back unchanged.
    struct UnexpandedRuleItem {
        Unrecognized rule;  ///< The rule as it was written.
        /// The variable names, in order of first use.
        std::vector<std::string> variables;

        friend bool operator==(const UnexpandedRuleItem&, const UnexpandedRuleItem&) = default;
    };

}  // namespace qicad::customRules
