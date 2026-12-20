/// @file
/// The tables of the design rule checks, exclusions, and what a violation says.
#include "QiCad/DesignRules.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using drc::MarkerCompatibility;
        using drc::MarkerType;

        template <ConstraintType... types>
        inline constexpr std::array<ConstraintType, sizeof...(types)> constraints{types...};

        /// One row of the specification's severity and marker tables.
        struct CheckRow {
            Check check;
            std::string_view identifier;
            Severity severity;
            std::optional<MarkerType> marker;
            MarkerCompatibility compatibility;
            std::span<const ConstraintType> enforces;
        };

        /// The compatibility of a check the specification's table leaves out is that
        /// of the unary checks it describes: an item's location, so Stable.
        constexpr auto stable = MarkerCompatibility::Stable;
        constexpr auto stableItems = MarkerCompatibility::StableItems;
        constexpr auto unstable = MarkerCompatibility::Unstable;

        constexpr std::array checkRows = std::to_array<CheckRow>({
            {Check::UnconnectedItems, "unconnected_items", Severity::Error, MarkerType::UnconnectedItems, unstable, {}},
            {Check::ShortingItems, "shorting_items", Severity::Error, MarkerType::ShortingItems, unstable, {}},
            {Check::TracksCrossing, "tracks_crossing", Severity::Error, MarkerType::TracksCrossing, stableItems, {}},
            {Check::ItemsNotAllowed, "items_not_allowed", Severity::Error, MarkerType::AllowedItems, stableItems, constraints<ConstraintType::Disallow>},
            {Check::TextOnEdgeCuts, "text_on_edge_cuts", Severity::Error, MarkerType::TextOnEdgeCuts, stable, {}},
            {Check::Clearance, "clearance", Severity::Error, MarkerType::Clearance, stableItems, constraints<ConstraintType::Clearance>},
            {Check::HoleClearance, "hole_clearance", Severity::Error, MarkerType::HoleClearance, stableItems, constraints<ConstraintType::HoleClearance>},
            {Check::CopperEdgeClearance, "copper_edge_clearance", Severity::Error, MarkerType::EdgeClearance, unstable,
             constraints<ConstraintType::EdgeClearance>},
            {Check::Creepage, "creepage", Severity::Error, MarkerType::Creepage, unstable, constraints<ConstraintType::Creepage>},
            {Check::CopperOutsideBoard, "copper_outside_board", Severity::Warning, MarkerType::CopperOutsideBoard, stable, {}},
            {Check::IsolatedCopper, "isolated_copper", Severity::Warning, MarkerType::IsolatedCopper, stable, {}},
            {Check::CopperSliver, "copper_sliver", Severity::Warning, MarkerType::CopperSliver, stable, {}},
            {Check::StarvedThermal, "starved_thermal", Severity::Error, MarkerType::StarvedThermal, stable, constraints<ConstraintType::MinResolvedSpokes>},
            {Check::ViaDangling, "via_dangling", Severity::Warning, MarkerType::DanglingVia, stable, constraints<ConstraintType::ViaDangling>},
            {Check::TrackDangling, "track_dangling", Severity::Warning, MarkerType::DanglingTrack, stable, {}},
            {Check::HoleToHole, "hole_to_hole", Severity::Warning, MarkerType::DrilledHolesTooClose, stableItems, constraints<ConstraintType::HoleToHole>},
            {Check::HolesCoLocated, "holes_co_located", Severity::Warning, MarkerType::DrilledHolesCoLocated, stableItems, {}},
            {Check::TrackWidth, "track_width", Severity::Error, MarkerType::TrackWidth, stable, constraints<ConstraintType::TrackWidth>},
            {Check::TrackAngle, "track_angle", Severity::Error, MarkerType::TrackAngle, unstable, constraints<ConstraintType::TrackAngle>},
            {Check::TrackSegmentLength, "track_segment_length", Severity::Error, MarkerType::TrackSegmentLength, stable,
             constraints<ConstraintType::TrackSegmentLength>},
            {Check::AnnularWidth, "annular_width", Severity::Error, MarkerType::AnnularWidth, stable, constraints<ConstraintType::AnnularWidth>},
            {Check::DrillOutOfRange, "drill_out_of_range", Severity::Error, MarkerType::DrillOutOfRange, stable, constraints<ConstraintType::HoleSize>},
            {Check::MicroviaDrillOutOfRange, "microvia_drill_out_of_range", Severity::Error, MarkerType::MicroviaDrillOutOfRange, stable,
             constraints<ConstraintType::HoleSize>},
            {Check::ViaDiameter, "via_diameter", Severity::Error, MarkerType::ViaDiameter, stable, constraints<ConstraintType::ViaDiameter>},
            {Check::HoleAspectRatio, "hole_aspect_ratio", Severity::Error, MarkerType::HoleAspectRatio, stable, constraints<ConstraintType::HoleAspectRatio>},
            {Check::ConnectionWidth, "connection_width", Severity::Warning, MarkerType::ConnectionWidth, unstable,
             constraints<ConstraintType::ConnectionWidth>},
            {Check::Padstack, "padstack", Severity::Warning, MarkerType::Padstack, stable, {}},
            {Check::PadstackInvalid, "padstack_invalid", Severity::Error, MarkerType::PadstackInvalid, stable, {}},
            {Check::ThroughHolePadWithoutHole, "through_hole_pad_without_hole", Severity::Error, MarkerType::ThroughHolePadWithNoHole, stable, {}},
            {Check::MalformedMicroviaStackSpan, "malformed_microvia_stack_span", Severity::Error, MarkerType::MalformedMicroviaStackSpan, stable, {}},
            {Check::MicroviaStackDepth, "microvia_stack_depth", Severity::Error, MarkerType::MicroviaStackDepth, stable,
             constraints<ConstraintType::MicroviaStackDepth>},
            {Check::MicroviaStackNotFilled, "microvia_stack_not_filled", Severity::Warning, MarkerType::MicroviaStackNotFilled, stable, {}},
            {Check::MicroviaCrossesCore, "microvia_crosses_core", Severity::Warning, MarkerType::MicroviaCrossesCore, stable, {}},
            {Check::CourtyardsOverlap, "courtyards_overlap", Severity::Error, MarkerType::OverlappingFootprints, stableItems,
             constraints<ConstraintType::CourtyardClearance>},
            {Check::MalformedCourtyard, "malformed_courtyard", Severity::Error, MarkerType::MalformedCourtyard, stable, {}},
            {Check::PthInsideCourtyard, "pth_inside_courtyard", Severity::Error, MarkerType::PthInCourtyard, stable, {}},
            {Check::NpthInsideCourtyard, "npth_inside_courtyard", Severity::Error, MarkerType::NpthInCourtyard, stable, {}},
            {Check::MissingCourtyard, "missing_courtyard", Severity::Ignore, MarkerType::MissingCourtyard, stable, {}},
            {Check::ItemOnDisabledLayer, "item_on_disabled_layer", Severity::Error, MarkerType::DisabledLayerItem, stable, {}},
            {Check::InvalidOutline, "invalid_outline", Severity::Error, MarkerType::InvalidOutline, unstable, {}},
            {Check::SilkscreenOverlap, "silk_overlap", Severity::Warning, MarkerType::SilkscreenClearance, stableItems,
             constraints<ConstraintType::SilkscreenClearance>},
            {Check::SilkscreenOverCopper, "silk_over_copper", Severity::Warning, MarkerType::SilkscreenMaskClearance, unstable,
             constraints<ConstraintType::SilkscreenClearance>},
            {Check::SilkscreenEdgeClearance, "silk_edge_clearance", Severity::Warning, MarkerType::SilkscreenEdgeClearance, unstable,
             constraints<ConstraintType::SilkscreenClearance>},
            {Check::TextHeight, "text_height", Severity::Warning, MarkerType::TextHeight, stable, constraints<ConstraintType::TextHeight>},
            {Check::LineWidth, "line_width", Severity::Warning, MarkerType::LineWidth, stable, constraints<ConstraintType::LineWidth>},
            // The web's width is the board's setting: a solder_mask_sliver rule is not consulted.
            {Check::SolderMaskBridge, "solder_mask_bridge", Severity::Error, MarkerType::SolderMaskBridge, stableItems,
             constraints<ConstraintType::BridgedMask>},
            {Check::LengthOutOfRange, "length_out_of_range", Severity::Error, MarkerType::LengthOutOfRange, unstable, constraints<ConstraintType::Length>},
            {Check::NetChainStubLength, "net_chain_stub_length", Severity::Error, MarkerType::NetChainStubTooLong, unstable,
             constraints<ConstraintType::StubLength>},
            {Check::NetChainReturnPath, "net_chain_return_path", Severity::Error, MarkerType::NetChainReturnPathBreak, unstable,
             constraints<ConstraintType::ReturnPath>},
            {Check::NetChainTuningProfiles, "net_chain_tuning_profiles", Severity::Error, MarkerType::NetChainTuningProfiles, unstable, {}},
            {Check::SkewOutOfRange, "skew_out_of_range", Severity::Error, MarkerType::SkewOutOfRange, unstable, constraints<ConstraintType::Skew>},
            {Check::TooManyVias, "too_many_vias", Severity::Error, MarkerType::ViaCountOutOfRange, unstable, constraints<ConstraintType::ViaCount>},
            {Check::DifferentialPairGapOutOfRange, "diff_pair_gap_out_of_range", Severity::Error, MarkerType::DifferentialPairGapOutOfRange, stableItems,
             constraints<ConstraintType::DifferentialPairGap>},
            {Check::DifferentialPairUncoupledLengthTooLong, "diff_pair_uncoupled_length_too_long", Severity::Error,
             MarkerType::DifferentialPairUncoupledLengthTooLong, unstable, constraints<ConstraintType::DifferentialPairUncoupled>},
            {Check::MirroredTextOnFrontLayer, "mirrored_text_on_front_layer", Severity::Warning, MarkerType::MirroredTextOnFrontLayer, stable, {}},
            {Check::NonmirroredTextOnBackLayer, "nonmirrored_text_on_back_layer", Severity::Warning, MarkerType::NonmirroredTextOnBackLayer, stable, {}},
            {Check::Footprint, "footprint", Severity::Error, MarkerType::Footprint, stable, {}},
            {Check::FootprintTypeMismatch, "footprint_type_mismatch", Severity::Ignore, MarkerType::FootprintTypeMismatch, stable, {}},
            {Check::FootprintScaledWithPads, "footprint_scaled_with_pads", Severity::Warning, MarkerType::FootprintScaledWithPads, stable, {}},
            {Check::DuplicateFootprints, "duplicate_footprints", Severity::Warning, MarkerType::DuplicateFootprint, unstable, {}},
            {Check::MissingFootprint, "missing_footprint", Severity::Warning, MarkerType::MissingFootprint, stable, {}},
            {Check::ExtraFootprint, "extra_footprint", Severity::Warning, MarkerType::ExtraFootprint, stable, {}},
            {Check::NetConflict, "net_conflict", Severity::Warning, MarkerType::NetConflict, stable, {}},
            {Check::FootprintSymbolMismatch, "footprint_symbol_mismatch", Severity::Warning, MarkerType::SchematicParity, stable, {}},
            {Check::FootprintSymbolFieldMismatch, "footprint_symbol_field_mismatch", Severity::Warning, MarkerType::SchematicFieldsParity, stable, {}},
            {Check::FootprintFiltersMismatch, "footprint_filters_mismatch", Severity::Ignore, MarkerType::FootprintFilters, stable, {}},
            {Check::TuningProfileTrackGeometries, "tuning_profile_track_geometries", Severity::Ignore, MarkerType::TuningProfileImplicitRules, stable, {}},
            {Check::TrackNotCenteredOnVia, "track_not_centered_on_via", Severity::Ignore, MarkerType::TrackNotCenteredOnVia, stable, {}},
            {Check::LibraryFootprintIssues, "lib_footprint_issues", Severity::Warning, MarkerType::LibraryFootprintIssues, stable, {}},
            {Check::LibraryFootprintMismatch, "lib_footprint_mismatch", Severity::Warning, MarkerType::LibraryFootprintMismatch, stable, {}},
            {Check::UnresolvedVariable, "unresolved_variable", Severity::Error, MarkerType::UnresolvedVariable, stable, {}},
            {Check::AssertionFailure, "assertion_failure", Severity::Error, MarkerType::AssertionFailure, stable, constraints<ConstraintType::Assertion>},
            {Check::GenericWarning, "generic_warning", Severity::Warning, MarkerType::GenericWarning, stable, {}},
            {Check::GenericError, "generic_error", Severity::Error, MarkerType::GenericError, stable, {}},
            {Check::MissingTuningProfile, "missing_tuning_profile", Severity::Warning, MarkerType::MissingTuningProfile, stable, {}},
            {Check::TrackOnPostMachinedLayer, "track_on_post_machined_layer", Severity::Error, MarkerType::TrackOnPostMachinedLayer, stable, {}},
            {Check::ViaStitchOverlap, "via_stitch_overlap", Severity::Error, std::nullopt, unstable, {}},
            {Check::PhysicalClearance, "physical_clearance", Severity::Error, MarkerType::Clearance, stableItems,
             constraints<ConstraintType::PhysicalClearance>},
            {Check::PhysicalHoleClearance, "physical_hole_clearance", Severity::Error, MarkerType::HoleClearance, stableItems,
             constraints<ConstraintType::PhysicalHoleClearance>},
        });

        static_assert(
            [] {
                for (std::size_t i = 0; i < checkRows.size(); ++i) {
                    if (static_cast<std::size_t>(checkRows[i].check) != i) {
                        return false;
                    }
                }
                return true;
            }(),
            "checkRows must list the checks in the order of Check");

        constexpr std::array<Check, checkRows.size()> everyCheck = [] {
            std::array<Check, checkRows.size()> out{};
            for (std::size_t i = 0; i < checkRows.size(); ++i) {
                out[i] = checkRows[i].check;
            }
            return out;
        }();

        constexpr const CheckRow& rowOf(Check check) noexcept {
            return checkRows[static_cast<std::size_t>(check)];
        }

        /// The specification's persisted identifiers, in the order of MarkerType.
        constexpr auto markerNames = std::to_array<std::string_view>({
            "DRCET_UNCONNECTED_ITEMS",
            "DRCET_SHORTING_ITEMS",
            "DRCET_ALLOWED_ITEMS",
            "DRCET_TEXT_ON_EDGECUTS",
            "DRCET_CLEARANCE",
            "DRCET_CREEPAGE",
            "DRCET_TRACKS_CROSSING",
            "DRCET_EDGE_CLEARANCE",
            "DRCET_ZONES_INTERSECT",
            "DRCET_ISOLATED_COPPER",
            "DRCET_STARVED_THERMAL",
            "DRCET_DANGLING_VIA",
            "DRCET_DANGLING_TRACK",
            "DRCET_DRILLED_HOLES_TOO_CLOSE",
            "DRCET_DRILLED_HOLES_COLOCATED",
            "DRCET_HOLE_CLEARANCE",
            "DRCET_CONNECTION_WIDTH",
            "DRCET_TRACK_WIDTH",
            "DRCET_TRACK_ANGLE",
            "DRCET_TRACK_SEGMENT_LENGTH",
            "DRCET_ANNULAR_WIDTH",
            "DRCET_DRILL_OUT_OF_RANGE",
            "DRCET_VIA_DIAMETER",
            "DRCET_PADSTACK",
            "DRCET_PADSTACK_INVALID",
            "DRCET_MICROVIA_DRILL_OUT_OF_RANGE",
            "DRCET_OVERLAPPING_FOOTPRINTS",
            "DRCET_MISSING_COURTYARD",
            "DRCET_MALFORMED_COURTYARD",
            "DRCET_PTH_IN_COURTYARD",
            "DRCET_NPTH_IN_COURTYARD",
            "DRCET_DISABLED_LAYER_ITEM",
            "DRCET_INVALID_OUTLINE",
            "DRCET_MISSING_FOOTPRINT",
            "DRCET_DUPLICATE_FOOTPRINT",
            "DRCET_NET_CONFLICT",
            "DRCET_EXTRA_FOOTPRINT",
            "DRCET_SCHEMATIC_PARITY",
            "DRCET_SCHEMATIC_FIELDS_PARITY",
            "DRCET_FOOTPRINT_FILTERS",
            "DRCET_LIB_FOOTPRINT_ISSUES",
            "DRCET_LIB_FOOTPRINT_MISMATCH",
            "DRCET_UNRESOLVED_VARIABLE",
            "DRCET_ASSERTION_FAILURE",
            "DRCET_GENERIC_WARNING",
            "DRCET_GENERIC_ERROR",
            "DRCET_COPPER_SLIVER",
            "DRCET_SILK_CLEARANCE",
            "DRCET_SILK_MASK_CLEARANCE",
            "DRCET_SILK_EDGE_CLEARANCE",
            "DRCET_SOLDERMASK_BRIDGE",
            "DRCET_TEXT_HEIGHT",
            "DRCET_LINE_WIDTH",
            "DRCET_LENGTH_OUT_OF_RANGE",
            "DRCET_SKEW_OUT_OF_RANGE",
            "DRCET_VIA_COUNT_OUT_OF_RANGE",
            "DRCET_DIFF_PAIR_GAP_OUT_OF_RANGE",
            "DRCET_DIFF_PAIR_UNCOUPLED_LENGTH_TOO_LONG",
            "DRCET_FOOTPRINT",
            "DRCET_FOOTPRINT_TYPE_MISMATCH",
            "DRCET_PAD_TH_WITH_NO_HOLE",
            "DRCET_MIRRORED_TEXT_ON_FRONT_LAYER",
            "DRCET_NONMIRRORED_TEXT_ON_BACK_LAYER",
            "DRCET_MISSING_TUNING_PROFILE",
            "DRCET_TUNING_PROFILE_IMPLICIT_RULES",
            "DRCET_TRACK_ON_POST_MACHINED_LAYER",
            "DRCET_TRACK_NOT_CENTERED_ON_VIA",
            "DRCET_FOOTPRINT_SCALED_WITH_PADS",
            "DRCET_NET_CHAIN_STUB_TOO_LONG",
            "DRCET_NET_CHAIN_RETURN_PATH_BREAK",
            "DRCET_NET_CHAIN_TUNING_PROFILES",
            "DRCET_MALFORMED_MICROVIA_STACK_SPAN",
            "DRCET_MICROVIA_STACK_NOT_FILLED",
            "DRCET_MICROVIA_STACK_DEPTH",
            "DRCET_HOLE_ASPECT_RATIO",
            "DRCET_MICROVIA_CROSSES_CORE",
            "DRCET_COPPER_OUTSIDE_BOARD",
        });

        static_assert(markerNames.size() == static_cast<std::size_t>(MarkerType::CopperOutsideBoard) + 1, "markerNames must name every MarkerType");

        std::optional<std::int64_t> nanometres(std::string_view text) {
            std::int64_t out = 0;
            const auto [end, failure] = std::from_chars(text.data(), text.data() + text.size(), out);
            return failure == std::errc{} && end == text.data() + text.size() ? std::optional(out) : std::nullopt;
        }

        /// A coordinate as the protocol writes it: a decimal string, though a
        /// number is taken too.
        std::optional<std::int64_t> nanometres(const Json& value) {
            if (value.is_number_integer()) {
                return value.get<std::int64_t>();
            }
            return value.is_string() ? nanometres(std::string_view(value.get_ref<const std::string&>())) : std::nullopt;
        }

        /// Whether markers of `type` persist a layer.
        bool persistsLayer(MarkerType type) {
            return type == MarkerType::CopperSliver || type == MarkerType::GenericWarning || type == MarkerType::GenericError ||
                   type == MarkerType::StarvedThermal || type == MarkerType::UnresolvedVariable;
        }

        /// The `BoardLayer` name of each canonical board layer, by that layer's name:
        /// the specification's whole vocabulary, but for its sentinels.
        const std::map<std::string, std::string, std::less<>>& boardLayers() {
            static const std::map<std::string, std::string, std::less<>> table = [] {
                std::map<std::string, std::string, std::less<>> out = {
                    {"F.Cu", "BL_F_Cu"},           {"B.Cu", "BL_B_Cu"},           {"F.Adhes", "BL_F_Adhes"},     {"B.Adhes", "BL_B_Adhes"},
                    {"F.Paste", "BL_F_Paste"},     {"B.Paste", "BL_B_Paste"},     {"F.SilkS", "BL_F_SilkS"},     {"B.SilkS", "BL_B_SilkS"},
                    {"F.Mask", "BL_F_Mask"},       {"B.Mask", "BL_B_Mask"},       {"Dwgs.User", "BL_Dwgs_User"}, {"Cmts.User", "BL_Cmts_User"},
                    {"Eco1.User", "BL_Eco1_User"}, {"Eco2.User", "BL_Eco2_User"}, {"Edge.Cuts", "BL_Edge_Cuts"}, {"Margin", "BL_Margin"},
                    {"F.CrtYd", "BL_F_CrtYd"},     {"B.CrtYd", "BL_B_CrtYd"},     {"F.Fab", "BL_F_Fab"},         {"B.Fab", "BL_B_Fab"},
                    {"Rescue", "BL_Rescue"},
                };
                for (int n = 1; n <= 30; ++n) {
                    out.emplace("In" + std::to_string(n) + ".Cu", "BL_In" + std::to_string(n) + "_Cu");
                }
                for (int n = 1; n <= 45; ++n) {
                    out.emplace("User." + std::to_string(n), "BL_User_" + std::to_string(n));
                }
                return out;
            }();
            return table;
        }

        /// The rest of that vocabulary: names of no layer, which a stored marker may
        /// hold, though no writer should give one.
        constexpr std::array<std::string_view, 3> layerSentinels = {"BL_UNKNOWN", "BL_UNDEFINED", "BL_UNSELECTED"};

        /// The exclusion a legacy marker string stands for, if it is a valid one:
        /// `CHECKING-ID|X-NM|Y-NM|ITEM-UUID|AUXILIARY-UUID`, and perhaps a layer.
        std::optional<drc::Exclusion> legacyExclusion(std::string_view text, std::optional<std::string> comment) {
            std::vector<std::string_view> fields;
            for (const auto field : std::views::split(text, '|')) {
                fields.emplace_back(field.begin(), field.end());
            }
            if (fields.size() != 5 && fields.size() != 6) {
                return std::nullopt;
            }
            const auto known = drc::check(fields[0]);
            const std::optional<MarkerType> type = fields[0] == "zones_intersect" ? MarkerType::ZonesIntersect : known ? drc::markerType(*known) : std::nullopt;
            const auto x = nanometres(fields[1]);
            const auto y = nanometres(fields[2]);
            if (!type || !x || !y) {
                return std::nullopt;
            }
            drc::Exclusion out;
            out.marker.type = *type;
            out.marker.xNanometres = *x;
            out.marker.yNanometres = *y;
            for (const std::string_view uuid : {fields[3], fields[4]}) {
                if (detail::nilUuid(uuid)) {
                    continue;
                }
                if (!isCanonicalUuid(uuid)) {
                    return std::nullopt;
                }
                out.marker.items.emplace_back(std::string(uuid));
            }
            if (fields.size() == 6 && !fields[5].empty()) {
                const auto layer = drc::markerLayer(fields[5]);
                if (!layer) {
                    return std::nullopt;
                }
                if (persistsLayer(*type)) {
                    out.marker.layer = std::string(*layer);
                }
            }
            out.comment = std::move(comment);
            return out;
        }

        /// `nanometres` to the nearest `step` of them, a half going away from zero.
        std::int64_t roundedTo(std::int64_t nanometres, std::int64_t step) {
            const std::int64_t size = (std::abs(nanometres) + step / 2) / step * step;
            return nanometres < 0 ? -size : size;
        }

        /// A length in nanometres as a violation shows it, in millimetres, without the
        /// zeros after it.
        /// A number held in millionths, without the zeros after it.
        std::string shownMillionths(std::int64_t millionths) {
            const std::int64_t size = std::abs(millionths);
            std::string text = std::format("{}{}.{:06}", millionths < 0 ? "-" : "", size / 1'000'000, size % 1'000'000);
            text.erase(text.find_last_not_of('0') + 1);
            if (text.back() == '.') {
                text.pop_back();
            }
            return text;
        }

        std::string netShown(const std::optional<NetName>& net) {
            return net && !net->name.empty() ? "net " + net->name : "no net";
        }

        /// What text shows, in double quotes and without the space around it: no more than
        /// its first line and twenty characters, then `...` if that leaves some out.
        std::string textQuoted(std::string_view text) {
            static constexpr std::string_view space = " \t\r\n";
            static constexpr std::size_t longest = 20;
            const std::size_t start = text.find_first_not_of(space);
            if (start == std::string_view::npos) {
                return "\"\"";
            }
            text = text.substr(start, text.find_last_not_of(space) - start + 1);
            std::string_view shown = text.substr(0, text.find_first_of("\r\n"));
            // Counting characters, which a UTF-8 continuation byte does not start.
            std::size_t characters = 0;
            for (std::size_t i = 0; i < shown.size(); ++i) {
                if ((static_cast<unsigned char>(shown[i]) & 0xC0) == 0x80) {
                    continue;
                }
                if (characters == longest) {
                    shown = shown.substr(0, i);
                    break;
                }
                ++characters;
            }
            const bool whole = shown.size() == text.size();
            shown = shown.substr(0, shown.find_last_not_of(space) + 1);
            return '"' + std::string(shown) + (whole ? "\"" : "...\"");
        }

        /// An item's name and net, as a person knows them.
        std::pair<std::string, std::optional<NetName>> itemAndNet(const Board& board, const drc::ViolationItem& violating) {
            using Out = std::pair<std::string, std::optional<NetName>>;
            const board::ItemReference& reference = violating.reference;
            if (reference.item >= board.items().size()) {
                return {"an item", std::nullopt};
            }
            const std::string in = reference.child ? " of " + detail::footprintReference(board, reference.item) : std::string();
            const std::string shows = textQuoted(violating.text);
            const auto of = [&](const auto& value) -> Out {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::SegmentItem>) {
                    return {"track", value.net};
                } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                    return {"arc", value.net};
                } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                    return {"via", value.net};
                } else if constexpr (std::is_same_v<T, board::PadItem>) {
                    return {(value.number.empty() ? std::string("pad") : "pad " + value.number) + in, value.net};
                } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                    return {(value.name.empty() ? std::string("zone") : "zone " + value.name) + in, value.effectiveNet()};
                } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                    return {(value.layer() == "Edge.Cuts" ? "board edge" : "graphic") + in, value.net};
                } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                    return {"barcode" + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::FootprintText>) {
                    return {"text " + shows + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                    return {"text box " + shows + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                    return {"field " + value.name + " " + shows + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                    return {"dimension" + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::TableItem>) {
                    return {"table" + in, std::nullopt};
                } else if constexpr (std::is_same_v<T, board::GeneratedItem>) {
                    return {value.type == "via_stack" ? "via stack" : "generated item", std::nullopt};
                } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                    return {"footprint " + detail::footprintReference(board, reference.item), std::nullopt};
                } else {
                    return {"an item", std::nullopt};
                }
            };
            const board::Item& item = board.items()[reference.item];
            Out out{"an item", std::nullopt};
            if (!reference.child) {
                out = qicad::visit(of, item);
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item); footprint && *reference.child < footprint->footprint.items.size()) {
                out = qicad::visit(of, footprint->footprint.items[*reference.child]);
            }
            if (reference.cell) {
                out.first = "cell " + std::to_string(*reference.cell + 1) + " " + shows + " of " + out.first;
            }
            return out;
        }

        /// What to call `item`, known as `name`: its hole, or one end of it, if that is what it
        /// concerns.
        std::string partShown(const drc::ViolationItem& item, const std::string& name) {
            if (const auto* end = std::get_if<drc::TrackEnd>(&item.part)) {
                return (end->end ? "end of " : "start of ") + name;
            }
            if (!std::holds_alternative<drc::Hole>(item.part)) {
                return name;
            }
            return name == "via" ? "via hole" : "hole of " + name;
        }

        /// An item, and its net, as a person knows them.
        std::string itemShown(const Board& board, const drc::ViolationItem& item) {
            const auto [name, net] = itemAndNet(board, item);
            return partShown(item, name) + " (" + netShown(net) + ")";
        }

        /// What violations of a check with a title of its own are called: one, or several.
        std::optional<std::string> checkTitle(drc::Check check, bool one) {
            using drc::Check;
            switch (check) {
                case Check::CopperEdgeClearance:
                    return one ? "Board edge clearance violation" : "Board edge clearance violations";
                case Check::CopperOutsideBoard:
                    return "Copper outside the board";
                case Check::InvalidOutline:
                    return "Invalid board outline";
                case Check::TextOnEdgeCuts:
                    return "Text on the board edge layer";
                case Check::PhysicalClearance:
                    return one ? "Physical clearance violation" : "Physical clearance violations";
                case Check::HoleClearance:
                    return one ? "Hole clearance violation" : "Hole clearance violations";
                case Check::PhysicalHoleClearance:
                    return one ? "Physical hole clearance violation" : "Physical hole clearance violations";
                case Check::HoleToHole:
                    return "Holes too close";
                case Check::HolesCoLocated:
                    return "Holes in one place";
                case Check::DrillOutOfRange:
                    return one ? "Drill out of range" : "Drills out of range";
                case Check::MicroviaDrillOutOfRange:
                    return one ? "Microvia drill out of range" : "Microvia drills out of range";
                case Check::ViaDiameter:
                    return one ? "Via diameter out of range" : "Via diameters out of range";
                case Check::AnnularWidth:
                    return one ? "Annular ring out of range" : "Annular rings out of range";
                case Check::HoleAspectRatio:
                    return one ? "Hole aspect ratio too high" : "Hole aspect ratios too high";
                case Check::MicroviaStackDepth:
                    return one ? "Microvia stack too deep" : "Microvia stacks too deep";
                case Check::MicroviaStackNotFilled:
                    return one ? "Stacked microvia not filled" : "Stacked microvias not filled";
                case Check::MicroviaCrossesCore:
                    return one ? "Microvia crossing a core" : "Microvias crossing a core";
                case Check::MalformedMicroviaStackSpan:
                    return one ? "Malformed microvia stack" : "Malformed microvia stacks";
                case Check::ThroughHolePadWithoutHole:
                    return one ? "Through-hole pad without a hole" : "Through-hole pads without a hole";
                case Check::Padstack:
                    return one ? "Questionable pad" : "Questionable pads";
                case Check::PadstackInvalid:
                    return one ? "Invalid pad" : "Invalid pads";
                case Check::TrackWidth:
                    return one ? "Track width out of range" : "Track widths out of range";
                case Check::TrackSegmentLength:
                    return one ? "Track segment length out of range" : "Track segment lengths out of range";
                case Check::TrackAngle:
                    return one ? "Track angle out of range" : "Track angles out of range";
                case Check::TextHeight:
                    return one ? "Text height out of range" : "Text heights out of range";
                case Check::LineWidth:
                    return one ? "Line width out of range" : "Line widths out of range";
                case Check::ItemsNotAllowed:
                    return one ? "Item not allowed" : "Items not allowed";
                case Check::AssertionFailure:
                    return one ? "Assertion failed" : "Assertions failed";
                case Check::ViaDangling:
                    return one ? "Dangling via" : "Dangling vias";
                case Check::ConnectionWidth:
                    return one ? "Connection too narrow" : "Connections too narrow";
                case Check::UnconnectedItems:
                    return one ? "Missing connection" : "Missing connections";
                case Check::TrackDangling:
                    return one ? "Dangling track" : "Dangling tracks";
                case Check::IsolatedCopper:
                    return "Isolated copper";
                case Check::StarvedThermal:
                    return one ? "Starved thermal relief" : "Starved thermal reliefs";
                case Check::CourtyardsOverlap:
                    return "Overlapping courtyards";
                case Check::MalformedCourtyard:
                    return one ? "Malformed courtyard" : "Malformed courtyards";
                case Check::MissingCourtyard:
                    return one ? "Missing courtyard" : "Missing courtyards";
                case Check::PthInsideCourtyard:
                    return one ? "Plated hole in a courtyard" : "Plated holes in courtyards";
                case Check::NpthInsideCourtyard:
                    return one ? "Non-plated hole in a courtyard" : "Non-plated holes in courtyards";
                case Check::SilkscreenOverlap:
                    return one ? "Silkscreen overlap" : "Silkscreen overlaps";
                case Check::SilkscreenOverCopper:
                    return "Silkscreen clipped by solder mask";
                case Check::SilkscreenEdgeClearance:
                    return "Silkscreen too near the board edge";
                case Check::Footprint:
                    return one ? "Malformed net tie" : "Malformed net ties";
                case Check::FootprintTypeMismatch:
                    return one ? "Footprint type not as its pads" : "Footprint types not as their pads";
                case Check::FootprintScaledWithPads:
                    return one ? "Scaled footprint with pads" : "Scaled footprints with pads";
                case Check::MirroredTextOnFrontLayer:
                    return "Mirrored text on a front layer";
                case Check::NonmirroredTextOnBackLayer:
                    return "Text not mirrored on a back layer";
                case Check::ItemOnDisabledLayer:
                    return one ? "Item on a disabled layer" : "Items on disabled layers";
                case Check::SolderMaskBridge:
                    return one ? "Solder mask bridge" : "Solder mask bridges";
                default:
                    return std::nullopt;
            }
        }

        std::string_view unitName(drc::Unit unit) {
            switch (unit) {
                case drc::Unit::Millimetres:
                    return "mm";
                case drc::Unit::Picoseconds:
                    return "ps";
                case drc::Unit::Degrees:
                    return "degrees";
                case drc::Unit::Count:
                    return "count";
                case drc::Unit::Ratio:
                    return "ratio";
            }
            return "";
        }

        std::string_view sourceKindName(drc::RequirementSource::Kind kind) {
            using Kind = drc::RequirementSource::Kind;
            switch (kind) {
                case Kind::Rule:
                    return "rule";
                case Kind::NetClass:
                    return "net_class";
                case Kind::Pad:
                    return "pad";
                case Kind::Footprint:
                    return "footprint";
                case Kind::Zone:
                    return "zone";
                case Kind::Project:
                    return "project";
                case Kind::BuiltIn:
                    return "built_in";
                case Kind::NetTie:
                    return "net_tie";
            }
            return "";
        }

        Json encoded(const drc::RequirementSource& source) {
            Json out = Json::object();
            out["kind"] = std::string(sourceKindName(source.kind));
            if (!source.name.empty()) {
                out["name"] = source.name;
            }
            return out;
        }

        Json encoded(const drc::Violation& violation, const Board& board) {
            Json out = Json::object();
            out["check"] = std::string(drc::to_string(violation.check));
            out["severity"] = std::string(qicad::to_string(violation.severity));
            out["description"] = drc::describe(violation, board);
            Json items = Json::array();
            for (const auto& item : violation.items) {
                Json entry = Json::object();
                entry["item"] = item.reference.item;
                if (item.reference.child) {
                    entry["child"] = *item.reference.child;
                }
                if (item.reference.cell) {
                    entry["cell"] = *item.reference.cell;
                }
                entry["name"] = itemShown(board, item);
                if (std::holds_alternative<drc::Hole>(item.part)) {
                    entry["hole"] = true;
                }
                if (!item.net.empty()) {
                    entry["net"] = item.net;
                }
                if (!item.text.empty()) {
                    entry["text"] = item.text;
                }
                if (!item.uuid.empty()) {
                    entry["uuid"] = item.uuid.str();
                }
                if (const auto* part = std::get_if<drc::FillPart>(&item.part)) {
                    entry["fill_part"] = part->filledPolygon;
                }
                if (const auto* end = std::get_if<drc::TrackEnd>(&item.part)) {
                    entry["track_end"] = end->end ? "end" : "start";
                }
                items.push_back(std::move(entry));
            }
            out["items"] = std::move(items);
            // The violation's own place, when it has one: its first location's
            // layer, and its point unless the layer is unknown and the point
            // is the origin's.  The locations keep their own, as they were.
            if (!violation.locations.empty()) {
                const auto& location = violation.locations.front();
                if (location.layer) {
                    out["layer"] = *location.layer;
                    out["pos"] = Json::array({location.point.x(), location.point.y()});
                } else if (location.point.x() != 0.0 || location.point.y() != 0.0) {
                    out["pos"] = Json::array({location.point.x(), location.point.y()});
                }
            }
            Json locations = Json::array();
            for (const auto& location : violation.locations) {
                Json entry = Json::object();
                if (location.item) {
                    entry["item"] = *location.item;
                }
                entry["x"] = location.point.x();
                entry["y"] = location.point.y();
                if (location.layer) {
                    entry["layer"] = *location.layer;
                }
                if (location.region) {
                    const geo::Box2d box = location.region->boundingBox();
                    entry["region"] = Json{
                        {"area", std::abs(location.region->signedArea())},
                        {"min", Json::array({box.start.x(), box.start.y()})},
                        {"max", Json::array({box.end.x(), box.end.y()})}};
                }
                locations.push_back(std::move(entry));
            }
            out["locations"] = std::move(locations);
            if (violation.measurement) {
                const drc::Measurement& measurement = *violation.measurement;
                out["measurement"] = Json{
                    {"measured", measurement.measured},
                    {"required", measurement.required},
                    {"maximum", measurement.maximum},
                    {"unit", std::string(unitName(measurement.unit))},
                    {"source", encoded(measurement.source)}};
            }
            if (violation.source) {
                out["source"] = encoded(*violation.source);
            }
            if (violation.marker) {
                out["marker"] = drc::encode(drc::Exclusion{*violation.marker, std::nullopt})["marker"];
            }
            if (violation.exclusion) {
                out["exclusion"] = drc::encode(*violation.exclusion);
            }
            if (const auto* nets = std::get_if<drc::NetMismatch>(&violation.detail)) {
                out["nets"] = Json::array({nets->expected, nets->actual});
            } else if (const auto* disallowed = std::get_if<drc::DisallowedKind>(&violation.detail)) {
                out["disallowed"] = std::string(customRules::to_string(disallowed->kind));
            } else if (const auto* assertion = std::get_if<drc::FailedAssertion>(&violation.detail)) {
                out["assertion"] = assertion->expression;
            } else if (const auto* variable = std::get_if<drc::UnresolvedVariable>(&violation.detail)) {
                out["variable"] = variable->name;
            } else if (const auto* problem = std::get_if<drc::PadProblem>(&violation.detail)) {
                out["condition"] = std::string(drc::to_string(problem->condition));
            } else if (const auto* fault = std::get_if<drc::NetTieFault>(&violation.detail)) {
                out["net_tie"] = Json{{"group", fault->group}, {"pad", fault->number}, {"repeated", fault->repeated}};
            } else if (const auto* outline = std::get_if<drc::OutlineProblem>(&violation.detail)) {
                out["outline"] = std::string(drc::to_string(outline->condition));
            } else if (const auto* missing = std::get_if<drc::MissingProfile>(&violation.detail)) {
                out["net_class"] = missing->netClass;
                out["tuning_profile"] = missing->profile;
            }
            return out;
        }

        /// Where the slashes of a decoded net name's path are, in order.  One inside brackets,
        /// as in `~{PSU/En}`, is part of a name.  A bracket left open takes the rest with it,
        /// which at worst shows more of the name.
        std::vector<std::size_t> pathSlashes(std::string_view name) {
            std::vector<std::size_t> out;
            int depth = 0;
            for (std::size_t i = 0; i < name.size(); ++i) {
                switch (name[i]) {
                    case '{':
                    case '(':
                    case '[':
                        ++depth;
                        break;
                    case '}':
                    case ')':
                    case ']':
                        depth = std::max(depth - 1, 0);
                        break;
                    case '/':
                        if (depth == 0) {
                            out.push_back(i);
                        }
                        break;
                    default:
                        break;
                }
            }
            return out;
        }

        /// The positions in `report`'s violations of those of each check and nets, by
        /// check and then nets, in the report's order.
        /// Whether what `check` finds is nothing to do with any net, whatever the nets of its items:
        /// the outline, text, footprints, courtyards, the silkscreen and layers.
        bool netless(Check check) {
            switch (check) {
                case Check::InvalidOutline:
                case Check::TextOnEdgeCuts:
                case Check::TextHeight:
                case Check::LineWidth:
                case Check::CourtyardsOverlap:
                case Check::MalformedCourtyard:
                case Check::MissingCourtyard:
                case Check::PthInsideCourtyard:
                case Check::NpthInsideCourtyard:
                case Check::SilkscreenOverlap:
                case Check::SilkscreenOverCopper:
                case Check::SilkscreenEdgeClearance:
                case Check::Footprint:
                case Check::FootprintTypeMismatch:
                case Check::FootprintScaledWithPads:
                case Check::MirroredTextOnFrontLayer:
                case Check::NonmirroredTextOnBackLayer:
                case Check::ItemOnDisabledLayer:
                    return true;
                default:
                    return false;
            }
        }

        std::map<std::pair<Check, std::vector<std::string>>, std::vector<std::size_t>> groupsByPosition(const drc::Report& report) {
            std::map<std::pair<Check, std::vector<std::string>>, std::vector<std::size_t>> out;
            std::size_t position = 0;
            for (const drc::Violation& violation : report.violations) {
                std::vector<std::string> nets;
                // What is wrong with the edge itself, text, footprints, courtyards, the silkscreen or
                // layers is nothing to do with any net.
                if (!netless(violation.check)) {
                    nets.reserve(violation.items.size());
                    for (const auto& item : violation.items) {
                        nets.push_back(item.net);
                    }
                    std::ranges::sort(nets);
                    nets.erase(std::ranges::unique(nets).begin(), nets.end());
                    // The edge or a keepout having no net says nothing of what comes near it.
                    if ((violation.check == Check::CopperEdgeClearance || violation.check == Check::ItemsNotAllowed) && nets.size() > 1 && nets.front().empty()) {
                        nets.erase(nets.begin());
                    }
                    // Nor is what a rule says of an item that has none.
                    if ((violation.check == Check::ItemsNotAllowed || violation.check == Check::AssertionFailure) && nets.size() == 1 && nets.front().empty()) {
                        nets.clear();
                    }
                }
                out[{violation.check, std::move(nets)}].push_back(position++);
            }
            return out;
        }

        /// What a source of a requirement is called.
        std::string sourceShown(const drc::RequirementSource& source) {
            using Kind = drc::RequirementSource::Kind;
            switch (source.kind) {
                case Kind::Rule:
                    return "rule \"" + source.name + "\"";
                case Kind::NetClass:
                    return "net class " + source.name;
                case Kind::Pad:
                    return "the pad";
                case Kind::Footprint:
                    return "the footprint";
                case Kind::Zone:
                    return "the zone";
                case Kind::Project:
                    return "the board minimum";
                case Kind::BuiltIn:
                    return "the default";
                case Kind::NetTie:
                    return "the net tie";
            }
            return "";
        }

    }  // namespace

    namespace drc {

        std::span<const Check> allChecks() noexcept {
            return everyCheck;
        }

        std::string_view to_string(Check check) noexcept {
            return rowOf(check).identifier;
        }

        std::optional<Check> check(std::string_view identifier) noexcept {
            if (identifier == "text_thickness") {
                return Check::LineWidth;
            }
            if (identifier == "hole_near_hole") {
                return Check::HoleToHole;
            }
            if (identifier == "solder_mask_sliver") {
                return Check::SolderMaskBridge;
            }
            if (identifier == "tuning_profile_implicit_rules") {
                return Check::TuningProfileTrackGeometries;
            }
            const auto found = std::ranges::find(checkRows, identifier, &CheckRow::identifier);
            return found == checkRows.end() ? std::nullopt : std::optional(found->check);
        }

        Severity defaultSeverity(Check check) noexcept {
            return rowOf(check).severity;
        }

        std::span<const customRules::ConstraintType> constraintTypes(Check check) noexcept {
            return rowOf(check).enforces;
        }

        std::string_view to_string(MarkerType type) noexcept {
            return markerNames[static_cast<std::size_t>(type)];
        }

        std::optional<MarkerType> markerType(std::string_view identifier) noexcept {
            // Its name up to KiCad 10.
            if (identifier == "DRCET_TEXT_THICKNESS") {
                return MarkerType::LineWidth;
            }
            const auto found = std::ranges::find(markerNames, identifier);
            return found == markerNames.end() ? std::nullopt : std::optional(static_cast<MarkerType>(found - markerNames.begin()));
        }

        std::optional<MarkerType> markerType(Check check) noexcept {
            return rowOf(check).marker;
        }

        std::optional<std::string_view> markerLayer(std::string_view layer) {
            const auto found = boardLayers().find(layer);
            return found == boardLayers().end() ? std::nullopt : std::optional<std::string_view>(found->second);
        }

        std::optional<std::string_view> layerOfMarker(std::string_view name) {
            const auto found = std::ranges::find(boardLayers(), name, [](const auto& layer) -> std::string_view { return layer.second; });
            return found == boardLayers().end() ? std::nullopt : std::optional<std::string_view>(found->first);
        }

        MarkerCompatibility markerCompatibility(Check check) noexcept {
            return rowOf(check).compatibility;
        }

        bool matches(const Exclusion& exclusion, const Marker& marker) noexcept {
            const Marker& held = exclusion.marker;
            const bool layers = held.type == MarkerType::UnconnectedItems || held.layer == marker.layer;
            return layers && held.type == marker.type && held.xNanometres == marker.xNanometres && held.yNanometres == marker.yNanometres &&
                   held.items == marker.items;
        }

        std::optional<Exclusion> exclusion(const Violation& violation, std::optional<std::string> comment) {
            if (!violation.marker) {
                return std::nullopt;
            }
            return Exclusion{*violation.marker, std::move(comment)};
        }

        std::optional<Exclusion> decodeExclusion(const Json& entry) {
            if (entry.is_string()) {
                return legacyExclusion(entry.get_ref<const std::string&>(), std::nullopt);
            }
            if (entry.is_array()) {
                if (entry.empty() || entry.size() > 2 || !std::ranges::all_of(entry, [](const Json& part) { return part.is_string(); })) {
                    return std::nullopt;
                }
                std::optional<std::string> comment;
                if (entry.size() == 2 && !entry[1].get_ref<const std::string&>().empty()) {
                    comment = entry[1].get<std::string>();
                }
                return legacyExclusion(entry[0].get_ref<const std::string&>(), std::move(comment));
            }
            if (!entry.is_object() || !entry.contains("marker") || !entry["marker"].is_object()) {
                return std::nullopt;
            }
            const Json& marker = entry["marker"];
            if (!marker.contains("error_type") || !marker["error_type"].is_string()) {
                return std::nullopt;
            }
            const auto type = markerType(marker["error_type"].get_ref<const std::string&>());
            if (!type) {
                return std::nullopt;
            }
            Exclusion out;
            out.marker.type = *type;
            if (marker.contains("position")) {
                const Json& position = marker["position"];
                if (!position.is_object()) {
                    return std::nullopt;
                }
                for (const auto& [name, into] : {std::pair{"x_nm", &out.marker.xNanometres}, std::pair{"y_nm", &out.marker.yNanometres}}) {
                    if (position.contains(name)) {
                        const auto value = nanometres(position[name]);
                        if (!value) {
                            return std::nullopt;
                        }
                        *into = *value;
                    }
                }
            }
            if (marker.contains("items")) {
                if (!marker["items"].is_array()) {
                    return std::nullopt;
                }
                for (const auto& item : marker["items"]) {
                    if (!item.is_object() || !item.contains("value") || !item["value"].is_string()) {
                        return std::nullopt;
                    }
                    out.marker.items.emplace_back(item["value"].get<std::string>());
                }
            }
            if (marker.contains("layer")) {
                if (!marker["layer"].is_string()) {
                    return std::nullopt;
                }
                out.marker.layer = marker["layer"].get<std::string>();
                if (std::ranges::find(layerSentinels, *out.marker.layer) == layerSentinels.end() &&
                    !std::ranges::any_of(boardLayers(), [&](const auto& named) { return named.second == *out.marker.layer; })) {
                    return std::nullopt;
                }
            }
            if (entry.contains("comment") && entry["comment"].is_string()) {
                out.comment = entry["comment"].get<std::string>();
            }
            return out;
        }

        Json encode(const Exclusion& exclusion) {
            const Marker& held = exclusion.marker;
            Json marker = Json::object();
            marker["error_type"] = std::string(to_string(held.type));
            marker["position"] = Json{{"x_nm", std::to_string(held.xNanometres)}, {"y_nm", std::to_string(held.yNanometres)}};
            if (!held.items.empty()) {
                Json items = Json::array();
                for (const auto& uuid : held.items) {
                    items.push_back(Json{{"value", uuid.str()}});
                }
                marker["items"] = std::move(items);
            }
            if (held.layer) {
                marker["layer"] = *held.layer;
            }
            Json out = Json::object();
            if (exclusion.comment) {
                out["comment"] = *exclusion.comment;
            }
            out["marker"] = std::move(marker);
            return out;
        }

        std::span<const KiCadQuirk> allKiCadQuirks() noexcept {
            static constexpr std::array quirks = {KiCadQuirk::CourtyardInset};
            return quirks;
        }

        std::string_view to_string(KiCadQuirk quirk) noexcept {
            switch (quirk) {
                case KiCadQuirk::CourtyardInset:
                    return "courtyard-inset";
            }
            return {};
        }

        std::optional<KiCadQuirk> kicadQuirk(std::string_view name) noexcept {
            for (const KiCadQuirk quirk : allKiCadQuirks()) {
                if (to_string(quirk) == name) {
                    return quirk;
                }
            }
            return std::nullopt;
        }

        double TrackPiece::length() const {
            if (const auto* line = std::get_if<geo::Line2d>(&centreLine)) {
                return line->length();
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&centreLine)) {
                return arc->length();
            }
            return 0.0;
        }

        Point2d TrackStretch::start() const {
            return pieces.empty() ? Point2d{} : geo::BRep2d::startPoint(pieces.front().centreLine);
        }

        Point2d TrackStretch::end() const {
            return pieces.empty() ? Point2d{} : geo::BRep2d::endPoint(pieces.back().centreLine);
        }

        double TrackStretch::length() const {
            double out = 0.0;
            for (const TrackPiece& piece : pieces) {
                out += piece.length();
            }
            return out;
        }

        const TrackPiece& TrackStretch::pieceAt(double along) const {
            double from = 0.0;
            for (const TrackPiece& piece : pieces) {
                const double length = piece.length();
                if (along <= from + length) {
                    return piece;
                }
                from += length;
            }
            return pieces.back();
        }

        Point2d TrackStretch::pointAt(double along) const {
            if (pieces.empty()) {
                return {};
            }
            double from = 0.0;
            for (const TrackPiece& piece : pieces) {
                const double length = piece.length();
                if (along <= from + length || &piece == &pieces.back()) {
                    const double s = length > 0.0 ? std::clamp((along - from) / length, 0.0, 1.0) : 0.0;
                    return geo::BRep2d::pointAlong(piece.centreLine, s);
                }
                from += length;
            }
            return end();
        }

        double ClearanceStretches::clearanceAt(std::size_t side, double along, std::size_t stretch) const {
            const TrackStretch& mine = stretches.at(side).at(stretch);
            const Point2d point = mine.pointAt(along);
            const double halfWidth = mine.pieceAt(along).halfWidth;
            const std::size_t other = 1 - side;
            double best = std::numeric_limits<double>::infinity();
            if (copper[other]) {
                // Its copper is outside a near miss's.
                best = copper[other]->distanceTo(point);
            }
            for (const TrackStretch& theirs : stretches[other]) {
                for (const TrackPiece& piece : theirs.pieces) {
                    const double s = std::clamp(geo::BRep2d::placeNearest(piece.centreLine, point), 0.0, 1.0);
                    best = std::min(best, (geo::BRep2d::pointAlong(piece.centreLine, s) - point).magnitude() - piece.halfWidth);
                }
            }
            return best - halfWidth;
        }

        bool ViolationOrder::operator()(const Violation& a, const Violation& b) const noexcept {
            if (const auto order = a.check <=> b.check; order != 0) {
                return order < 0;
            }
            if (const auto order = a.marker <=> b.marker; order != 0) {
                return order < 0;
            }
            if (const auto order = a.items <=> b.items; order != 0) {
                return order < 0;
            }
            const auto where = [](const Location& location) {
                return std::tuple<double, double, const std::optional<std::string>&>(location.point.x(), location.point.y(), location.layer);
            };
            const auto before = [&](const Violation& x, const Violation& y) {
                return std::lexicographical_compare(x.locations.begin(), x.locations.end(), y.locations.begin(), y.locations.end(),
                                                    [&](const Location& p, const Location& q) { return where(p) < where(q); });
            };
            if (before(a, b) || before(b, a)) {
                return before(a, b);
            }
            const auto condition = [](const Violation& violation) -> std::optional<PadCondition> {
                const auto* problem = std::get_if<PadProblem>(&violation.detail);
                return problem ? std::optional(problem->condition) : std::nullopt;
            };
            if (const auto order = condition(a) <=> condition(b); order != 0) {
                return order < 0;
            }
            // Each pad number a net tie is wrong to name is wrong of its own.
            const auto fault = [](const Violation& violation) -> std::optional<NetTieFault> {
                const auto* named = std::get_if<NetTieFault>(&violation.detail);
                return named ? std::optional(*named) : std::nullopt;
            };
            if (const auto order = fault(a) <=> fault(b); order != 0) {
                return order < 0;
            }
            // So is each width of a text box: its border's, and its text's.
            const bool strokesA = std::holds_alternative<TextStrokes>(a.detail);
            const bool strokesB = std::holds_alternative<TextStrokes>(b.detail);
            if (strokesA != strokesB) {
                return strokesB;
            }
            // Two assertions an item fails are each a failure of their own.
            const auto expression = [](const Violation& violation) -> std::optional<std::string_view> {
                const auto* assertion = std::get_if<FailedAssertion>(&violation.detail);
                return assertion ? std::optional<std::string_view>(assertion->expression) : std::nullopt;
            };
            if (const auto order = expression(a) <=> expression(b); order != 0) {
                return order < 0;
            }
            // Each net class naming a missing tuning profile, which has no item or place to tell it.
            const auto missing = [](const Violation& violation) -> std::optional<std::pair<std::string_view, std::string_view>> {
                const auto* named = std::get_if<MissingProfile>(&violation.detail);
                return named ? std::optional(std::pair<std::string_view, std::string_view>(named->netClass, named->profile)) : std::nullopt;
            };
            return missing(a) < missing(b);
        }

        std::vector<ViolationGroup> groupViolations(const Report& report) {
            std::vector<ViolationGroup> out;
            const auto groups = groupsByPosition(report);
            out.reserve(groups.size());
            for (const auto& [key, positions] : groups) {
                ViolationGroup group{key.first, key.second, {}};
                group.violations.reserve(positions.size());
                for (const std::size_t position : positions) {
                    group.violations.push_back(report.violations.begin()[static_cast<std::ptrdiff_t>(position)]);
                }
                out.push_back(std::move(group));
            }
            return out;
        }

        std::string groupTitle(const ViolationGroup& group) {
            const bool one = group.violations.size() == 1;
            switch (group.check) {
                case Check::Clearance:
                    return one ? "Clearance violation" : "Clearance violations";
                case Check::ShortingItems:
                    return "Short";
                case Check::TracksCrossing:
                    return "Tracks crossing";
                default:
                    break;
            }
            if (auto title = checkTitle(group.check, one)) {
                return *title;
            }
            std::string out(to_string(group.check));
            std::ranges::replace(out, '_', ' ');
            return out;
        }

        std::string describe(const NetTieFault& fault) {
            const std::string named = "group " + std::to_string(fault.group + 1) + " names pad " + fault.number;
            return fault.repeated ? named + " twice" : named + ", which the footprint has none of";
        }

        std::string describe(const ViolationGroup& group) {
            return group.nets.empty() ? groupTitle(group) : groupTitle(group) + " in " + describeNets(group.nets);
        }

        ShortenedNets shortenNets(std::span<const std::string> nets) {
            ShortenedNets out;
            out.names.reserve(nets.size());
            for (const auto& net : nets) {
                out.names.push_back(detail::netNameDecoded(net));
            }
            // What they share only makes sense of several nets, all with names.
            if (out.names.size() < 2 || std::ranges::any_of(out.names, [](const std::string& name) { return name.empty(); })) {
                return out;
            }
            std::size_t common = out.names.front().size();
            for (const auto& name : out.names) {
                common =
                    std::min<std::size_t>(common, static_cast<std::size_t>(std::ranges::mismatch(out.names.front(), name).in1 - out.names.front().begin()));
            }
            // Up to and including a slash of the path, leaving something of each, and more
            // than the first.  What they share is in brackets alike, so the first will do.
            const std::vector<std::size_t> slashes = pathSlashes(out.names.front());
            const auto after = std::ranges::lower_bound(slashes, common);
            if (after == slashes.begin() || *std::prev(after) == 0) {
                return out;
            }
            const std::size_t slash = *std::prev(after);
            out.shared = out.names.front().substr(0, slash + 1);
            for (auto& name : out.names) {
                name.erase(0, slash + 1);
            }
            return out;
        }

        std::string describeNets(std::span<const std::string> nets,
                                 const std::function<std::string(const std::string& net, const std::string& name)>& decorate) {
            const ShortenedNets shortened = shortenNets(nets);
            const auto shown = [&](std::size_t i) -> std::string {
                const std::string& name = shortened.names[i];
                if (name.empty()) {
                    return "(no net)";
                }
                if (decorate) {
                    return decorate(nets[i], name);
                }
                return name.find(' ') == std::string::npos ? name : '"' + name + '"';
            };
            std::string out;
            const bool braced = !shortened.shared.empty();
            for (std::size_t i = 0; i < nets.size(); ++i) {
                out += (i == 0 ? "" : braced ? ", " : i + 1 == nets.size() ? " and " : ", ") + shown(i);
            }
            return braced ? shortened.shared + "{" + out + "}" : out;
        }

        std::vector<std::string> netLeaves(std::span<const std::string> nets) {
            std::vector<std::string> names;
            names.reserve(nets.size());
            // The slashes of each up to where what is shown of it starts, after the last.
            std::vector<std::vector<std::size_t>> slashes;
            slashes.reserve(nets.size());
            std::vector<std::size_t> starts(nets.size(), 0);
            const auto startAfterLast = [&](std::size_t i) { starts[i] = slashes[i].empty() ? 0 : slashes[i].back() + 1; };
            for (std::size_t i = 0; i < nets.size(); ++i) {
                const std::string& name = names.emplace_back(detail::netNameDecoded(nets[i]));
                slashes.push_back(name.starts_with('/') ? pathSlashes(name) : std::vector<std::size_t>{});
                // A name ending in a slash has no last component to show alone.
                if (!slashes[i].empty() && slashes[i].back() + 1 == name.size()) {
                    slashes[i].clear();
                }
                startAfterLast(i);
            }
            const auto shown = [&](std::size_t i) { return std::string_view(names[i]).substr(starts[i]); };
            const auto widen = [&](std::size_t i) {
                if (!slashes[i].empty()) {
                    slashes[i].pop_back();
                    startAfterLast(i);
                }
            };
            for (bool same = true; same;) {
                same = false;
                for (std::size_t i = 0; i < names.size(); ++i) {
                    for (std::size_t j = i + 1; j < names.size(); ++j) {
                        // Reading the same, until neither has any more to show.
                        if (shown(i) == shown(j) && starts[i] + starts[j] > 0) {
                            widen(i);
                            widen(j);
                            same = true;
                        }
                    }
                }
            }
            std::vector<std::string> out;
            out.reserve(names.size());
            for (std::size_t i = 0; i < names.size(); ++i) {
                out.emplace_back(shown(i));
            }
            return out;
        }

        std::string itemName(const ViolationItem& item, const Board& board) {
            return partShown(item, itemAndNet(board, item).first);
        }

        std::string_view to_string(PadCondition condition) noexcept {
            switch (condition) {
                case PadCondition::NonPositiveLand:
                    return "land with no size";
                case PadCondition::DrillTooSmall:
                    return "drill too small to make";
                case PadCondition::DrillOnSurfacePad:
                    return "drill on a surface pad";
                case PadCondition::NegativeRatio:
                    return "negative corner ratio";
                case PadCondition::ExcessiveChamfer:
                    return "chamfer over 50 percent";
                case PadCondition::TrapezoidDeltaTooLarge:
                    return "trapezoid delta larger than its land";
                case PadCondition::CustomPadNotOnePolygon:
                    return "custom pad not one polygon";
                case PadCondition::NoOuterCopper:
                    return "no outer copper";
                case PadCondition::DrillLeavesNoCopper:
                    return "drill leaves no copper";
                case PadCondition::NonPlatedDrillOffLand:
                    return "drill centre off its land";
                case PadCondition::NegativeClearance:
                    return "negative local clearance";
                case PadCondition::MaskMarginTooNegative:
                    return "mask margin too negative";
                case PadCondition::NoPasteLeft:
                    return "paste margin leaves no paste";
                case PadCondition::ExcessiveRadius:
                    return "corner radius over 50 percent";
                case PadCondition::SmdOnBothSides:
                    return "surface pad on both sides";
                case PadCondition::SmdWithWrongSideLayers:
                    return "mask or paste on the wrong side";
                case PadCondition::SmdOnlyOnInnerLayers:
                    return "surface pad only on inner layers";
                case PadCondition::ConnectorWithPaste:
                    return "connector pad with paste";
                case PadCondition::PropertyDoesNotFit:
                    return "property does not fit its pad";
            }
            return "";
        }

        std::string_view to_string(OutlineCondition condition) noexcept {
            switch (condition) {
                case OutlineCondition::Missing:
                    return "no outline";
                case OutlineCondition::Open:
                    return "not a closed shape";
                case OutlineCondition::SelfCrossing:
                    return "self-intersecting";
                case OutlineCondition::Crossing:
                    return "outlines intersect";
            }
            return "";
        }

        std::vector<std::string> layersOf(const Violation& violation) {
            std::vector<std::string> out;
            for (const auto& location : violation.locations) {
                if (location.layer && std::ranges::find(out, *location.layer) == out.end()) {
                    out.push_back(*location.layer);
                }
            }
            return out;
        }

        std::string layerName(const std::string& layer, const Board& board) {
            const auto found = std::ranges::find(board.layers(), layer, &board::LayerDefinition::name);
            return found != board.layers().end() ? found->shownName() : layer;
        }

        MeasurementText measurementText(const Measurement& measurement) {
            const std::int64_t measured = std::llround(measurement.measured * 1e6);
            const std::int64_t required = std::llround(measurement.required * 1e6);
            // Two places, or as many more as tell them apart.
            std::int64_t step = 10'000;
            while (step > 1 && roundedTo(measured, step) == roundedTo(required, step)) {
                step /= 10;
            }
            const std::string unit = measurement.unit == Unit::Millimetres ? "mm" : measurement.unit == Unit::Degrees ? "\xC2\xB0" : "";
            return {shownMillionths(roundedTo(measured, step)) + unit, shownMillionths(roundedTo(required, step)) + unit, sourceShown(measurement.source)};
        }

        Totals totals(const Report& report) noexcept {
            Totals out;
            for (const auto& violation : report.violations) {
                if (violation.exclusion) {
                    ++out.excluded;
                } else if (violation.severity == Severity::Error) {
                    ++out.errors;
                } else if (violation.severity == Severity::Warning) {
                    ++out.warnings;
                } else {
                    ++out.ignored;
                }
            }
            return out;
        }

        std::string_view to_string(Unavailability reason) noexcept {
            switch (reason) {
                case Unavailability::NeedsSchematic:
                    return "needs_schematic";
                case Unavailability::NeedsLibraries:
                    return "needs_libraries";
                case Unavailability::NeedsStackup:
                    return "needs_stackup";
                case Unavailability::NeedsGeneratedData:
                    return "needs_generated_data";
                case Unavailability::NotImplemented:
                    return "not_implemented";
            }
            return "";
        }

        Json encode(const Report& report, const Board& board) {
            const Totals counted = totals(report);
            Json violations = Json::array();
            for (const auto& violation : report.violations) {
                violations.push_back(encoded(violation, board));
            }
            Json groups = Json::array();
            for (const auto& [key, positions] : groupsByPosition(report)) {
                Json nets = Json::array();
                for (const auto& net : key.second) {
                    nets.push_back(net);
                }
                Json members = Json::array();
                for (const std::size_t position : positions) {
                    members.push_back(position);
                }
                groups.push_back(Json{
                    {"check", std::string(to_string(key.first))},
                    {"nets", std::move(nets)},
                    {"description", describe(ViolationGroup{key.first, key.second, {}})},
                    {"violations", std::move(members)}});
            }
            Json skipped = Json::array();
            for (const auto& check : report.skipped) {
                skipped.push_back(Json{{"check", std::string(to_string(check.check))}, {"reason", std::string(to_string(check.reason))}});
            }
            Json warnings = Json::array();
            for (const auto& warning : report.warnings) {
                warnings.push_back(warning.message);
            }
            Json out = Json::object();
            out["fills"] = report.measured == MeasuredFills::Latest ? "latest" : "authoritative";
            out["totals"] = Json{{"errors", counted.errors}, {"warnings", counted.warnings}, {"ignored", counted.ignored}, {"excluded", counted.excluded}};
            out["violations"] = std::move(violations);
            out["groups"] = std::move(groups);
            out["skipped"] = std::move(skipped);
            out["warnings"] = std::move(warnings);
            return out;
        }

        std::string describe(const Violation& violation, const Board& board) {
            std::string out;
            switch (violation.check) {
                case Check::Clearance:
                    out = "Clearance violation";
                    break;
                case Check::ShortingItems:
                    out = "Items shorting two nets";
                    break;
                case Check::TracksCrossing:
                    out = "Tracks crossing";
                    break;
                default:
                    if (auto title = checkTitle(violation.check, true)) {
                        out = std::move(*title);
                        break;
                    }
                    out = std::string(to_string(violation.check));
                    std::ranges::replace(out, '_', ' ');
                    break;
            }
            // Those it names in brief, where it does.
            std::vector<const ViolationItem*> named;
            for (std::size_t i : violation.principal) {
                if (i < violation.items.size()) {
                    named.push_back(&violation.items[i]);
                }
            }
            if (violation.principal.empty()) {
                for (const ViolationItem& item : violation.items) {
                    named.push_back(&item);
                }
            }
            for (std::size_t i = 0; i < named.size(); ++i) {
                out += (i == 0 ? ": " : i + 1 == named.size() ? " and " : ", ") + itemShown(board, *named[i]);
            }
            const std::vector<std::string> layers = layersOf(violation);
            for (std::size_t i = 0; i < layers.size(); ++i) {
                const std::string name = layerName(layers[i], board);
                out += (i == 0 ? " on " : i + 1 == layers.size() ? " and " : ", ") + (name.find(' ') == std::string::npos ? name : '"' + name + '"');
            }
            if (violation.measurement) {
                const MeasurementText text = measurementText(*violation.measurement);
                out += ": " + text.measured + (violation.measurement->maximum ? ", at most " : ", at least ") + text.required + " required by " + text.source;
            }
            if (const auto* problem = std::get_if<PadProblem>(&violation.detail)) {
                out += ": " + std::string(to_string(problem->condition));
            }
            if (const auto* assertion = std::get_if<FailedAssertion>(&violation.detail)) {
                out += ": " + assertion->expression;
            }
            if (const auto* fault = std::get_if<NetTieFault>(&violation.detail)) {
                out += ": net tie " + describe(*fault);
            }
            if (const auto* outline = std::get_if<OutlineProblem>(&violation.detail)) {
                out += ": " + std::string(to_string(outline->condition));
            }
            if (const auto* disallowed = std::get_if<DisallowedKind>(&violation.detail)) {
                out += ": " + std::string(customRules::to_string(disallowed->kind)) + " not allowed";
            }
            if (const auto* missing = std::get_if<MissingProfile>(&violation.detail)) {
                out += ": net class " + missing->netClass + " names tuning profile " + missing->profile + ", which the project has not got";
            }
            return out;
        }

    }  // namespace drc

    namespace detail {

        /// A net's name with `{slash}` and the like as the characters they stand for.  *The
        /// specification gives these spellings for symbol library files, and none for net
        /// names, which KiCad writes them in too.  `{tab}` and `{return}` stay as they are,
        /// as they would break a line.
        std::string netNameDecoded(std::string_view name) {
            static constexpr std::array<std::pair<std::string_view, char>, 7> spellings = {
                {{"{slash}", '/'}, {"{backslash}", '\\'}, {"{dblquote}", '"'}, {"{lt}", '<'}, {"{gt}", '>'}, {"{bar}", '|'}, {"{colon}", ':'}}};
            std::string out;
            while (!name.empty()) {
                char next = name.front();
                std::size_t taken = 1;
                for (const auto& [spelling, character] : spellings) {
                    if (name.starts_with(spelling)) {
                        next = character;
                        taken = spelling.size();
                        break;
                    }
                }
                out += next;
                name.remove_prefix(taken);
            }
            return out;
        }

        /// A footprint's reference as stored; "?" without one.
        std::string footprintReference(const Board& board, std::size_t item) {
            if (item < board.items().size()) {
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&board.items()[item])) {
                    for (const auto& child : footprint->footprint.items) {
                        if (const auto* field = qicad::getIf<board::FootprintProperty>(&child); field && field->name == "Reference") {
                            return field->attributes.text.text;
                        }
                    }
                }
            }
            return "?";
        }

        drc::Fallbacks fallbacksOf(const Project* project) {
            drc::Fallbacks out;
            if (!project) {
                return out;
            }
            if (project->netSettings()) {
                out.netSettings = *project->netSettings();
            }
            if (project->boardSettings() && project->boardSettings()->designSettings) {
                const auto& settings = *project->boardSettings()->designSettings;
                if (settings.rules) {
                    out.projectLimits = *settings.rules;
                }
                if (settings.defaults && settings.defaults->zones) {
                    out.zoneClearance = settings.defaults->zones->minClearance;
                }
            }
            out.tuningProfiles = project->tuningProfiles();
            return out;
        }

    }  // namespace detail

}  // namespace qicad
