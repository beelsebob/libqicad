/// @file
/// Design-rule constraints and their vocabulary.  The conventions of
/// CustomRules.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Drawing.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::customRules {

    /// What a constraint limits.
    enum class ConstraintType {
        // Numeric constraints: (constraint TYPE [(min V)] [(opt V)] [(max V)]).
        AnnularWidth,               ///< `annular_width`: how wide the copper ring about a via's or pad's hole is.
        Clearance,                  ///< `clearance`: the gap between copper of different nets.
        Creepage,                   ///< `creepage`: the distance along the board's surface between copper of different nets.
        ConnectionWidth,            ///< `connection_width`: how wide a neck in a net's copper is.
        CourtyardClearance,         ///< `courtyard_clearance`: the gap between courtyards.
        DifferentialPairGap,        ///< `diff_pair_gap`: the gap between the tracks of a differential pair.
        DifferentialPairUncoupled,  ///< `diff_pair_uncoupled`: how far a differential pair runs uncoupled.
        EdgeClearance,              ///< `edge_clearance`: the gap to the board's edge.
        HoleClearance,              ///< `hole_clearance`: the gap between a hole and copper of another net.
        HoleSize,                   ///< `hole_size`: a hole's diameter.
        HoleToHole,                 ///< `hole_to_hole`: the gap between holes.
        HoleAspectRatio,            ///< `hole_aspect_ratio`: a plated hole's depth over its diameter.
        Length,                     ///< `length`: how long a net is routed.
        NetChainLength,             ///< `net_chain_length`: how long the trunk of a net chain is routed.
        StubLength,                 ///< `stub_length`: how long a branch off a net chain's trunk is.
        MicroviaStackDepth,         ///< `microvia_stack_depth`: how many microvias are stacked.
        PhysicalClearance,          ///< `physical_clearance`: the gap between items on any layer, whatever their nets.
        PhysicalHoleClearance,      ///< `physical_hole_clearance`: the gap between a hole and any item, whatever its net.
        SilkscreenClearance,        ///< `silk_clearance`: the gap between silkscreen and other items.
        SolderMaskExpansion,        ///< `solder_mask_expansion`: how far a solder mask opening reaches past its pad.
        SolderMaskSliver,           ///< `solder_mask_sliver`: how wide the solder mask between openings is.
        SolderPasteAbsoluteMargin,  ///< `solder_paste_abs_margin`: how far solder paste reaches past its pad.
        SolderPasteRelativeMargin,  ///< `solder_paste_rel_margin`: how far solder paste reaches past its pad, as a part of the pad's size.
        TextHeight,                 ///< `text_height`: how high text is.
        LineWidth,                  ///< `line_width`, or `text_thickness`: how thick the strokes of text, graphics and text boxes' borders are.
        ThermalReliefGap,           ///< `thermal_relief_gap`: the gap around a pad connected by thermal reliefs.
        ThermalSpokeWidth,          ///< `thermal_spoke_width`: how wide a thermal relief's spokes are.
        TrackWidth,                 ///< `track_width`: how wide a track is.
        TrackAngle,                 ///< `track_angle`: the angle between connected tracks, in degrees.
        TrackSegmentLength,         ///< `track_segment_length`: how long one track segment is.
        ViaCount,                   ///< `via_count`: how many vias a net has.
        ViaDiameter,                ///< `via_diameter`: a via's diameter.
        Skew,                       ///< Also takes (within_diff_pairs).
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
        bool min = false;  ///< Whether it uses `min`.
        bool opt = false;  ///< Whether it uses `opt`.
        bool max = false;  ///< Whether it uses `max`.

        friend bool operator==(const ValueClauses&, const ValueClauses&) = default;
    };

    /// The value clauses KiCad uses for `type`; none for a type that is not numeric.
    [[nodiscard]] ValueClauses intendedValueClauses(ConstraintType type) noexcept;

    /// How a numeric constraint type's values are evaluated.
    enum class QuantityKind {
        Length,        ///< A length: values need mm, mil or in.
        LengthOrTime,  ///< length, net_chain_length, stub_length, skew: a length, or a time in fs or ps.
        Unitless,      ///< Counts and ratios: values may not use any unit.
        Angle,         ///< track_angle: an angle, in degrees whether or not it says `deg`.
        General,       ///< solder_paste_rel_margin: the general evaluator; a length or a plain number.
    };
    /// How the values of `type` are evaluated.
    [[nodiscard]] QuantityKind quantityKind(ConstraintType type) noexcept;

    /// Which items a constraint type tests, and so which objects its rule's
    /// condition may name.
    enum class Arity {
        Pair,                  ///< Pair-capable: the condition may name B and AB.
        SingleItem,            ///< One item: the condition may name neither B nor AB.
        SingleItemAllowingAB,  ///< length, net_chain_length, skew: AB allowed, B not.
    };
    /// Which items `type` tests.
    [[nodiscard]] Arity arity(ConstraintType type) noexcept;

    /// How a `zone_connection` rule connects a zone to a pad.
    enum class ZoneConnection {
        Solid,           ///< `solid`: solidly.
        ThermalReliefs,  ///< `thermal_reliefs`: by spokes.
        None             ///< `none`: not at all.
    };
    /// The keyword a rule spells it with.
    [[nodiscard]] std::string_view to_string(ZoneConnection value) noexcept;

    /// A kind of item a `disallow` rule may name.
    enum class ItemKind {
        Track,       ///< `track`.
        Via,         ///< All via kinds.
        ThroughVia,  ///< `through_via`.
        BlindVia,    ///< `blind_via`.
        BuriedVia,   ///< `buried_via`.
        MicroVia,    ///< `micro_via`.
        Pad,         ///< `pad`.
        Zone,        ///< `zone`.
        Text,        ///< `text`.
        Graphic,     ///< `graphic`.
        Hole,        ///< `hole`.
        Footprint,   ///< `footprint`.
    };
    /// The keyword a rule spells it with.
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
        ConstraintType type = ConstraintType::Clearance;  ///< What it limits.
        std::optional<std::string> min;                   ///< The least allowed, as an expression.
        std::optional<std::string> opt;                   ///< The value preferred, as an expression.
        std::optional<std::string> max;                   ///< The most allowed, as an expression.
        bool withinDifferentialPairs = false;             ///< `skew`: whether it is the skew within each differential pair.
        std::optional<std::int64_t> resolvedSpokes;       ///< `min_resolved_spokes`: how many spokes a pad must have at least.
        std::optional<ZoneConnection> zoneConnection;     ///< `zone_connection`: how zones connect to pads.
        std::vector<ItemKind> disallow;                   ///< `disallow`: the kinds of item that are not allowed.
        std::optional<std::string> expression;            ///< `assertion`: what must hold.
        std::optional<std::string> layer;                 ///< `return_path`: the layer the return current is on.
        std::optional<std::string> net;                   ///< `return_path`: the net of the zones it flows in, if any will not do.
        /// `line_width` spelled `text_thickness`, as KiCad 10 has it.  Either is one
        /// constraint here; a KiCad 10 that reads it tests text alone.
        bool spelledTextThickness = false;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Constraint&, const Constraint&) = default;
    };

}  // namespace qicad::customRules
