// Design rules: layer selectors, severities and rules.  The conventions of
// custom_rules.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/custom_rules/constraint.hpp"
#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    enum class DrcLayerKind {
        Outer,  ///< `(layer outer)`: the two outer copper layers.
        Inner,  ///< `(layer inner)`: every internal copper layer.
        Named,  ///< `(layer "NAME")`: one named board layer.
    };

    /// A rule's `(layer ...)` selector.  `name` is used only by Named.  An
    /// unquoted `outer`/`inner` is the keyword; a quoted one is a layer name.
    struct DrcLayerSelector {
        DrcLayerKind kind = DrcLayerKind::Named;
        std::string name;

        friend bool operator==(const DrcLayerSelector&, const DrcLayerSelector&) = default;
    };

    enum class DrcSeverity {
        Error,
        Warning,
        Ignore,
        Exclusion
    };
    [[nodiscard]] std::string_view to_string(DrcSeverity value) noexcept;

    /// `(rule NAME CLAUSE ...)`.  The name is a diagnostic label, not an
    /// identifier (duplicates are allowed).  A missing condition means the rule
    /// is unconditional, a missing layer means all layers and a missing severity
    /// means error.  An empty condition is unconditional and is not written.
    /// When a file repeats `condition`, the last one applies (all are validated)
    /// and only it is kept.
    /// Comments before a constraint belong to that constraint; other comments in
    /// the rule are kept in `extra`.
    struct DrcRule {
        std::string name;
        std::optional<std::string> condition;
        std::optional<DrcLayerSelector> layer;
        std::optional<DrcSeverity> severity;
        /// At most one constraint of each type.
        std::vector<DrcConstraint> constraints;
        Extra extra;

        friend bool operator==(const DrcRule&, const DrcRule&) = default;
    };

    /// A rule that uses project text variables (`${NAME}`; the `${Class:name}`
    /// component-class selector does not count).  KiCad expands them before it
    /// parses the rules, so the rule cannot be validated without them: it is kept
    /// exactly as written and written back unchanged.
    struct DrcUnexpandedRule {
        sexpr::List rule;
        /// The variable names, in order of first use.
        std::vector<std::string> variables;

        friend bool operator==(const DrcUnexpandedRule&, const DrcUnexpandedRule&) = default;
    };

}  // namespace kicad
