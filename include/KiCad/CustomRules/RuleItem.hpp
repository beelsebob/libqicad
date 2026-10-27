// Design rules: layer selectors, severities and rules.  The conventions of
// CustomRules.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "KiCad/CustomRules/Constraint.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::customRules {

    enum class LayerKind {
        Outer,  ///< `(layer outer)`: the two outer copper layers.
        Inner,  ///< `(layer inner)`: every internal copper layer.
        Named,  ///< `(layer "NAME")`: one named board layer.
    };

    /// A rule's `(layer ...)` selector.  `name` is used only by Named.  An
    /// unquoted `outer`/`inner` is the keyword; a quoted one is a layer name.
    struct LayerSelector {
        LayerKind kind = LayerKind::Named;
        std::string name;

        friend bool operator==(const LayerSelector&, const LayerSelector&) = default;
    };

    enum class Severity {
        Error,
        Warning,
        Ignore,
        Exclusion
    };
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
        std::string name;
        std::optional<std::string> condition;
        std::optional<LayerSelector> layer;
        std::optional<Severity> severity;
        /// At most one constraint of each type.
        std::vector<Constraint> constraints;
        Extra extra;

        friend bool operator==(const RuleItem&, const RuleItem&) = default;
    };

    /// A rule that uses project text variables (`${NAME}`; the `${Class:name}`
    /// component-class selector does not count).  KiCad expands them before it
    /// parses the rules, so the rule cannot be validated without them: it is kept
    /// exactly as written and written back unchanged.
    struct UnexpandedRuleItem {
        Unrecognized rule;
        /// The variable names, in order of first use.
        std::vector<std::string> variables;

        friend bool operator==(const UnexpandedRuleItem&, const UnexpandedRuleItem&) = default;
    };

    /// A rule, a rule kept unexpanded, or a node kept as it is: a comment, or
    /// (when read leniently) a top-level form or rule that could not be
    /// interpreted.
    using Item = std::variant<RuleItem, UnexpandedRuleItem, Comment, Unrecognized>;

}  // namespace kicad::customRules
