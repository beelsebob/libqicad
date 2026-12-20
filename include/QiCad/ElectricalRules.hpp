/// @file
/// Electrical rule checking: what to check a schematic hierarchy for, and what
/// was found.  Schematic::checkElectricalRules() and the ElectricalRules job (see
/// Schematic.hpp) do the checking, as `docs/Electrical Rule Checking.md` describes
/// it.  Lengths are millimetres.
///
/// This mirrors design rule checking (DesignRules.hpp): a RuleSet says what to
/// check, a Report what was found, each finding a Violation carrying data only,
/// which describe() turns into text, and a Marker its persisted identity, which
/// an Exclusion in the project's `erc.erc_exclusions` names.
///
/// Checks needing what no file holds (simulation context; symbol libraries
/// unless Environment::symbolLibraries gives them; footprint libraries unless
/// Environment::footprintLibraries does) are listed in Report::skipped, never
/// guessed.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/FlatSet.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project/ERCSettings.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"

namespace qicad {

    namespace detail {
        struct ErcJob;
    }  // namespace detail

    namespace erc {

        /// A check, one for each `erc.rule_severities` key of the specification's
        /// table, in its order, and then the checks with no key of their own.
        enum class Check {
            DuplicateSheetNames,  ///< `duplicate_sheet_names`: duplicate sheet names within a sheet.
            EndpointOffGrid,      ///< `endpoint_off_grid`: connection point off the connection grid.
            PinNotConnected,      ///< `pin_not_connected`: pin not connected.
            PinNotDriven,         ///< `pin_not_driven`: input pin not driven by any output pin.
            PowerPinNotDriven,    ///< `power_pin_not_driven`: power input pin not driven by any power output pin.
            DuplicatePins,        ///< `duplicate_pins`: pins of one number on different nets.
            WiredImplicitPower,   ///< `wired_implicit_power`: invisible power pin wired.
            /// The pin matrix's warnings; its errors are PinToPinError.
            PinToPin,
            HierLabelMismatch,          ///< `hier_label_mismatch`: sheet pin and hierarchical label do not match.
            FourWayJunction,            ///< `four_way_junction`: four or more connections at one point.
            LabelMultipleWires,         ///< `label_multiple_wires`: label joins wires crossing it.
            NoConnectConnected,         ///< `no_connect_connected`: no-connect connected.
            NoConnectDangling,          ///< `no_connect_dangling`: no-connect flag not connected to anything.
            LabelDangling,              ///< `label_dangling`: label not connected.
            IsolatedPinLabel,           ///< `isolated_pin_label`: label connected to only one pin.
            SimilarLabels,              ///< `similar_labels`: labels differ only in case or form.
            SimilarPower,               ///< `similar_power`: power symbols differ only in case or form.
            SimilarLabelAndPower,       ///< `similar_label_and_power`: label and power symbol differ only in case or form.
            SingleGlobalLabel,          ///< `single_global_label`: global label used only once.
            SameLocalGlobalLabel,       ///< `same_local_global_label`: local and global label of one name.
            SameLocalGlobalPower,       ///< `same_local_global_power`: local and global power symbol of one name.
            DifferentUnitFootprint,     ///< `different_unit_footprint`: units of one symbol with different footprints.
            DifferentUnitNet,           ///< `different_unit_net`: pin of one number on different nets in different units.
            BusDefinitionConflict,      ///< `bus_definition_conflict`: conflicting bus alias definitions.
            MultipleNetNames,           ///< `multiple_net_names`: more than one name given to one wire.
            NetNotBusMember,            ///< `net_not_bus_member`: net not a member of the bus it enters.
            BusToBusConflict,           ///< `bus_to_bus_conflict`: buses with no members in common connected.
            BusToNetConflict,           ///< `bus_to_net_conflict`: bus and net connected.
            GroundPinNotGround,         ///< `ground_pin_not_ground`: ground pin not connected to ground.
            StackedPinName,             ///< `stacked_pin_name`: malformed stacked pin number.
            FieldNameWhitespace,        ///< `field_name_whitespace`: field name with space before or after it.
            EmptyLabelName,             ///< `empty_label_name`: label with no name.
            EmptyPowerValue,            ///< `empty_power_value`: power symbol with no value.
            PinMapBadPad,               ///< `pin_map_bad_pad`: pin map names a pad the footprint has none of.
            PinMapUnmappedPin,          ///< `pin_map_unmapped_pin`: connected pin maps to no pad.
            PinMapDuplicatePad,         ///< `pin_map_duplicate_pad`: pins mapped to the same pad.
            PinMapStalePin,             ///< `pin_map_stale_pin`: pin map names a pin the symbol has none of.
            UnresolvedVariable,         ///< `unresolved_variable`: unresolved text variable.
            GenericWarning,             ///< `generic-warning`: a warning that text in the schematic gives.
            GenericError,               ///< `generic-error`: an error that text in the schematic gives.
            UndefinedNetclass,          ///< `undefined_netclass`: undefined net class.
            SimulationModelIssue,       ///< `simulation_model_issue`: simulation model problem.
            WireDangling,               ///< `wire_dangling`: wires not connected to anything.
            LibSymbolIssues,            ///< `lib_symbol_issues`: symbol's library or symbol not found.
            LibSymbolMismatch,          ///< `lib_symbol_mismatch`: symbol differs from its library's.
            FootprintLinkIssues,        ///< `footprint_link_issues`: footprint not found.
            FootprintFilter,            ///< `footprint_filter`: footprint matches none of the symbol's filters.
            Unannotated,                ///< `unannotated`: symbol not annotated.
            ExtraUnits,                 ///< `extra_units`: unit beyond the symbol's units.
            MissingUnit,                ///< `missing_unit`: units not placed.
            MissingInputPin,            ///< `missing_input_pin`: units with input pins not placed.
            MissingBidiPin,             ///< `missing_bidi_pin`: units with bidirectional pins not placed.
            MissingPowerPin,            ///< `missing_power_pin`: units with power input pins not placed.
            UnitValueMismatch,          ///< `unit_value_mismatch`: units of one symbol with different values.
            DuplicateReference,         ///< `duplicate_reference`: duplicate reference.
            BusEntryNeeded,             ///< `bus_entry_needed`: bus entry needed.
            UnconnectedWireEndpoint,    ///< `unconnected_wire_endpoint`: unconnected wire end.
            VariantSymbolInvalid,       ///< `variant_symbol_invalid`: variant's symbol cannot be found.
            VariantSymbolIncompatible,  ///< `variant_symbol_incompatible`: variant's symbol does not fit the symbol it stands for.
            DuplicateSheetSuffix,       ///< `duplicate_sheet_suffix`: reused sheets with the same reference suffix.
            ReferenceSuffixMismatch,    ///< `ref_suffix_mismatch`: reference that does not match its reused sheet.
            LibraryPartNotReleased,     ///< `lib_part_not_released`: workspace part that is not released.
            // Reported apart, with no key of its own: the pin matrix's errors,
            // which `pin_to_pin` does not set the severity of.
            PinToPinError,  ///< `pin_to_pin`: conflicting pin types connected.
        };

        /// Every check, in the order of Check.
        [[nodiscard]] std::span<const Check> allChecks() noexcept;
        /// Its `rule_severities` key (`pin_to_pin` for both pin-matrix checks).
        [[nodiscard]] std::string_view to_string(Check check) noexcept;
        /// The check a `rule_severities` key sets (`pin_to_pin` the matrix's
        /// warnings); none for any other text.
        [[nodiscard]] std::optional<Check> check(std::string_view key) noexcept;
        /// The severity a project that does not say gives `check`.
        [[nodiscard]] Severity defaultSeverity(Check check) noexcept;
        /// The annotation checks (`unannotated`, `extra_units`, `unit_value_mismatch`
        /// and `duplicate_reference`): KiCad's dialog runs them before the others,
        /// its headless job does not, so a RuleSet for comparison with that leaves
        /// them out.
        [[nodiscard]] std::span<const Check> annotationChecks() noexcept;
        /// Whether `check`'s severity is its own and not the project's: the text
        /// assertions, the pin matrix's errors and duplicate pins.
        [[nodiscard]] bool hasFixedSeverity(Check check) noexcept;

        /// A persisted marker type, `ERCET_` and the suffix of the specification's
        /// table: one for each check, but two for `pin_to_pin`.
        enum class MarkerType {
            DuplicateSheetName,         ///< `ERCET_DUPLICATE_SHEET_NAME`.
            EndpointOffGrid,            ///< `ERCET_ENDPOINT_OFF_GRID`.
            PinNotConnected,            ///< `ERCET_PIN_NOT_CONNECTED`.
            PinNotDriven,               ///< `ERCET_PIN_NOT_DRIVEN`.
            PowerPinNotDriven,          ///< `ERCET_POWERPIN_NOT_DRIVEN`.
            DuplicatePinError,          ///< `ERCET_DUPLICATE_PIN_ERROR`.
            WiredImplicitPower,         ///< `ERCET_WIRED_IMPLICIT_POWER`.
            PinToPinWarning,            ///< `ERCET_PIN_TO_PIN_WARNING`.
            PinToPinError,              ///< `ERCET_PIN_TO_PIN_ERROR`.
            HierarchicalLabel,          ///< `ERCET_HIERARCHICAL_LABEL`.
            FourWayJunction,            ///< `ERCET_FOUR_WAY_JUNCTION`.
            LabelMultipleWires,         ///< `ERCET_LABEL_MULTIPLE_WIRES`.
            NoConnectConnected,         ///< `ERCET_NOCONNECT_CONNECTED`.
            NoConnectNotConnected,      ///< `ERCET_NOCONNECT_NOT_CONNECTED`.
            LabelNotConnected,          ///< `ERCET_LABEL_NOT_CONNECTED`.
            LabelSinglePin,             ///< `ERCET_LABEL_SINGLE_PIN`.
            SimilarLabels,              ///< `ERCET_SIMILAR_LABELS`.
            SimilarPower,               ///< `ERCET_SIMILAR_POWER`.
            SimilarLabelAndPower,       ///< `ERCET_SIMILAR_LABEL_AND_POWER`.
            SingleGlobalLabel,          ///< `ERCET_SINGLE_GLOBAL_LABEL`.
            SameLocalGlobalLabel,       ///< `ERCET_SAME_LOCAL_GLOBAL_LABEL`.
            SameLocalGlobalPower,       ///< `ERCET_SAME_LOCAL_GLOBAL_POWER`.
            DifferentUnitFootprint,     ///< `ERCET_DIFFERENT_UNIT_FP`.
            DifferentUnitNet,           ///< `ERCET_DIFFERENT_UNIT_NET`.
            BusAliasConflict,           ///< `ERCET_BUS_ALIAS_CONFLICT`.
            DriverConflict,             ///< `ERCET_DRIVER_CONFLICT`.
            BusEntryConflict,           ///< `ERCET_BUS_ENTRY_CONFLICT`.
            BusToBusConflict,           ///< `ERCET_BUS_TO_BUS_CONFLICT`.
            BusToNetConflict,           ///< `ERCET_BUS_TO_NET_CONFLICT`.
            GroundPinNotGround,         ///< `ERCET_GROUND_PIN_NOT_GROUND`.
            StackedPinSyntax,           ///< `ERCET_STACKED_PIN_SYNTAX`.
            FieldNameWhitespace,        ///< `ERCET_FIELD_NAME_WHITESPACE`.
            EmptyLabelName,             ///< `ERCET_EMPTY_LABEL_NAME`.
            EmptyPowerValue,            ///< `ERCET_EMPTY_POWER_VALUE`.
            PinMapBadPad,               ///< `ERCET_PIN_MAP_BAD_PAD`.
            PinMapUnmappedPin,          ///< `ERCET_PIN_MAP_UNMAPPED_PIN`.
            PinMapDuplicatePad,         ///< `ERCET_PIN_MAP_DUPLICATE_PAD`.
            PinMapStalePin,             ///< `ERCET_PIN_MAP_STALE_PIN`.
            UnresolvedVariable,         ///< `ERCET_UNRESOLVED_VARIABLE`.
            GenericWarning,             ///< `ERCET_GENERIC_WARNING`.
            GenericError,               ///< `ERCET_GENERIC_ERROR`.
            UndefinedNetclass,          ///< `ERCET_UNDEFINED_NETCLASS`.
            SimulationModel,            ///< `ERCET_SIMULATION_MODEL`.
            WireDangling,               ///< `ERCET_WIRE_DANGLING`.
            LibSymbolIssues,            ///< `ERCET_LIB_SYMBOL_ISSUES`.
            LibSymbolMismatch,          ///< `ERCET_LIB_SYMBOL_MISMATCH`.
            FootprintLinkIssues,        ///< `ERCET_FOOTPRINT_LINK_ISSUES`.
            FootprintFilters,           ///< `ERCET_FOOTPRINT_FILTERS`.
            Unannotated,                ///< `ERCET_UNANNOTATED`.
            ExtraUnits,                 ///< `ERCET_EXTRA_UNITS`.
            MissingUnit,                ///< `ERCET_MISSING_UNIT`.
            MissingInputPin,            ///< `ERCET_MISSING_INPUT_PIN`.
            MissingBidiPin,             ///< `ERCET_MISSING_BIDI_PIN`.
            MissingPowerInputPin,       ///< `ERCET_MISSING_POWER_INPUT_PIN`.
            DifferentUnitValue,         ///< `ERCET_DIFFERENT_UNIT_VALUE`.
            DuplicateReference,         ///< `ERCET_DUPLICATE_REFERENCE`.
            BusEntryNeeded,             ///< `ERCET_BUS_ENTRY_NEEDED`.
            UnconnectedWireEndpoint,    ///< `ERCET_UNCONNECTED_WIRE_ENDPOINT`.
            VariantSymbolInvalid,       ///< `ERCET_VARIANT_SYMBOL_INVALID`.
            VariantSymbolIncompatible,  ///< `ERCET_VARIANT_SYMBOL_INCOMPATIBLE`.
            DuplicateSheetSuffix,       ///< `ERCET_DUPLICATE_SHEET_SUFFIX`.
            ReferenceSuffixMismatch,    ///< `ERCET_REF_SUFFIX_MISMATCH`.
            LibraryPartNotReleased,     ///< `ERCET_LIB_PART_NOT_RELEASED`.
        };

        /// `ERCET_PIN_NOT_CONNECTED`, and so on.
        [[nodiscard]] std::string_view to_string(MarkerType type) noexcept;
        /// The marker type an identifier such as `ERCET_PIN_NOT_CONNECTED` names, if it names one.
        [[nodiscard]] std::optional<MarkerType> markerType(std::string_view identifier) noexcept;
        /// The marker type `check` persists as (the matrix's warnings and errors
        /// apart).
        [[nodiscard]] MarkerType markerType(Check check) noexcept;

        /// A sheet instance's path as a marker holds it: its sheets' UUIDs from the
        /// root's own, which is first.
        using SheetPath = std::vector<Uuid>;

        /// A violation's identity, as the check emits it, and as the project's
        /// `erc.erc_exclusions` persists it.  Exclusions read from a project keep
        /// their markers verbatim and are only ever compared, never rebuilt.
        struct Marker {
            MarkerType type{};  ///< What kind of violation it marks.
            /// `position`: the marker's point, in nanometres, on the schematic's
            /// 100 nm grid.
            std::int64_t xNanometres = 0;
            std::int64_t yNanometres = 0;  ///< Its y, as `xNanometres`.
            /// The main item, then the auxiliary one and any others, in the
            /// check's order of roles, never sorted.  An item with no UUID is left
            /// out.
            std::vector<Uuid> items;
            /// The sheet instance the marker is on, and those of its main and
            /// auxiliary items.
            std::optional<SheetPath> sheetSpecificPath;
            std::optional<SheetPath> mainItemSheetPath;  ///< The sheet instance its main item is on.
            std::optional<SheetPath> auxItemSheetPath;   ///< The sheet instance its auxiliary item is on.
            /// What locates a field's text assertion within the field's owner, the
            /// main item: the field's text as stored (its value, not its name),
            /// `child.text_value`.  Other text checks name the owner alone.
            std::optional<std::string> child;

            friend auto operator<=>(const Marker&, const Marker&) = default;
        };

        /// One `erc.erc_exclusions` entry.
        struct Exclusion {
            Marker marker;                       ///< The violation it excludes.
            std::optional<std::string> comment;  ///< Not part of matching.

            friend bool operator==(const Exclusion&, const Exclusion&) = default;
        };

        /// Whether `exclusion` matches `marker`: equal markers.
        [[nodiscard]] bool matches(const Exclusion& exclusion, const Marker& marker) noexcept;

        /// Decode and encode `erc.erc_exclusions` entries: objects (a `marker` and an
        /// optional `comment`), and the legacy forms, a `RULE|X|Y|MAIN|AUX` string
        /// (or with `|SPECIFIC|MAIN-PATH|AUX-PATH` after it), X and Y in internal
        /// units, or an array of that string and an optional comment.  An entry that
        /// is none of these, or names no known marker type, decodes to none, and
        /// should be left in the project as it is.
        [[nodiscard]] std::optional<Exclusion> decodeExclusion(const Json& entry);
        /// `exclusion` as an entry of `erc.erc_exclusions`.
        [[nodiscard]] Json encode(const Exclusion& exclusion);

        /// The specification's default pin matrix.
        [[nodiscard]] project::PinMap defaultPinMap() noexcept;
        /// The matrix row and column of a pin's electrical type.
        [[nodiscard]] project::PinType pinType(schematic::PinElectricalType type) noexcept;

        /// What to check and how.  A copy holds everything it needs, so it can be
        /// handed to another thread.
        struct RuleSet {
            /// The checks to run and the severity each reports at.  A check not
            /// listed is not run; one at Ignore is, its violations marked so, as
            /// for design rules.  Two exceptions follow the specification.  The pin
            /// matrix's classifications report at their own severities, warning
            /// and error; Ignore disables one, and it is set aside before pairs are
            /// chosen.  The text assertions are not looked for at all unless
            /// UnresolvedVariable is run and not at Ignore.
            std::map<Check, Severity> checks;
            /// `erc.pin_map`: what each pair of pin types connected together is.
            project::PinMap pinMap = defaultPinMap();
            /// The grid connection points should be on, in millimetres: the
            /// project's `schematic.connection_grid_size` (in mils) rounded to
            /// 100 nm, if that is 25 to 10000 mil, else 50 mil.  Only
            /// endpoint_off_grid uses it; points connect wherever they coincide.
            double connectionGrid = 1.27;
            /// Whether an undriven net reports each of its pins needing a driver,
            /// rather than one (KiCad's Show all errors).
            bool showAllErrors = false;
            /// Decoded `erc.erc_exclusions` entries; matching violations are marked.
            std::vector<Exclusion> exclusions;
            /// What could not be taken from the files, such as an exclusion that
            /// does not decode; every report under these rules repeats them.
            std::vector<Error> warnings;

            friend bool operator==(const RuleSet&, const RuleSet&) = default;
        };

        /// What a violation's item is.
        enum class ItemKind {
            Wire,               ///< A wire.
            Bus,                ///< A bus.
            Junction,           ///< A junction.
            NoConnect,          ///< A no-connect flag.
            BusEntry,           ///< A bus entry.
            Text,               ///< Text.
            TextBox,            ///< A text box.
            TableCell,          ///< A cell of a table.
            Label,              ///< A local label.
            GlobalLabel,        ///< A global label.
            HierarchicalLabel,  ///< A hierarchical label.
            DirectiveLabel,     ///< A directive label.
            Symbol,             ///< A placed symbol.
            Pin,                ///< A pin of a placed symbol.
            Sheet,              ///< A sheet symbol.
            SheetPin,           ///< A pin of a sheet symbol.
            Field,              ///< A field of a symbol, a label or a sheet.
            /// Text of a placed symbol's definition.
            LibraryText,
            /// Text of the worksheet a page is drawn on.
            WorksheetText,
        };

        /// What it is called, for a person to read.
        [[nodiscard]] std::string_view to_string(ItemKind kind) noexcept;

        /// An item a violation implicates, with what a person needs to know it by,
        /// so that a report needs no schematic to say it.
        struct ViolationItem {
            ItemKind kind{};  ///< What kind of item it is.
            /// The instance path of the sheet it is on (SchematicSheet::path).
            std::string sheet;
            /// Its index in that sheet's document's `items`; for worksheet text, in
            /// the worksheet's.
            std::size_t item = 0;
            /// For a pin, its index among its symbol's active pins; for a sheet pin,
            /// among its sheet's `pins`; for a field, among its owner's
            /// `properties`; for a table cell, among its table's `cells`; for library
            /// text, among its symbol's selected bodies' items; for worksheet text,
            /// which repeated copy.  None otherwise.
            std::optional<std::size_t> sub;
            /// Its identity in a marker: the item's own UUID, a pin's placed UUID
            /// (*its symbol's when it has none), and a field's or library text's
            /// owner's.  Empty when it has none, as worksheet text has not.
            Uuid uuid;
            /// Where it is, as a report gives it: a pin's or a sheet pin's
            /// connection point, a line's start, a field's or text's anchor, a
            /// symbol's or sheet's position.
            Point2d position;
            /// The displayed reference of a symbol, or of the symbol a pin, field or
            /// library text is of; a sheet's name, for it and its pins and fields.
            std::string reference;
            /// What it shows: a label's or sheet pin's text, a pin's number, a
            /// field's value, text's text, as resolved for the check.
            std::string text;
            /// A pin's name; a field's name.
            std::string name;
            /// A pin's electrical type in effect (its alternate's, if it has one).
            std::optional<schematic::PinElectricalType> pinType;
            /// The full name of its net; empty for an item on none or with no name.
            std::string net;
            /// For a symbol, and a pin or field of one: the symbol's reference
            /// without its unit suffix.
            std::string baseReference{};
            /// For a symbol: its library ID's item name, without the nickname.
            std::string libraryItem{};
            /// For a pin: whether it is hidden, and its graphic style in effect
            /// (its alternate's, if it has one).
            bool hidden = false;
            std::optional<schematic::PinGraphicStyle> pinShape{};  ///< For a pin: its graphic style in effect.
            /// For a wire or bus: its last point (`position` is its first).
            std::optional<Point2d> end{};
            /// For a directive label: its first field's name and shown text, if
            /// it has a field.  For a table cell: its address (`A0`), in `first`.
            std::optional<std::pair<std::string, std::string>> firstField{};

            friend bool operator==(const ViolationItem&, const ViolationItem&) = default;
        };

        /// Where a violation is.
        struct Location {
            /// The instance path of the sheet it is on.
            std::string sheet;
            Point2d point;  ///< The point itself, in mm on the sheet.

            friend bool operator==(const Location&, const Location&) = default;
        };

        /// Facts a few checks need beyond items and locations.
        struct NoDetail {
            friend bool operator==(const NoDetail&, const NoDetail&) = default;
        };

        /// Names at odds: two drivers of a net, two nets of one pin number, similar
        /// or equal spellings, a missing counterpart's name, an undefined class.
        struct Names {
            std::vector<std::string> names;  ///< The names.

            friend bool operator==(const Names&, const Names&) = default;
        };

        /// missing_unit and the missing pin types: up to three units' names, and
        /// whether there are more.
        struct MissingUnits {
            std::vector<std::string> units;  ///< The names of the first three units.
            bool more = false;               ///< Whether there are more.

            friend bool operator==(const MissingUnits&, const MissingUnits&) = default;
        };

        /// unresolved_variable: the first reference left unexpanded, `${NAME}`.
        struct UnresolvedReference {
            std::string reference;  ///< The reference, `${NAME}`.

            friend bool operator==(const UnresolvedReference&, const UnresolvedReference&) = default;
        };

        /// generic_warning and generic_error: the assertion's message.
        struct Assertion {
            std::string message;  ///< The assertion's message.

            friend bool operator==(const Assertion&, const Assertion&) = default;
        };

        /// pin_map_stale_pin and pin_map_duplicate_pad: the map and its entry.
        struct PinMapEntry {
            std::string map;  ///< The map's name.
            std::string pin;  ///< The pin's number.
            std::string pad;  ///< The pad's number.

            friend bool operator==(const PinMapEntry&, const PinMapEntry&) = default;
        };

        /// pin_to_pin between nets of a net chain: the chain.
        struct NetChain {
            std::string name;  ///< The chain's name.

            friend bool operator==(const NetChain&, const NetChain&) = default;
        };

        /// lib_symbol_issues and lib_symbol_mismatch: the library and symbol a
        /// placed symbol's library ID names, and for lib_symbol_issues why the
        /// symbol cannot be had (symbolLibraries::to_string()), what was found
        /// wanting and, for an unavailable library, its expanded URI.
        struct LibrarySymbol {
            std::string library;  ///< The library's nickname.
            std::string symbol;   ///< The symbol's name.
            std::string reason;   ///< Why the symbol cannot be had.
            std::string message;  ///< What was found wanting.
            std::string uri{};    ///< The library's expanded URI, for one that is unavailable.

            friend bool operator==(const LibrarySymbol&, const LibrarySymbol&) = default;
        };

        /// footprint_link_issues: the placed symbol's Footprint field as
        /// resolved, the nickname and item it was split into (illegal item
        /// characters repaired), why its footprint cannot be had
        /// (`invalid_id`, or footprintLibraries::to_string()), what was found
        /// wanting and, for an unavailable library, its expanded URI.
        struct FootprintLink {
            std::string id;         ///< The Footprint field, as resolved.
            std::string library;    ///< The library's nickname.
            std::string footprint;  ///< The footprint's name.
            std::string reason;     ///< Why the footprint cannot be had.
            std::string message;    ///< What was found wanting.
            std::string uri{};      ///< The library's expanded URI, for one that is unavailable.

            friend bool operator==(const FootprintLink&, const FootprintLink&) = default;
        };

        /// pin_map_bad_pad: a map, a pad it names, and the associated footprint
        /// without it; pin_map_unmapped_pin: the pin's number (in `pin`) and
        /// the assigned footprint, with no map or pad.
        struct FootprintPad {
            std::string map;        ///< The map's name.
            std::string pin;        ///< The pin's number.
            std::string pad;        ///< The pad's number.
            std::string footprint;  ///< The footprint's library ID.

            friend bool operator==(const FootprintPad&, const FootprintPad&) = default;
        };

        /// variant_symbol_invalid and variant_symbol_incompatible: the variant,
        /// the alternate library ID it puts in the symbol's place and, for
        /// variant_symbol_incompatible, the one incompatibility found, in
        /// KiCad's English (`Unit 1, body style 1: pin '3' not found in
        /// candidate`).
        struct VariantSymbol {
            std::string variant;    ///< The variant's name.
            std::string alternate;  ///< The alternate symbol's library ID.
            std::string finding{};  ///< The incompatibility found.

            friend bool operator==(const VariantSymbol&, const VariantSymbol&) = default;
        };

        /// ref_suffix_mismatch: a reference recorded without the suffix its sheet gives
        /// it, or whose number is not that of the first use of its sheet.
        struct ReferenceMismatch {
            std::string reference;  ///< The reference as recorded without `suffix`; else as shown.
            std::string suffix;     ///< The suffix it was recorded without; empty for the other finding.
            std::string first{};    ///< The reference its symbol has on the first use of its sheet; empty for the other.

            friend bool operator==(const ReferenceMismatch&, const ReferenceMismatch&) = default;
        };

        /// What a violation has beyond items and locations.
        using Detail = std::variant<NoDetail, Names, MissingUnits, UnresolvedReference, Assertion, PinMapEntry, NetChain, LibrarySymbol, FootprintLink,
                                    FootprintPad, VariantSymbol, ReferenceMismatch>;

        /// Something wrong with a schematic.
        struct Violation {
            Check check{};                        ///< The check that found it.
            Severity severity = Severity::Error;  ///< How much it matters, by the rules it was checked under.
            /// Every item implicated, the main one first.  Not the exclusion
            /// identity: that is `marker`.
            std::vector<ViolationItem> items;
            /// At least one; the first is the marker's.
            std::vector<Location> locations;
            /// Its persisted identity.
            std::optional<Marker> marker;
            /// The `erc.erc_exclusions` entry that matched it, comment and all.
            std::optional<Exclusion> exclusion;
            Detail detail;  ///< The facts its check has beyond these.

            friend bool operator==(const Violation&, const Violation&) = default;
        };

        /// An exclusion for `violation`; none when it has no marker.
        [[nodiscard]] std::optional<Exclusion> exclusion(const Violation& violation, std::optional<std::string> comment = {});

        /// Why a check was not run.
        enum class Unavailability {
            NeedsSymbolLibraries,     ///< It needs the symbol libraries, which were not given.
            NeedsFootprintLibraries,  ///< It needs the footprint libraries, which were not given.
            /// simulation_model_issue: this library has no simulation models.
            NeedsSimulator,
            /// lib_part_not_released: what a workspace says of its parts is not in any file.
            NeedsWorkspace,
            NotImplemented,  ///< This library does not make it.
        };

        /// Why, as a person reads it.
        [[nodiscard]] std::string_view to_string(Unavailability reason) noexcept;

        /// A check that was not run, and why.
        struct SkippedCheck {
            Check check{};            ///< The check.
            Unavailability reason{};  ///< Why it was not run.

            friend auto operator<=>(const SkippedCheck&, const SkippedCheck&) = default;
        };

        /// A sheet instance a report covers.
        struct ReportSheet {
            /// Its instance path (SchematicSheet::path), as violations name it.
            std::string path;
            /// Its human-readable path: `/`, `/A/`, `/A/B/`; below one of several
            /// top-level sheets, after its name: `/Logic/`, `/Logic/A/`.
            std::string name;
            /// Its page number: that recorded, or the one it is given when it has
            /// none or another sheet's (see Schematic::renumberPages()).
            std::optional<std::string> page;
            /// Its path as a marker holds it.
            SheetPath uuidPath;
            /// Its place in the hierarchy's depth-first traversal, each document's
            /// sheet symbols taken by X, then Y, then UUID, and several top-level
            /// sheets as the project lists them, the first's 0 (where
            /// Report::sheets are in page order).
            std::size_t traversal = 0;

            friend bool operator==(const ReportSheet&, const ReportSheet&) = default;
        };

        /// What a check of a schematic found.
        struct Report {
            /// The sheet instances checked, in page order: by page number across the
            /// whole project (whole numbers, then other text naturally), equal ones
            /// by their places in the traversals of their own top-level sheets.  A sheet can so be before the one
            /// placing it, and the root need not be first.
            std::vector<ReportSheet> sheets;
            /// In the order the checks ran and found them: by check, in the
            /// specification's order of execution, and within one, by page and then
            /// the order of items, nets or pairs it looked at.
            std::vector<Violation> violations;
            FlatSet<SkippedCheck> skipped;  ///< The checks it could not run.
            /// Sheets that could not be read, symbols with no definition, and the
            /// like: what makes the check less than complete.
            std::vector<Error> warnings;
            /// For Schematic::isCurrent().
            std::shared_ptr<const qicad::detail::ErcJob> job;
        };

        /// How many violations of a report are of each kind, each counted once.
        struct Totals {
            std::size_t errors = 0;    ///< At error severity and not excluded: what should fail a schematic.
            std::size_t warnings = 0;  ///< At warning severity and not excluded.
            std::size_t ignored = 0;   ///< At ignore severity and not excluded.
            std::size_t excluded = 0;  ///< Excluded, whatever their severity.

            friend bool operator==(const Totals&, const Totals&) = default;
        };

        /// The violations of `report`, counted.
        [[nodiscard]] Totals totals(const Report& report) noexcept;

        /// A report's violations of one sheet, as KiCad's own reports group them.
        struct SheetViolations {
            /// Index into Report::sheets.
            std::size_t sheet = 0;
            /// Indices into Report::violations: errors, then warnings, then those
            /// at ignore severity, each in the report's order.
            std::vector<std::size_t> violations;
        };

        /// `report`'s violations by sheet, as KiCad's reports group them: the sheet
        /// of its marker's main item, else the sheet its marker is specific to,
        /// else the first in the traversal.  In page order; sheets with none left
        /// out.
        [[nodiscard]] std::vector<SheetViolations> bySheet(const Report& report);

        /// How far a check has got: how many of the checks to run have run.
        struct Progress {
            std::size_t checked = 0;  ///< How many checks have run.
            std::size_t total = 0;    ///< How many checks there are to run.
            /// The violations and skipped checks found so far.  Valid only during
            /// the call; copy what is needed.
            const Report& report;
        };

        /// Called on the checking thread, now and then, while checking.
        using ProgressCallback = std::function<void(const Progress&)>;
        /// Called once, on the checking thread, with the report or an error.
        using Completion = std::function<void(Result<Report>)>;

        /// What violations of `check` are called, such as `Pin not connected`.
        [[nodiscard]] std::string_view title(Check check) noexcept;

        /// An item as a person knows it: `pin 2 (IN) of U1`, `label "SDA"`,
        /// `wire`, `field "Netclass" of label "SDA"`.
        [[nodiscard]] std::string itemName(const ViolationItem& item);


        /// English text for a violation: its title, what sets it apart, and its
        /// items.  For people; not stable.
        [[nodiscard]] std::string describe(const Violation& violation);

        /// `report` as JSON for programs:
        ///
        ///     {"totals": {"errors": N, "warnings": N, "ignored": N, "excluded": N},
        ///      "sheets": [{"path": PATH, "name": NAME, "page": PAGE}],
        ///      "violations": [{"check": KEY, "severity": "error" | "warning" | "ignore",
        ///                      "description": TEXT (for people; not stable),
        ///                      "items": [{"kind": KIND, "sheet": PATH, "item": N, "sub": N?, "uuid": UUID?,
        ///                                 "reference": TEXT?, "text": TEXT?, "name": TEXT?, "pin_type": TYPE?, "net": NET?,
        ///                                 "description": TEXT}],
        ///                      "locations": [{"sheet": PATH, "x": MM, "y": MM}],
        ///                      "marker": the marker of an `erc_exclusions` entry?,
        ///                      "exclusion": the entry that excluded it?,
        ///                      "names": [TEXT]?, "missing_units": [TEXT]?, "more_units": BOOL?,
        ///                      "reference": TEXT?, "message": TEXT?, "pin_map": {"map": M, "pin": P, "pad": D}?,
        ///                      "net_chain": NAME?,
        ///                      "library_symbol": {"library": L, "symbol": S, "reason": R?, "message": TEXT?, "uri": U?}?}],
        ///      "skipped": [{"check": KEY, "reason": REASON}],
        ///      "warnings": [TEXT]}
        ///
        /// A member marked ? is left out where it has no value.  A violation's
        /// `marker`, with a `comment` if wanted, is what to add to a project's
        /// `erc.erc_exclusions` to exclude it.
        [[nodiscard]] Json encode(const Report& report);

        /// The units a report file gives positions in.
        enum class ReportUnits {
            Millimetres,  ///< Millimetres.
            Inches,       ///< Inches.
            Mils          ///< Thousandths of an inch.
        };

        /// `mm`, `in` or `mils`.
        [[nodiscard]] std::string_view to_string(ReportUnits units) noexcept;

        /// What reportFile() and reportJson() need besides a report.
        struct ReportFileOptions {
            /// What the report calls the schematic: its root file's name, `Amp.kicad_sch`.
            std::string schematicName;
            /// When the report was made, as the header gives it: `2026-11-04T02:58:57`.
            std::string created;
            /// The rules' checks and their severities (RuleSet::checks), whose checks
            /// at ignore severity it lists, in the specification's order.
            std::map<Check, Severity> checks;
            /// Whether to list excluded violations too.
            bool exclusions = false;
            ReportUnits units = ReportUnits::Millimetres;  ///< The unit a report file gives positions in.
            /// A JSON report's `kicad_version`, `major.minor.patch`: the version of
            /// the program writing it; this library's when empty.
            std::string version;
        };

        /// An item as KiCad's English reports describe it, lengths in `units`:
        /// `Symbol U1 [LM358]`, `Symbol U1 Pin 3 [+, Input, Line]` (`Hidden pin`
        /// for a hidden one; no name and comma when it has no name),
        /// `Horizontal Wire, length 2.54`, `Label 'SDA'`, `Global Label 'VCC'`,
        /// `Hierarchical Label 'CLK'`, `Hierarchical Sheet 'Child'`,
        /// `Hierarchical Sheet Pin 'CLK'`, `Bus to wire entry`, `No Connect`,
        /// `Junction`, `Field Value '10k'` (`Field Value (empty)`), `Directive
        /// Label [Netclass Power]`, `Graphic Text 'note'` (a symbol's text
        /// too), `Text box 'note'`, `Table Cell B0`.  References carry no unit
        /// suffix; references, library item names and pin names are decoded,
        /// and not shortened.  Worksheet text has no description: empty.
        [[nodiscard]] std::string kicadItemDescription(const ViolationItem& item, ReportUnits units = ReportUnits::Millimetres);

        /// `report` as a report file in the form KiCad writes one:
        ///
        ///     ERC report (CREATED, Encoding UTF8)
        ///     Report includes: Errors, Warnings
        ///
        ///     ***** Sheet /
        ///     [pin_not_connected]: Pin not connected
        ///         ; error
        ///         @(25.40 mm, 12.70 mm): pin 1 of R1
        ///
        ///      ** ERC messages: 1  Errors 1  Warnings 0
        ///
        ///      ** Ignored checks:
        ///         - None
        ///
        /// A section for each sheet, in page order (Report::sheets), each with
        /// its violations as bySheet() groups them: errors, then warnings, and with
        /// `exclusions` the excluded ones too, ` (excluded)` after their severity and
        /// their comment on a line of its own.  Each violation is its check's key and
        /// message (title(), with what sets it apart; for the worksheet's text,
        /// `Unresolved text variable in drawing sheet`, or an assertion's with
        /// ` (in drawing sheet)` after it; for lib_symbol_mismatch and
        /// lib_symbol_issues, KiCad's own sentences, as `Symbol 'R' doesn't
        /// match copy in library 'Device'`), then its severity line (the
        /// specification's empty rule description before the `;`), then a line for
        /// each of the first two of its items that have a UUID, at the item's
        /// position (not the marker's) as kicadItemDescription() describes it.  The counts are of
        /// the violations listed, the excluded ones at their own severities; the
        /// ignored checks are those of `options.checks` at Ignore, by title.
        /// Positions are as KiCad's schematic reports give them: millimetres to
        /// three places less one trailing zero (`25.40`, `0.123`), inches to three
        /// places and mils to none, a value that is not zero but would be shown as
        /// zero in scientific notation to three places (`4.000e-05`).  An excluded
        /// violation's comment is indented four spaces.
        [[nodiscard]] std::string reportFile(const Report& report, const ReportFileOptions& options);

        /// `report` as KiCad's JSON report (schema `erc.v1`), the violations as
        /// reportFile() lists them but the sheets in hierarchy order
        /// (ReportSheet::traversal), each sheet listed even without any:
        ///
        ///     {"$schema": "https://schemas.kicad.org/erc.v1.json", "source": NAME,
        ///      "date": CREATED, "kicad_version": VERSION, "coordinate_units": UNITS,
        ///      "included_severities": ["error", "warning", "exclusion"?],
        ///      "sheets": [{"uuid_path": PATH, "path": NAME,
        ///                  "violations": [{"type": KEY, "description": MESSAGE, "severity": SEVERITY,
        ///                                  "items": [{"uuid": UUID, "description": TEXT, "pos": {"x": X, "y": Y}}],
        ///                                  "excluded": true?, "comment": TEXT?}]}],
        ///      "ignored_checks": [{"key": KEY, "description": TITLE}]}
        ///
        /// Members are in that order.  Write it with dump(4) and a newline after, as
        /// KiCad does.
        [[nodiscard]] OrderedJson reportJson(const Report& report, const ReportFileOptions& options);

    }  // namespace erc

}  // namespace qicad
