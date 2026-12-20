/// @file
/// Projects and local state from older schemas, and for older KiCad releases:
/// the numbered migrations of `docs/KiCad File-Format Conventions.md`, "Project
/// and local-state migration", and "Settings conversion to KiCad 10".
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/Compatibility.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Schematic.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project/Versions.hpp"

namespace qicad::detail {

    namespace {

        namespace versions = project::versions;

        constexpr const char* nilUuidText = "00000000-0000-0000-0000-000000000000";

        Error refused(std::string_view path, std::string what) {
            return Error{ErrorCode::ConversionRefused, displayPath(path) + ": " + std::move(what)};
        }

        /// The member of `object` at `keys`, one inside the other; null if one is not
        /// there.
        Json* memberAt(Json& object, std::initializer_list<const char*> keys) {
            Json* at = &object;
            for (const char* key : keys) {
                if (!at->is_object()) {
                    return nullptr;
                }
                const auto found = at->find(key);
                if (found == at->end()) {
                    return nullptr;
                }
                at = &*found;
            }
            return at;
        }

        std::optional<std::int64_t> versionOf(Json& group) {
            const Json* version = memberAt(group, {"meta", "version"});
            return version && version->is_number_integer() ? std::optional(version->get<std::int64_t>()) : std::nullopt;
        }

        /// The elements of the array `value`; none if it is not one.
        std::vector<Json*> elements(Json* value) {
            std::vector<Json*> out;
            if (value && value->is_array()) {
                for (auto& element : *value) {
                    out.push_back(&element);
                }
            }
            return out;
        }

        // --- older schemas ----------------------------------------------------------

        /// The number a board layer has now, by that it had before.
        std::optional<std::int64_t> currentLayer(std::int64_t old) {
            if (old < 0) {
                return old;  // no layer
            }
            if (old == 0) {
                return 0;  // F.Cu
            }
            if (old == 31) {
                return 2;  // B.Cu
            }
            if (old < 31) {
                return 2 * old + 2;  // In1.Cu to In30.Cu
            }
            // From B.Adhes to F.Fab.
            constexpr std::array technical = {11, 9, 15, 13, 7, 5, 3, 1, 17, 19, 21, 23, 25, 27, 29, 31, 33, 35};
            if (old < 32 + static_cast<std::int64_t>(technical.size())) {
                return technical[static_cast<std::size_t>(old - 32)];
            }
            if (old <= 58) {
                return 39 + 2 * (old - 50);  // User.1 to User.9
            }
            return std::nullopt;
        }

        /// The names of what can be shown or hidden, by the numbers they had.
        const std::map<std::int64_t, const char*>& visibilityNames() {
            static const std::map<std::int64_t, const char*> names = {
                {0, "vias"},           {5, "footprint_text"},    {8, "footprint_anchors"},       {11, "ratsnest"},         {12, "grid"},
                {15, "footprints_front"}, {16, "footprints_back"}, {17, "footprint_values"},       {18, "footprint_references"}, {19, "tracks"},
                {23, "drc_errors"},    {24, "drawing_sheet"},    {30, "bitmaps"},                {32, "pads"},             {33, "zones"},
                {36, "drc_warnings"},  {37, "drc_exclusions"},   {39, "locked_item_shadows"},    {40, "conflict_shadows"}, {41, "shapes"},
            };
            return names;
        }

        /// As visibilityNames(), for a layer preset's.
        const char* presetVisibilityName(std::int64_t number) {
            switch (number) {
                case 5: return nullptr;
                case 6: return "footprint_text";
                case 44: return "board_outline_area";
                case 45: return "ly_points";
                default: break;
            }
            const auto found = visibilityNames().find(number);
            return found == visibilityNames().end() ? nullptr : found->second;
        }

        /// One step of a group's migration; returns why it cannot be made.
        using Step = std::function<std::optional<Error>(Json& group)>;

        /// The steps of a group from `first` on.
        struct Migration {
            std::string path;  ///< Its JSON Pointer.
            std::string name;  ///< Empty for the document itself.
            std::int64_t first = 0;
            std::vector<Step> steps;
        };

        std::optional<Error> migrate(Json& group, const Migration& migration) {
            const std::string what = migration.name.empty() ? std::string("its schema") : "the schema of its " + migration.name;
            const auto version = versionOf(group);
            if (!version) {
                return refused(migration.path + "/meta/version", "it does not say which version " + what + " has, so there is no telling how to convert it");
            }
            const std::int64_t newest = migration.first + static_cast<std::int64_t>(migration.steps.size());
            if (*version > newest) {
                return Error{ErrorCode::UnsupportedVersion,
                             displayPath(migration.path + "/meta/version") + ": version " + std::to_string(*version) + " is newer than " + std::to_string(newest) +
                                 ", the newest this library supports"};
            }
            if (*version < migration.first) {
                return refused(migration.path + "/meta/version", what + " has version " + std::to_string(*version) + ", and how that differs from version " +
                                                                     std::to_string(migration.first) + " is not documented");
            }
            for (std::int64_t from = *version; from < newest; ++from) {
                if (auto error = migration.steps[static_cast<std::size_t>(from - migration.first)](group)) {
                    return error;
                }
            }
            group["meta"]["version"] = newest;
            return std::nullopt;
        }

        std::optional<Error> layerPresetNumbers(Json& root) {
            std::size_t index = 0;
            for (Json* preset : elements(memberAt(root, {"board", "layer_presets"}))) {
                const std::string path = "/board/layer_presets/" + std::to_string(index++);
                std::vector<Json*> layers = elements(memberAt(*preset, {"layers"}));
                if (Json* active = memberAt(*preset, {"activeLayer"})) {
                    layers.push_back(active);
                }
                for (Json* layer : layers) {
                    if (!layer->is_number_integer()) {
                        continue;
                    }
                    const auto current = currentLayer(layer->get<std::int64_t>());
                    if (!current) {
                        return refused(path, "there is no telling which layer the old number " + layer->dump() + " is of");
                    }
                    *layer = *current;
                }
            }
            return std::nullopt;
        }

        /// The active layer of a local state before its schema 4, whose number
        /// changed.  Its mask of visible layers is kept as it is.
        std::optional<Error> localActiveLayer(Json& root) {
            if (Json* active = memberAt(root, {"board", "active_layer"}); active && active->is_number_integer()) {
                const auto current = currentLayer(active->get<std::int64_t>());
                if (!current) {
                    return refused("/board/active_layer", "there is no telling which layer the old number " + active->dump() + " is of");
                }
                *active = *current;
            }
            return std::nullopt;
        }

        std::optional<Error> layerPresetNames(Json& root) {
            for (Json* preset : elements(memberAt(root, {"board", "layer_presets"}))) {
                Json* shown = memberAt(*preset, {"renderLayers"});
                if (!shown || !shown->is_array()) {
                    continue;
                }
                Json names = Json::array();
                for (const auto& item : *shown) {
                    if (item.is_string()) {
                        names.push_back(item);
                    } else if (item.is_number_integer()) {
                        if (const char* name = presetVisibilityName(item.get<std::int64_t>() - 125)) {
                            names.push_back(name);
                        }
                    }
                }
                *shown = std::move(names);
            }
            return std::nullopt;
        }

        std::optional<Error> emptyBusAliases(Json& root) {
            if (const Json* aliases = memberAt(root, {"schematic", "bus_aliases"}); aliases && aliases->is_object() && aliases->empty()) {
                root["schematic"].erase("bus_aliases");
            }
            return std::nullopt;
        }

        std::vector<Step> netSettingsSteps() {
            return {
                [](Json& group) -> std::optional<Error> {
                    for (Json* netClass : elements(memberAt(group, {"classes"}))) {
                        for (Json* net : elements(memberAt(*netClass, {"nets"}))) {
                            if (net->is_string()) {
                                *net = sch::modernOverbar(net->get_ref<const std::string&>());
                            }
                        }
                    }
                    return std::nullopt;
                },
                [](Json&) -> std::optional<Error> { return std::nullopt; },
                [](Json& group) -> std::optional<Error> {
                    Json patterns = Json::array();
                    if (const Json* present = memberAt(group, {"netclass_patterns"}); present && present->is_array()) {
                        patterns = *present;
                    }
                    for (Json* netClass : elements(memberAt(group, {"classes"}))) {
                        for (const Json* net : elements(memberAt(*netClass, {"nets"}))) {
                            if (net->is_string()) {
                                patterns.push_back(Json{{"pattern", *net}, {"netclass", netClass->value("name", std::string())}});
                            }
                        }
                        if (netClass->is_object()) {
                            netClass->erase("nets");
                        }
                    }
                    group["netclass_patterns"] = std::move(patterns);
                    return std::nullopt;
                },
                [](Json& group) -> std::optional<Error> {
                    std::int64_t priority = 0;
                    for (Json* netClass : elements(memberAt(group, {"classes"}))) {
                        if (netClass->is_object()) {
                            (*netClass)["priority"] = netClass->value("name", std::string()) == "Default" ? std::int64_t{2147483647} : priority++;
                        }
                    }
                    if (Json* assignments = memberAt(group, {"netclass_assignments"}); assignments && assignments->is_object()) {
                        for (auto& assigned : *assignments) {
                            if (assigned.is_string()) {
                                assigned = assigned.get_ref<const std::string&>().empty() ? Json::array() : Json::array({assigned});
                            }
                        }
                    }
                    return std::nullopt;
                },
                [](Json& group) -> std::optional<Error> {
                    for (Json* netClass : elements(memberAt(group, {"classes"}))) {
                        if (netClass->is_object()) {
                            (*netClass)["tuning_profile"] = "";
                        }
                    }
                    return std::nullopt;
                },
            };
        }

        /// Converts each entry of `list` with `current`, which returns none for one
        /// to be kept as it is.
        template <class Current>
        void convertExclusions(Json* list, const std::string& path, std::vector<Error>& kept, const Current& current) {
            std::size_t index = 0;
            for (Json* entry : elements(list)) {
                const std::string at = indexPath(path, index++);
                if (entry->is_object()) {
                    continue;
                }
                if (auto converted = current(*entry)) {
                    *entry = std::move(*converted);
                } else {
                    kept.push_back(Error{ErrorCode::InvalidValue, displayPath(at) + ": not an exclusion that is understood, so kept as it is"});
                }
            }
        }

        /// Moves the member `from` of `object` to `to`, unless that is there already;
        /// either way `from` goes.
        void renameMember(Json* object, const char* from, const char* to) {
            if (!object || !object->is_object() || !object->contains(from)) {
                return;
            }
            if (!object->contains(to)) {
                (*object)[to] = (*object)[from];
            }
            object->erase(from);
        }

        /// Takes the severities of board settings `group` that had another name or
        /// form: an old name's only where the current one has none, and those KiCad
        /// 5.1's importer wrote as Booleans, whatever the current one is.
        void legacySeverities(Json& group) {
            if (!group.is_object()) {
                return;
            }
            Json* severities = memberAt(group, {"rule_severities"});
            renameMember(severities, "hole_near_hole", "hole_to_hole");
            if (severities && severities->is_object()) {
                for (const auto& [from, to] :
                     {std::pair{"legacy_no_courtyard_defined", "missing_courtyard"}, std::pair{"legacy_courtyards_overlap", "courtyards_overlap"}}) {
                    if (const auto found = severities->find(from); found != severities->end()) {
                        if (found->is_boolean()) {
                            (*severities)[to] = found->get<bool>() ? "error" : "ignore";
                        }
                        severities->erase(from);
                    }
                }
            }
            // Misspelt ones, which mean nothing.
            group.erase("rule_severitieslegacy_no_courtyard_defined");
            group.erase("rule_severitieslegacy_courtyards_overlap");
        }

        std::vector<Step> designSettingsSteps(const std::string& path, std::vector<Error>& kept) {
            return {
                [path](Json& group) -> std::optional<Error> {
                    Json* defaults = memberAt(group, {"defaults"});
                    Json* precision = defaults ? memberAt(*defaults, {"dimension_precision"}) : nullptr;
                    if (!precision) {
                        return std::nullopt;
                    }
                    constexpr std::array extra = {3, 0, 2};  // inches, mils, millimetres
                    const Json* units = memberAt(*defaults, {"dimension_units"});
                    if (!precision->is_number_integer() || !units || !units->is_number_integer() || *units < 0 || *units >= extra.size()) {
                        return refused(path + "/defaults/dimension_precision", "there is no telling its digits without the units, 0, 1 or 2, it is for");
                    }
                    *precision = precision->get<std::int64_t>() + extra[units->get<std::size_t>()];
                    return std::nullopt;
                },
                [path](Json& group) -> std::optional<Error> {
                    for (const char* name : {"solder_mask_clearance", "solder_mask_min_width", "solder_paste_clearance", "solder_paste_margin_ratio"}) {
                        if (memberAt(group, {"rules", name})) {
                            return refused(path + "/rules/" + name,
                                           "this setting is now the board's, in its `setup`: set it there, and remove it here, before converting the project");
                        }
                    }
                    return std::nullopt;
                },
                [path, &kept](Json& group) -> std::optional<Error> {
                    convertExclusions(memberAt(group, {"drc_exclusions"}), path + "/drc_exclusions", kept, [](const Json& entry) -> std::optional<Json> {
                        const auto decoded = drc::decodeExclusion(entry);
                        return decoded ? std::optional(drc::encode(*decoded)) : std::nullopt;
                    });
                    return std::nullopt;
                },
                [](Json& group) -> std::optional<Error> {
                    renameMember(memberAt(group, {"rule_severities"}), "text_thickness", "line_width");
                    renameMember(memberAt(group, {"rules"}), "min_text_thickness", "min_silk_line_width");
                    legacySeverities(group);
                    return std::nullopt;
                },
            };
        }

        std::vector<Step> ercSteps(const std::string& path, std::vector<Error>& kept) {
            return {[path, &kept](Json& group) -> std::optional<Error> {
                convertExclusions(memberAt(group, {"erc_exclusions"}), path + "/erc_exclusions", kept, [](const Json& entry) -> std::optional<Json> {
                    const auto decoded = erc::decodeExclusion(entry);
                    return decoded ? std::optional(erc::encode(*decoded)) : std::nullopt;
                });
                return std::nullopt;
            }};
        }

        constexpr double defaultTuningFrequency = 1e9;

        std::vector<Step> tuningProfileSteps() {
            const auto each = [](auto change) {
                return [change](Json& group) -> std::optional<Error> {
                    for (Json* profile : elements(memberAt(group, {"tuning_profiles_impedance_geometric"}))) {
                        if (profile->is_object()) {
                            change(*profile);
                        }
                    }
                    return std::nullopt;
                };
            };
            return {each([](Json& profile) {
                        profile["frequency"] = defaultTuningFrequency;
                        profile["model_solder_mask"] = false;
                    }),
                    each([](Json& profile) { profile["net_chain_bridge_prop_delay"] = 0; })};
        }

        std::vector<Step> schematicSteps() {
            return {[](Json& group) -> std::optional<Error> {
                // 0 → 1: the stored numeric text-offset ratio becomes the label
                // size ratio, copied, not moved.
                Json* drawing = memberAt(group, {"drawing"});
                const Json* ratio = drawing ? memberAt(*drawing, {"text_offset_ratio"}) : nullptr;
                if (ratio && ratio->is_number()) {
                    (*drawing)["label_size_ratio"] = *ratio;
                }
                return std::nullopt;
            }};
        }

        // --- KiCad 10's schemas -----------------------------------------------------

        /// Why `uuid` cannot be in a legacy exclusion, whose parts a bar separates.
        bool separable(std::string_view text) {
            return text.find('|') == std::string_view::npos;
        }

        /// The checks KiCad 10 does not have.
        bool isLaterCheck(drc::MarkerType type) {
            using M = drc::MarkerType;
            return type == M::FootprintScaledWithPads || type == M::NetChainStubTooLong || type == M::NetChainReturnPathBreak || type == M::NetChainTuningProfiles ||
                   type == M::MalformedMicroviaStackSpan || type == M::MicroviaStackNotFilled || type == M::MicroviaStackDepth || type == M::HoleAspectRatio ||
                   type == M::MicroviaCrossesCore;
        }

        std::optional<std::string> settingsKey(drc::MarkerType type) {
            if (type == drc::MarkerType::ZonesIntersect) {
                return "zones_intersect";
            }
            for (const auto check : drc::allChecks()) {
                if (drc::markerType(check) == type) {
                    return std::string(drc::to_string(check));
                }
            }
            return std::nullopt;
        }

        std::optional<std::string> settingsKey(erc::MarkerType type) {
            for (const auto check : erc::allChecks()) {
                if (erc::markerType(check) == type) {
                    return std::string(erc::to_string(check));
                }
            }
            return std::nullopt;
        }

        /// A legacy exclusion: its marker, with its comment if it has one.
        Json legacyEntry(std::string marker, const std::optional<std::string>& comment) {
            return comment && !comment->empty() ? Json::array({std::move(marker), *comment}) : Json(std::move(marker));
        }

        /// `exclusion` as KiCad 10 writes it, or why it cannot be.
        Result<Json> legacyExclusion(const drc::Exclusion& exclusion) {
            const auto& marker = exclusion.marker;
            const auto refuse = [](std::string why) { return std::unexpected(Error{ErrorCode::ConversionRefused, std::move(why)}); };
            const auto key = settingsKey(marker.type);
            if (isLaterCheck(marker.type) || !key) {
                return refuse("an exclusion of a check KiCad 10 does not have, " + std::string(drc::to_string(marker.type)));
            }
            if (marker.items.size() > 2) {
                return refuse("an exclusion of " + std::to_string(marker.items.size()) + " items, where KiCad 10's are of two at most");
            }
            std::string text = (marker.type == drc::MarkerType::LineWidth ? "text_thickness" : *key) + "|" + std::to_string(marker.xNanometres) + "|" +
                               std::to_string(marker.yNanometres);
            for (std::size_t i = 0; i < 2; ++i) {
                text += "|" + (i < marker.items.size() ? marker.items[i].str() : std::string(nilUuidText));
            }
            if (marker.layer) {
                const auto layer = drc::layerOfMarker(*marker.layer);
                if (!layer) {
                    return refuse("an exclusion on " + *marker.layer + ", which names no layer");
                }
                text += "|" + std::string(*layer);
            }
            Json out = legacyEntry(std::move(text), exclusion.comment);
            if (const auto back = drc::decodeExclusion(out); !back || back->marker != marker) {
                return refuse("an exclusion with something KiCad 10's have no place for");
            }
            return out;
        }

        Result<Json> legacyExclusion(const erc::Exclusion& exclusion) {
            const auto& marker = exclusion.marker;
            const auto refuse = [](std::string why) { return std::unexpected(Error{ErrorCode::ConversionRefused, std::move(why)}); };
            const auto key = settingsKey(marker.type);
            if (marker.type == erc::MarkerType::DuplicateSheetSuffix || marker.type == erc::MarkerType::ReferenceSuffixMismatch ||
                marker.type == erc::MarkerType::LibraryPartNotReleased) {
                return refuse("an exclusion of a check KiCad 10 does not have, " + std::string(erc::to_string(marker.type)));
            }
            if (!key) {
                return refuse("an exclusion of a check without a name of its own, " + std::string(erc::to_string(marker.type)));
            }
            // With a child, its text takes the place of its UUID, which is only
            // that of the moment.
            const std::size_t items = marker.items.size() - (marker.child && marker.items.size() == 2 ? 1 : 0);
            if (items > 2 || (marker.child && (items != 1 || !separable(*marker.child) || marker.child->empty()))) {
                return refuse("an exclusion of more items than KiCad 10's have places for, or with text they cannot hold");
            }
            constexpr std::int64_t unit = 100;  // nanometres
            if (marker.xNanometres % unit != 0 || marker.yNanometres % unit != 0) {
                return refuse("an exclusion at a position finer than KiCad 10's");
            }
            std::string text = *key + "|" + std::to_string(marker.xNanometres / unit) + "|" + std::to_string(marker.yNanometres / unit) + "|" +
                               (items > 0 ? marker.items[0].str() : std::string(nilUuidText)) + "|" +
                               (marker.child ? *marker.child : items > 1 ? marker.items[1].str() : std::string(nilUuidText));
            const auto path = [](const std::optional<erc::SheetPath>& sheets) {
                std::string out;
                for (const auto& sheet : sheets.value_or(erc::SheetPath{})) {
                    out += "/" + sheet.str();
                }
                return out;
            };
            if (marker.sheetSpecificPath || marker.mainItemSheetPath || marker.auxItemSheetPath) {
                text += "|" + path(marker.sheetSpecificPath) + "|" + path(marker.mainItemSheetPath) + "|" + path(marker.auxItemSheetPath);
            }
            Json out = legacyEntry(std::move(text), exclusion.comment);
            erc::Marker expected = marker;
            expected.items.resize(items);
            if (const auto back = erc::decodeExclusion(out); !back || back->marker != expected) {
                return refuse("an exclusion with something KiCad 10's have no place for");
            }
            return out;
        }

        /// Whether `member` is the JSON boolean true.
        bool isTrue(const Json* member) {
            return member && member->is_boolean() && member->get<bool>();
        }

        template <class Decode>
        void legacyExclusions(Json* list, const std::string& path, Compatibility& out, const Decode& decode) {
            std::size_t index = 0;
            for (Json* entry : elements(list)) {
                const std::string at = indexPath(path, index++);
                if (!entry->is_object()) {
                    continue;
                }
                const auto decoded = decode(*entry);
                if (!decoded) {
                    out.refused.push_back(refused(at, "an exclusion that is not understood"));
                    continue;
                }
                auto legacy = legacyExclusion(*decoded);
                if (!legacy) {
                    out.refused.push_back(refused(at, legacy.error().message));
                    continue;
                }
                *entry = std::move(*legacy);
            }
        }

        /// Writes `version` in `group`'s meta if it has a newer one.
        void lowerVersion(Json& group, std::int64_t version) {
            if (const auto held = versionOf(group); held && *held > version) {
                group["meta"]["version"] = version;
            }
        }

        /// Refuses the members `names` of `group` that hold anything.
        void refuseUsed(Json& group, const std::string& path, std::initializer_list<const char*> names, const std::string& why, Compatibility& out) {
            for (const char* name : names) {
                if (const Json* member = memberAt(group, {name}); member && !member->empty()) {
                    out.refused.push_back(refused(childPath(path, name), why));
                }
            }
        }

        /// The entry for a job setting whose held value misses its documented
        /// type or value domain: a known wrong type blocks the exact claim as
        /// an invalid setting, an unsupported value blocks it likewise, and no
        /// default is silently given to a present invalid value (jobset format,
        /// "Job-settings conformance boundary").
        void invalidSetting(const std::string& memberPath, std::string_view why, Compatibility& out) {
            out.unverified.push_back(refused(memberPath, std::string(why) + ", and what KiCad 10 makes of it is not established"));
        }

        /// Whether the member is a string equal to one of `values`.
        bool isOneOf(const Json& member, std::initializer_list<std::string_view> values) {
            if (!member.is_string()) {
                return false;
            }
            const std::string text = member.get<std::string>();
            return std::ranges::find(values, text) != values.end();
        }

        /// Checks the saved options of a `pcb_export_ipc2581` job.  They do not
        /// come from the project's dialog preferences, and are checked even at
        /// the jobset's schema version: the baseline keeps its sheet, units,
        /// revision, precision, compression, `bom_rev` and `field_bom_map`
        /// entries, and the later execution settings are equivalent to it only
        /// at the values the jobset format gives as its defaults.  Every
        /// present setting's documented type and value domain is checked: an
        /// omitted key uses its default, and an invalid present one is not
        /// silently defaulted.
        void checkIpc2581JobSettings(Json& settings, const std::string& path, Compatibility& out) {
            const auto unknown = [&](const std::string& memberPath) {
                out.unverified.push_back(refused(memberPath, "it is not one of the 10.0.0 job's settings, and its compatibility is not established"));
            };
            const auto notString = [&](const std::string& memberPath) {
                invalidSetting(memberPath, "its value is not a string", out);
            };
            // These are all the recognized 10.0.0 keys, with the later
            // execution settings the table below judges; a key outside them
            // passes exact mode only if its compatibility is established, and
            // a nested `field_bom_map` object is not the saved job mapping.
            static const std::set<std::string, std::less<>> known = {
                "description",
                "output_filename",
                "drawing_sheet",
                "units",
                "version",
                "precision",
                "compress",
                "bom_rev",
                "field_bom_map.internal_id",
                "field_bom_map.mfg_pn",
                "field_bom_map.mfg",
                "field_bom_map.dist_pn",
                "field_bom_map.dist",
                "data_set",
                "mode",
                "sections",
                "custom_sections",
                "net_names",
                "ref_des",
                "check_zones",
                "variant_names",
                "variant"};
            for (const auto& [name, value] : settings.items()) {
                if (!known.contains(name)) {
                    unknown(childPath(path, name));
                }
            }
            // The baseline's types and value domains: the strings, the unit and
            // the IPC revision, the integer precision and the Boolean
            // compression.
            for (const char* name :
                 {"description", "output_filename", "drawing_sheet", "bom_rev", "field_bom_map.internal_id", "field_bom_map.mfg_pn", "field_bom_map.mfg",
                  "field_bom_map.dist_pn", "field_bom_map.dist"}) {
                if (const Json* member = memberAt(settings, {name}); member && !member->is_string()) {
                    notString(childPath(path, name));
                }
            }
            if (const Json* member = memberAt(settings, {"units"}); member && !isOneOf(*member, {"mm", "in"})) {
                invalidSetting(childPath(path, "units"), "its value is not one of the values the 10.0.0 setting takes", out);
            }
            if (const Json* member = memberAt(settings, {"version"}); member && !isOneOf(*member, {"C", "B"})) {
                invalidSetting(childPath(path, "version"), "its value is not one of the values the 10.0.0 setting takes", out);
            }
            if (const Json* member = memberAt(settings, {"precision"}); member && !member->is_number_integer()) {
                invalidSetting(childPath(path, "precision"), "its value is not an integer", out);
            }
            if (const Json* member = memberAt(settings, {"compress"}); member && !member->is_boolean()) {
                invalidSetting(childPath(path, "compress"), "its value is not a Boolean", out);
            }
            const auto report = [&](const char* name, bool equivalent) {
                if (!equivalent) {
                    out.unverified.push_back(
                        refused(childPath(path, name),
                                "it is outside the 10.0.0 job, and whether the value held is the one KiCad 10 would run by itself is not established"));
                }
            };
            const auto selectsDefault = [](const Json* member, std::string_view value, bool ignoreCase) {
                if (!member) {
                    return true;  // Absent: the baseline runs by itself.
                }
                if (!member->is_string()) {
                    return false;
                }
                const std::string text = member->get<std::string>();
                if (text.empty()) {
                    return true;  // An empty value selects the default too.
                }
                if (!ignoreCase) {
                    return text == value;
                }
                return text.size() == value.size() &&
                       std::equal(text.begin(), text.end(), value.begin(), value.end(), [](char a, char b) { return (a | 32) == (b | 32); });
            };
            // The newer job reads `data_set`, or `mode` from the development
            // builds when `data_set` is absent; the baseline exports its legacy
            // data set.  A held value of the wrong type is invalid in its own
            // right, so the equivalence is not reached for it.
            const Json* dataSet = memberAt(settings, {"data_set"});
            const Json* mode = memberAt(settings, {"mode"});
            if (dataSet) {
                if (dataSet->is_string()) {
                    report("data_set", selectsDefault(dataSet, "USERDEF", true));
                } else {
                    notString(childPath(path, "data_set"));
                }
            } else if (mode) {
                if (mode->is_string()) {
                    report("mode", selectsDefault(mode, "USERDEF", true));
                } else {
                    notString(childPath(path, "mode"));
                }
            }
            // Sections: the default selection, or a selection equivalent to the
            // legacy set, whose canonical key this is; an explicit empty
            // selection with `custom_sections` true does not qualify.
            const Json* sections = memberAt(settings, {"sections"});
            const Json* customMember = memberAt(settings, {"custom_sections"});
            if (customMember && !customMember->is_boolean()) {
                invalidSetting(childPath(path, "custom_sections"), "its value is not a Boolean", out);
            }
            const bool custom = isTrue(customMember);
            bool sectionsOk = false;
            bool sectionsReported = true;
            if (sections) {
                if (sections->is_string()) {
                    const std::string text = sections->get<std::string>();
                    sectionsOk = text == "KBCASUMPLRDOIEF" || (text.empty() && !custom);
                } else {
                    notString(childPath(path, "sections"));
                    sectionsReported = false;
                }
            } else if (!custom) {
                sectionsOk = true;
            }
            if (sectionsReported) {
                report("sections", sectionsOk);
            }
            if (customMember && customMember->is_boolean()) {
                report("custom_sections", custom ? sectionsOk : true);
            }
            for (const char* name : {"net_names", "ref_des"}) {
                if (const Json* member = memberAt(settings, {name})) {
                    if (member->is_string()) {
                        report(name, selectsDefault(member, "include", false));
                    } else {
                        notString(childPath(path, name));
                    }
                }
            }
            // `check_zones` true requests a zone refill the baseline does not
            // run; a held value of the wrong type is invalid in its own right.
            if (const Json* checkZones = memberAt(settings, {"check_zones"})) {
                if (!checkZones->is_boolean()) {
                    invalidSetting(childPath(path, "check_zones"), "its value is not a Boolean", out);
                } else if (isTrue(checkZones)) {
                    out.unverified.push_back(
                        refused(childPath(path, "check_zones"),
                                "KiCad 10.0.0 runs no zone refill before the export, and whether omitting the request changes the output is "
                                "not established"));
                }
            }
            // A nonempty variant selection has no saved job option in 10.0.0; the
            // newer job uses the first string of `variant_names`, or the legacy
            // `variant` when that list member is absent.  An empty effective
            // selection leaves the board's active variant unchanged.
            const Json* variantNames = memberAt(settings, {"variant_names"});
            std::optional<std::string> selection;
            if (variantNames) {
                if (variantNames->is_array()) {
                    if (!variantNames->empty()) {
                        const Json& first = variantNames->front();
                        if (first.is_string()) {
                            selection = first.get<std::string>();
                        } else {
                            out.unverified.push_back(refused(childPath(path, "variant_names"),
                                                             "its first entry is not a string, and what the source reader makes of it is not established"));
                        }
                    }
                } else {
                    out.unverified.push_back(
                        refused(childPath(path, "variant_names"), "it is not a list, and what the source reader makes of it is not established"));
                }
            } else if (const Json* variant = memberAt(settings, {"variant"})) {
                if (variant->is_string()) {
                    selection = variant->get<std::string>();
                } else {
                    out.unverified.push_back(
                        refused(childPath(path, "variant"), "it is not a string, and what the source reader makes of it is not established"));
                }
            }
            if (selection && !selection->empty()) {
                out.unverified.push_back(refused(childPath(path, variantNames ? "variant_names" : "variant"),
                                                 "KiCad 10.0.0 has no saved variant selector for this job, so the selection is lost: a known loss"));
            }
        }

        /// Checks the saved options of a `sch_export_plot_pdf` job against the
        /// KiCad 10.0.0 baseline the jobset format documents: the baseline's
        /// settings list, plus the two later members, with the equivalences
        /// stated for them.  A job whose settings use these verified defaults
        /// can pass the exact settings check.  Every present setting's
        /// documented type and value domain is checked: an omitted key uses its
        /// default, and an invalid present one is not silently defaulted.
        void checkPdfJobSettings(Json& settings, const std::string& path, Compatibility& out) {
            const auto unknown = [&](const std::string& memberPath) {
                out.unverified.push_back(refused(memberPath, "it is not one of the 10.0.0 job's settings, and its compatibility is not established"));
            };
            const auto notString = [&](const std::string& memberPath) {
                invalidSetting(memberPath, "its value is not a string", out);
            };
            // `output_dir` is not an output setting of this registration, and
            // neither version's jobset saves a `plot_pages` list.
            static const std::set<std::string, std::less<>> known = {
                "description",         "output_filename",        "format",       "drawing_sheet",        "plot_all",      "plot_drawing_sheet",
                "black_and_white",     "show_hop_over",          "page_size",    "use_background_color", "min_pen_width", "color_theme",
                "pdf_property_popups", "pdf_hierarchical_links", "pdf_metadata", "variant_name",         "sheet_path",    "variant_names"};
            for (const auto& [name, value] : settings.items()) {
                if (!known.contains(name)) {
                    unknown(childPath(path, name));
                }
            }
            // The baseline's types and value domains: the strings, the Booleans
            // below `plot_all`, the integer pen width and the page size.
            for (const char* name : {"description", "output_filename", "drawing_sheet", "color_theme", "variant_name"}) {
                if (const Json* member = memberAt(settings, {name}); member && !member->is_string()) {
                    notString(childPath(path, name));
                }
            }
            for (const char* name :
                 {"plot_drawing_sheet", "black_and_white", "show_hop_over", "use_background_color", "pdf_property_popups", "pdf_hierarchical_links",
                  "pdf_metadata"}) {
                if (const Json* member = memberAt(settings, {name}); member && !member->is_boolean()) {
                    invalidSetting(childPath(path, name), "its value is not a Boolean", out);
                }
            }
            if (const Json* member = memberAt(settings, {"min_pen_width"}); member && !member->is_number_integer()) {
                invalidSetting(childPath(path, "min_pen_width"), "its value is not an integer", out);
            }
            if (const Json* member = memberAt(settings, {"page_size"}); member && !isOneOf(*member, {"auto", "A4", "A"})) {
                invalidSetting(childPath(path, "page_size"), "its value is not one of the values the 10.0.0 setting takes", out);
            }
            // The job plots PDF with `format` "pdf" or with it absent; a
            // different recognized value can affect dispatch, so an
            // inconsistent record is not established.
            if (const Json* format = memberAt(settings, {"format"})) {
                if (!format->is_string()) {
                    notString(childPath(path, "format"));
                } else if (format->get<std::string>() != "pdf") {
                    out.unverified.push_back(refused(childPath(path, "format"), "it is not \"pdf\", and whether the job still plots PDF is not established"));
                }
            }
            // `sheet_path` and `variant_names` are later members: an empty
            // value or list is equivalent to omission.  An explicit
            // `sheet_path` is inactive while every sheet is plotted; in
            // single-sheet mode a nonempty path has no saved baseline
            // equivalent unless the baseline's current-sheet selection is
            // proven to pick the same instance, and an array variant choice
            // the same proof of the effective variant.  An invalid `plot_all`
            // leaves the mode unknown, so the path's own equivalence is not
            // reached for it.
            const Json* plotAll = memberAt(settings, {"plot_all"});
            if (plotAll && !plotAll->is_boolean()) {
                invalidSetting(childPath(path, "plot_all"), "its value is not a Boolean", out);
            }
            if (const Json* sheet = memberAt(settings, {"sheet_path"})) {
                if (!sheet->is_string()) {
                    notString(childPath(path, "sheet_path"));
                } else if (!sheet->get<std::string>().empty() && plotAll && plotAll->is_boolean() && !plotAll->get<bool>()) {
                    out.unverified.push_back(
                        refused(childPath(path, "sheet_path"),
                                "it names a sheet for single-sheet mode, and whether the baseline's current-sheet selection picks the same "
                                "instance is not established"));
                }
            }
            // A valid nonempty `variant_name` takes precedence over a
            // well-typed `variant_names` list: the list is inert, even when it
            // names a different variant, and there is no comparison to make.
            // Only when the scalar is empty or absent must the selected list
            // entry be representable by the baseline scalar with the same
            // effect.
            const Json* variantName = memberAt(settings, {"variant_name"});
            const bool scalarRules = variantName && variantName->is_string() && !variantName->get<std::string>().empty();
            if (const Json* variants = memberAt(settings, {"variant_names"})) {
                if (!variants->is_array()) {
                    out.unverified.push_back(refused(childPath(path, "variant_names"), "it is not a list, and what the job makes of it is not established"));
                } else if (!scalarRules && !variants->empty()) {
                    out.unverified.push_back(
                        refused(childPath(path, "variant_names"),
                                "it selects variants as a list, and whether the baseline yields the same effective variant is not established"));
                }
            }
        }

    }  // namespace

    Result<void> upgradeProject(Json& document, std::vector<Error>& kept) {
        Migration root{"", "", 1, {layerPresetNumbers, layerPresetNames, emptyBusAliases}};
        if (auto error = migrate(document, root)) {
            return std::unexpected(std::move(*error));
        }
        const std::string design = "/board/design_settings";
        const std::vector<std::pair<Json*, Migration>> groups = {
            {memberAt(document, {"net_settings"}), {"/net_settings", "net_settings", 0, netSettingsSteps()}},
            {memberAt(document, {"board", "design_settings"}), {design, "board.design_settings", 0, designSettingsSteps(design, kept)}},
            {memberAt(document, {"schematic"}), {"/schematic", "schematic", 0, schematicSteps()}},
            {memberAt(document, {"schematic", "ngspice"}), {"/schematic/ngspice", "schematic.ngspice", 0, {}}},
            {memberAt(document, {"erc"}), {"/erc", "erc", 0, ercSteps("/erc", kept)}},
            {memberAt(document, {"tuning_profiles"}), {"/tuning_profiles", "tuning_profiles", 0, tuningProfileSteps()}},
            {memberAt(document, {"component_class_settings"}), {"/component_class_settings", "component_class_settings", 0, {}}},
        };
        for (const auto& [group, migration] : groups) {
            if (!group || !group->is_object() || group->empty()) {
                continue;
            }
            if (auto error = migrate(*group, migration)) {
                return std::unexpected(std::move(*error));
            }
        }
        return {};
    }

    Result<void> upgradeLocalState(Json& document) {
        // Each step of a list of what is shown: given none (or, but for the
        // first two, an empty one) it is cleared, for the defaults.
        const auto shown = [](bool clearsEmpty, std::function<void(Json&)> change) {
            return [clearsEmpty, change = std::move(change)](Json& root) -> std::optional<Error> {
                Json* items = memberAt(root, {"board", "visible_items"});
                if (!items) {
                    return std::nullopt;
                }
                if (!items->is_array() || (clearsEmpty && items->empty())) {
                    root["board"].erase("visible_items");
                } else {
                    change(*items);
                }
                return std::nullopt;
            };
        };
        const auto adding = [&shown](const char* name) {
            return shown(true, [name](Json& items) { items.push_back(name); });
        };
        static const std::map<std::int64_t, std::int64_t> corrected = {{22, 34}, {23, 22}, {24, 35}, {25, 23}, {26, 36}, {27, 37}, {28, 38}, {29, 24},
                                                                       {30, 25}, {31, 26}, {32, 27}, {33, 28}, {34, 29}, {35, 30}, {39, 32}, {40, 33}};
        const Migration root{
            "",
            "",
            1,
            {
                shown(false,
                      [](Json& items) {
                          items.push_back(39);
                          items.push_back(40);
                      }),
                shown(false,
                      [](Json& items) {
                          for (auto& item : items) {
                              if (item.is_number_integer()) {
                                  if (const auto found = corrected.find(item.get<std::int64_t>()); found != corrected.end()) {
                                      item = found->second;
                                  }
                              }
                          }
                      }),
                [filledShapes = shown(true, [](Json& items) { items.push_back(41); })](Json& settings) -> std::optional<Error> {
                    if (auto error = localActiveLayer(settings)) {
                        return error;
                    }
                    return filledShapes(settings);
                },
                shown(false,
                      [](Json& items) {
                          Json names = Json::array();
                          for (const auto& item : items) {
                              if (item.is_string()) {
                                  names.push_back(item);
                              } else if (item.is_number_integer()) {
                                  if (const auto found = visibilityNames().find(item.get<std::int64_t>()); found != visibilityNames().end()) {
                                      names.push_back(found->second);
                                  }
                              }
                          }
                          items = std::move(names);
                      }),
                adding("subgrids"),
                adding("via_stitching"),
            },
        };
        if (auto error = migrate(document, root)) {
            return std::unexpected(std::move(*error));
        }
        return {};
    }

    std::optional<Error> unverifiedRootVersion(const std::optional<Metadata>& metadata) {
        if (metadata && metadata->version && *metadata->version != 0) {
            return std::nullopt;
        }
        return refused(
            "/meta/version",
            metadata && metadata->version
                ? "its schema version is 0, so KiCad 10 runs no numbered migration and whether every setting is applied is not established"
                : "it does not say which schema version its settings have; KiCad 10 can open it, but whether every setting is applied is not established");
    }

    void recordUnknownMembers(const std::vector<std::string>& paths, Compatibility& out) {
        for (const auto& path : paths) {
            out.unverified.push_back(
                refused(path, "this library does not interpret it, so writing keeps it as opaque data, and its effect in either release is not established"));
        }
    }

    void recordKeptRecord(const std::string& path, const char* kind, Compatibility& out) {
        out.unverified.push_back(refused(path, std::string(kind) + " record this library does not interpret, so what KiCad 10 makes of it is not established"));
    }

    void downgradeProject(Json& document, KiCadRelease release, Compatibility& out) {
        const FormatVersions& target = formatVersions(release);
        if (Json* nets = memberAt(document, {"net_settings"})) {
            refuseUsed(*nets, "/net_settings", {"net_chain_classes", "net_chain_netclasses"}, "KiCad 10 has no net chains", out);
            lowerVersion(*nets, target.netSettings);
        }
        if (Json* design = memberAt(document, {"board", "design_settings"})) {
            const std::string path = "/board/design_settings";
            legacyExclusions(memberAt(*design, {"drc_exclusions"}), path + "/drc_exclusions", out, drc::decodeExclusion);
            if (const Json* fill = memberAt(*design, {"defaults", "zones", "fill_mode"}); fill && *fill == 2) {
                out.refused.push_back(refused(path + "/defaults/zones/fill_mode", "new zones are to be copper thieving, which KiCad 10 does not have"));
            }
            // `td_enabled` is read from 10.0.7 under the same schema 2, so the
            // header does not show it, and `false` is equivalent to absence.  A
            // true entry is identified by its `td_target_name`, not by the
            // `teardrop_options` switches: the track-end preset enables
            // track-to-track regeneration the baseline does not enable, a known
            // loss; the round and rect shape presets need verification that the
            // enable cannot affect the source behaviour; a missing or
            // unrecognised target name supplies no preset in the documented
            // reader, so its enable is inert.
            std::size_t index = 0;
            for (Json* teardrop : elements(memberAt(*design, {"teardrop_parameters"}))) {
                const std::string itemPath = indexPath(path + "/teardrop_parameters", index);
                if (isTrue(memberAt(*teardrop, {"td_enabled"}))) {
                    const Json* targetName = memberAt(*teardrop, {"td_target_name"});
                    const std::string name = targetName && targetName->is_string() ? targetName->get<std::string>() : std::string();
                    if (name == "td_track_end") {
                        out.unverified.push_back(refused(itemPath + "/td_enabled",
                                                         "KiCad 10.0.0 does not enable track-to-track regeneration from the saved project, so the track-end "
                                                         "regeneration it enables is lost: a known loss"));
                    } else if (name == "td_round_shape" || name == "td_rect_shape") {
                        out.unverified.push_back(refused(itemPath + "/td_enabled",
                                                         "KiCad 10.0.0 does not read `td_enabled`, and whether omitting a true value leaves the effective "
                                                         "teardrop behaviour unchanged requires verification"));
                    } else if (!targetName || targetName->is_string()) {
                        // Missing or unrecognised: the entry supplies no preset,
                        // so its enable changes nothing.
                    } else {
                        out.unverified.push_back(
                            refused(itemPath + "/td_target_name", "it is not a string, and the source reader's treatment of the entry is not established"));
                    }
                }
                ++index;
            }
            // KiCad 10 tests text alone against the one setting, and newer releases
            // graphics and text boxes' borders too.
            if (const Json* severity = memberAt(*design, {"rule_severities", "line_width"}); !severity || *severity != "ignore") {
                if (const Json* width = memberAt(*design, {"rules", "min_silk_line_width"}); width && width->is_number() && *width > 0.0) {
                    out.unverified.push_back(refused(path + "/rules/min_silk_line_width",
                                                     "it becomes min_text_thickness, which KiCad 10 tests text alone against: not graphics, nor the borders "
                                                     "of text boxes"));
                }
            }
            for (const auto& [parent, from, to] :
                 {std::tuple{"rule_severities", "line_width", "text_thickness"}, std::tuple{"rules", "min_silk_line_width", "min_text_thickness"}}) {
                if (Json* group = memberAt(*design, {parent}); group && group->is_object() && group->contains(from)) {
                    (*group)[to] = (*group)[from];
                    group->erase(from);
                }
            }
            lowerVersion(*design, target.designSettings);
        }
        // These later export options are outside the 10.0.0 settings.  The
        // saved choices that select what KiCad 10 exports by itself are
        // equivalent to absence; anything else is not established, and an
        // unknown token needs validation even where an importer would fall
        // back to a default.
        if (Json* exportSettings = memberAt(document, {"board", "ipc2581"}); exportSettings && exportSettings->is_object()) {
            const std::string path = "/board/ipc2581";
            const auto report = [&](const char* name, bool equivalent) {
                if (!equivalent) {
                    out.unverified.push_back(refused(path + "/" + name,
                                                     "it is outside the 10.0.0 export settings, and whether the value held is the one "
                                                     "KiCad 10 would use by itself is not established"));
                }
            };
            const auto selectsDefault = [](const Json* member, std::string_view value) {
                if (!member) {
                    return true;  // Absent: KiCad 10 exports its legacy data set by itself.
                }
                if (!member->is_string()) {
                    return false;
                }
                const std::string text = member->get<std::string>();
                if (text.empty()) {
                    return true;  // An empty value selects the default too.
                }
                if (value == "USERDEF") {
                    // Case-insensitive, as the conventions state it.
                    return text.size() == value.size() &&
                           std::equal(text.begin(), text.end(), value.begin(), value.end(), [](char a, char b) { return (a | 32) == (b | 32); });
                }
                return text == value;
            };
            report("mode", selectsDefault(memberAt(*exportSettings, {"mode"}), "USERDEF"));
            report("net_names", selectsDefault(memberAt(*exportSettings, {"net_names"}), "include"));
            report("ref_des", selectsDefault(memberAt(*exportSettings, {"ref_des"}), "include"));
            // Sections: absent, or empty with `custom_sections` absent or false,
            // leaves the selection to the default data set; an explicit selection
            // qualifies only as the legacy set, whose canonical key this is; an
            // empty selection with `custom_sections` true does not qualify.
            const Json* sections = memberAt(*exportSettings, {"sections"});
            const bool customSections = isTrue(memberAt(*exportSettings, {"custom_sections"}));
            bool sectionsOk = false;
            if (sections && sections->is_string()) {
                const std::string text = sections->get<std::string>();
                sectionsOk = text == "KBCASUMPLRDOIEF" || (text.empty() && !customSections);
            } else if (!sections && !customSections) {
                sectionsOk = true;
            }
            report("sections", sectionsOk);
            report("custom_sections", customSections ? sectionsOk : true);
        }
        // `pcbnew.last_paths.step` is read as a saved STEP export path from
        // 10.0.5; the baseline does not apply it, so a nonempty path is a
        // preference the target loses.  An empty path has the same effect as
        // absence.
        if (Json* lastPaths = memberAt(document, {"pcbnew", "last_paths"}); lastPaths && lastPaths->is_object()) {
            const Json* step = memberAt(*lastPaths, {"step"});
            if (step && step->is_string() && !step->get<std::string>().empty()) {
                out.unverified.push_back(
                    refused("/pcbnew/last_paths/step", "KiCad 10 does not apply a saved STEP export path, so the preference is lost: a known loss"));
            }
        }
        if (Json* schematic = memberAt(document, {"schematic"})) {
            lowerVersion(*schematic, target.schematicSettings);
            if (Json* annotation = memberAt(*schematic, {"annotation"}); annotation && annotation->is_object()) {
                // References are stored whole; only annotating again would differ.
                if (isTrue(memberAt(*annotation, {"reused_sheet_suffixes"}))) {
                    out.unverified.push_back(refused("/schematic/annotation/reused_sheet_suffixes",
                                                     "KiCad 10 has no sheet reference suffixes, so annotating there would number the sheets' symbols again"));
                }
                annotation->erase("reused_sheet_suffixes");
                annotation->erase("increment_pasted_suffix");
            }
            if (Json* ngspice = memberAt(*schematic, {"ngspice"})) {
                if (Json* options = memberAt(*ngspice, {"options"})) {
                    if (options->is_object() && std::ranges::any_of(*options, [](const Json& value) { return value != ""; })) {
                        out.unverified.push_back(refused("/schematic/ngspice/options", "KiCad 10 gives the simulator none of them, so its results may differ"));
                    }
                    ngspice->erase("options");
                }
                lowerVersion(*ngspice, target.ngspiceSettings);
            }
        }
        if (Json* electrical = memberAt(document, {"erc"})) {
            legacyExclusions(memberAt(*electrical, {"erc_exclusions"}), "/erc/erc_exclusions", out, erc::decodeExclusion);
            // Checks KiCad 10 does not have.
            if (Json* severities = memberAt(*electrical, {"rule_severities"}); severities && severities->is_object()) {
                for (const auto& [name, usual] :
                     {std::pair{"duplicate_sheet_suffix", "error"}, {"ref_suffix_mismatch", "warning"}, {"lib_part_not_released", "warning"}}) {
                    if (const Json* severity = memberAt(*severities, {name}); severity && *severity != usual) {
                        out.dropped.push_back(refused("/erc/rule_severities/" + std::string(name), "KiCad 10 does not have this check"));
                    }
                    severities->erase(name);
                }
            }
            lowerVersion(*electrical, target.erc);
        }
        if (Json* tuning = memberAt(document, {"tuning_profiles"})) {
            const std::map<std::string, Json> defaults = {
                {"frequency", defaultTuningFrequency}, {"model_solder_mask", false}, {"net_chain_bridge_prop_delay", 0}};
            std::size_t index = 0;
            for (Json* profile : elements(memberAt(*tuning, {"tuning_profiles_impedance_geometric"}))) {
                const std::string path = indexPath("/tuning_profiles/tuning_profiles_impedance_geometric", index++);
                for (const auto& [name, usual] : defaults) {
                    const Json* held = memberAt(*profile, {name.c_str()});
                    if (held && *held != usual) {
                        out.refused.push_back(refused(childPath(path, name), "KiCad 10 does not have this setting, and tunes as if it were " + usual.dump()));
                    } else if (held) {
                        profile->erase(name);
                    }
                }
            }
            lowerVersion(*tuning, target.tuningProfiles);
        }
        if (Json* classes = memberAt(document, {"component_class_settings"})) {
            std::size_t index = 0;
            for (Json* assignment : elements(memberAt(*classes, {"assignments"}))) {
                const std::string path = indexPath("/component_class_settings/assignments", index++) + "/conditions";
                Json* conditions = memberAt(*assignment, {"conditions"});
                if (!conditions || !conditions->is_object()) {
                    continue;
                }
                for (auto& [name, condition] : conditions->items()) {
                    const Json* primary = memberAt(condition, {"primary"});
                    if ((name == "CUSTOM" || name.starts_with("CUSTOM-")) && primary && primary->is_string()) {
                        // A component class's condition has no dedicated check
                        // in the conventions' receiver table, so only a guard
                        // in the expression can establish a non-zone receiver;
                        // the project carries no board of its own here.
                        checkRuleExpression(primary->get<std::string>(), displayPath(childPath(path, name)), /*zoneFreeReceiver=*/false, /*board=*/nullptr,
                                            out);
                    }
                }
            }
            lowerVersion(*classes, target.componentClassSettings);
        }
        if (Json* workspace = memberAt(document, {"workspace"})) {
            if (workspace->is_object() && !workspace->empty()) {
                out.unverified.push_back(refused("/workspace", "KiCad 10 has no workspaces, so the project's link to one is lost: a known loss"));
            }
            document.erase("workspace");
        }
        // From schema 4 an empty table means that there are none; before, that
        // the sheets' own are taken (the 3 -> 4 migration).
        if (const Json* aliases = memberAt(document, {"schematic", "bus_aliases"});
            aliases && aliases->is_object() && aliases->empty() && versionOf(document).value_or(0) > target.project) {
            out.unverified.push_back(refused("/schematic/bus_aliases",
                                             "KiCad 10 takes an empty table of bus aliases for the aliases in the schematic's sheets, and whether they "
                                             "have any is not checked here"));
        }
        // KiCad 10 does not use these comparison switches: a member at the
        // value KiCad 10 would do without it is exact, one selecting otherwise
        // is a known loss, and a switch not in this list is not established.
        static const std::map<std::string, bool, std::less<>> comparisons = {{"missing_fields", true},
                                                                             {"extra_fields", false},
                                                                             {"field_texts", true},
                                                                             {"field_visibilities", false},
                                                                             {"field_styles", false},
                                                                             {"field_positions", false},
                                                                             {"pin_name_number_visibilities", false},
                                                                             {"pin_alt_function_definitions", true},
                                                                             {"exclude_from_board_flags", true},
                                                                             {"dnp_flags", false},
                                                                             {"exclude_from_bom_flags", false},
                                                                             {"exclude_from_position_file_flags", true}};
        if (const Json* compared = memberAt(document, {"schematic", "compare_symbols"}); compared && compared->is_object()) {
            for (const auto& [name, held] : compared->items()) {
                const auto found = comparisons.find(name);
                if (found == comparisons.end()) {
                    out.unverified.push_back(refused("/schematic/compare_symbols/" + name, "it is not documented which comparison switches KiCad 10 has"));
                } else if (held != Json(found->second)) {
                    out.unverified.push_back(refused("/schematic/compare_symbols/" + name,
                                                     "KiCad 10 does not use this switch, so the comparison it selects is not available there: a known loss"));
                }
            }
        }
        // KiCad 10 does not use this switch either; whether its default display
        // matches the value held is not established.
        if (Json* drawing = memberAt(document, {"schematic", "drawing"}); drawing && drawing->is_object()) {
            if (memberAt(*drawing, {"show_dnp_markers"})) {
                out.unverified.push_back(
                    refused("/schematic/drawing/show_dnp_markers",
                            "KiCad 10 does not use this switch, and whether its default display matches the value held is not established"));
            }
        }
        lowerVersion(document, target.project);
    }

    void downgradeLocalState(Json& document, KiCadRelease release, Compatibility& out) {
        if (Json* items = memberAt(document, {"board", "visible_items"}); items && items->is_array()) {
            for (const char* name : {"subgrids", "via_stitching"}) {
                const auto found = std::ranges::find(*items, Json(name));
                if (found == items->end()) {
                    continue;
                }
                items->erase(found);
                out.dropped.push_back(refused("/board/visible_items", std::string("KiCad 10 has no `") + name + "` to show or hide"));
            }
            if (!out.dropped.empty() && items->empty()) {
                items->push_back("none");
            }
        }
        if (document.is_object() && document.erase("workspace") > 0) {
            out.dropped.push_back(refused("/workspace", "KiCad 10 has no workspaces, so what is kept of one is left out"));
        }
        if (Json* opacity = memberAt(document, {"board", "opacity"}); opacity && opacity->is_object()) {
            if (const Json* outside = memberAt(*opacity, {"outside_group"}); outside && *outside != 1.0) {
                out.dropped.push_back(refused("/board/opacity/outside_group", "KiCad 10 does not fade what is outside a group"));
            }
            opacity->erase("outside_group");
        }
        // KiCad 10 cannot group the net inspector by net chain; the setting is a
        // loss of UI state, left out as such.
        if (Json* panel = memberAt(document, {"net_inspector_panel"}); panel && panel->is_object()) {
            if (panel->erase("group_by_net_chain") > 0) {
                out.dropped.push_back(
                    refused("/net_inspector_panel/group_by_net_chain", "KiCad 10 cannot group the net inspector by net chain, so the setting is left out"));
            }
        }
        lowerVersion(document, formatVersions(release).localState);
    }

}  // namespace qicad::detail

namespace qicad {

    std::optional<Error> refusal(const Compatibility& compatibility, KiCadRelease release, Validation validation, bool force) {
        if (force || compatibility.writable(validation)) {
            return std::nullopt;
        }
        std::vector<std::string> reasons;
        std::map<std::string, std::size_t> counts;
        const auto add = [&](const std::vector<Error>& problems) {
            for (const auto& problem : problems) {
                if (counts[problem.message]++ == 0) {
                    reasons.push_back(problem.message);
                }
            }
        };
        add(compatibility.refused);
        if (validation == Validation::Strict) {
            add(compatibility.unverified);
        }
        constexpr std::size_t shown = 10;
        std::string text = "it cannot be converted for KiCad " + std::to_string(static_cast<int>(release)) + ": ";
        for (std::size_t i = 0; i < std::min(shown, reasons.size()); ++i) {
            const std::size_t count = counts[reasons[i]];
            text += (i == 0 ? "" : "; ") + reasons[i] + (count > 1 ? " (" + std::to_string(count) + " times)" : "");
        }
        if (reasons.size() > shown) {
            text += "; and " + std::to_string(reasons.size() - shown) + " more";
        }
        return Error{ErrorCode::ConversionRefused, std::move(text)};
    }

    const FormatVersions& formatVersions(KiCadRelease release) noexcept {
        // `docs/KiCad File-Format Conventions.md`, "KiCad 10 compatibility target".
        // Custom rules are written `(version 1)`, as KiCad 10 writes them in a new
        // file; its parser accepts 2 with compatible rules, and changing the
        // header alone cannot make a newer rule compatible.
        static constexpr FormatVersions ten{
            .board = 20260206,
            .footprint = 20260206,
            .schematic = 20260306,
            .symbolLibrary = 20251024,
            .worksheet = 20231118,
            .customRules = 1,
            .libraryTable = 7,
            .jobset = 1,
            .databaseLibrary = 1,
            .project = 3,
            .netSettings = 5,
            .designSettings = 2,
            .schematicSettings = 1,
            .ngspiceSettings = 0,
            .erc = 0,
            .tuningProfiles = 0,
            .componentClassSettings = 0,
            .localState = 5,
        };
        switch (release) {
            case KiCadRelease::V10: break;
        }
        return ten;
    }

    Compatibility DatabaseLibrary::compatibility(KiCadRelease release) const {
        switch (release) {
            case KiCadRelease::V10:
                break;
        }
        Compatibility out;
        if (const auto known = source().knownType(); !known) {
            out.unverified.push_back(
                detail::refused("/source/type", "whether KiCad 10 can connect to a source of type \"" + source().typeOrDefault() + "\" is not established"));
        } else if (*known != databaseLibrary::SourceType::Odbc) {
            out.refused.push_back(detail::refused(
                "/source/type", "KiCad 10 connects to a database only by ODBC, not to the file of a \"" + source().typeOrDefault() + "\" source"));
        }
        return out;
    }

    Compatibility Jobset::compatibility(KiCadRelease release) const {
        // Only KiCad 10's vocabulary is documented.
        switch (release) {
            case KiCadRelease::V10:
                break;
        }
        Compatibility out;
        // Members this library does not interpret are kept as opaque data;
        // their effect in either release is not established (conventions,
        // "Settings conversion to KiCad 10").  A record the reader
        // could not make sense of is kept whole, for the same reason.
        std::vector<std::string> unknown;
        const auto collect = [&unknown](const std::string& path, const Json& extra) {
            for (const auto& [name, value] : extra.items()) {
                unknown.push_back(detail::childPath(path, name));
            }
        };
        collect("", extra());
        collect("/meta", metadataExtra());
        std::size_t index = 0;
        for (const auto& entry : jobs()) {
            const std::string path = detail::indexPath("/jobs", index);
            if (const auto* job = std::get_if<jobset::Job>(&entry)) {
                collect(path, job->extra);
                Json settings = job->settings;
                if (job->type == "pcb_export_ipc2581") {
                    detail::checkIpc2581JobSettings(settings, path, out);
                } else if (job->type == "sch_export_plot_pdf") {
                    detail::checkPdfJobSettings(settings, path, out);
                } else if (job->type == "pcb_export_hyperlynx") {
                    out.refused.push_back(detail::refused(path, "KiCad 10 has no job that exports HyperLynx files"));
                } else if (constexpr std::array never = {"fp_diff", "gerber_diff", "gerber_export_png", "gerber_info", "pcb_diff", "sch_diff", "sym_diff"};
                           std::ranges::find(never, std::string_view(job->type)) != never.end()) {
                    out.refused.push_back(detail::refused(path, "no KiCad 10 runs \"" + job->type + "\" jobs: it is kept, but is not available there"));
                } else {
                    // No applicable execution schema for the type: registration
                    // alone does not establish what the job runs in the target,
                    // so an exact claim fails on it and a permissive run keeps
                    // the record with the warning.
                    out.unverified.push_back(detail::refused(path, "KiCad 10.0.0 documents no execution schema for this \"" + job->type +
                                                                       "\" job, and registration alone does not establish what it runs"));
                }
            } else {
                detail::recordKeptRecord(path, "job", out);
            }
            ++index;
        }
        index = 0;
        for (const auto& entry : outputs()) {
            const std::string path = detail::indexPath("/outputs", index);
            if (const auto* output = std::get_if<jobset::Output>(&entry)) {
                collect(path, output->extra);
                collect(detail::childPath(path, "settings"), output->settingsExtra);
            } else {
                detail::recordKeptRecord(path, "output", out);
            }
            ++index;
        }
        detail::recordUnknownMembers(unknown, out);
        return out;
    }

}  // namespace qicad
