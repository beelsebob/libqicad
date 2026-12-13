// Design rule checking: what to check and to what limits, and what was found.
// Board::checkDesignRules() and the DesignRules job (see Board.hpp) do the
// checking.  Lengths are millimetres.
//
// Checked so far: copper clearance and shorts, which are `clearance`,
// `shorting_items` and `tracks_crossing`; holes, which are `hole_clearance`,
// `physical_hole_clearance`, `hole_to_hole`, `holes_co_located`, `drill_out_of_range`,
// `microvia_drill_out_of_range`, `hole_aspect_ratio`, `annular_width`, `via_diameter`,
// `microvia_stack_depth`, `microvia_stack_not_filled`, `malformed_microvia_stack_span`,
// `microvia_crosses_core`, `through_hole_pad_without_hole`, `padstack` and
// `padstack_invalid`; the board's edge and physical clearance, which are
// `copper_edge_clearance`, `copper_outside_board`, `invalid_outline`, `text_on_edge_cuts`
// and `physical_clearance`; and items one at a time, which are `track_width`,
// `track_segment_length`, `track_angle`, `text_height`, `text_thickness`,
// `items_not_allowed`, `assertion_failure`, `via_dangling` and `connection_width`; how
// copper connects, which are `unconnected_items`, `track_dangling`, `isolated_copper` and
// `starved_thermal`; copper's shape, which is `copper_sliver`; footprints' courtyards, which are `courtyards_overlap`,
// `malformed_courtyard`, `missing_courtyard`, `pth_inside_courtyard` and
// `npth_inside_courtyard`; the silkscreen, which is `silk_overlap`, `silk_over_copper` and
// `silk_edge_clearance`; footprints, text and layers an item at a
// time, which are `footprint`, `footprint_type_mismatch`, `footprint_scaled_with_pads`,
// `mirrored_text_on_front_layer`, `nonmirrored_text_on_back_layer` and `item_on_disabled_layer`;
// the solder mask, which is `solder_mask_bridge`; and routes, net chains and tuning profiles, which are
// `length_out_of_range`, `too_many_vias`, `skew_out_of_range`, `diff_pair_gap_out_of_range`,
// `diff_pair_uncoupled_length_too_long`, `net_chain_stub_length`, `net_chain_return_path` and
// `missing_tuning_profile`.
// The others are listed in Report::skipped.
#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <flat_set>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/Clearances.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project/DesignSettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Project/TuningProfiles.hpp"

namespace qicad {

    class Board;

    namespace detail {
        struct DrcJob;
    }  // namespace detail

    namespace drc {

        /// A check, one for each `rule_severities` identifier of the
        /// specification's table, in its order, and then the checking identifiers
        /// with no key of their own there.  Aliases (`hole_near_hole`,
        /// `solder_mask_sliver`, `tuning_profile_implicit_rules`) parse to the check
        /// they stand for; obsolete identifiers (`zones_intersect`) to none.
        enum class Check {
            UnconnectedItems,
            ShortingItems,
            TracksCrossing,
            ItemsNotAllowed,
            TextOnEdgeCuts,
            Clearance,
            HoleClearance,
            CopperEdgeClearance,
            Creepage,
            CopperOutsideBoard,
            IsolatedCopper,
            CopperSliver,
            StarvedThermal,
            ViaDangling,
            TrackDangling,
            HoleToHole,
            HolesCoLocated,
            TrackWidth,
            TrackAngle,
            TrackSegmentLength,
            AnnularWidth,
            DrillOutOfRange,
            MicroviaDrillOutOfRange,
            ViaDiameter,
            HoleAspectRatio,
            ConnectionWidth,
            Padstack,
            PadstackInvalid,
            ThroughHolePadWithoutHole,
            MalformedMicroviaStackSpan,
            MicroviaStackDepth,
            MicroviaStackNotFilled,
            MicroviaCrossesCore,
            CourtyardsOverlap,
            MalformedCourtyard,
            PthInsideCourtyard,
            NpthInsideCourtyard,
            MissingCourtyard,
            ItemOnDisabledLayer,
            InvalidOutline,
            SilkscreenOverlap,
            SilkscreenOverCopper,
            SilkscreenEdgeClearance,
            TextHeight,
            TextThickness,
            SolderMaskBridge,
            LengthOutOfRange,
            NetChainStubLength,
            NetChainReturnPath,
            NetChainTuningProfiles,
            SkewOutOfRange,
            TooManyVias,
            DifferentialPairGapOutOfRange,
            DifferentialPairUncoupledLengthTooLong,
            MirroredTextOnFrontLayer,
            NonmirroredTextOnBackLayer,
            Footprint,
            FootprintTypeMismatch,
            FootprintScaledWithPads,
            DuplicateFootprints,
            MissingFootprint,
            ExtraFootprint,
            NetConflict,
            FootprintSymbolMismatch,
            FootprintSymbolFieldMismatch,
            FootprintFiltersMismatch,
            TuningProfileTrackGeometries,
            TrackNotCenteredOnVia,
            LibraryFootprintIssues,
            LibraryFootprintMismatch,
            UnresolvedVariable,
            AssertionFailure,
            GenericWarning,
            GenericError,
            MissingTuningProfile,
            TrackOnPostMachinedLayer,
            ViaStitchOverlap,
            // Reported apart, but with no `rule_severities` key: `clearance` and
            // `hole_clearance` set their severities.
            PhysicalClearance,
            PhysicalHoleClearance,
        };

        /// Every check, in the order of Check.
        [[nodiscard]] std::span<const Check> allChecks() noexcept;
        [[nodiscard]] std::string_view to_string(Check check) noexcept;
        [[nodiscard]] std::optional<Check> check(std::string_view identifier) noexcept;
        [[nodiscard]] Severity defaultSeverity(Check check) noexcept;
        /// The constraint types `check` enforces; empty for checks with none.
        [[nodiscard]] std::span<const customRules::ConstraintType> constraintTypes(Check check) noexcept;

        /// *A behaviour of KiCad's checks that this library does not follow unless a RuleSet asks
        /// for it: each a defect in KiCad, kept only so that a report can be made to match one of
        /// its own.
        enum class KiCadQuirk {
            /// Courtyards shrunk by 0.005 mm, their acute corners cut square, before courtyard
            /// overlap and pad holes in courtyards are tested: so two courtyards may overlap by up
            /// to 0.010 mm, and a hole enter one by up to 0.005 mm, unreported.  Curves stay exact,
            /// where KiCad first approximates them.
            CourtyardInset,
        };

        /// Every quirk, in the order of KiCadQuirk.
        [[nodiscard]] std::span<const KiCadQuirk> allKiCadQuirks() noexcept;
        /// Its name, as the tool takes it: `courtyard-inset`.
        [[nodiscard]] std::string_view to_string(KiCadQuirk quirk) noexcept;
        [[nodiscard]] std::optional<KiCadQuirk> kicadQuirk(std::string_view name) noexcept;

        /// A persisted error identifier (`DRCET_CLEARANCE`, ...).  Several checks
        /// share one (clearance and physical_clearance); the compatibility one
        /// (zones_intersect) is here so that it decodes.
        enum class MarkerType {
            UnconnectedItems,
            ShortingItems,
            AllowedItems,
            TextOnEdgeCuts,
            Clearance,
            Creepage,
            TracksCrossing,
            EdgeClearance,
            ZonesIntersect,
            IsolatedCopper,
            StarvedThermal,
            DanglingVia,
            DanglingTrack,
            DrilledHolesTooClose,
            DrilledHolesCoLocated,
            HoleClearance,
            ConnectionWidth,
            TrackWidth,
            TrackAngle,
            TrackSegmentLength,
            AnnularWidth,
            DrillOutOfRange,
            ViaDiameter,
            Padstack,
            PadstackInvalid,
            MicroviaDrillOutOfRange,
            OverlappingFootprints,
            MissingCourtyard,
            MalformedCourtyard,
            PthInCourtyard,
            NpthInCourtyard,
            DisabledLayerItem,
            InvalidOutline,
            MissingFootprint,
            DuplicateFootprint,
            NetConflict,
            ExtraFootprint,
            SchematicParity,
            SchematicFieldsParity,
            FootprintFilters,
            LibraryFootprintIssues,
            LibraryFootprintMismatch,
            UnresolvedVariable,
            AssertionFailure,
            GenericWarning,
            GenericError,
            CopperSliver,
            SilkscreenClearance,
            SilkscreenMaskClearance,
            SilkscreenEdgeClearance,
            SolderMaskBridge,
            TextHeight,
            TextThickness,
            LengthOutOfRange,
            SkewOutOfRange,
            ViaCountOutOfRange,
            DifferentialPairGapOutOfRange,
            DifferentialPairUncoupledLengthTooLong,
            Footprint,
            FootprintTypeMismatch,
            ThroughHolePadWithNoHole,
            MirroredTextOnFrontLayer,
            NonmirroredTextOnBackLayer,
            MissingTuningProfile,
            TuningProfileImplicitRules,
            TrackOnPostMachinedLayer,
            TrackNotCenteredOnVia,
            FootprintScaledWithPads,
            NetChainStubTooLong,
            NetChainReturnPathBreak,
            NetChainTuningProfiles,
            MalformedMicroviaStackSpan,
            MicroviaStackNotFilled,
            MicroviaStackDepth,
            HoleAspectRatio,
            MicroviaCrossesCore,
            CopperOutsideBoard,
        };

        [[nodiscard]] std::string_view to_string(MarkerType type) noexcept;
        [[nodiscard]] std::optional<MarkerType> markerType(std::string_view identifier) noexcept;
        /// The marker type `check` persists as; none for via_stitch_overlap.
        [[nodiscard]] std::optional<MarkerType> markerType(Check check) noexcept;

        /// How far a check's markers can match exclusions KiCad made, per the
        /// specification's compatibility table.
        enum class MarkerCompatibility {
            Stable,       ///< Fixed roles; items and point match.
            StableItems,  ///< Items match; the point may not (collisions, courtyards).
            Unstable,     ///< Neither is reproducible; the deterministic fallback is used.
        };

        /// The name a marker's `layer` has for the canonical board layer `layer`
        /// (`F.Cu` is `BL_F_Cu`); none for any other name, as this is an enumeration
        /// and not a rule for spelling them.
        [[nodiscard]] std::optional<std::string_view> markerLayer(std::string_view layer);
        /// The layer whose markerLayer() is `name`; none if it is no layer's.
        [[nodiscard]] std::optional<std::string_view> layerOfMarker(std::string_view name);

        /// `check`'s compatibility; Unstable for via_stitch_overlap.
        [[nodiscard]] MarkerCompatibility markerCompatibility(Check check) noexcept;

        /// A violation's marker identity, as the check emits it.  For a check with
        /// no stable roles, the specification's fallback: UUIDs ascending after any
        /// fixed roles, the first four kept; an ambiguous point the least (x, y)
        /// candidate, rounded to the nearest nanometre (halves away from zero).
        /// Exclusions read from a project keep their markers verbatim and are only
        /// ever compared, never rebuilt.
        struct Marker {
            MarkerType type{};
            std::int64_t xNanometres = 0;  ///< `position.x_nm`: the exact report point.
            std::int64_t yNanometres = 0;  ///< `position.y_nm`
            /// At most four, in the specification's marker order.  An item with no
            /// UUID is left out.
            std::vector<Uuid> items;
            /// The API's name for the layer (`BL_F_Cu`, not `F.Cu`), for the few
            /// types that persist one (copper_sliver, generic_warning, generic_error,
            /// starved_thermal and a drawing sheet's unresolved_variable); never
            /// unconnected_items's.  Not matched for unconnected_items, so an
            /// exclusion that has one still matches.
            std::optional<std::string> layer;

            friend auto operator<=>(const Marker&, const Marker&) = default;
        };

        /// One `drc_exclusions` entry.
        struct Exclusion {
            Marker marker;
            std::optional<std::string> comment;  ///< Not part of matching.

            friend bool operator==(const Exclusion&, const Exclusion&) = default;
        };

        /// Whether `exclusion` matches `marker`: equal markers, the layer aside
        /// for DRCET_UNCONNECTED_ITEMS.
        [[nodiscard]] bool matches(const Exclusion& exclusion, const Marker& marker) noexcept;

        /// Decode and encode `drc_exclusions` entries: objects, and the legacy forms,
        /// a `CHECKING-ID|X-NM|Y-NM|ITEM-UUID|AUXILIARY-UUID[|LAYER]` string, its layer
        /// a canonical board layer's name, or an array of that string and an optional
        /// comment.  An entry that is neither, or an object whose layer is no name of
        /// the specification's `BoardLayer` vocabulary, decodes to none, and should be
        /// left in the project as it is.
        [[nodiscard]] std::optional<Exclusion> decodeExclusion(const Json& entry);
        [[nodiscard]] Json encode(const Exclusion& exclusion);

        /// The limits that apply where no custom rule does: the fallback column of
        /// the specification's resolution table, taken from the project.
        struct Fallbacks {
            /// The net classes, and which nets are in them.
            project::NetSettings netSettings;
            /// `rules.min_*` and friends.
            project::DesignRules projectLimits;
            /// `defaults.zones.min_clearance`.
            std::optional<double> zoneClearance;
            /// `tuning_profiles`: the propagation delays a length in time is measured by, and a
            /// layer's gap for a differential pair.
            std::optional<project::TuningProfiles> tuningProfiles;

            friend bool operator==(const Fallbacks&, const Fallbacks&) = default;
        };

        /// What to check and to what limits.  A copy holds everything it needs, so
        /// it can be handed to another thread.
        struct RuleSet {
            /// The checks to run and the severity each reports at.  A check not
            /// listed is not run; one at Ignore is, its violations marked so.
            std::map<Check, Severity> checks;
            /// Custom rules, applied in order as the rules file specifies.
            std::optional<CustomRules> customRules;
            Fallbacks fallbacks;
            /// Decoded `drc_exclusions` entries; matching violations are marked.
            std::vector<Exclusion> exclusions;
            /// What could not be taken from the files, such as an exclusion that
            /// does not decode; every report under these rules repeats them.
            std::vector<Error> warnings;
            /// How far inside its stated distance a positive clearance is tested, in
            /// millimetres: a setting of the checker, which no file holds.  The default
            /// is KiCad's own, so fills it stored pass as they do there.
            double clearanceEpsilon = 0.0005;
            /// How far short of opposite two stretches of a hole's boundary in a zone's fill may
            /// run, in degrees, and still count as facing each other across a gap: likewise a
            /// setting of the checker, its default KiCad's own.
            double sliverAngleTolerance = 20.0;
            /// *KiCad's defects to reproduce, so as to match its reports; none by default.
            std::set<KiCadQuirk> kicadQuirks;

            friend bool operator==(const RuleSet&, const RuleSet&) = default;
        };

        /// The part of an item a violation concerns, where that is finer than the
        /// item.
        struct WholeItem {
            friend auto operator<=>(const WholeItem&, const WholeItem&) = default;
        };

        /// One part of a zone's fill, as the report measured it (see
        /// Report::measured): an index into its `filled_polygon`s (the part a
        /// clearance or short was measured on).
        struct FillPart {
            std::size_t filledPolygon = 0;

            friend auto operator<=>(const FillPart&, const FillPart&) = default;
        };

        /// One end of a track or arc (a dangling end).
        struct TrackEnd {
            bool end = false;

            friend auto operator<=>(const TrackEnd&, const TrackEnd&) = default;
        };

        /// One primitive of a custom pad, an index into its `primitives`.
        struct PadPrimitive {
            std::size_t primitive = 0;

            friend auto operator<=>(const PadPrimitive&, const PadPrimitive&) = default;
        };

        /// A pad's or via's hole, rather than its copper.
        struct Hole {
            friend auto operator<=>(const Hole&, const Hole&) = default;
        };

        /// One vertex or segment of an outline (Edge.Cuts, courtyard, zone).
        struct OutlineSegment {
            std::size_t index = 0;

            friend auto operator<=>(const OutlineSegment&, const OutlineSegment&) = default;
        };

        using ItemPart = std::variant<WholeItem, FillPart, TrackEnd, PadPrimitive, Hole, OutlineSegment>;

        struct ViolationItem {
            board::ItemReference reference;  ///< On the board the report was made from.
            Uuid uuid;                       ///< Identity across edits; empty for an item with none.
            ItemPart part;
            std::string net;  ///< Its net's name, as the board holds it; empty for an item with none.
            /// What text, a text box, a field or a table's cell showed as it was checked, its
            /// text variables expanded; empty for any other item.
            std::string text{};

            friend auto operator<=>(const ViolationItem&, const ViolationItem&) = default;
        };

        /// Where a violation is.  A pair violation usually has one per item (the
        /// nearest points of two holes, each on its hole); an item-less one (a gap
        /// in an outline, an overlap) has one with no item.
        struct Location {
            /// Index into the violation's `items` this location is on, if any.
            std::optional<std::size_t> item;
            Point2d point;
            /// The layer; for `via_diameter` or `annular_width`, the record of a padstack,
            /// which may be the pseudo-layer `Inner`, no marker keeping that, and none for a
            /// padstack's one record for all layers.
            std::optional<std::string> layer;
            /// The offending area, for highlighting: the overlap, the uncovered
            /// courtyard.
            std::optional<geo::BRep2d> region;

            friend bool operator==(const Location&, const Location&) = default;
        };

        /// What set a requirement.  Generalises board::ClearanceSource.
        struct RequirementSource {
            enum class Kind {
                Rule,
                NetClass,
                Pad,
                Footprint,
                Zone,
                Project,
                BuiltIn,
                NetTie,
            };

            Kind kind = Kind::BuiltIn;
            std::string name;  ///< The rule's or net class's name; empty otherwise.

            friend auto operator<=>(const RequirementSource&, const RequirementSource&) = default;
        };

        /// The specification's result-value units.
        enum class Unit {
            Millimetres,
            Picoseconds,
            Degrees,
            Count,
            Ratio,
        };

        /// A measured value and the bound it broke.  Checks with no scalar
        /// measurement have none, rather than a made-up zero.
        struct Measurement {
            double measured = 0.0;
            double required = 0.0;  ///< The bound that failed, not the optimum.
            bool maximum = false;   ///< Whether `required` is a max rather than a min.
            Unit unit = Unit::Millimetres;
            RequirementSource source;
            /// The rule selected for the item, where it is not what set `required`: the implicit
            /// net-class rule of a sizing check (track width, via diameter and drill, microvia
            /// diameter and drill, a differential pair's gap), which carries the board's minimum
            /// beside the class's preferred size, named for the class that supplied that size.
            std::optional<RequirementSource> rule{};

            friend auto operator<=>(const Measurement&, const Measurement&) = default;
        };

        /// Facts a few checks need beyond items, locations and a measurement.
        struct NoDetail {
            friend bool operator==(const NoDetail&, const NoDetail&) = default;
        };

        /// items_not_allowed
        struct DisallowedKind {
            customRules::ItemKind kind{};

            friend bool operator==(const DisallowedKind&, const DisallowedKind&) = default;
        };

        /// assertion_failure
        struct FailedAssertion {
            std::string expression;

            friend bool operator==(const FailedAssertion&, const FailedAssertion&) = default;
        };

        /// unresolved_variable
        struct UnresolvedVariable {
            std::string name;

            friend bool operator==(const UnresolvedVariable&, const UnresolvedVariable&) = default;
        };

        /// shorting_items: the nets of the two items, in the order of their
        /// marker; net_conflict: the net the schematic gives, and the board's.
        struct NetMismatch {
            std::string expected;
            std::string actual;

            friend bool operator==(const NetMismatch&, const NetMismatch&) = default;
        };

        /// What is wrong with how a pad is made, each its own violation of its check.
        enum class PadCondition {
            // padstack_invalid
            NonPositiveLand,
            DrillTooSmall,
            DrillOnSurfacePad,
            NegativeRatio,
            ExcessiveChamfer,
            TrapezoidDeltaTooLarge,
            CustomPadNotOnePolygon,
            // padstack
            NoOuterCopper,
            DrillLeavesNoCopper,
            NonPlatedDrillOffLand,
            NegativeClearance,
            MaskMarginTooNegative,
            NoPasteLeft,
            ExcessiveRadius,
            SmdOnBothSides,
            SmdWithWrongSideLayers,
            SmdOnlyOnInnerLayers,
            ConnectorWithPaste,
            PropertyDoesNotFit,
        };

        [[nodiscard]] std::string_view to_string(PadCondition condition) noexcept;

        /// padstack and padstack_invalid
        struct PadProblem {
            PadCondition condition{};

            friend bool operator==(const PadProblem&, const PadProblem&) = default;
        };

        /// footprint: a pad number one of a footprint's net-tie groups names, of no pad it has, or
        /// for the second time.
        struct NetTieFault {
            std::size_t group = 0;  ///< Its position among `net_tie_pad_groups`.
            std::string number;
            bool repeated = false;  ///< Named again, rather than of no pad.

            friend auto operator<=>(const NetTieFault&, const NetTieFault&) = default;
        };

        /// What is wrong with a net tie, as a person reads it: `group 1 names pad 3, which the
        /// footprint has none of`, or `group 1 names pad 2 twice`, the groups counted from 1.
        [[nodiscard]] std::string describe(const NetTieFault& fault);

        /// What is wrong with an outline, the board's or a courtyard's.
        enum class OutlineCondition {
            Missing,       ///< Nothing to make one of.
            Open,          ///< A run of shapes that does not close.
            SelfCrossing,  ///< A loop that crosses or runs back over itself, enclosing no one region.
            Crossing,      ///< Two loops that cross, or one twice over.
        };

        /// `not a closed shape`, and the like.
        [[nodiscard]] std::string_view to_string(OutlineCondition condition) noexcept;

        /// invalid_outline and malformed_courtyard
        struct OutlineProblem {
            OutlineCondition condition{};

            friend bool operator==(const OutlineProblem&, const OutlineProblem&) = default;
        };

        /// missing_tuning_profile: a net class naming a tuning profile the project has not got.
        struct MissingProfile {
            std::string netClass;
            std::string profile;

            friend bool operator==(const MissingProfile&, const MissingProfile&) = default;
        };

        /// A piece of the centre line of a track or routed arc, as a TrackStretch passes along it.
        struct TrackPiece {
            std::size_t item = 0;  ///< Index into the violation's `items`.
            /// In board coordinates, exact, running the way the stretch does.
            geo::BRep2d::Edge centreLine;
            double halfWidth = 0.0;  ///< Of the track's copper.

            [[nodiscard]] double length() const;

            friend bool operator==(const TrackPiece&, const TrackPiece&) = default;
        };

        /// A continuous stretch of a run of track: tracks and routed arcs of one net on one layer
        /// joined end to end, two at a joint, with no via or pad on it.  Its pieces join end to end.
        struct TrackStretch {
            std::vector<TrackPiece> pieces;

            [[nodiscard]] Point2d start() const;
            [[nodiscard]] Point2d end() const;
            [[nodiscard]] double length() const;
            /// The point on its centre line `along` from its start, held to the stretch.
            [[nodiscard]] Point2d pointAt(double along) const;
            /// The piece `along` from its start, held to the stretch.
            [[nodiscard]] const TrackPiece& pieceAt(double along) const;

            friend bool operator==(const TrackStretch&, const TrackStretch&) = default;
        };

        /// *clearance along runs of track, this library's own way of reporting it.  KiCad reports
        /// one clearance per pair of items it happens to test, so a curve drawn as many short
        /// tracks gives many results, or few chosen by the order it finds them in.  This library
        /// reports one violation for each continuous stretch along which a run of track is too
        /// close to another run, or to one pad, via, graphic or fill; its measurement and the
        /// violation's `principal` items are those of its closest approach.  *A differential pair's
        /// gap between two parallel tracks has it too: what of each runs together, all of it equally
        /// near the other, its locations their middles.
        struct ClearanceStretches {
            /// For each side of the violation, in the order of its `principal` items: where that
            /// side's run is too close to the other side, in order along the run; none for a side
            /// that is not track.  One, but where the other side's stretch is continuous and this
            /// one is not, as when a track bends away from a pad and back again.
            std::array<std::vector<TrackStretch>, 2> stretches;
            /// For a side that is not track, its copper as it was measured, near the other side's
            /// stretches.
            std::array<std::optional<geo::BRep2d>, 2> copper;

            /// The clearance between side `side`'s copper at `along` from the start of its stretch
            /// `stretch` and the other side's copper: from the edge of the track there, across its
            /// width at that point of its centre line.  Exact for lines and circular arcs.
            [[nodiscard]] double clearanceAt(std::size_t side, double along, std::size_t stretch = 0) const;

            friend bool operator==(const ClearanceStretches&, const ClearanceStretches&) = default;
        };

        using Detail = std::variant<NoDetail, DisallowedKind, FailedAssertion, UnresolvedVariable, NetMismatch, PadProblem, NetTieFault, OutlineProblem, MissingProfile,
                                    ClearanceStretches>;

        struct Violation {
            Check check{};
            Severity severity = Severity::Error;
            /// Every item implicated, in the order most useful to read (route order
            /// for a length violation, source then target for unconnected items).
            /// Not the exclusion identity: that is `marker`, whose items may be fewer
            /// and differently ordered.  None for what is of the board as a whole, as
            /// `invalid_outline` is of a board with no outline to speak of.
            std::vector<ViolationItem> items;
            /// The items to name when telling of it briefly, by index into `items`; empty for
            /// all of them.  *For a clearance along runs of track (ClearanceStretches), the two
            /// at its closest approach, of every track along its stretches.
            std::vector<std::size_t> principal;
            /// At least one, but for what is of the project and not the board, as missing_tuning_profile
            /// is, which has none.
            std::vector<Location> locations;
            /// Its persisted identity; none for via_stitch_overlap, which cannot be
            /// excluded.
            std::optional<Marker> marker;
            /// The `drc_exclusions` entry that matched it, comment and all, or for a
            /// custom rule of `(severity exclusion)` one with no comment.
            std::optional<Exclusion> exclusion;
            std::optional<Measurement> measurement;
            /// What set the bound broken, for a violation with no measurement to say so: the
            /// custom rule that disallows an item, the minimum thickness a face of outlines falls
            /// short of, the clearance of nothing that silk or a courtyard reaches.  None with a
            /// measurement, and where no rule or setting does: a short, a dangling track.
            std::optional<RequirementSource> source;
            Detail detail;

            friend bool operator==(const Violation&, const Violation&) = default;
        };

        /// An exclusion for `violation`; none when it has no marker.
        [[nodiscard]] std::optional<Exclusion> exclusion(const Violation& violation, std::optional<std::string> comment = {});

        /// Orders violations by identity: check, marker, items, then locations' points and
        /// layers, then for a pad's or a net tie's, what is wrong with it, an assertion's expression, and a
        /// missing tuning profile's net class and name.  Regions and measurements do not
        /// take part, so two reports of one root cause are one entry.
        struct ViolationOrder {
            [[nodiscard]] bool operator()(const Violation& a, const Violation& b) const noexcept;
        };

        /// Why a check was not run.
        enum class Unavailability {
            NeedsSchematic,
            NeedsLibraries,
            NeedsStackup,
            NeedsGeneratedData,
            NotImplemented,
        };

        struct SkippedCheck {
            Check check{};
            Unavailability reason{};

            friend auto operator<=>(const SkippedCheck&, const SkippedCheck&) = default;
        };

        /// Which fills a report measured.  The specification requires a run that
        /// refills first to be labelled as different from one measuring the fills
        /// stored in the board, which is what KiCad's own check does.
        enum class MeasuredFills {
            Latest,         ///< A request: the board's latest fills, stale or not.
            Authoritative,  ///< The DesignRules job: the ZoneFill job's, made for this board.
        };

        struct Report {
            MeasuredFills measured = MeasuredFills::Latest;
            std::flat_set<Violation, ViolationOrder> violations;
            std::flat_set<SkippedCheck> skipped;
            /// Rules that could not be taken into account, items that could not be
            /// measured, and the like.
            std::vector<Error> warnings;
            /// For Board::isCurrent().
            std::shared_ptr<const qicad::detail::DrcJob> job;
        };

        /// Violations of one check between the same nets, whatever their severities,
        /// which one change may well clear together: a track run too close to two pads, or
        /// two runs of track too close in several places.
        struct ViolationGroup {
            Check check{};
            /// The nets of the violations' items, by name as the board holds them, each
            /// once, in order; "" among them for an item with none, other than the board's
            /// edge beside an item with one.  None for what is wrong with the edge itself,
            /// text, footprints, courtyards, the silkscreen or layers.
            std::vector<std::string> nets;
            /// In the report's order.
            std::vector<Violation> violations;
        };

        /// `report`'s violations, each in one group, by check and then nets.
        [[nodiscard]] std::vector<ViolationGroup> groupViolations(const Report& report);

        /// How many violations of a report are of each kind, each counted once.
        struct Totals {
            std::size_t errors = 0;    ///< At error severity and not excluded: what should fail a board.
            std::size_t warnings = 0;  ///< At warning severity and not excluded.
            std::size_t ignored = 0;   ///< At ignore severity and not excluded.
            std::size_t excluded = 0;  ///< Excluded, whatever their severity.

            friend bool operator==(const Totals&, const Totals&) = default;
        };

        [[nodiscard]] Totals totals(const Report& report) noexcept;

        [[nodiscard]] std::string_view to_string(Unavailability reason) noexcept;

        /// How far a check has got.  `checked` and `total` count rule/item
        /// combinations: one check applied to one item, or to one candidate pair.
        /// `total` is known once candidate pairs have been found and does not change
        /// after; until then it is 0.
        struct Progress {
            std::size_t checked = 0;
            std::size_t total = 0;
            /// The violations and skipped checks found so far.  Valid only during
            /// the call; copy what is needed.
            const Report& report;
        };

        /// Called on the checking thread, now and then, while checking.
        using ProgressCallback = std::function<void(const Progress&)>;
        /// Called once, on the checking thread, with the report or an error.
        using Completion = std::function<void(Result<Report>)>;

        /// English text for a violation, naming items as `board` names them
        /// (references, net names, layers).  For people; not stable.
        [[nodiscard]] std::string describe(const Violation& violation, const Board& board);

        /// English text for a group, such as `Clearance violations in /USB/{D+, D-}`, its
        /// nets as describeNets() gives them.  For people; not stable.
        [[nodiscard]] std::string describe(const ViolationGroup& group);

        /// What a group's violations are called, such as `Clearance violations`, or
        /// `Clearance violation` for one.
        [[nodiscard]] std::string groupTitle(const ViolationGroup& group);

        /// Nets as a person best reads them together: each one's name with `{slash}` and
        /// the like as the characters they stand for, less the path they all share up to
        /// a slash, if they share more than the first.  A slash inside brackets, as in
        /// `~{PSU/En}`, is part of a name and not of a path, here and in netLeaves().
        struct ShortenedNets {
            std::string shared;              ///< Empty if they share nothing to take out.
            std::vector<std::string> names;  ///< What is left of each, in order; empty for "".
        };

        [[nodiscard]] ShortenedNets shortenNets(std::span<const std::string> nets);

        /// Nets as text, shortened: `/USB/{D+, D-}` for what they share and the rest,
        /// `A, B and C` where they share nothing.  `decorate` is given each net as the
        /// board holds it, and what is left of its name, and says how to show that; by
        /// default, in double quotes if it has a space, to be read as one word.  A net ""
        /// is always `(no net)`.
        [[nodiscard]] std::string describeNets(std::span<const std::string> nets,
                                               const std::function<std::string(const std::string& net, const std::string& name)>& decorate = {});

        /// What to call each of `nets` once they have been seen in full: the last
        /// component of a hierarchical name, one starting with a slash, with `{slash}` and
        /// the like as the characters they stand for, or as much more of its path as tells
        /// it from another that would read the same.  In order; empty for "".
        [[nodiscard]] std::vector<std::string> netLeaves(std::span<const std::string> nets);

        /// An item as a person knows it, without its net: `track`, `pad 1 of U7`,
        /// `via hole`, `hole of pad 1 of U7`, `end of track`.  Text, a text box, a field or a
        /// table's cell says what it shows (`item.text`), up to the end of its first line and
        /// twenty characters: `text "I^{2}C SDA"`, `field Value "10k" of U7`, or
        /// `text "Blah blah blah blah..."` where that leaves some out.
        [[nodiscard]] std::string itemName(const ViolationItem& item, const Board& board);

        /// The layers of `violation`'s locations, each once, in order, by their canonical
        /// names.  layerName() says what to show for each.
        [[nodiscard]] std::vector<std::string> layersOf(const Violation& violation);

        /// A layer as a person knows it: the display name in `board`'s layer table, such
        /// as `F.Silkscreen` for `F.SilkS`, else `layer` as it is, as for `Inner`.
        [[nodiscard]] std::string layerName(const std::string& layer, const Board& board);

        /// A measurement as a person best compares its figures.
        struct MeasurementText {
            /// Such as `0.145mm` and `0.15mm`, or `5.33` and `5` for a ratio or a count: to
            /// two places, or as many more as tell them apart, to a millionth, without
            /// the zeros after them.
            std::string measured;
            std::string required;
            /// What set the requirement, such as `net class Default` or `rule "wide"`.
            std::string source;
        };

        [[nodiscard]] MeasurementText measurementText(const Measurement& measurement);

        /// `report`, made from `board`, as JSON for programs:
        ///
        ///     {"fills": "latest" | "authoritative",
        ///      "totals": {"errors": N, "warnings": N, "ignored": N, "excluded": N},
        ///      "violations": [{"check": IDENTIFIER, "severity": "error" | "warning" | "ignore",
        ///                      "description": TEXT (for people; not stable),
        ///                      "items": [{"item": N, "child": N?, "cell": N?, "name": TEXT, "net": NET?, "text": TEXT?, "uuid": UUID?, "fill_part": N?,
        ///                                 "track_end": "start" | "end"?, "hole": true?}],
        ///                      "locations": [{"item": N?, "x": MM, "y": MM, "layer": NAME?,
        ///                                     "region": {"area": MM2, "min": [X, Y], "max": [X, Y]}?}],
        ///                      "measurement": {"measured": V, "required": V, "maximum": BOOL, "unit": UNIT,
        ///                                      "source": {"kind": KIND, "name": NAME?}}?,
        ///                      "source": {"kind": KIND, "name": NAME?}?,
        ///                      "marker": the marker of a `drc_exclusions` entry?,
        ///                      "exclusion": the `drc_exclusions` entry that excluded it?,
        ///                      "nets": [NET, NET]?, "disallowed": KIND?, "assertion": TEXT?, "variable": NAME?, "condition": CONDITION?,
        ///                      "net_tie": {"group": N, "pad": NUMBER, "repeated": BOOL}?, "outline": CONDITION?,
        ///                      "net_class": NAME?, "tuning_profile": NAME?}],
        ///      "groups": [{"check": IDENTIFIER, "nets": [NET], "description": TEXT, "violations": [INDEX]}],
        ///      "skipped": [{"check": IDENTIFIER, "reason": REASON}],
        ///      "warnings": [TEXT]}
        ///
        /// A member marked ? is left out where it has no value.  A violation's `marker`,
        /// with a `comment` if wanted, is what to add to a project to exclude it.  A
        /// group's `violations` are positions in `violations` (see groupViolations()),
        /// and its `nets` the names as the board holds them.  A location's `layer` is
        /// the canonical name, where a `description` has what layerName() gives.
        [[nodiscard]] Json encode(const Report& report, const Board& board);

        /// What reportFile() needs besides a report and its board.
        struct ReportFileOptions {
            /// What the header calls the board: its file's name, `Keyboard Hub.kicad_pcb`.
            std::string boardName;
            /// When the report was made, as the header gives it: `2026-11-04T02:58:57`.
            std::string created;
            /// The rules' checks and their severities (RuleSet::checks), whose checks at
            /// ignore severity it lists, in the order KiCad's own reports list them so far as
            /// one has shown it.
            std::map<Check, Severity> checks;
            /// Whether to list violations at ignore severity and excluded ones too.
            bool all = false;
        };

        /// `report`, made from `board`, as a report file in the form KiCad writes one:
        ///
        ///     ** Drc report for BOARD **
        ///     ** Created on CREATED **
        ///     ** Report includes: Errors, Warnings **
        ///
        ///     ** Found 2 DRC violations **
        ///     [clearance]: Clearance violation (netclass 'Default' clearance 0.2000 mm; actual 0.1000 mm)
        ///         Rule: netclass 'Default'; error
        ///         @(10.0000 mm, 20.0000 mm): Track [GND] on F.Cu, length 5.0000 mm
        ///         @(10.0000 mm, 20.3000 mm): Pad 1 [VCC] of R1 on F.Cu
        ///     [track_dangling]: Track has unconnected end
        ///         Local override; warning
        ///         @(40.0000 mm, 10.0000 mm): Track [GND] on F.Cu, length 5.0000 mm
        ///
        ///     ** Found 1 unconnected pads **
        ///     [unconnected_items]: Missing connection between items
        ///         Local override; error
        ///         @(60.0000 mm, 10.0000 mm): Pad 1 [GND] of R2 on F.Cu
        ///         @(70.0000 mm, 10.0000 mm): Pad 2 [GND] of R3 on F.Cu
        ///
        ///     ** Found 0 Footprint errors **
        ///
        ///     ** Ignored checks **
        ///         - Footprint doesn't match symbol's footprint filters
        ///
        ///     ** End of Report **
        ///
        /// Each violation is its check's identifier, what violations of it are called and what
        /// sets this one apart (its figures, the nets it shorts, why an outline is malformed); the
        /// rule broken, or `Local override` where none is, and its severity; then each of its
        /// items where the board has it and as the report describes it.  Errors come first, then
        /// warnings, and with `all`, those at ignore severity and the excluded ones, `excluded`
        /// and its comment in place of a severity.  Missing connections are listed apart, as
        /// unconnected pads, in the same order, and are not among the DRC violations counted.  Footprints at odds with the schematic are listed apart, as footprint
        /// errors, in that order too.  Violations of one severity go by check, in the order
        /// one of KiCad's reports showed and then by identifier, dangling tracks and vias together, then by where their items are in the file, as near as new
        /// results come to the order KiCad's checks find them in, which its reports keep.  For
        /// people and for programs that read KiCad's reports; the wording of what KiCad's own
        /// reports show none of is this library's.
        [[nodiscard]] std::string reportFile(const Report& report, const Board& board, const ReportFileOptions& options);

    }  // namespace drc

}  // namespace qicad
