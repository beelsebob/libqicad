// Design-rule constraints and their vocabulary.  The conventions of
// CustomRules.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Drawing.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::customRules {

    enum class ConstraintType {
        // Numeric constraints: (constraint TYPE [(min V)] [(opt V)] [(max V)]).
        AnnularWidth,
        Clearance,
        Creepage,
        ConnectionWidth,
        CourtyardClearance,
        DifferentialPairGap,
        DifferentialPairUncoupled,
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
        SilkscreenClearance,
        SolderMaskExpansion,
        SolderMaskSliver,
        SolderPasteAbsoluteMargin,
        SolderPasteRelativeMargin,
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
    [[nodiscard]] std::string_view to_string(ConstraintType type) noexcept;
    /// The constraint type a spelling names, including the deprecated spellings.
    [[nodiscard]] std::optional<ConstraintType> constraintType(std::string_view spelling) noexcept;

    /// True for the constraint types that take `min`/`opt`/`max` value clauses.
    [[nodiscard]] bool isNumeric(ConstraintType type) noexcept;

    /// The value clauses KiCad uses for a numeric constraint type.  Every
    /// numeric type accepts all three syntactically; the others are ineffective.
    struct ValueClauses {
        bool min = false;
        bool opt = false;
        bool max = false;

        friend bool operator==(const ValueClauses&, const ValueClauses&) = default;
    };

    [[nodiscard]] ValueClauses intendedValueClauses(ConstraintType type) noexcept;

    /// How a numeric constraint type's values are evaluated.
    enum class QuantityKind {
        Length,        ///< A length: values need mm, mil or in.
        LengthOrTime,  ///< length, net_chain_length, stub_length, skew: a length, or a time in fs or ps.
        Unitless,      ///< Counts, ratios and angles in degrees: values may not use any unit.
        General,       ///< solder_paste_rel_margin: the general evaluator; a length or a plain number.
    };
    [[nodiscard]] QuantityKind quantityKind(ConstraintType type) noexcept;

    /// Which items a constraint type tests, and so which objects its rule's
    /// condition may name.
    enum class Arity {
        Pair,                  ///< Pair-capable: the condition may name B and AB.
        SingleItem,            ///< One item: the condition may name neither B nor AB.
        SingleItemAllowingAB,  ///< length, net_chain_length, skew: AB allowed, B not.
    };
    [[nodiscard]] Arity arity(ConstraintType type) noexcept;

    enum class ZoneConnection {
        Solid,
        ThermalReliefs,
        None
    };
    [[nodiscard]] std::string_view to_string(ZoneConnection value) noexcept;

    enum class ItemKind {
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
    [[nodiscard]] std::string_view to_string(ItemKind value) noexcept;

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
    struct Constraint {
        /// Comments on the lines just before the constraint, inside its rule.
        std::vector<Comment> leadingComments;
        ConstraintType type = ConstraintType::Clearance;
        std::optional<std::string> min;
        std::optional<std::string> opt;
        std::optional<std::string> max;
        bool withinDifferentialPairs = false;
        std::optional<std::int64_t> resolvedSpokes;
        std::optional<ZoneConnection> zoneConnection;
        std::vector<ItemKind> disallow;
        std::optional<std::string> expression;
        std::optional<std::string> layer;
        std::optional<std::string> net;
        Extra extra;

        friend bool operator==(const Constraint&, const Constraint&) = default;
    };

}  // namespace qicad::customRules
