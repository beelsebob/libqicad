// Design-rule constraints and their vocabulary.  The conventions of
// custom_rules.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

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

}  // namespace kicad
