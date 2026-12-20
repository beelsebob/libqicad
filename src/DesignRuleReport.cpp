/// @file
/// Design rule reports in the form KiCad writes them to a file: drc::reportFile().
///
/// The form is taken from a report KiCad wrote, which the specification does not give.
/// What that report shows none of is marked * where it is decided here: the titles of
/// most checks, what most measured bounds are called, how most items are named, and
/// how ignored and excluded violations are listed.
#include "QiCad/DesignRules.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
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
#include <variant>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/Layers.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"

namespace qicad {

    namespace {

        using drc::Check;
        using SourceKind = drc::RequirementSource::Kind;

        /// What violations of `check` are called.  *Those the report this form is taken from
        /// shows are its own; the others are this library's.
        std::string_view titleOf(Check check) noexcept {
            switch (check) {
                case Check::UnconnectedItems:
                    return "Missing connection between items";
                case Check::ShortingItems:
                    return "Items shorting two nets";
                case Check::TracksCrossing:
                    return "Tracks crossing";
                case Check::ItemsNotAllowed:
                    return "Items not allowed";
                case Check::TextOnEdgeCuts:
                    return "Text on the board edge layer";
                case Check::Clearance:
                    return "Clearance violation";
                case Check::HoleClearance:
                    return "Hole clearance violation";
                case Check::CopperEdgeClearance:
                    return "Board edge clearance violation";
                case Check::Creepage:
                    return "Creepage violation";
                case Check::CopperOutsideBoard:
                    return "Copper outside the board";
                case Check::IsolatedCopper:
                    return "Isolated copper";
                case Check::CopperSliver:
                    return "Copper sliver";
                case Check::StarvedThermal:
                    return "Starved thermal relief";
                case Check::ViaDangling:
                    return "Via is not connected or connected on only one layer";
                case Check::TrackDangling:
                    return "Track has unconnected end";
                case Check::HoleToHole:
                    return "Drilled hole too close to other hole";
                case Check::HolesCoLocated:
                    return "Drilled holes co-located";
                case Check::TrackWidth:
                    return "Track width";
                case Check::TrackAngle:
                    return "Track angle";
                case Check::TrackSegmentLength:
                    return "Track segment length";
                case Check::AnnularWidth:
                    return "Annular width";
                case Check::DrillOutOfRange:
                    return "Drill out of range";
                case Check::MicroviaDrillOutOfRange:
                    return "Microvia drill out of range";
                case Check::ViaDiameter:
                    return "Via diameter";
                case Check::HoleAspectRatio:
                    return "Hole aspect ratio too high";
                case Check::ConnectionWidth:
                    return "Copper connection too narrow";
                case Check::Padstack:
                    return "Questionable pad";
                case Check::PadstackInvalid:
                    return "Invalid pad";
                case Check::ThroughHolePadWithoutHole:
                    return "Through-hole pad without a hole";
                case Check::MalformedMicroviaStackSpan:
                    return "Malformed microvia stack";
                case Check::MicroviaStackDepth:
                    return "Microvia stack too deep";
                case Check::MicroviaStackNotFilled:
                    return "Stacked microvia not filled";
                case Check::MicroviaCrossesCore:
                    return "Microvia crossing a core";
                case Check::CourtyardsOverlap:
                    return "Courtyards overlap";
                case Check::MalformedCourtyard:
                    return "Footprint has malformed courtyard";
                case Check::PthInsideCourtyard:
                    return "Plated hole inside a courtyard";
                case Check::NpthInsideCourtyard:
                    return "Non-plated hole inside a courtyard";
                case Check::MissingCourtyard:
                    return "Footprint has no courtyard defined";
                case Check::ItemOnDisabledLayer:
                    return "Item on a disabled layer";
                case Check::InvalidOutline:
                    return "Board has malformed outline";
                case Check::SilkscreenOverlap:
                    return "Silkscreen clearance";
                case Check::SilkscreenOverCopper:
                    return "Silkscreen clipped by solder mask";
                case Check::SilkscreenEdgeClearance:
                    return "Silkscreen too near the board edge";
                case Check::TextHeight:
                    return "Text height out of range";
                case Check::LineWidth:
                    return "Line width out of range";
                case Check::SolderMaskBridge:
                    return "Solder mask aperture bridges items with different nets";
                case Check::LengthOutOfRange:
                    return "Length out of range";
                case Check::NetChainStubLength:
                    return "Net chain stub too long";
                case Check::NetChainReturnPath:
                    return "Net chain return path broken";
                case Check::NetChainTuningProfiles:
                    return "Net chain tuning profiles";
                case Check::SkewOutOfRange:
                    return "Skew out of range";
                case Check::TooManyVias:
                    return "Too many vias";
                case Check::DifferentialPairGapOutOfRange:
                    return "Differential pair gap out of range";
                case Check::DifferentialPairUncoupledLengthTooLong:
                    return "Differential pair uncoupled length too long";
                case Check::MirroredTextOnFrontLayer:
                    return "Mirrored text on a front layer";
                case Check::NonmirroredTextOnBackLayer:
                    return "Text not mirrored on a back layer";
                case Check::Footprint:
                    return "Malformed net tie";
                case Check::FootprintTypeMismatch:
                    return "Footprint component type doesn't match footprint pads";
                case Check::FootprintScaledWithPads:
                    return "Footprint with pads is scaled";
                case Check::DuplicateFootprints:
                    return "Duplicate footprints";
                case Check::MissingFootprint:
                    return "Missing footprint";
                case Check::ExtraFootprint:
                    return "Footprint not in the schematic";
                case Check::NetConflict:
                    return "Pad net doesn't match the schematic";
                case Check::FootprintSymbolMismatch:
                    return "Footprint doesn't match its symbol";
                case Check::FootprintSymbolFieldMismatch:
                    return "Footprint fields don't match its symbol's";
                case Check::FootprintFiltersMismatch:
                    return "Footprint doesn't match symbol's footprint filters";
                case Check::TuningProfileTrackGeometries:
                    return "Tuning profile track geometries";
                case Check::TrackNotCenteredOnVia:
                    return "Track endpoint not centered on via";
                case Check::LibraryFootprintIssues:
                    return "Library footprint issues";
                case Check::LibraryFootprintMismatch:
                    return "Footprint doesn't match copy in library";
                case Check::UnresolvedVariable:
                    return "Unresolved text variable";
                case Check::AssertionFailure:
                    return "Assertion failed";
                case Check::GenericWarning:
                    return "Warning";
                case Check::GenericError:
                    return "Error";
                case Check::MissingTuningProfile:
                    return "Missing tuning profile";
                case Check::TrackOnPostMachinedLayer:
                    return "Track on a post-machined layer";
                case Check::ViaStitchOverlap:
                    return "Stitching vias overlap";
                case Check::PhysicalClearance:
                    return "Physical clearance violation";
                case Check::PhysicalHoleClearance:
                    return "Physical hole clearance violation";
            }
            return "";
        }

        /// Whether violations of `check` are footprints at odds with the schematic, which the
        /// report lists apart as footprint errors: the specification's schematic parity checks.
        bool footprintError(Check check) noexcept {
            switch (check) {
                case Check::DuplicateFootprints:
                case Check::MissingFootprint:
                case Check::ExtraFootprint:
                case Check::NetConflict:
                case Check::FootprintSymbolMismatch:
                case Check::FootprintSymbolFieldMismatch:
                    return true;
                default:
                    return false;
            }
        }

        /// What a violation is listed as, those listed first being the least.
        enum class Listing {
            Error,
            Warning,
            Ignored,
            Excluded
        };

        Listing listingOf(const drc::Violation& violation) {
            if (violation.exclusion) {
                return Listing::Excluded;
            }
            return violation.severity == Severity::Error ? Listing::Error : violation.severity == Severity::Warning ? Listing::Warning : Listing::Ignored;
        }

        /// The order the report lists ignored checks in.  KiCad lists them in the order it
        /// registers its checks, which the specification leaves unsaid and does not promise to
        /// keep.  These six are in the order a report KiCad wrote lists them, in the places this
        /// library's order has them; *every other check is where that order has it.
        std::vector<Check> ignoredOrder() {
            static constexpr std::array<Check, 6> listed = {Check::MissingCourtyard,         Check::TrackNotCenteredOnVia, Check::TuningProfileTrackGeometries,
                                                            Check::FootprintFiltersMismatch, Check::FootprintTypeMismatch, Check::LibraryFootprintMismatch};
            const std::span<const Check> every = drc::allChecks();
            std::vector<Check> out(every.begin(), every.end());
            auto next = listed.begin();
            for (Check& check : out) {
                if (std::ranges::find(listed, check) != listed.end()) {
                    check = *next++;
                }
            }
            return out;
        }

        /// Where violations of `check` go among others of their severity.  KiCad lists checks in
        /// no particular order; to compare reports, these go in the order one of KiCad's showed,
        /// *then the rest by identifier.  A via left dangling goes among the tracks left
        /// dangling, which KiCad finds in the same walk over the tracks, routed arcs and vias,
        /// listing them in the order it finds them.
        std::pair<std::size_t, std::string_view> groupOf(Check check) noexcept {
            static constexpr std::array<Check, 14> shown = {
                Check::AnnularWidth,
                Check::ItemsNotAllowed,
                Check::Clearance,
                Check::ShortingItems,
                Check::HoleClearance,
                Check::CourtyardsOverlap,
                Check::TrackWidth,
                Check::ViaDiameter,
                Check::SolderMaskBridge,
                Check::DifferentialPairGapOutOfRange,
                Check::ViaDangling,
                Check::LineWidth,
                Check::SilkscreenOverCopper,
                Check::UnconnectedItems};
            const Check grouped = check == Check::TrackDangling ? Check::ViaDangling : check;
            const auto at = static_cast<std::size_t>(std::ranges::find(shown, grouped) - shown.begin());
            return {at, at < shown.size() ? std::string_view{} : drc::to_string(check)};
        }

        /// Whether `a` is listed before `b` in their section of the report.  As the specification
        /// orders a report: missing connections after all else, and in each of those blocks
        /// errors, then warnings, then the excluded, *those at ignore severity coming before the
        /// excluded.
        ///
        /// Within those, KiCad lists violations in the order its checks find them, which new
        /// results cannot wholly recover.  For now, to match its reports as closely as can be:
        /// by check (groupOf), then by where their items are in the file, the order the specification
        /// gives for dangling tracks and vias and that reports show for others too; *then by the
        /// marker's items, its layer and its point, those with no marker after those with one, and
        /// otherwise as the report has them.  A more sensible order is to replace this one.
        bool listedBefore(const drc::Violation* a, const drc::Violation* b) {
            const auto band = [](const drc::Violation* violation) { return std::pair{violation->check == Check::UnconnectedItems, listingOf(*violation)}; };
            if (const auto order = band(a) <=> band(b); order != 0) {
                return order < 0;
            }
            if (const auto order = groupOf(a->check) <=> groupOf(b->check); order != 0) {
                return order < 0;
            }
            const auto inFile = [](const drc::Violation* violation) { return violation->items | std::views::transform(&drc::ViolationItem::reference); };
            if (std::ranges::lexicographical_compare(inFile(a), inFile(b))) {
                return true;
            }
            if (std::ranges::lexicographical_compare(inFile(b), inFile(a))) {
                return false;
            }
            if (!a->marker || !b->marker) {
                return a->marker.has_value() && !b->marker.has_value();
            }
            const drc::Marker& p = *a->marker;
            const drc::Marker& q = *b->marker;
            return std::tie(p.items, p.layer, p.xNanometres, p.yNanometres) < std::tie(q.items, q.layer, q.xNanometres, q.yNanometres);
        }

        /// `value` to four places, as the report gives lengths and positions, never `-0.0000`.
        std::string fourPlaces(double value) {
            std::string out = std::format("{:.4f}", value);
            return out == "-0.0000" ? "0.0000" : out;
        }

        std::string millimetres(double value) {
            return fourPlaces(value) + " mm";
        }

        /// A measured value or bound in its unit.  *The report this form is taken from shows
        /// millimetres alone.
        std::string valueShown(double value, drc::Unit unit) {
            switch (unit) {
                case drc::Unit::Millimetres:
                    return millimetres(value);
                case drc::Unit::Picoseconds:
                    return fourPlaces(value) + " ps";
                case drc::Unit::Degrees:
                    return fourPlaces(value) + " deg";
                case drc::Unit::Count:
                    return std::to_string(std::llround(value));
                case drc::Unit::Ratio:
                    return fourPlaces(value);
            }
            return fourPlaces(value);
        }

        /// What a bound of `check` is called, a maximum or else a minimum.  *Beyond those of
        /// clearance, hole_clearance, annular_width, track_width, via_diameter, hole_to_hole and
        /// diff_pair_gap_out_of_range, which the report this form is taken from shows.
        std::string_view boundName(const drc::Violation& violation, bool maximum) noexcept {
            switch (violation.check) {
                case Check::Clearance:
                case Check::SilkscreenOverlap:
                case Check::SilkscreenOverCopper:
                case Check::SilkscreenEdgeClearance:
                    return "clearance";
                case Check::HoleClearance:
                    return "hole clearance";
                case Check::PhysicalClearance:
                    return "physical clearance";
                case Check::PhysicalHoleClearance:
                    return "physical hole clearance";
                case Check::CopperEdgeClearance:
                    return "edge clearance";
                case Check::CourtyardsOverlap:
                    return "courtyard clearance";
                case Check::AnnularWidth:
                    return maximum ? "max annular width" : "min annular width";
                case Check::TrackWidth:
                    return maximum ? "max width" : "min width";
                case Check::ViaDiameter:
                    return maximum ? "max diameter" : "min diameter";
                case Check::DrillOutOfRange:
                case Check::MicroviaDrillOutOfRange:
                    return maximum ? "max drill" : "min drill";
                case Check::HoleAspectRatio:
                    return maximum ? "max aspect ratio" : "min aspect ratio";
                case Check::TrackSegmentLength:
                case Check::LengthOutOfRange:
                    return maximum ? "max length" : "min length";
                case Check::TrackAngle:
                    return maximum ? "max angle" : "min angle";
                case Check::TextHeight:
                    return maximum ? "max height" : "min height";
                case Check::LineWidth:
                    if (std::holds_alternative<drc::TextStrokes>(violation.detail)) {
                        return maximum ? "max thickness" : "min thickness";
                    }
                    return maximum ? "max width" : "min width";
                case Check::ConnectionWidth:
                    return "min connection width";
                case Check::StarvedThermal:
                    return "min spoke count";
                case Check::MicroviaStackDepth:
                    return "max stack depth";
                case Check::DifferentialPairGapOutOfRange:
                    return maximum ? "maximum gap" : "minimum gap";
                case Check::DifferentialPairUncoupledLengthTooLong:
                    return "max uncoupled length";
                case Check::SkewOutOfRange:
                    return maximum ? "max skew" : "min skew";
                case Check::TooManyVias:
                    return maximum ? "max via count" : "min via count";
                default:
                    return maximum ? "max" : "min";
            }
        }

        /// What set a bound, as a violation's title gives it: `rule 'wide'`, `netclass 'Default'`,
        /// `board setup constraints`.  *Pads', footprints' and zones' own clearances, and net
        /// ties', are this library's: the report this form is taken from shows none.
        std::string sourceInTitle(const drc::RequirementSource& source, Check check) {
            switch (source.kind) {
                case SourceKind::Rule:
                    // As the report this form is taken from names a differential pair's.
                    return check == Check::DifferentialPairGapOutOfRange ? source.name : "rule '" + source.name + "'";
                case SourceKind::NetClass:
                    return "netclass '" + source.name + "'";
                case SourceKind::Project:
                case SourceKind::BuiltIn:
                    return "board setup constraints";
                case SourceKind::Pad:
                case SourceKind::Footprint:
                case SourceKind::Zone:
                    return "local override";
                case SourceKind::NetTie:
                    return "net tie";
            }
            return "";
        }

        /// The zone `reference` is, if it is one.
        const board::ZoneItem* zoneAt(const Board& board, const board::ItemReference& reference) {
            if (reference.item >= board.items().size()) {
                return nullptr;
            }
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::getIf<board::ZoneItem>(&item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint && *reference.child < footprint->footprint.items.size() ? qicad::getIf<board::ZoneItem>(&footprint->footprint.items[*reference.child])
                                                                                    : nullptr;
        }

        /// Whether `item` is a rule area.
        bool ruleAreaItem(const drc::ViolationItem& item, const Board& board) {
            const board::ZoneItem* zone = zoneAt(board, item.reference);
            return zone && detail::ruleArea(*zone);
        }

        /// The keepout an item is not allowed in, as the report calls it, if it is one of the
        /// violation's items: `keepout area of J1`.  *A named one, `keepout area 'name'`.
        std::optional<std::string> keepoutOf(const drc::Violation& violation, const Board& board) {
            if (violation.check != Check::ItemsNotAllowed) {
                return std::nullopt;
            }
            for (const auto& item : violation.items) {
                if (!ruleAreaItem(item, board)) {
                    continue;
                }
                const board::ZoneItem& zone = *zoneAt(board, item.reference);
                std::string out = "keepout area";
                if (!zone.name.empty()) {
                    out += " '" + zone.name + "'";
                }
                if (item.reference.child) {
                    out += " of " + detail::footprintReference(board, item.reference.item);
                }
                return out;
            }
            return std::nullopt;
        }

        /// The rule a violation breaks, as its rule line gives it, or none where that is
        /// `Local override`, which it is for what no rule or setting decides.
        std::optional<std::string> ruleOf(const drc::Violation& violation, const Board& board) {
            // The rule selected, where that is not what set the bound broken.
            const drc::RequirementSource* source = violation.measurement ? (violation.measurement->rule ? &*violation.measurement->rule : &violation.measurement->source)
                                                                         : violation.source ? &*violation.source : nullptr;
            if (!source) {
                if (violation.check == Check::SolderMaskBridge) {
                    return "board setup solder mask min width";
                }
                return keepoutOf(violation, board);
            }
            switch (source->kind) {
                case SourceKind::Rule:
                    return source->name;
                case SourceKind::NetClass:
                    return "netclass '" + source->name + "'";
                case SourceKind::Project:
                case SourceKind::BuiltIn:
                    // The setting it is, for the checks the report this form is taken from shows
                    // it of.  The board's minimum text applies on silk alone.
                    switch (violation.check) {
                        case Check::HoleClearance:
                            return "board setup constraints hole";
                        case Check::SilkscreenOverlap:
                            return "board setup constraints silk";
                        case Check::CourtyardsOverlap:
                            return "board setup constraints courtyard";
                        case Check::SilkscreenOverCopper:
                            // The mask's zero floor, where no rule selects a clearance, is no setting.
                            return std::nullopt;
                        case Check::LineWidth:
                            return "board setup constraints silk line width";
                        case Check::TextHeight:
                            return "board setup constraints silk text height";
                        default:
                            return "board setup constraints";
                    }
                case SourceKind::NetTie:
                    return "net tie";
                case SourceKind::Pad:
                case SourceKind::Footprint:
                case SourceKind::Zone:
                    break;
            }
            return std::nullopt;
        }

        /// The layer of a violation's first location, if it has one.
        std::optional<std::string> layerOf(const drc::Violation& violation) {
            return violation.locations.empty() ? std::nullopt : violation.locations.front().layer;
        }

        /// What sets a violation apart, to go in brackets after its title: its figures, the
        /// nets it shorts, why an outline is malformed; none if nothing does.
        std::optional<std::string> detailOf(const drc::Violation& violation, const Board& board) {
            if (violation.measurement) {
                const drc::Measurement& measurement = *violation.measurement;
                return std::format("{} {} {}; actual {}", sourceInTitle(measurement.source, violation.check), boundName(violation, measurement.maximum),
                                   valueShown(measurement.required, measurement.unit), valueShown(measurement.measured, measurement.unit));
            }
            if (violation.check == Check::CopperSliver) {
                const std::optional<std::string> layer = layerOf(violation);
                return layer ? std::optional(drc::layerName(*layer, board)) : std::nullopt;
            }
            // Only a face of outlines is too thin with nothing measured.
            if (violation.check == Check::LineWidth) {
                return "TrueType font characters with insufficient stroke weight";
            }
            return std::visit(
                [&](const auto& detail) -> std::optional<std::string> {
                    using T = std::decay_t<decltype(detail)>;
                    if constexpr (std::is_same_v<T, drc::NetMismatch>) {
                        return "nets " + detail.expected + " and " + detail.actual;
                    } else if constexpr (std::is_same_v<T, drc::OutlineProblem> || std::is_same_v<T, drc::PadProblem>) {
                        return std::string(drc::to_string(detail.condition));
                    } else if constexpr (std::is_same_v<T, drc::FailedAssertion>) {
                        return detail.expression;
                    } else if constexpr (std::is_same_v<T, drc::NetTieFault>) {
                        return "net tie " + drc::describe(detail);
                    } else if constexpr (std::is_same_v<T, drc::UnresolvedVariable>) {
                        return "${" + detail.name + "}";
                    } else if constexpr (std::is_same_v<T, drc::MissingProfile>) {
                        return "netclass '" + detail.netClass + "', tuning profile '" + detail.profile + "'";
                    } else if constexpr (std::is_same_v<T, drc::DisallowedKind>) {
                        if (auto keepout = keepoutOf(violation, board)) {
                            return keepout;
                        }
                        return violation.source ? sourceInTitle(*violation.source, violation.check) : std::string(customRules::to_string(detail.kind)) + " not allowed";
                    } else {
                        return std::nullopt;
                    }
                },
                violation.detail);
        }

        /// What a violation of `violation`'s check is called: for a solder mask bridge, of the
        /// side it is on.
        std::string titleShown(const drc::Violation& violation) {
            const std::string title(titleOf(violation.check));
            if (violation.check == Check::SolderMaskBridge) {
                const std::optional<std::string> layer = layerOf(violation);
                if (layer == "F.Mask") {
                    return "Front s" + title.substr(1);
                }
                if (layer == "B.Mask") {
                    return "Back s" + title.substr(1);
                }
            }
            return title;
        }

        /// Layers in a list: `F.Cu`, *`F.Cu and B.Cu`, `F.Cu, B.Cu and 3 more`.
        std::string layersShown(const std::vector<std::string>& layers, const Board& board) {
            if (layers.empty()) {
                return {};
            }
            const std::string first = drc::layerName(layers[0], board);
            if (layers.size() == 1) {
                return first;
            }
            const std::string second = drc::layerName(layers[1], board);
            return layers.size() == 2 ? first + " and " + second : std::format("{}, {} and {} more", first, second, layers.size() - 2);
        }

        /// The copper layers `names` takes, wildcards spelled out, in the order of their numbers
        /// in the board's layer table, which puts B.Cu after F.Cu, as the report this form is
        /// taken from does.  Without any, as on a board with no table, the others it names.
        std::vector<std::string> layersNamed(const StringList& names, const Board& board) {
            std::vector<std::string> out;
            for (const std::string& layer : detail::copperStack(board)) {
                if (detail::takesLayer(names, layer)) {
                    out.push_back(layer);
                }
            }
            if (out.empty()) {
                std::ranges::copy_if(names, std::back_inserter(out), [](const std::string& name) { return !name.contains('*') && !name.contains('&'); });
            }
            const auto number = [&](const std::string& layer) {
                const auto found = std::ranges::find(board.layers(), layer, &board::LayerDefinition::name);
                return found == board.layers().end() ? std::numeric_limits<std::int64_t>::max() : found->id;
            };
            std::ranges::stable_sort(out, {}, number);
            return out;
        }

        /// What text shows, as an item's name gives it: in single quotes, to the end of its
        /// first line, *then `...` if that leaves some out.
        std::string textShown(std::string_view text) {
            const std::size_t end = text.find_first_of("\r\n");
            return "'" + std::string(text.substr(0, end)) + (end == std::string_view::npos ? "'" : "...'");
        }

        /// What a field shows, as its name gives it: in parentheses, *to the end of its first
        /// line, then `...` if that leaves some out.
        std::string fieldShown(std::string_view text) {
            const std::size_t end = text.find_first_of("\r\n");
            return "(" + std::string(text.substr(0, end)) + (end == std::string_view::npos ? ")" : "...)");
        }

        /// What a graphic's shape is called.  *But for a segment, which the report this form is
        /// taken from shows.
        std::string_view shapeName(const board::GraphicShape& shape) {
            return std::visit(
                [](const auto& geometry) -> std::string_view {
                    using T = std::decay_t<decltype(geometry)>;
                    if constexpr (std::is_same_v<T, geo::Line2d>) {
                        return "Segment";
                    } else if constexpr (std::is_same_v<T, geo::Box2d> || std::is_same_v<T, geo::RoundBox2d>) {
                        return "Rectangle";
                    } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                        return "Circle";
                    } else if constexpr (std::is_same_v<T, geo::Arc2d>) {
                        return "Arc";
                    } else if constexpr (std::is_same_v<T, geo::BRep2d>) {
                        return "Polygon";
                    } else if constexpr (std::is_same_v<T, geo::Bezier2d>) {
                        return "Bezier curve";
                    } else if constexpr (std::is_same_v<T, geo::Ellipse2d>) {
                        return "Ellipse";
                    } else {
                        return "Elliptical arc";
                    }
                },
                shape);
        }

        /// An item as the report names it: what it is, its net in brackets, the footprint it is
        /// of and where it is, as `Pad 2 [HV_{R}] of R42 on F.Cu` or `Track [GND] on F.Cu, length
        /// 1.1428 mm`.  *Those the report this form is taken from shows no example of are this
        /// library's: arcs, blind, buried and micro vias, graphics other than segments, text
        /// other than the board's and Value fields, text boxes, tables, dimensions, barcodes,
        /// images, targets and rule areas.
        std::string itemShown(const drc::ViolationItem& item, const Board& board) {
            const board::ItemReference& reference = item.reference;
            if (reference.item >= board.items().size()) {
                return "Item";
            }
            const std::string net = item.net.empty() ? std::string() : " [" + detail::netNameDecoded(item.net) + "]";
            const std::string of = reference.child ? " of " + detail::footprintReference(board, reference.item) : std::string();
            const std::optional<std::string> layer = detail::soleLayerOf(board, reference);
            const std::string on = layer ? " on " + drc::layerName(*layer, board) : std::string();
            const auto onLayers = [&](const StringList& names) {
                const std::vector<std::string> layers = layersNamed(names, board);
                return layers.empty() ? std::string() : " on " + layersShown(layers, board);
            };
            const auto named = [](const std::string& name) { return name.empty() ? std::string() : " '" + name + "'"; };
            const auto shown = [&](const auto& value) -> std::string {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::SegmentItem>) {
                    return "Track" + net + on + ", length " + millimetres(std::hypot(value.end.x(), value.end.y()));
                } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                    return "Track (arc)" + net + on + ", length " + millimetres(value.arc.length());
                } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                    static constexpr std::array<std::string_view, 4> kinds = {"Via", "Blind via", "Buried via", "Microvia"};
                    const std::vector<std::string> stack = detail::copperStack(board);
                    const std::string start = value.layers ? value.layers->start : stack.empty() ? "F.Cu" : stack.front();
                    const std::string end = value.layers ? value.layers->end : stack.empty() ? "B.Cu" : stack.back();
                    return std::string(kinds[static_cast<std::size_t>(value.type)]) + net + " on " + drc::layerName(start, board) + " - " + drc::layerName(end, board);
                } else if constexpr (std::is_same_v<T, board::PadItem>) {
                    const std::string number = value.number.empty() ? std::string() : " " + value.number;
                    switch (value.type) {
                        case board::PadType::ThroughHole:
                            return "PTH pad" + number + net + of;
                        case board::PadType::NonPlatedThroughHole:
                            return "NPTH pad" + number + net + of;
                        case board::PadType::Smd:
                        case board::PadType::Connect:
                        case board::PadType::NonComponent:
                            break;
                    }
                    return "Pad" + number + net + of + onLayers(value.layers);
                } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                    if (value.attributes && value.attributes->teardrop) {
                        return "Teardrop" + net + of + onLayers(value.layers);
                    }
                    if (detail::ruleArea(value)) {
                        return "Rule area" + named(value.name) + of + onLayers(value.layers);
                    }
                    return "Zone" + named(value.name) + net + of + onLayers(value.layers) + ", priority " + std::to_string(value.priority.value_or(0));
                } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                    return std::string(shapeName(value.shape)) + net + of + on;
                } else if constexpr (std::is_same_v<T, board::TextItem>) {
                    return "PCB text " + textShown(item.text) + on;
                } else if constexpr (std::is_same_v<T, board::FootprintText>) {
                    return "Footprint text " + textShown(item.text) + of + on;
                } else if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                    // As `Value field of TP10 (DS1 HV IRQ)`, with no layer.
                    return value.name + " field" + of + " " + fieldShown(item.text);
                } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                    return (reference.child ? "Footprint text box " : "PCB text box ") + textShown(item.text) + of + on;
                } else if constexpr (std::is_same_v<T, board::TableItem>) {
                    return (reference.cell ? "Table cell " + textShown(item.text) : std::string("Table")) + of + on;
                } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                    return "Dimension" + of + on;
                } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                    return "Barcode" + of + on;
                } else if constexpr (std::is_same_v<T, board::ImageItem>) {
                    return "Reference image" + of + on;
                } else if constexpr (std::is_same_v<T, board::TargetItem>) {
                    return "Target" + on;
                } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                    return "Footprint " + detail::footprintReference(board, reference.item);
                } else if constexpr (std::is_same_v<T, board::GeneratedItem>) {
                    return value.type == "via_stack" ? "Via stack" : "Generated item";
                } else if constexpr (std::is_same_v<T, board::ReferencePointItem>) {
                    return "Reference point" + of;
                } else {
                    return "Item";
                }
            };
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::visit(shown, top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint && *reference.child < footprint->footprint.items.size() ? qicad::visit(shown, footprint->footprint.items[*reference.child]) : "Item";
        }

        /// Writes `violation` to `out`.
        void write(std::string& out, const drc::Violation& violation, const Board& board) {
            out += "[" + std::string(drc::to_string(violation.check)) + "]: " + titleShown(violation);
            if (const auto detail = detailOf(violation, board)) {
                out += " (" + *detail + ")";
            }
            out += "\n    ";
            const std::optional<std::string> rule = ruleOf(violation, board);
            out += rule ? "Rule: " + *rule : std::string("Local override");
            // *Excluded in place of a severity, and why if it says.
            if (violation.exclusion) {
                out += "; excluded";
                if (violation.exclusion->comment && !violation.exclusion->comment->empty()) {
                    out += " (" + *violation.exclusion->comment + ")";
                }
            } else {
                out += "; " + std::string(qicad::to_string(violation.severity));
            }
            out += '\n';
            // A keepout is what the item is not allowed in, which the title has already said.
            const bool keepout = keepoutOf(violation, board).has_value();
            // *Where it names some of its items, those alone: the closest approach of a clearance
            // along runs of track, of every track along them.
            std::vector<const drc::ViolationItem*> shown;
            for (std::size_t i : violation.principal) {
                if (i < violation.items.size()) {
                    shown.push_back(&violation.items[i]);
                }
            }
            if (violation.principal.empty()) {
                for (const auto& item : violation.items) {
                    shown.push_back(&item);
                }
            }
            for (const drc::ViolationItem* named : shown) {
                const drc::ViolationItem& item = *named;
                if (keepout && ruleAreaItem(item, board)) {
                    continue;
                }
                const Point2d at = item.reference.item < board.items().size() ? detail::positionOn(board, item.reference) : Point2d{};
                out += "    @(" + millimetres(at.x()) + ", " + millimetres(at.y()) + "): " + itemShown(item, board) + '\n';
            }
        }

    }  // namespace

    std::string drc::reportFile(const Report& report, const Board& board, const ReportFileOptions& options) {
        // The specification's blocks: DRC violations, then unconnected pads (missing
        // connections), then footprint errors.
        std::vector<const Violation*> listed;
        std::vector<const Violation*> unconnected;
        std::vector<const Violation*> footprints;
        for (const Violation& violation : report.violations) {
            if (options.all || listingOf(violation) <= Listing::Warning) {
                (footprintError(violation.check)                 ? footprints
                 : violation.check == Check::UnconnectedItems ? unconnected
                                                              : listed)
                    .push_back(&violation);
            }
        }
        std::ranges::stable_sort(listed, listedBefore);
        std::ranges::stable_sort(unconnected, listedBefore);
        std::ranges::stable_sort(footprints, listedBefore);

        std::string out = "** Drc report for " + options.boardName + " **\n";
        out += "** Created on " + options.created + " **\n";
        // *What ignored and excluded violations are called here.
        out += options.all ? "** Report includes: Errors, Warnings, Ignored, Exclusions **\n" : "** Report includes: Errors, Warnings **\n";
        out += "\n** Found " + std::to_string(listed.size()) + " DRC violations **\n";
        for (const Violation* violation : listed) {
            write(out, *violation, board);
        }
        out += "\n** Found " + std::to_string(unconnected.size()) + " unconnected pads **\n";
        for (const Violation* violation : unconnected) {
            write(out, *violation, board);
        }
        out += "\n** Found " + std::to_string(footprints.size()) + " Footprint errors **\n";
        for (const Violation* violation : footprints) {
            write(out, *violation, board);
        }
        out += "\n** Ignored checks **\n";
        for (const Check check : ignoredOrder()) {
            if (const auto found = options.checks.find(check); found != options.checks.end() && found->second == Severity::Ignore) {
                out += "    - " + std::string(titleOf(check)) + '\n';
            }
        }
        out += "\n** End of Report **\n";
        return out;
    }

}  // namespace qicad
