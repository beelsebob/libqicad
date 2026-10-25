// Data model of the KiCad custom design-rules file (`*.kicad_dru`).
//
// The file has no root list: a `(version N)` list is followed by zero or
// more `(rule NAME CLAUSE ...)` lists.  The conventions of board.hpp apply:
//  * Rules, their constraints, layer selectors and severities are typed.
//    Condition and assertion expressions, and constraint value expressions,
//    are kept as text: they are validated while reading but not evaluated
//    (see evaluate_drc_value() for value expressions).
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
} // namespace dru_versions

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
    Skew, ///< Also takes (within_diff_pairs).
    // Constraints with their own forms.
    MinResolvedSpokes, ///< (constraint min_resolved_spokes INTEGER)
    ZoneConnection,    ///< (constraint zone_connection solid|thermal_reliefs|none)
    Disallow,          ///< (constraint disallow ITEM-KIND ...)
    ViaDangling,       ///< (constraint via_dangling)
    BridgedMask,       ///< (constraint bridged_mask)
    Assertion,         ///< (constraint assertion "EXPRESSION")
    ReturnPath,        ///< (constraint return_path (layer L) [(net N)])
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

/// The quantity a numeric constraint type measures.
enum class DrcQuantityKind {
    Length,   ///< Lengths: values may use mm, mil or in (or plain numbers).
    Unitless, ///< Counts, ratios and angles in degrees: values carry no unit.
    Other,    ///< Not stated (solder_paste_rel_margin): lengths or plain numbers.
};
[[nodiscard]] DrcQuantityKind quantity_kind(DrcConstraintType type) noexcept;

enum class DrcZoneConnection { Solid, ThermalReliefs, None };
[[nodiscard]] std::string_view to_string(DrcZoneConnection value) noexcept;

enum class DrcItemKind {
    Track,
    Via, ///< All via kinds.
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
    Opt<std::string> min;
    Opt<std::string> opt;
    Opt<std::string> max;
    bool within_diff_pairs = false;
    Opt<std::int64_t> resolved_spokes;
    Opt<DrcZoneConnection> zone_connection;
    std::vector<DrcItemKind> disallow;
    Opt<std::string> expression;
    Opt<std::string> layer;
    Opt<std::string> net;
    Extra extra;

    friend bool operator==(const DrcConstraint&, const DrcConstraint&) = default;
};

enum class DrcLayerKind {
    Outer, ///< `(layer outer)`: the two outer copper layers.
    Inner, ///< `(layer inner)`: every internal copper layer.
    Named, ///< `(layer "NAME")`: one named board layer.
};

/// A rule's `(layer ...)` selector.  `name` is used only by Named.  An
/// unquoted `outer`/`inner` is the keyword; a quoted one is a layer name.
struct DrcLayerSelector {
    DrcLayerKind kind = DrcLayerKind::Named;
    std::string name;

    friend bool operator==(const DrcLayerSelector&, const DrcLayerSelector&) = default;
};

enum class DrcSeverity { Error, Warning, Ignore, Exclusion };
[[nodiscard]] std::string_view to_string(DrcSeverity value) noexcept;

/// `(rule NAME CLAUSE ...)`.  The name is a diagnostic label, not an
/// identifier (duplicates are allowed).  A missing condition means the rule
/// is unconditional, a missing layer means all layers and a missing severity
/// means error.  An empty condition is unconditional and is not written.
/// Comments before a constraint belong to that constraint; other comments in
/// the rule are kept in `extra`.
struct DrcRule {
    std::string name;
    Opt<std::string> condition;
    Opt<DrcLayerSelector> layer;
    Opt<DrcSeverity> severity;
    /// At most one constraint of each type.
    std::vector<DrcConstraint> constraints;
    Extra extra;

    friend bool operator==(const DrcRule&, const DrcRule&) = default;
};

/// A rule, or a node kept as it is: a comment, or (when read leniently) a
/// top-level form or rule that could not be interpreted.
using CustomRulesItem = std::variant<DrcRule, sexpr::Node>;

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
    /// The expression names `B` (or the pair object `AB`), so it can only
    /// be used with constraints that test two items.
    bool refers_to_b = false;
    /// The expression contains an unexpanded `${...}` text variable.
    bool has_text_variables = false;
};

/// Check the syntax of a condition or assertion expression (the text of
/// the quoted string, after the file's escapes are decoded).  An empty or
/// blank expression is valid (and unconditional).
[[nodiscard]] Result<DrcExpressionInfo> check_drc_expression(std::string_view expression);

/// The value of a constraint value expression.
struct DrcQuantity {
    double value = 0.0;
    /// Power of length: 1 for a length (value in millimetres), 0 for a plain
    /// number.
    int length_power = 0;

    friend bool operator==(const DrcQuantity&, const DrcQuantity&) = default;
};

/// Check the syntax and dimensions of a value expression such as "0.2mm",
/// "-1", "5mil" or "1.5mm + 2mm".  An unexpanded text variable makes the
/// value unknown: it is accepted, and its quantity is std::nullopt.
[[nodiscard]] Result<std::optional<DrcQuantity>> evaluate_drc_value(std::string_view expression);

} // namespace kicad
