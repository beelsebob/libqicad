/// @file
/// Electrical rule checking's vocabulary: its checks and marker types, its
/// exclusions, and its reports as text and JSON.  The checks themselves are in
/// SchematicElectricalRules.cpp.
#include "QiCad/ElectricalRules.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/SchematicText.hpp"

namespace qicad {

    namespace {

        using erc::Check;
        using erc::MarkerType;

        /// One row of the specification's table.
        struct CheckRow {
            Check check;
            std::string_view key;
            Severity severity;
            MarkerType marker;
            std::string_view title;
        };

        constexpr Severity E = Severity::Error;
        constexpr Severity W = Severity::Warning;
        constexpr Severity I = Severity::Ignore;

        constexpr std::array checkRows = std::to_array<CheckRow>({
            {Check::DuplicateSheetNames, "duplicate_sheet_names", E, MarkerType::DuplicateSheetName, "Duplicate sheet names within a sheet"},
            {Check::EndpointOffGrid, "endpoint_off_grid", W, MarkerType::EndpointOffGrid, "Connection point off the connection grid"},
            {Check::PinNotConnected, "pin_not_connected", E, MarkerType::PinNotConnected, "Pin not connected"},
            {Check::PinNotDriven, "pin_not_driven", E, MarkerType::PinNotDriven, "Input pin not driven by any output pin"},
            {Check::PowerPinNotDriven, "power_pin_not_driven", E, MarkerType::PowerPinNotDriven, "Power input pin not driven by any power output pin"},
            {Check::DuplicatePins, "duplicate_pins", E, MarkerType::DuplicatePinError, "Pins of one number on different nets"},
            {Check::WiredImplicitPower, "wired_implicit_power", W, MarkerType::WiredImplicitPower, "Invisible power pin wired"},
            {Check::PinToPin, "pin_to_pin", W, MarkerType::PinToPinWarning, "Conflicting pin types connected"},
            {Check::HierLabelMismatch, "hier_label_mismatch", E, MarkerType::HierarchicalLabel, "Sheet pin and hierarchical label do not match"},
            {Check::FourWayJunction, "four_way_junction", I, MarkerType::FourWayJunction, "Four or more connections at one point"},
            {Check::LabelMultipleWires, "label_multiple_wires", W, MarkerType::LabelMultipleWires, "Label joins wires crossing it"},
            {Check::NoConnectConnected, "no_connect_connected", W, MarkerType::NoConnectConnected, "No-connect connected"},
            {Check::NoConnectDangling, "no_connect_dangling", W, MarkerType::NoConnectNotConnected, "No-connect flag not connected to anything"},
            {Check::LabelDangling, "label_dangling", E, MarkerType::LabelNotConnected, "Label not connected"},
            {Check::IsolatedPinLabel, "isolated_pin_label", W, MarkerType::LabelSinglePin, "Label connected to only one pin"},
            {Check::SimilarLabels, "similar_labels", W, MarkerType::SimilarLabels, "Labels differ only in case or form"},
            {Check::SimilarPower, "similar_power", W, MarkerType::SimilarPower, "Power symbols differ only in case or form"},
            {Check::SimilarLabelAndPower, "similar_label_and_power", W, MarkerType::SimilarLabelAndPower, "Label and power symbol differ only in case or form"},
            {Check::SingleGlobalLabel, "single_global_label", I, MarkerType::SingleGlobalLabel, "Global label used only once"},
            {Check::SameLocalGlobalLabel, "same_local_global_label", W, MarkerType::SameLocalGlobalLabel, "Local and global label of one name"},
            {Check::SameLocalGlobalPower, "same_local_global_power", W, MarkerType::SameLocalGlobalPower, "Local and global power symbol of one name"},
            {Check::DifferentUnitFootprint, "different_unit_footprint", E, MarkerType::DifferentUnitFootprint, "Units of one symbol with different footprints"},
            {Check::DifferentUnitNet, "different_unit_net", E, MarkerType::DifferentUnitNet, "Pin of one number on different nets in different units"},
            {Check::BusDefinitionConflict, "bus_definition_conflict", E, MarkerType::BusAliasConflict, "Conflicting bus alias definitions"},
            {Check::MultipleNetNames, "multiple_net_names", W, MarkerType::DriverConflict, "More than one name given to one wire"},
            {Check::NetNotBusMember, "net_not_bus_member", W, MarkerType::BusEntryConflict, "Net not a member of the bus it enters"},
            {Check::BusToBusConflict, "bus_to_bus_conflict", E, MarkerType::BusToBusConflict, "Buses with no members in common connected"},
            {Check::BusToNetConflict, "bus_to_net_conflict", E, MarkerType::BusToNetConflict, "Bus and net connected"},
            {Check::GroundPinNotGround, "ground_pin_not_ground", W, MarkerType::GroundPinNotGround, "Ground pin not connected to ground"},
            {Check::StackedPinName, "stacked_pin_name", W, MarkerType::StackedPinSyntax, "Malformed stacked pin number"},
            {Check::FieldNameWhitespace, "field_name_whitespace", W, MarkerType::FieldNameWhitespace, "Field name with space before or after it"},
            {Check::EmptyLabelName, "empty_label_name", E, MarkerType::EmptyLabelName, "Label with no name"},
            {Check::EmptyPowerValue, "empty_power_value", E, MarkerType::EmptyPowerValue, "Power symbol with no value"},
            {Check::PinMapBadPad, "pin_map_bad_pad", E, MarkerType::PinMapBadPad, "Pin map names a pad the footprint has none of"},
            {Check::PinMapUnmappedPin, "pin_map_unmapped_pin", W, MarkerType::PinMapUnmappedPin, "Connected pin maps to no pad"},
            {Check::PinMapDuplicatePad, "pin_map_duplicate_pad", E, MarkerType::PinMapDuplicatePad, "Pins mapped to the same pad"},
            {Check::PinMapStalePin, "pin_map_stale_pin", W, MarkerType::PinMapStalePin, "Pin map names a pin the symbol has none of"},
            {Check::UnresolvedVariable, "unresolved_variable", E, MarkerType::UnresolvedVariable, "Unresolved text variable"},
            {Check::GenericWarning, "generic-warning", W, MarkerType::GenericWarning, "Assertion warning"},
            {Check::GenericError, "generic-error", E, MarkerType::GenericError, "Assertion error"},
            {Check::UndefinedNetclass, "undefined_netclass", E, MarkerType::UndefinedNetclass, "Undefined net class"},
            {Check::SimulationModelIssue, "simulation_model_issue", I, MarkerType::SimulationModel, "Simulation model problem"},
            {Check::WireDangling, "wire_dangling", E, MarkerType::WireDangling, "Wires not connected to anything"},
            {Check::LibSymbolIssues, "lib_symbol_issues", W, MarkerType::LibSymbolIssues, "Symbol's library or symbol not found"},
            {Check::LibSymbolMismatch, "lib_symbol_mismatch", W, MarkerType::LibSymbolMismatch, "Symbol differs from its library's"},
            {Check::FootprintLinkIssues, "footprint_link_issues", W, MarkerType::FootprintLinkIssues, "Footprint not found"},
            {Check::FootprintFilter, "footprint_filter", I, MarkerType::FootprintFilters, "Footprint matches none of the symbol's filters"},
            {Check::Unannotated, "unannotated", E, MarkerType::Unannotated, "Symbol not annotated"},
            {Check::ExtraUnits, "extra_units", E, MarkerType::ExtraUnits, "Unit beyond the symbol's units"},
            {Check::MissingUnit, "missing_unit", W, MarkerType::MissingUnit, "Units not placed"},
            {Check::MissingInputPin, "missing_input_pin", W, MarkerType::MissingInputPin, "Units with input pins not placed"},
            {Check::MissingBidiPin, "missing_bidi_pin", W, MarkerType::MissingBidiPin, "Units with bidirectional pins not placed"},
            {Check::MissingPowerPin, "missing_power_pin", E, MarkerType::MissingPowerInputPin, "Units with power input pins not placed"},
            {Check::UnitValueMismatch, "unit_value_mismatch", E, MarkerType::DifferentUnitValue, "Units of one symbol with different values"},
            {Check::DuplicateReference, "duplicate_reference", E, MarkerType::DuplicateReference, "Duplicate reference"},
            {Check::BusEntryNeeded, "bus_entry_needed", E, MarkerType::BusEntryNeeded, "Bus entry needed"},
            {Check::UnconnectedWireEndpoint, "unconnected_wire_endpoint", W, MarkerType::UnconnectedWireEndpoint, "Unconnected wire end"},
            {Check::VariantSymbolInvalid, "variant_symbol_invalid", E, MarkerType::VariantSymbolInvalid, "Variant's symbol cannot be found"},
            {Check::VariantSymbolIncompatible, "variant_symbol_incompatible", W, MarkerType::VariantSymbolIncompatible,
             "Variant's symbol does not fit the symbol it stands for"},
            {Check::DuplicateSheetSuffix, "duplicate_sheet_suffix", E, MarkerType::DuplicateSheetSuffix, "Reused sheets have the same reference suffix"},
            {Check::ReferenceSuffixMismatch, "ref_suffix_mismatch", W, MarkerType::ReferenceSuffixMismatch, "Reference does not match its reused sheet"},
            {Check::LibraryPartNotReleased, "lib_part_not_released", W, MarkerType::LibraryPartNotReleased, "Team library part is not released"},
            {Check::PinToPinError, "pin_to_pin", E, MarkerType::PinToPinError, "Conflicting pin types connected"},
        });

        static_assert(checkRows.size() == static_cast<std::size_t>(Check::PinToPinError) + 1, "checkRows must have a row for every Check");

        constexpr auto checkList = [] {
            std::array<Check, checkRows.size()> out{};
            for (std::size_t i = 0; i < checkRows.size(); ++i) {
                out[i] = checkRows[i].check;
            }
            return out;
        }();

        constexpr std::array annotation{Check::Unannotated, Check::ExtraUnits, Check::UnitValueMismatch, Check::DuplicateReference};

        constexpr std::array markerNames = std::to_array<std::string_view>({
            "ERCET_DUPLICATE_SHEET_NAME",
            "ERCET_ENDPOINT_OFF_GRID",
            "ERCET_PIN_NOT_CONNECTED",
            "ERCET_PIN_NOT_DRIVEN",
            "ERCET_POWERPIN_NOT_DRIVEN",
            "ERCET_DUPLICATE_PIN_ERROR",
            "ERCET_WIRED_IMPLICIT_POWER",
            "ERCET_PIN_TO_PIN_WARNING",
            "ERCET_PIN_TO_PIN_ERROR",
            "ERCET_HIERARCHICAL_LABEL",
            "ERCET_FOUR_WAY_JUNCTION",
            "ERCET_LABEL_MULTIPLE_WIRES",
            "ERCET_NOCONNECT_CONNECTED",
            "ERCET_NOCONNECT_NOT_CONNECTED",
            "ERCET_LABEL_NOT_CONNECTED",
            "ERCET_LABEL_SINGLE_PIN",
            "ERCET_SIMILAR_LABELS",
            "ERCET_SIMILAR_POWER",
            "ERCET_SIMILAR_LABEL_AND_POWER",
            "ERCET_SINGLE_GLOBAL_LABEL",
            "ERCET_SAME_LOCAL_GLOBAL_LABEL",
            "ERCET_SAME_LOCAL_GLOBAL_POWER",
            "ERCET_DIFFERENT_UNIT_FP",
            "ERCET_DIFFERENT_UNIT_NET",
            "ERCET_BUS_ALIAS_CONFLICT",
            "ERCET_DRIVER_CONFLICT",
            "ERCET_BUS_ENTRY_CONFLICT",
            "ERCET_BUS_TO_BUS_CONFLICT",
            "ERCET_BUS_TO_NET_CONFLICT",
            "ERCET_GROUND_PIN_NOT_GROUND",
            "ERCET_STACKED_PIN_SYNTAX",
            "ERCET_FIELD_NAME_WHITESPACE",
            "ERCET_EMPTY_LABEL_NAME",
            "ERCET_EMPTY_POWER_VALUE",
            "ERCET_PIN_MAP_BAD_PAD",
            "ERCET_PIN_MAP_UNMAPPED_PIN",
            "ERCET_PIN_MAP_DUPLICATE_PAD",
            "ERCET_PIN_MAP_STALE_PIN",
            "ERCET_UNRESOLVED_VARIABLE",
            "ERCET_GENERIC_WARNING",
            "ERCET_GENERIC_ERROR",
            "ERCET_UNDEFINED_NETCLASS",
            "ERCET_SIMULATION_MODEL",
            "ERCET_WIRE_DANGLING",
            "ERCET_LIB_SYMBOL_ISSUES",
            "ERCET_LIB_SYMBOL_MISMATCH",
            "ERCET_FOOTPRINT_LINK_ISSUES",
            "ERCET_FOOTPRINT_FILTERS",
            "ERCET_UNANNOTATED",
            "ERCET_EXTRA_UNITS",
            "ERCET_MISSING_UNIT",
            "ERCET_MISSING_INPUT_PIN",
            "ERCET_MISSING_BIDI_PIN",
            "ERCET_MISSING_POWER_INPUT_PIN",
            "ERCET_DIFFERENT_UNIT_VALUE",
            "ERCET_DUPLICATE_REFERENCE",
            "ERCET_BUS_ENTRY_NEEDED",
            "ERCET_UNCONNECTED_WIRE_ENDPOINT",
            "ERCET_VARIANT_SYMBOL_INVALID",
            "ERCET_VARIANT_SYMBOL_INCOMPATIBLE",
            // Our convention: the documents give these checks' keys alone.
            "ERCET_DUPLICATE_SHEET_SUFFIX",
            "ERCET_REF_SUFFIX_MISMATCH",
            "ERCET_LIB_PART_NOT_RELEASED",
        });

        static_assert(markerNames.size() == static_cast<std::size_t>(MarkerType::LibraryPartNotReleased) + 1, "markerNames must name every MarkerType");

        const CheckRow& rowOf(Check check) { return checkRows[static_cast<std::size_t>(check)]; }

        std::optional<std::int64_t> integer(std::string_view text) {
            std::int64_t out = 0;
            const auto [end, failure] = std::from_chars(text.data(), text.data() + text.size(), out);
            return failure == std::errc{} && end == text.data() + text.size() && !text.empty() ? std::optional(out) : std::nullopt;
        }

        /// A coordinate as the protocol writes it: a decimal string, though a
        /// number is taken too.
        std::optional<std::int64_t> nanometres(const Json& value) {
            if (value.is_number_integer()) {
                return value.get<std::int64_t>();
            }
            return value.is_string() ? integer(value.get_ref<const std::string&>()) : std::nullopt;
        }

        /// A `{"path": [{"value": UUID}, ...]}` record.
        std::optional<erc::SheetPath> decodedPath(const Json& record) {
            if (!record.is_object() || !record.contains("path") || !record["path"].is_array()) {
                return std::nullopt;
            }
            erc::SheetPath out;
            for (const auto& part : record["path"]) {
                if (!part.is_object() || !part.contains("value") || !part["value"].is_string()) {
                    return std::nullopt;
                }
                out.emplace_back(part["value"].get<std::string>());
            }
            return out;
        }

        Json encodedPath(const erc::SheetPath& path) {
            Json parts = Json::array();
            for (const auto& uuid : path) {
                parts.push_back(Json{{"value", uuid.str()}});
            }
            return Json{{"path", std::move(parts)}};
        }

        /// A legacy path component: its UUIDs from the root's, each after a slash,
        /// empty parts ignored; none for an empty component.
        std::optional<erc::SheetPath> legacyPath(std::string_view text) {
            if (text.empty()) {
                return std::nullopt;
            }
            erc::SheetPath out;
            std::size_t start = 0;
            while (start <= text.size()) {
                const std::size_t slash = std::min(text.find('/', start), text.size());
                if (slash > start) {
                    out.emplace_back(std::string(text.substr(start, slash - start)));
                }
                start = slash + 1;
            }
            return out;
        }

        std::optional<erc::Exclusion> legacyExclusion(std::string_view text, std::optional<std::string> comment) {
            std::vector<std::string_view> parts;
            std::size_t start = 0;
            for (;;) {
                const std::size_t bar = text.find('|', start);
                parts.push_back(text.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start));
                if (bar == std::string_view::npos) {
                    break;
                }
                start = bar + 1;
            }
            if (parts.size() != 5 && parts.size() != 8) {
                return std::nullopt;
            }
            // The rule a legacy marker names, by its settings key (`pin_to_pin`
            // the matrix's warnings).
            std::optional<MarkerType> type;
            if (const auto check = erc::check(parts[0])) {
                type = erc::markerType(*check);
            }
            const auto x = integer(parts[1]);
            const auto y = integer(parts[2]);
            if (!type || !x || !y) {
                return std::nullopt;
            }
            erc::Exclusion out;
            out.comment = std::move(comment);
            out.marker.type = *type;
            // Internal units of 100 nm.
            out.marker.xNanometres = *x * 100;
            out.marker.yNanometres = *y * 100;
            if (!detail::nilUuid(parts[3])) {
                out.marker.items.emplace_back(std::string(parts[3]));
            }
            const bool childText = *type == MarkerType::GenericWarning || *type == MarkerType::GenericError || *type == MarkerType::UnresolvedVariable;
            if (!detail::nilUuid(parts[4])) {
                if (childText && !isCanonicalUuid(parts[4])) {
                    out.marker.child = std::string(parts[4]);
                } else {
                    out.marker.items.emplace_back(std::string(parts[4]));
                }
            }
            if (parts.size() == 8) {
                out.marker.sheetSpecificPath = legacyPath(parts[5]);
                out.marker.mainItemSheetPath = legacyPath(parts[6]);
                out.marker.auxItemSheetPath = legacyPath(parts[7]);
            }
            return out;
        }

        std::string quotedText(std::string_view text) {
            const std::size_t line = text.find_first_of("\r\n");
            std::string shown(text.substr(0, line));
            const bool cut = line != std::string_view::npos || shown.size() > 30;
            if (shown.size() > 30) {
                shown.resize(30);
            }
            return "\"" + shown + (cut ? "...\"" : "\"");
        }

        std::string_view pinTypeName(schematic::PinElectricalType type) {
            switch (type) {
                case schematic::PinElectricalType::Input: return "input";
                case schematic::PinElectricalType::Output: return "output";
                case schematic::PinElectricalType::Bidirectional: return "bidirectional";
                case schematic::PinElectricalType::TriState: return "tri-state";
                case schematic::PinElectricalType::Passive: return "passive";
                case schematic::PinElectricalType::Unspecified: return "unspecified";
                case schematic::PinElectricalType::PowerIn: return "power input";
                case schematic::PinElectricalType::PowerOut: return "power output";
                case schematic::PinElectricalType::OpenCollector: return "open collector";
                case schematic::PinElectricalType::OpenEmitter: return "open emitter";
                case schematic::PinElectricalType::Free: return "not internally connected";
                case schematic::PinElectricalType::NoConnect: return "no-connect";
            }
            return "unspecified";
        }

        /// KiCad's English name of a pin's electrical type.
        std::string_view kicadPinTypeName(schematic::PinElectricalType type) {
            switch (type) {
                case schematic::PinElectricalType::Input: return "Input";
                case schematic::PinElectricalType::Output: return "Output";
                case schematic::PinElectricalType::Bidirectional: return "Bidirectional";
                case schematic::PinElectricalType::TriState: return "Tri-state";
                case schematic::PinElectricalType::Passive: return "Passive";
                case schematic::PinElectricalType::Free: return "Free";
                case schematic::PinElectricalType::Unspecified: return "Unspecified";
                case schematic::PinElectricalType::PowerIn: return "Power input";
                case schematic::PinElectricalType::PowerOut: return "Power output";
                case schematic::PinElectricalType::OpenCollector: return "Open collector";
                case schematic::PinElectricalType::OpenEmitter: return "Open emitter";
                case schematic::PinElectricalType::NoConnect: return "Unconnected";
            }
            return "Unspecified";
        }

        /// KiCad's English name of a pin's graphic style.
        std::string_view kicadPinShapeName(schematic::PinGraphicStyle style) {
            switch (style) {
                case schematic::PinGraphicStyle::Line: return "Line";
                case schematic::PinGraphicStyle::Inverted: return "Inverted";
                case schematic::PinGraphicStyle::Clock: return "Clock";
                case schematic::PinGraphicStyle::InvertedClock: return "Inverted clock";
                case schematic::PinGraphicStyle::InputLow: return "Input low";
                case schematic::PinGraphicStyle::ClockLow: return "Clock low";
                case schematic::PinGraphicStyle::OutputLow: return "Output low";
                case schematic::PinGraphicStyle::EdgeClockHigh: return "Falling edge clock";
                case schematic::PinGraphicStyle::NonLogic: return "NonLogic";
            }
            return "Line";
        }

        /// What is wrong with a reference on a reused sheet.
        std::string mismatchShown(const erc::ReferenceMismatch& mismatch) {
            return mismatch.first.empty() ? "Reference " + mismatch.reference + " was saved without the suffix " + mismatch.suffix
                                          : "Reference " + mismatch.reference + " does not share the base of " + mismatch.first;
        }

        /// What a violation's detail adds to its title, in brackets; empty for none.
        std::string detailShown(const erc::Violation& violation) {
            return std::visit(
                [&](const auto& detail) -> std::string {
                    using D = std::decay_t<decltype(detail)>;
                    if constexpr (std::is_same_v<D, erc::Names>) {
                        std::string out;
                        for (const auto& name : detail.names) {
                            out += (out.empty() ? "" : ", ") + quotedText(name);
                        }
                        return out;
                    } else if constexpr (std::is_same_v<D, erc::MissingUnits>) {
                        std::string out = detail.units.size() == 1 && !detail.more ? "unit " : "units ";
                        for (std::size_t i = 0; i < detail.units.size(); ++i) {
                            out += (i == 0 ? "" : ", ") + detail.units[i];
                        }
                        return out + (detail.more ? "..." : "");
                    } else if constexpr (std::is_same_v<D, erc::UnresolvedReference>) {
                        return detail.reference;
                    } else if constexpr (std::is_same_v<D, erc::Assertion>) {
                        return detail.message;
                    } else if constexpr (std::is_same_v<D, erc::PinMapEntry>) {
                        return "map " + quotedText(detail.map) + ": pin " + detail.pin + " to pad " + detail.pad;
                    } else if constexpr (std::is_same_v<D, erc::NetChain>) {
                        return "net chain " + quotedText(detail.name);
                    } else if constexpr (std::is_same_v<D, erc::LibrarySymbol>) {
                        std::string out = quotedText(detail.symbol) + " in library " + quotedText(detail.library);
                        return detail.message.empty() ? out : out + ": " + detail.message;
                    } else if constexpr (std::is_same_v<D, erc::FootprintLink>) {
                        return quotedText(detail.id) + (detail.message.empty() ? "" : ": " + detail.message);
                    } else if constexpr (std::is_same_v<D, erc::FootprintPad>) {
                        if (detail.map.empty()) {
                            return "pin " + detail.pin + " on " + quotedText(detail.footprint);
                        }
                        return "map " + quotedText(detail.map) + ": pad " + detail.pad + " on " + quotedText(detail.footprint);
                    } else if constexpr (std::is_same_v<D, erc::ReferenceMismatch>) {
                        return mismatchShown(detail);
                    } else if constexpr (std::is_same_v<D, erc::VariantSymbol>) {
                        std::string out = "variant " + quotedText(detail.variant) + ", " + quotedText(detail.alternate);
                        return detail.finding.empty() ? out : out + ": " + detail.finding;
                    } else {
                        if ((violation.check == Check::PinToPin || violation.check == Check::PinToPinError) && violation.items.size() == 2 &&
                            violation.items[0].pinType && violation.items[1].pinType) {
                            return std::string(pinTypeName(*violation.items[0].pinType)) + " and " + std::string(pinTypeName(*violation.items[1].pinType));
                        }
                        return {};
                    }
                },
                violation.detail);
        }

        Json encodedItem(const erc::ViolationItem& item) {
            Json out = Json::object();
            out["kind"] = std::string(erc::to_string(item.kind));
            out["sheet"] = item.sheet;
            out["item"] = item.item;
            if (item.sub) {
                out["sub"] = *item.sub;
            }
            if (!item.uuid.empty()) {
                out["uuid"] = item.uuid.str();
            }
            for (const auto& [name, value] : {std::pair{"reference", &item.reference}, std::pair{"text", &item.text}, std::pair{"name", &item.name},
                                              std::pair{"net", &item.net}}) {
                if (!value->empty()) {
                    out[name] = *value;
                }
            }
            if (item.pinType) {
                out["pin_type"] = std::string(pinTypeName(*item.pinType));
            }
            out["x"] = item.position.x();
            out["y"] = item.position.y();
            out["description"] = erc::itemName(item);
            return out;
        }

        /// The sheet a report groups a violation under: its marker's main item's,
        /// else the one its marker is specific to, else the first in the
        /// hierarchy; without a marker, its main item's.
        std::size_t sheetOf(const erc::Report& report, const erc::Violation& violation, const std::map<erc::SheetPath, std::size_t>& byPath) {
            // Where the traversal starts; by page number it can be anywhere.
            const auto first = static_cast<std::size_t>(std::ranges::min_element(report.sheets, {}, &erc::ReportSheet::traversal) - report.sheets.begin());
            if (violation.marker) {
                for (const auto* path : {&violation.marker->mainItemSheetPath, &violation.marker->sheetSpecificPath}) {
                    if (*path) {
                        if (const auto found = byPath.find(**path); found != byPath.end()) {
                            return found->second;
                        }
                    }
                }
                return first;
            }
            if (!violation.items.empty()) {
                for (std::size_t i = 0; i < report.sheets.size(); ++i) {
                    if (report.sheets[i].path == violation.items.front().sheet) {
                        return i;
                    }
                }
            }
            return first;
        }

        /// Whether a report file lists `violation`: errors and warnings, and the
        /// excluded ones when asked, but never those at ignore severity.
        bool listed(const erc::Violation& violation, const erc::ReportFileOptions& options) {
            return violation.severity != Severity::Ignore && (!violation.exclusion || options.exclusions);
        }

        double inUnits(double millimetres, erc::ReportUnits units) {
            switch (units) {
                case erc::ReportUnits::Millimetres: return millimetres;
                case erc::ReportUnits::Inches: return millimetres / 25.4;
                case erc::ReportUnits::Mils: return millimetres / 0.0254;
            }
            return millimetres;
        }

        /// A text report's coordinate, `value` in `units`: millimetres to three
        /// places less one trailing zero, inches to three and mils to none; but
        /// in scientific notation to three places if it is not zero but would be
        /// shown as if it were.
        std::string reportNumber(double value, erc::ReportUnits units) {
            if (value == 0.0) {
                value = 0.0;  // Not -0.
            }
            const int places = units == erc::ReportUnits::Mils ? 0 : 3;
            std::string out = std::format("{:.{}f}", value, places);
            if (value != 0.0 && out.find_first_not_of("-0.") == std::string::npos) {
                return std::format("{:.3e}", value);
            }
            if (units == erc::ReportUnits::Millimetres && out.back() == '0') {
                out.pop_back();
            }
            return out;
        }

        /// A violation's message: its title, and what sets it apart; for the
        /// worksheet's text, that it is in the drawing sheet.
        std::string message(const erc::Violation& violation) {
            // KiCad's own message, which the specification gives.
            if (const auto* symbol = std::get_if<erc::LibrarySymbol>(&violation.detail)) {
                // KiCad's own words, the names decoded.
                const std::string item = detail::decodedBraceEscapes(symbol->symbol);
                const std::string library = detail::decodedBraceEscapes(symbol->library);
                if (violation.check == erc::Check::LibSymbolMismatch) {
                    return "Symbol '" + item + "' doesn't match copy in library '" + library + "'";
                }
                if (violation.check == erc::Check::LibSymbolIssues) {
                    if (symbol->reason == "no_symbol") {
                        return "Symbol '" + item + "' not found in symbol library '" + library + "'";
                    }
                    if (symbol->reason == "library_unavailable") {
                        return "The symbol library '" + library + "' was not found at '" + symbol->uri + "'";
                    }
                    return "The current configuration does not include the symbol library '" + library + "'";
                }
            }
            if (const auto* link = std::get_if<erc::FootprintLink>(&violation.detail)) {
                if (link->reason == "invalid_id") {
                    return "'" + link->id + "' is not a valid footprint identifier";
                }
                if (link->reason == "library_disabled") {
                    return "The footprint library '" + link->library + "' is not enabled in the current configuration";
                }
                if (link->reason == "no_footprint") {
                    return "Footprint '" + link->footprint + "' not found in library '" + link->library + "'";
                }
                return "The current configuration does not include the footprint library '" + link->library + "'";
            }
            if (const auto* pad = std::get_if<erc::FootprintPad>(&violation.detail)) {
                if (violation.check == erc::Check::PinMapBadPad) {
                    return "Pin map '" + pad->map + "' references pad '" + pad->pad + "' not present on footprint '" + pad->footprint + "'";
                }
                return "Pin '" + pad->pin + "' is connected but maps to no pad on footprint '" + pad->footprint + "'";
            }
            if (const auto* variant = std::get_if<erc::VariantSymbol>(&violation.detail)) {
                if (violation.check == erc::Check::VariantSymbolInvalid) {
                    return "Variant '" + variant->variant + "': symbol '" + variant->alternate + "' not found in libraries";
                }
                return "Variant '" + variant->variant + "', alternate '" + variant->alternate + "': " + variant->finding;
            }
            if (const auto* mismatch = std::get_if<erc::ReferenceMismatch>(&violation.detail)) {
                return mismatchShown(*mismatch);
            }
            if (violation.check == erc::Check::DuplicateSheetSuffix) {
                return std::string(erc::title(violation.check));
            }
            const bool drawingSheet = !violation.items.empty() && violation.items.front().kind == erc::ItemKind::WorksheetText;
            std::string out(erc::title(violation.check));
            if (drawingSheet && violation.check == erc::Check::UnresolvedVariable) {
                out += " in drawing sheet";
            }
            if (const std::string detail = detailShown(violation); !detail.empty()) {
                out += " (" + detail + ")";
            }
            if (drawingSheet && (violation.check == erc::Check::GenericWarning || violation.check == erc::Check::GenericError)) {
                out += " (in drawing sheet)";
            }
            return out;
        }

        /// The items a report shows: the first two that have a UUID, as the
        /// marker's first two slots name them.
        std::vector<const erc::ViolationItem*> shownItems(const erc::Violation& violation) {
            std::vector<const erc::ViolationItem*> out;
            for (const auto& item : violation.items) {
                if (out.size() < 2 && !item.uuid.empty()) {
                    out.push_back(&item);
                }
            }
            return out;
        }

        /// The checks of `options` at ignore severity, in the specification's order,
        /// each key once.
        std::vector<Check> ignoredChecks(const erc::ReportFileOptions& options) {
            std::vector<Check> out;
            for (const Check check : erc::allChecks()) {
                if (check == Check::PinToPinError) {
                    continue;  // No key of its own.
                }
                if (const auto found = options.checks.find(check); found != options.checks.end() && found->second == Severity::Ignore) {
                    out.push_back(check);
                }
            }
            return out;
        }

    }  // namespace

    namespace erc {

        std::span<const Check> allChecks() noexcept { return checkList; }

        std::string_view to_string(Check check) noexcept { return rowOf(check).key; }

        std::optional<Check> check(std::string_view key) noexcept {
            for (const auto& row : checkRows) {
                if (row.key == key) {
                    return row.check;
                }
            }
            return std::nullopt;
        }

        Severity defaultSeverity(Check check) noexcept { return rowOf(check).severity; }

        std::span<const Check> annotationChecks() noexcept { return annotation; }

        bool hasFixedSeverity(Check check) noexcept {
            return check == Check::GenericWarning || check == Check::GenericError || check == Check::PinToPinError || check == Check::DuplicatePins;
        }

        std::string_view to_string(MarkerType type) noexcept { return markerNames[static_cast<std::size_t>(type)]; }

        std::optional<MarkerType> markerType(std::string_view identifier) noexcept {
            for (std::size_t i = 0; i < markerNames.size(); ++i) {
                if (markerNames[i] == identifier) {
                    return static_cast<MarkerType>(i);
                }
            }
            return std::nullopt;
        }

        MarkerType markerType(Check check) noexcept { return rowOf(check).marker; }

        bool matches(const Exclusion& exclusion, const Marker& marker) noexcept { return exclusion.marker == marker; }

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
            for (const auto& [name, into] : {std::pair{"sheet_specific_path", &out.marker.sheetSpecificPath},
                                             std::pair{"main_item_sheet_path", &out.marker.mainItemSheetPath},
                                             std::pair{"aux_item_sheet_path", &out.marker.auxItemSheetPath}}) {
                if (marker.contains(name)) {
                    *into = decodedPath(marker[name]);
                    if (!*into) {
                        return std::nullopt;
                    }
                }
            }
            if (marker.contains("child")) {
                const Json& child = marker["child"];
                if (!child.is_object() || !child.contains("text_value") || !child["text_value"].is_string()) {
                    return std::nullopt;
                }
                out.marker.child = child["text_value"].get<std::string>();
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
            Json items = Json::array();
            for (const auto& uuid : held.items) {
                items.push_back(Json{{"value", uuid.str()}});
            }
            marker["items"] = std::move(items);
            if (held.sheetSpecificPath) {
                marker["sheet_specific_path"] = encodedPath(*held.sheetSpecificPath);
            }
            if (held.mainItemSheetPath) {
                marker["main_item_sheet_path"] = encodedPath(*held.mainItemSheetPath);
            }
            if (held.auxItemSheetPath) {
                marker["aux_item_sheet_path"] = encodedPath(*held.auxItemSheetPath);
            }
            if (held.child) {
                marker["child"] = Json{{"text_value", *held.child}};
            }
            Json out = Json::object();
            out["marker"] = std::move(marker);
            if (exclusion.comment) {
                out["comment"] = *exclusion.comment;
            }
            return out;
        }

        project::PinMap defaultPinMap() noexcept {
            // The specification's table, row by row in the matrix's type order.
            constexpr std::array<std::array<int, project::pinTypeCount>, project::pinTypeCount> table{{
                {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2},
                {0, 2, 0, 1, 0, 0, 1, 0, 2, 2, 2, 2},
                {0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 2},
                {0, 1, 0, 0, 0, 0, 1, 1, 2, 1, 1, 2},
                {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2},
                {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2},
                {1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 2},
                {0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 2},
                {0, 2, 1, 2, 0, 0, 1, 0, 2, 2, 2, 2},
                {0, 2, 0, 1, 0, 0, 1, 0, 2, 0, 0, 2},
                {0, 2, 1, 1, 0, 0, 1, 0, 2, 0, 0, 2},
                {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2},
            }};
            project::PinMap out{};
            for (std::size_t row = 0; row < project::pinTypeCount; ++row) {
                for (std::size_t column = 0; column < project::pinTypeCount; ++column) {
                    out[row][column] = static_cast<project::PinConflict>(table[row][column]);
                }
            }
            return out;
        }

        project::PinType pinType(schematic::PinElectricalType type) noexcept {
            using P = project::PinType;
            switch (type) {
                case schematic::PinElectricalType::Input: return P::Input;
                case schematic::PinElectricalType::Output: return P::Output;
                case schematic::PinElectricalType::Bidirectional: return P::Bidirectional;
                case schematic::PinElectricalType::TriState: return P::TriState;
                case schematic::PinElectricalType::Passive: return P::Passive;
                case schematic::PinElectricalType::Unspecified: return P::Unspecified;
                case schematic::PinElectricalType::PowerIn: return P::PowerInput;
                case schematic::PinElectricalType::PowerOut: return P::PowerOutput;
                case schematic::PinElectricalType::OpenCollector: return P::OpenCollector;
                case schematic::PinElectricalType::OpenEmitter: return P::OpenEmitter;
                case schematic::PinElectricalType::Free: return P::NotInternallyConnected;
                case schematic::PinElectricalType::NoConnect: return P::NotConnected;
            }
            return P::Unspecified;
        }

        std::string_view to_string(ItemKind kind) noexcept {
            switch (kind) {
                case ItemKind::Wire: return "wire";
                case ItemKind::Bus: return "bus";
                case ItemKind::Junction: return "junction";
                case ItemKind::NoConnect: return "no_connect";
                case ItemKind::BusEntry: return "bus_entry";
                case ItemKind::Text: return "text";
                case ItemKind::TextBox: return "text_box";
                case ItemKind::TableCell: return "table_cell";
                case ItemKind::Label: return "label";
                case ItemKind::GlobalLabel: return "global_label";
                case ItemKind::HierarchicalLabel: return "hierarchical_label";
                case ItemKind::DirectiveLabel: return "directive_label";
                case ItemKind::Symbol: return "symbol";
                case ItemKind::Pin: return "pin";
                case ItemKind::Sheet: return "sheet";
                case ItemKind::SheetPin: return "sheet_pin";
                case ItemKind::Field: return "field";
                case ItemKind::LibraryText: return "library_text";
                case ItemKind::WorksheetText: return "worksheet_text";
            }
            return "item";
        }

        std::string_view to_string(Unavailability reason) noexcept {
            switch (reason) {
                case Unavailability::NeedsSymbolLibraries: return "needs symbol libraries";
                case Unavailability::NeedsFootprintLibraries: return "needs footprint libraries";
                case Unavailability::NeedsSimulator: return "enabling it requires simulation context";
                case Unavailability::NeedsWorkspace:
                    return "needs the project's workspace";
                case Unavailability::NotImplemented: return "not implemented";
            }
            return "not implemented";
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

        std::vector<SheetViolations> bySheet(const Report& report) {
            std::map<SheetPath, std::size_t> byPath;
            for (std::size_t i = 0; i < report.sheets.size(); ++i) {
                byPath.emplace(report.sheets[i].uuidPath, i);
            }
            std::vector<SheetViolations> out(report.sheets.size());
            for (std::size_t i = 0; i < out.size(); ++i) {
                out[i].sheet = i;
            }
            for (const Severity severity : {Severity::Error, Severity::Warning, Severity::Ignore}) {
                for (std::size_t v = 0; v < report.violations.size(); ++v) {
                    const Violation& violation = report.violations[v];
                    if (violation.severity != severity) {
                        continue;
                    }
                    out[sheetOf(report, violation, byPath)].violations.push_back(v);
                }
            }
            std::erase_if(out, [](const SheetViolations& sheet) { return sheet.violations.empty(); });
            return out;
        }

        std::string_view title(Check check) noexcept { return rowOf(check).title; }

        std::string itemName(const ViolationItem& item) {
            const auto of = [&](std::string text) { return item.reference.empty() ? text : text + " of " + item.reference; };
            switch (item.kind) {
                case ItemKind::Wire: return "wire";
                case ItemKind::Bus: return "bus";
                case ItemKind::Junction: return "junction";
                case ItemKind::NoConnect: return "no-connect flag";
                case ItemKind::BusEntry: return "bus entry";
                case ItemKind::Text: return "text " + quotedText(item.text);
                case ItemKind::TextBox: return "text box " + quotedText(item.text);
                case ItemKind::TableCell: return "table cell " + quotedText(item.text);
                case ItemKind::Label: return "label " + quotedText(item.text);
                case ItemKind::GlobalLabel: return "global label " + quotedText(item.text);
                case ItemKind::HierarchicalLabel: return "hierarchical label " + quotedText(item.text);
                case ItemKind::DirectiveLabel: return "directive label";
                case ItemKind::Symbol: return item.reference.empty() ? std::string("symbol") : "symbol " + item.reference;
                case ItemKind::Pin: {
                    std::string out = "pin " + item.text;
                    if (!item.name.empty() && item.name != item.text) {
                        out += " (" + item.name + ")";
                    }
                    return of(std::move(out));
                }
                case ItemKind::Sheet: return item.reference.empty() ? std::string("sheet") : "sheet " + quotedText(item.reference);
                case ItemKind::SheetPin: return "sheet pin " + quotedText(item.text) + (item.reference.empty() ? "" : " of sheet " + quotedText(item.reference));
                case ItemKind::Field: return of("field " + item.name + " " + quotedText(item.text));
                case ItemKind::LibraryText: return of("text " + quotedText(item.text));
                case ItemKind::WorksheetText: return "worksheet text " + quotedText(item.text);
            }
            return "item";
        }

        namespace {

            /// Text as a menu shows it: brace escapes decoded, line breaks and
            /// tabs as spaces, and over 36 characters cut to 34 and "...".
            std::string menuText(const std::string& text) {
                std::string out = detail::decodedBraceEscapes(text);
                std::ranges::replace_if(out, [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
                std::size_t characters = 0;
                std::size_t cut = out.size();
                for (std::size_t i = 0; i < out.size(); ++i) {
                    if ((static_cast<unsigned char>(out[i]) & 0xC0) != 0x80) {
                        if (characters == 34) {
                            cut = i;
                        }
                        ++characters;
                    }
                }
                if (characters > 36) {
                    out.resize(cut);
                    out += "...";
                }
                return out;
            }

        }  // namespace

        std::string kicadItemDescription(const ViolationItem& item, ReportUnits units) {
            const auto quoted = [](const std::string& text) { return "'" + text + "'"; };
            const auto length = [&](double millimetres) { return reportNumber(inUnits(millimetres, units), units); };
            const std::string reference = detail::decodedBraceEscapes(item.baseReference.empty() ? item.reference : item.baseReference);
            switch (item.kind) {
                case ItemKind::Wire:
                case ItemKind::Bus: {
                    const Point2d end = item.end.value_or(item.position);
                    const auto grid = [](double v) { return std::llround(v * 10000.0); };
                    std::string out = item.kind == ItemKind::Bus ? "Bus" : "Wire";
                    if (grid(end.x()) == grid(item.position.x())) {
                        out = "Vertical " + out;
                    } else if (grid(end.y()) == grid(item.position.y())) {
                        out = "Horizontal " + out;
                    }
                    return out + ", length " + length(std::hypot(end.x() - item.position.x(), end.y() - item.position.y()));
                }
                case ItemKind::Junction: return "Junction";
                case ItemKind::NoConnect: return "No Connect";
                case ItemKind::BusEntry: return "Bus to wire entry";
                case ItemKind::Text:
                case ItemKind::LibraryText: return "Graphic Text " + quoted(item.text);
                case ItemKind::TextBox: return "Text box " + quoted(item.text);
                case ItemKind::TableCell: return "Table Cell " + (item.firstField ? item.firstField->first : std::string());
                case ItemKind::Label: return "Label " + quoted(item.text);
                case ItemKind::GlobalLabel: return "Global Label " + quoted(item.text);
                case ItemKind::HierarchicalLabel: return "Hierarchical Label " + quoted(item.text);
                case ItemKind::DirectiveLabel:
                    if (!item.firstField) {
                        return "Directive Label";
                    }
                    return "Directive Label [" + item.firstField->first + " " +
                           (item.firstField->second.empty() ? std::string("(empty)") : item.firstField->second) + "]";
                case ItemKind::Symbol: {
                    const std::string& unshortened = item.baseReference.empty() ? item.reference : item.baseReference;
                    return "Symbol " + menuText(unshortened) + " [" + menuText(item.libraryItem) + "]";
                }
                case ItemKind::Pin: {
                    std::string out = "Symbol " + reference + (item.hidden ? " Hidden pin " : " Pin ") + item.text + " [";
                    if (!item.name.empty()) {
                        out += detail::decodedBraceEscapes(item.name) + ", ";
                    }
                    out += std::string(kicadPinTypeName(item.pinType.value_or(schematic::PinElectricalType::Unspecified))) + ", ";
                    return out + std::string(kicadPinShapeName(item.pinShape.value_or(schematic::PinGraphicStyle::Line))) + "]";
                }
                case ItemKind::Sheet: return "Hierarchical Sheet " + quoted(item.reference);
                case ItemKind::SheetPin: return "Hierarchical Sheet Pin " + quoted(item.text);
                case ItemKind::Field: return "Field " + item.name + " " + (item.text.empty() ? std::string("(empty)") : quoted(item.text));
                case ItemKind::WorksheetText: return {};
            }
            return {};
        }

        std::string describe(const Violation& violation) {
            std::string out(title(violation.check));
            if (const std::string detail = detailShown(violation); !detail.empty()) {
                out += " (" + detail + ")";
            }
            for (std::size_t i = 0; i < violation.items.size(); ++i) {
                out += (i == 0 ? ": " : ", ") + itemName(violation.items[i]);
            }
            return out;
        }

        Json encode(const Report& report) {
            const Totals counted = totals(report);
            Json out = Json::object();
            out["totals"] = Json{{"errors", counted.errors}, {"warnings", counted.warnings}, {"ignored", counted.ignored}, {"excluded", counted.excluded}};
            Json sheets = Json::array();
            for (const auto& sheet : report.sheets) {
                Json entry{{"path", sheet.path}, {"name", sheet.name}};
                if (sheet.page) {
                    entry["page"] = *sheet.page;
                }
                sheets.push_back(std::move(entry));
            }
            out["sheets"] = std::move(sheets);
            Json violations = Json::array();
            for (const auto& violation : report.violations) {
                Json entry = Json::object();
                entry["check"] = std::string(to_string(violation.check));
                entry["severity"] = std::string(qicad::to_string(violation.severity));
                entry["description"] = describe(violation);
                Json items = Json::array();
                for (const auto& item : violation.items) {
                    items.push_back(encodedItem(item));
                }
                entry["items"] = std::move(items);
                Json locations = Json::array();
                for (const auto& location : violation.locations) {
                    locations.push_back(Json{{"sheet", location.sheet}, {"x", location.point.x()}, {"y", location.point.y()}});
                }
                entry["locations"] = std::move(locations);
                if (violation.marker) {
                    entry["marker"] = encode(Exclusion{*violation.marker, std::nullopt})["marker"];
                }
                if (violation.exclusion) {
                    entry["exclusion"] = encode(*violation.exclusion);
                }
                std::visit(
                    [&](const auto& detail) {
                        using D = std::decay_t<decltype(detail)>;
                        if constexpr (std::is_same_v<D, Names>) {
                            entry["names"] = detail.names;
                        } else if constexpr (std::is_same_v<D, MissingUnits>) {
                            entry["missing_units"] = detail.units;
                            entry["more_units"] = detail.more;
                        } else if constexpr (std::is_same_v<D, UnresolvedReference>) {
                            entry["reference"] = detail.reference;
                        } else if constexpr (std::is_same_v<D, Assertion>) {
                            entry["message"] = detail.message;
                        } else if constexpr (std::is_same_v<D, PinMapEntry>) {
                            entry["pin_map"] = Json{{"map", detail.map}, {"pin", detail.pin}, {"pad", detail.pad}};
                        } else if constexpr (std::is_same_v<D, NetChain>) {
                            entry["net_chain"] = detail.name;
                        } else if constexpr (std::is_same_v<D, LibrarySymbol>) {
                            entry["library_symbol"] = Json{{"library", detail.library}, {"symbol", detail.symbol}};
                            if (!detail.reason.empty()) {
                                entry["library_symbol"]["reason"] = detail.reason;
                                entry["library_symbol"]["message"] = detail.message;
                            }
                            if (!detail.uri.empty()) {
                                entry["library_symbol"]["uri"] = detail.uri;
                            }
                        } else if constexpr (std::is_same_v<D, FootprintLink>) {
                            entry["footprint_link"] = Json{{"id", detail.id},         {"library", detail.library}, {"footprint", detail.footprint},
                                                           {"reason", detail.reason}, {"message", detail.message}};
                            if (!detail.uri.empty()) {
                                entry["footprint_link"]["uri"] = detail.uri;
                            }
                        } else if constexpr (std::is_same_v<D, FootprintPad>) {
                            entry["footprint_pad"] = Json{{"footprint", detail.footprint}};
                            for (const auto& [name, value] : {std::pair{"map", &detail.map}, std::pair{"pin", &detail.pin}, std::pair{"pad", &detail.pad}}) {
                                if (!value->empty()) {
                                    entry["footprint_pad"][name] = *value;
                                }
                            }
                        } else if constexpr (std::is_same_v<D, ReferenceMismatch>) {
                            entry["reference_mismatch"] = Json{{"reference", detail.reference}};
                            entry["reference_mismatch"][detail.first.empty() ? "suffix" : "first"] = detail.first.empty() ? detail.suffix : detail.first;
                        } else if constexpr (std::is_same_v<D, VariantSymbol>) {
                            entry["variant_symbol"] = Json{{"variant", detail.variant}, {"alternate", detail.alternate}};
                            if (!detail.finding.empty()) {
                                entry["variant_symbol"]["finding"] = detail.finding;
                            }
                        }
                    },
                    violation.detail);
                violations.push_back(std::move(entry));
            }
            out["violations"] = std::move(violations);
            Json skipped = Json::array();
            for (const auto& entry : report.skipped) {
                skipped.push_back(Json{{"check", std::string(to_string(entry.check))}, {"reason", std::string(to_string(entry.reason))}});
            }
            out["skipped"] = std::move(skipped);
            Json warnings = Json::array();
            for (const auto& warning : report.warnings) {
                warnings.push_back(warning.message);
            }
            out["warnings"] = std::move(warnings);
            return out;
        }

        std::string_view to_string(ReportUnits units) noexcept {
            switch (units) {
                case ReportUnits::Millimetres: return "mm";
                case ReportUnits::Inches: return "in";
                case ReportUnits::Mils: return "mils";
            }
            return "mm";
        }

        std::string reportFile(const Report& report, const ReportFileOptions& options) {
            const std::string units(to_string(options.units));
            std::string out = "ERC report (" + options.created + ", Encoding UTF8)\n";
            out += options.exclusions ? "Report includes: Errors, Warnings, Exclusions\n" : "Report includes: Errors, Warnings\n";
            // Sheets by page number: the order Report::sheets are in.
            std::vector<std::vector<std::size_t>> ofSheet(report.sheets.size());
            for (const auto& group : bySheet(report)) {
                ofSheet[group.sheet] = group.violations;
            }
            std::size_t errors = 0;
            std::size_t warnings = 0;
            for (std::size_t sheet = 0; sheet < report.sheets.size(); ++sheet) {
                out += "\n***** Sheet " + report.sheets[sheet].name + "\n";
                for (const std::size_t index : ofSheet[sheet]) {
                    const Violation& violation = report.violations[index];
                    if (!listed(violation, options)) {
                        continue;
                    }
                    ++(violation.severity == Severity::Error ? errors : warnings);
                    out += "[" + std::string(to_string(violation.check)) + "]: " + message(violation) + "\n";
                    out += "    ; " + std::string(qicad::to_string(violation.severity)) + (violation.exclusion ? " (excluded)" : "") + "\n";
                    if (violation.exclusion && violation.exclusion->comment && !violation.exclusion->comment->empty()) {
                        out += "    " + *violation.exclusion->comment + "\n";
                    }
                    for (const ViolationItem* item : shownItems(violation)) {
                        out += "    @(" + reportNumber(inUnits(item->position.x(), options.units), options.units) + " " + units + ", " +
                               reportNumber(inUnits(item->position.y(), options.units), options.units) + " " + units + "): " + kicadItemDescription(*item, options.units) + "\n";
                    }
                }
            }
            out += std::format("\n ** ERC messages: {}  Errors {}  Warnings {}\n", errors + warnings, errors, warnings);
            out += "\n ** Ignored checks:\n";
            const std::vector<Check> ignored = ignoredChecks(options);
            if (ignored.empty()) {
                out += "    - None\n";
            }
            for (const Check check : ignored) {
                out += "    - " + std::string(title(check)) + "\n";
            }
            return out;
        }

        OrderedJson reportJson(const Report& report, const ReportFileOptions& options) {
            OrderedJson out = OrderedJson::object();
            out["$schema"] = "https://schemas.kicad.org/erc.v1.json";
            out["source"] = options.schematicName;
            out["date"] = options.created;
            out["kicad_version"] = !options.version.empty() ? options.version : Generator::currentLibQiCad.version.value_or("");
            out["coordinate_units"] = std::string(to_string(options.units));
            OrderedJson severities = OrderedJson::array();
            severities.push_back("error");
            severities.push_back("warning");
            if (options.exclusions) {
                severities.push_back("exclusion");
            }
            out["included_severities"] = std::move(severities);
            std::vector<std::vector<std::size_t>> ofSheet(report.sheets.size());
            for (const auto& group : bySheet(report)) {
                ofSheet[group.sheet] = group.violations;
            }
            std::vector<std::size_t> order(report.sheets.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                order[i] = i;
            }
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return report.sheets[i].traversal; });
            OrderedJson sheets = OrderedJson::array();
            for (const std::size_t sheet : order) {
                OrderedJson entry = OrderedJson::object();
                entry["uuid_path"] = report.sheets[sheet].path;
                entry["path"] = report.sheets[sheet].name;
                OrderedJson violations = OrderedJson::array();
                for (const std::size_t index : ofSheet[sheet]) {
                    const Violation& violation = report.violations[index];
                    if (!listed(violation, options)) {
                        continue;
                    }
                    OrderedJson shown = OrderedJson::object();
                    shown["type"] = std::string(to_string(violation.check));
                    shown["description"] = message(violation);
                    shown["severity"] = std::string(qicad::to_string(violation.severity));
                    OrderedJson items = OrderedJson::array();
                    for (const ViolationItem* item : shownItems(violation)) {
                        OrderedJson named = OrderedJson::object();
                        named["uuid"] = item->uuid.str();
                        named["description"] = kicadItemDescription(*item, options.units);
                        OrderedJson position = OrderedJson::object();
                        position["x"] = inUnits(item->position.x(), options.units);
                        position["y"] = inUnits(item->position.y(), options.units);
                        named["pos"] = std::move(position);
                        items.push_back(std::move(named));
                    }
                    shown["items"] = std::move(items);
                    if (violation.exclusion) {
                        shown["excluded"] = true;
                        shown["comment"] = violation.exclusion->comment.value_or("");
                    }
                    violations.push_back(std::move(shown));
                }
                entry["violations"] = std::move(violations);
                sheets.push_back(std::move(entry));
            }
            out["sheets"] = std::move(sheets);
            OrderedJson ignored = OrderedJson::array();
            for (const Check check : ignoredChecks(options)) {
                OrderedJson entry = OrderedJson::object();
                entry["key"] = std::string(to_string(check));
                entry["description"] = std::string(title(check));
                ignored.push_back(std::move(entry));
            }
            out["ignored_checks"] = std::move(ignored);
            return out;
        }

    }  // namespace erc

}  // namespace qicad
