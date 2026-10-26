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
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// Format versions of the custom design-rules file.
    namespace dru_versions {
        /// The version this library writes.  Later versions are read (their clauses
        /// are still validated against the vocabulary below) but not written back
        /// unless the downgrade is explicit.
        inline constexpr std::int64_t current = 2;
    }  // namespace dru_versions

    enum class DrcConstraintType {
        // Numeric constraints: (constraint TYPE [(min V)] [(opt V)] [(max V)]).
        AnnularWidth,
        Clearance,
        Creepage,
        ConnectionWidth,
        CourtyardClearance,
        DiffPairGap,
        DiffPairUncoupled,
        EdgeClearance,
        HoleClearance,
        HoleSize,
        HoleToHole,
        HoleAspectRatio,
        Length,
        NetChainLength,
        StubLength,
        MicroviaStackDepth,
        PhysicalClearance,
        PhysicalHoleClearance,
        SilkClearance,
        SolderMaskExpansion,
        SolderMaskSliver,
        SolderPasteAbsMargin,
        SolderPasteRelMargin,
        TextHeight,
        TextThickness,
        ThermalReliefGap,
        ThermalSpokeWidth,
        TrackWidth,
        TrackAngle,
        TrackSegmentLength,
        ViaCount,
        ViaDiameter,
        Skew,  ///< Also takes (within_diff_pairs).
        // Constraints with their own forms.
        MinResolvedSpokes,  ///< (constraint min_resolved_spokes INTEGER)
        ZoneConnection,     ///< (constraint zone_connection solid|thermal_reliefs|none)
        Disallow,           ///< (constraint disallow ITEM-KIND ...)
        ViaDangling,        ///< (constraint via_dangling)
        BridgedMask,        ///< (constraint bridged_mask)
        Assertion,          ///< (constraint assertion "EXPRESSION")
        ReturnPath,         ///< (constraint return_path (layer L) [(net N)])
    };

    /// The current spelling of a constraint type (e.g. "physical_clearance").
    [[nodiscard]] std::string_view to_string(DrcConstraintType type) noexcept;
    /// The constraint type a spelling names, including the deprecated spellings.
    [[nodiscard]] std::optional<DrcConstraintType> drc_constraint_type(std::string_view spelling) noexcept;

    /// True for the constraint types that take `min`/`opt`/`max` value clauses.
    [[nodiscard]] bool is_numeric(DrcConstraintType type) noexcept;

    /// The value clauses KiCad uses for a numeric constraint type.  Every
    /// numeric type accepts all three syntactically; the others are ineffective.
    struct DrcValueClauses {
        bool min = false;
        bool opt = false;
        bool max = false;

        friend bool operator==(const DrcValueClauses&, const DrcValueClauses&) = default;
    };

    [[nodiscard]] DrcValueClauses intended_value_clauses(DrcConstraintType type) noexcept;

    /// How a numeric constraint type's values are evaluated.
    enum class DrcQuantityKind {
        Length,        ///< A length: values need mm, mil or in.
        LengthOrTime,  ///< length, net_chain_length, stub_length, skew: a length, or a time in fs or ps.
        Unitless,      ///< Counts, ratios and angles in degrees: values may not use any unit.
        General,       ///< solder_paste_rel_margin: the general evaluator; a length or a plain number.
    };
    [[nodiscard]] DrcQuantityKind quantity_kind(DrcConstraintType type) noexcept;

    /// Which items a constraint type tests, and so which objects its rule's
    /// condition may name.
    enum class DrcArity {
        Pair,                  ///< Pair-capable: the condition may name B and AB.
        SingleItem,            ///< One item: the condition may name neither B nor AB.
        SingleItemAllowingAB,  ///< length, net_chain_length, skew: AB allowed, B not.
    };
    [[nodiscard]] DrcArity drc_arity(DrcConstraintType type) noexcept;

    enum class DrcZoneConnection {
        Solid,
        ThermalReliefs,
        None
    };
    [[nodiscard]] std::string_view to_string(DrcZoneConnection value) noexcept;

    enum class DrcItemKind {
        Track,
        Via,  ///< All via kinds.
        ThroughVia,
        BlindVia,
        BuriedVia,
        MicroVia,
        Pad,
        Zone,
        Text,
        Graphic,
        Hole,
        Footprint,
    };
    [[nodiscard]] std::string_view to_string(DrcItemKind value) noexcept;

    /// One `(constraint TYPE ...)` clause.  Members used by type:
    ///   numeric types: min, opt, max (value-expression text, e.g. "0.2mm" or
    ///                  "1.5mm + 2mm"); skew also within_diff_pairs
    ///   MinResolvedSpokes: resolved_spokes      ZoneConnection: zone_connection
    ///   Disallow: disallow (at least one)        Assertion: expression
    ///   ReturnPath: layer (required for writing), net
    ///   ViaDangling, BridgedMask: nothing
    /// Members not used by the type must be empty.  `extra` holds comments
    /// inside the constraint and, for ReturnPath, nested option lists without a
    /// documented meaning (kept for round trips; strict writing refuses them).
    struct DrcConstraint {
        /// Comments on the lines just before the constraint, inside its rule.
        std::vector<sexpr::Comment> leading_comments;
        DrcConstraintType type = DrcConstraintType::Clearance;
        std::optional<std::string> min;
        std::optional<std::string> opt;
        std::optional<std::string> max;
        bool within_diff_pairs = false;
        std::optional<std::int64_t> resolved_spokes;
        std::optional<DrcZoneConnection> zone_connection;
        std::vector<DrcItemKind> disallow;
        std::optional<std::string> expression;
        std::optional<std::string> layer;
        std::optional<std::string> net;
        Extra extra;

        friend bool operator==(const DrcConstraint&, const DrcConstraint&) = default;
    };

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

    // ---------------------------------------------------------------------------
    // Expressions
    // ---------------------------------------------------------------------------

    /// What a valid condition or assertion expression refers to.
    struct DrcExpressionInfo {
        /// The expression names `B` (including `B.Parent`).
        bool refers_to_b = false;
        /// The expression names the pair object `AB`.
        bool refers_to_ab = false;
        /// A string literal contains an unexpanded `${...}` text variable (other
        /// than a `${Class:name}` selector), so its meaning is not yet known.
        bool has_text_variables = false;
        /// Findings KiCad accepts but a strict semantic validator may report,
        /// each starting "column N: ": function calls whose arguments do not
        /// match the documented signature, deprecated function spellings,
        /// comparisons or arithmetic with unlike units.
        std::vector<std::string> warnings;

        friend bool operator==(const DrcExpressionInfo&, const DrcExpressionInfo&) = default;
    };

    /// Check the syntax of a condition or assertion expression (the text of the
    /// quoted string, after the file's escapes are decoded) and its names (`A`,
    /// `B`, `AB`, `L`, `L.Layer`, `A.Parent`, `B.Parent`, registered functions,
    /// units).  Text variables must already be expanded: `$` is only valid
    /// inside a single-quoted string.  A `${Class:name}` selector selects
    /// footprints in an argument of memberOfFootprint or a courtyard function;
    /// in any other string it is literal text.  Function arguments are not checked, as KiCad does not check
    /// them statically; mismatches are listed in `warnings`.  An empty or blank
    /// expression is valid (unconditional).
    [[nodiscard]] Result<DrcExpressionInfo> check_drc_expression(std::string_view expression);

    enum class DrcDimension {
        None,    ///< A plain number.
        Length,  ///< Millimetres (mm, mil, in).
        Time,    ///< Picoseconds (fs, ps).
        Angle,   ///< Degrees (deg).
    };

    /// What a constraint value expression computes.
    struct DrcValueInfo {
        /// The result is numeric.  Strings, comparisons, Booleans, properties,
        /// functions, `null` and text variables are accepted but not numeric.
        bool numeric = false;
        /// The dimension of a numeric result; std::nullopt when it is not one of
        /// the four (e.g. a length squared) or cannot be told (unlike units were
        /// combined).
        std::optional<DrcDimension> dimension;
        /// The value in the dimension's unit; std::nullopt when it cannot be
        /// determined (not numeric, units inferred for a bare number, or the
        /// dimension is unknown).
        std::optional<double> value;
        /// Some number carries a unit; some carries a time unit (fs, ps).
        bool uses_units = false;
        bool uses_time_units = false;
        /// A bare number is added to or subtracted from a quantity with units,
        /// so the evaluator infers its unit (not reliably).
        bool infers_units = false;
        /// Quantities with unlike units are added, subtracted or compared.
        bool mixes_dimensions = false;
        /// The whole expression is one unscaled number such as `0`, `1.5`, `(1)`
        /// or `+1`.  Unary minus adds an operand, so `-1` is not a lone number.
        bool lone_number = false;
        /// As DrcExpressionInfo::has_text_variables.
        bool has_text_variables = false;
        /// As DrcExpressionInfo::warnings.
        std::vector<std::string> warnings;

        friend bool operator==(const DrcValueInfo&, const DrcValueInfo&) = default;
    };

    /// Analyse a value expression such as "0.2mm", "5mil", "1.5mm + 2mm" or
    /// "(1mm + 2mm) * 2": numbers start with a digit and have no exponent; units
    /// are mm, mil, in, deg, fs and ps (lower case).  Fails only on syntax errors
    /// and unknown names.
    [[nodiscard]] Result<DrcValueInfo> analyze_drc_value(std::string_view expression);

    /// Check a value expression for a numeric constraint type as KiCad's reader
    /// does: unitless types refuse every unit, only length, net_chain_length,
    /// stub_length and skew accept time units, and the other types refuse a lone
    /// unscaled number ("missing units").  No final dimension is enforced.
    [[nodiscard]] Result<DrcValueInfo> check_drc_value(DrcConstraintType type, std::string_view expression);

    /// Semantic findings for a value KiCad accepts: a non-numeric result, an
    /// inferred unit, a value without a unit (any general-evaluator type), a
    /// value with the wrong dimension for a length or time constraint, and the
    /// expression's own warnings.
    [[nodiscard]] std::vector<std::string> drc_value_diagnostics(DrcConstraintType type, const DrcValueInfo& info);

    /// Everything a strict semantic validator may report about rules KiCad
    /// loads (an empty vector means none): ineffective value clauses, the
    /// findings of drc_value_diagnostics() and DrcExpressionInfo::warnings, empty
    /// assertions, and rules left unvalidated because they use text variables.
    [[nodiscard]] std::vector<Error> diagnose_custom_rules(const CustomRules& rules);

}  // namespace kicad
