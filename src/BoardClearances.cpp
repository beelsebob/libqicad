/// @file
/// The clearances between a board's copper items, under its project's net
/// classes and its custom design rules.
#include <algorithm>
#include <bitset>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/Layers.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Evaluation.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace {

        using customRules::Value;
        using customRules::wildcardMatch;

        /// Copper layers a board can have at most.
        constexpr std::size_t maxCopperLayers = 64;
        using LayerSet = std::bitset<maxCopperLayers>;

        constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

        std::string lower(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
            return out;
        }

        /// A property or field name as conditions write it: lower case, with
        /// underscores for spaces.
        std::string conditionName(std::string_view name) {
            std::string out = lower(name);
            std::ranges::replace(out, ' ', '_');
            return out;
        }

        /// A length in millimetres as conditions take it, in nanometres.
        Value length(double mm) {
            return Value::of(mm * 1e6);
        }

        /// What an item of copper is.
        enum class Kind {
            Track,
            Arc,
            Via,
            Pad,
            Zone,
            Graphic,
            Text,
            TextBox,
            Barcode,
            Dimension,
            Leader,
            Table,
            TableCell,
        };

        std::string_view typeName(Kind kind) {
            switch (kind) {
                case Kind::Track:
                    return "Track";
                case Kind::Arc:
                    return "Track";
                case Kind::Via:
                    return "Via";
                case Kind::Pad:
                    return "Pad";
                case Kind::Zone:
                    return "Zone";
                case Kind::Graphic:
                    return "Graphic";
                case Kind::Text:
                    return "Text";
                case Kind::TextBox:
                    return "Text Box";
                case Kind::Barcode:
                    return "Barcode";
                case Kind::Dimension:
                    return "Dimension";
                case Kind::Leader:
                    return "Leader";
                case Kind::Table:
                    return "Table";
                case Kind::TableCell:
                    return "Table Cell";
            }
            return "";
        }

        std::string_view padTypeName(board::PadType type) {
            switch (type) {
                case board::PadType::ThroughHole:
                    return "Through-hole";
                case board::PadType::Smd:
                    return "SMD";
                case board::PadType::Connect:
                    return "Edge connector";
                case board::PadType::NonPlatedThroughHole:
                    return "NPTH, mechanical";
                case board::PadType::NonComponent:
                    return "Non-component";
            }
            return "";
        }

        /// *A rounded rectangle with a chamfered corner is a chamfered one.
        std::string_view padShapeName(board::PadShape shape, const std::optional<board::ChamferCorners>& chamfer) {
            switch (shape) {
                case board::PadShape::Circle:
                    return "Circle";
                case board::PadShape::Rectangle:
                    return "Rectangle";
                case board::PadShape::Oval:
                    return "Oval";
                case board::PadShape::Trapezoid:
                    return "Trapezoid";
                case board::PadShape::RoundRectangle:
                    return chamfer && *chamfer != board::ChamferCorners{} ? "Chamfered rectangle" : "Rounded rectangle";
                case board::PadShape::Custom:
                    return "Custom";
            }
            return "";
        }

        std::string_view viaTypeName(board::ViaType type) {
            switch (type) {
                case board::ViaType::Through:
                    return "Through";
                case board::ViaType::Blind:
                    return "Blind";
                case board::ViaType::Buried:
                    return "Buried";
                case board::ViaType::Micro:
                    return "Micro";
            }
            return "";
        }

        /// `path` without a final `/`; the root, `/`, is empty.
        std::string_view sheetPath(std::string_view path) {
            if (path.ends_with('/')) {
                path.remove_suffix(1);
            }
            return path;
        }

        /// The slash-separated components of `path`, without empty ones.
        std::vector<std::string_view> components(std::string_view path) {
            std::vector<std::string_view> out;
            while (!path.empty()) {
                const std::size_t slash = path.find('/');
                if (slash != 0) {
                    out.push_back(path.substr(0, slash));
                }
                if (slash == std::string_view::npos) {
                    break;
                }
                path.remove_prefix(slash + 1);
            }
            return out;
        }

        /// The functions a Subject here evaluates.
        constexpr std::array<std::string_view, 21> supportedFunctions = {
            "existsonlayer",     "isplated",      "ismicrovia",        "isblindvia",        "isburiedvia",
            "isblindburiedvia",  "memberofgroup", "memberoffootprint", "memberofsheet",     "memberofsheetorchildren",
            "getfield",          "hasnetclass",   "hasexactnetclass",  "hascomponentclass", "customproperty",
            "hascustomproperty", "indiffpair",    "iscoupleddiffpair", "innetchain",        "hasnetchain",
            "innetchainclass",
        };

        bool supported(std::string_view function) {
            return std::ranges::find(supportedFunctions, function) != supportedFunctions.end();
        }

    }  // namespace

    namespace detail {

        std::vector<std::vector<std::string>> netTieGroups(const board::FootprintInstanceItem& footprint) {
            std::vector<std::vector<std::string>> out;
            for (const auto& group : footprint.footprint.netTiePadGroups) {
                std::vector<std::string> numbers;
                std::string number;
                for (const char ch : group + ",") {
                    if (ch == ',' || std::isspace(static_cast<unsigned char>(ch))) {
                        if (!number.empty()) {
                            numbers.push_back(std::move(number));
                            number.clear();
                        }
                    } else {
                        number += ch;
                    }
                }
                out.push_back(std::move(numbers));
            }
            return out;
        }

        struct ClearanceData;

        /// A placed footprint, as conditions see it.
        struct FootprintEntry {
            const board::FootprintInstanceItem* item = nullptr;
            std::size_t index = 0;
            /// Fields by conditionName(), with the variant's overrides.
            std::map<std::string, std::string> fields;
            /// The effective component classes, found when first asked for;
            /// none when undecided.
            mutable std::optional<std::optional<StringList>> classes;
        };

        /// A copper item.
        struct CopperEntry {
            board::ItemReference reference;
            Kind kind = Kind::Track;
            /// Known for what rules say of it, but no copper item: a table's cell, hidden footprint
            /// text or a rule area, and the copper layers it is tested on if it is one of those.
            bool knownOnly = false;
            LayerSet testedOn;
            const std::optional<Uuid>* uuid = nullptr;
            const board::PadItem* pad = nullptr;
            const board::ZoneItem* zone = nullptr;
            const board::ViaItem* via = nullptr;
            const board::SegmentItem* segment = nullptr;
            const board::TrackArcItem* arc = nullptr;
            const board::ShapeItem* shape = nullptr;
            /// The single layer of a track, arc, shape or text.
            const std::string* layer = nullptr;
            std::size_t footprint = none;  ///< Into ClearanceData::footprints.
            std::string net;
            std::string netClass;
            /// The classes its net's effective class is made of, in priority order.
            std::shared_ptr<const std::vector<std::string>> netClasses;
            LayerSet layers;
            geo::Box2d box;
            /// Its net's code for conditions: 0 for "", else its position in
            /// the board's nets() from 1.
            std::size_t netCode = 0;
            /// Its net class's clearance, and the name of the class that gave it.
            std::optional<double> netClassClearance;
            std::string netClassClearanceFrom;
            /// A pad's override, other than on one padstack layer: its own
            /// clearance, else its footprint's.
            board::Clearance padOverride;
            /// A zone's `connect_pads` clearance, else the project's default.
            std::optional<double> zoneClearance;
        };

        /// A footprint, as rules' expressions read it.
        class FootprintSubject final : public customRules::Subject {
        public:
            FootprintSubject(const ClearanceData& data, std::size_t footprint) : _data(&data), _footprint(footprint) {}

            [[nodiscard]] Value property(std::string_view name, std::string_view layer) const override;
            [[nodiscard]] Value call(std::string_view name, std::span<const Value> arguments, std::string_view layer, const Subject* other) const override;

        private:
            const ClearanceData* _data;
            std::size_t _footprint;
        };

        /// An item of copper, as rules' expressions read it.
        class CopperSubject final : public customRules::Subject {
        public:
            CopperSubject(const ClearanceData& data, std::size_t entry) : _data(&data), _entry(entry) {}

            [[nodiscard]] Value property(std::string_view name, std::string_view layer) const override;
            [[nodiscard]] Value call(std::string_view name, std::span<const Value> arguments, std::string_view layer, const Subject* other) const override;
            [[nodiscard]] const Subject* parent() const override;

        private:
            const ClearanceData* _data;
            std::size_t _entry;
        };

        /// A custom rule with a fixed `clearance` minimum.
        /// One constraint of a custom rule that the resolver applies.
        struct ClearanceRule {
            std::string name;
            customRules::Condition condition;
            LayerSet layers;
            customRules::ConstraintType type = customRules::ConstraintType::Clearance;
            /// A length constraint's value.
            double value = 0.0;
            /// A `zone_connection` constraint's.
            std::optional<customRules::ZoneConnection> connection;
            std::optional<customRules::Severity> severity;
            /// The bounds of a constraint a hole is checked by.
            std::optional<double> minimum;
            std::optional<double> optimum;
            std::optional<double> maximum;
            /// Whether it has a layer selector, the layer it names, if it does, and
            /// whether what it selects is on the board at all.
            bool restricted = false;
            std::string namedLayer;
            bool selectsSomething = true;
            /// A `disallow` constraint's item kinds.
            std::vector<customRules::ItemKind> disallow{};
            /// An `assertion` constraint's expression, as given and compiled.
            std::string expression{};
            std::optional<customRules::Condition> assertion{};
            /// A `skew` constraint's `(within_diff_pairs)`.
            bool withinDifferentialPairs = false;
            /// Whether a `length`, `skew`, `net_chain_length` or `stub_length` constraint's bounds are
            /// times, in picoseconds.
            bool time = false;
            /// A `return_path` constraint's layer and net pattern.
            std::string referenceLayer{};
            std::optional<std::string> referenceNet{};
        };

        /// What a ClearanceResolver holds.
        struct ClearanceData {
            const Board* board = nullptr;
            /// Held while a footprint's component classes are found, as
            /// several threads may ask for them at once.
            mutable std::mutex classesMutex;
            Environment environment;
            /// What a project gives: the net classes, and the limits below.
            drc::Fallbacks fallbacks;
            /// The copper layers, in stack order.
            std::vector<std::string> stack;
            std::unordered_map<std::string, std::size_t> stackIndex;
            std::vector<FootprintEntry> footprints;
            std::vector<FootprintSubject> footprintSubjects;
            std::vector<CopperEntry> entries;
            std::vector<CopperSubject> subjects;
            std::vector<board::ItemReference> references;
            std::map<board::ItemReference, std::size_t> entryOf;
            /// Group membership: an object's UUID -> the groups holding it
            /// (their names and UUIDs).
            std::multimap<Uuid, std::pair<std::string, std::optional<Uuid>>> groupsOf;
            std::vector<ClearanceRule> rules;
            /// The largest value a rule gives any length constraint.
            double largestRule = 0.0;
            /// The largest bound a rule gives each constraint with bounds.
            std::map<customRules::ConstraintType, double> largestBounds;
            /// A rule gives `physical_clearance`, `physical_hole_clearance` or `silk_clearance`,
            /// which hold on non-copper layers, so what is on those has to be known too.
            bool physicalRules = false;
            /// A rule gives `silk_clearance`, which also holds against what is on the courtyard and
            /// fabrication layers.
            bool silkRules = false;
            /// A rule asks of any item whatever: `text_height`, `line_width`, `disallow` or
            /// `assertion`.  So every item has to be known, on any layer.
            bool everyItem = false;
            /// The constraints with a rule that can be applied.
            std::set<customRules::ConstraintType> ruled;
            /// Whether an assertion cannot be tested, for what it calls.
            bool untestableAssertion = false;
            /// A zone's clearance when it gives none: the project's
            /// `defaults.zones.min_clearance`, else the built-in 0.5 mm.
            double zoneDefault = 0.5;
            /// The project's board minimum clearance.
            std::optional<double> boardMinimum;
            /// Net codes by name (see CopperEntry::netCode).
            std::unordered_map<std::string, std::size_t> netCodes;
            /// The net chain each net is a member of: the last record naming it.
            std::unordered_map<std::string, std::string> chainOf;
            double largest = 0.0;
            geo::BoxTree<2, double> tree;
            std::vector<Error> warnings;

            /// A net's class, its clearance (else Default's), and which of them
            /// gave it, cached.
            struct NetClassInfo {
                std::string name;
                /// The classes it is made of, in priority order.
                std::shared_ptr<const std::vector<std::string>> classes;
                std::optional<double> clearance;
                std::string clearanceFrom;
            };

            std::unordered_map<std::string, NetClassInfo> netClasses;

            const NetClassInfo& netClass(const std::string& net) {
                if (const auto found = netClasses.find(net); found != netClasses.end()) {
                    return found->second;
                }
                // Netless copper's class is the empty name's, so a pattern
                // matching it applies.
                // Its clearance from the first of its classes to have one, else Default's, named
                // for the class it came from.
                detail::EffectiveNetClass effective = detail::effectiveNetClass(fallbacks.netSettings, NetName{net});
                NetClassInfo info{effective.name, std::make_shared<const std::vector<std::string>>(std::move(effective.classes)), effective.settings.clearance, {}};
                const auto from = effective.from.find("clearance");
                info.clearanceFrom = from != effective.from.end() ? from->second : "Default";
                return netClasses.emplace(net, std::move(info)).first->second;
            }

            [[nodiscard]] bool outer(std::size_t layer) const { return layer == 0 || layer + 1 == stack.size(); }

            [[nodiscard]] LayerSet listed(const StringList& names) const {
                LayerSet out;
                for (std::size_t i = 0; i < stack.size(); ++i) {
                    out[i] = detail::takesLayer(names, stack[i]);
                }
                return out;
            }

            [[nodiscard]] LayerSet single(const std::string& name) const {
                LayerSet out;
                if (const auto found = stackIndex.find(name); found != stackIndex.end()) {
                    out[found->second] = true;
                }
                return out;
            }

            [[nodiscard]] const FootprintEntry* footprintOf(std::size_t entry) const {
                const std::size_t index = entries[entry].footprint;
                return index == none ? nullptr : &footprints[index];
            }

            [[nodiscard]] const std::optional<StringList>& componentClasses(const FootprintEntry& footprint) const {
                const std::scoped_lock lock(classesMutex);
                if (!footprint.classes) {
                    footprint.classes = board->componentClasses(*footprint.item, environment);
                }
                return *footprint.classes;
            }

            /// Whether the object `uuid`, or a group holding it, is in a group
            /// whose name matches `pattern`.
            [[nodiscard]] bool inGroup(const std::optional<Uuid>& uuid, std::string_view pattern) const {
                std::vector<Uuid> pending;
                std::set<Uuid> seen;
                if (uuid) {
                    pending.push_back(*uuid);
                }
                while (!pending.empty()) {
                    const Uuid current = std::move(pending.back());
                    pending.pop_back();
                    if (!seen.insert(current).second) {
                        continue;
                    }
                    const auto [first, last] = groupsOf.equal_range(current);
                    for (auto it = first; it != last; ++it) {
                        if (wildcardMatch(pattern, it->second.first)) {
                            return true;
                        }
                        if (it->second.second) {
                            pending.push_back(*it->second.second);
                        }
                    }
                }
                return false;
            }

            /// Whether `footprint` matches a memberOfFootprint selector.
            [[nodiscard]] bool selects(const FootprintEntry& footprint, std::string_view selector) const {
                if (selector.starts_with("${Class:") && selector.ends_with('}')) {
                    const std::string_view name = selector.substr(8, selector.size() - 9);
                    const auto& classes = componentClasses(footprint);
                    return classes && std::ranges::find(*classes, name) != classes->end();
                }
                if (selector.find(':') != std::string_view::npos) {
                    return wildcardMatch(selector, footprint.item->footprint.libraryId);
                }
                const auto reference = footprint.fields.find("reference");
                return reference != footprint.fields.end() && wildcardMatch(selector, reference->second);
            }

            /// The functions an item and its footprint answer alike.
            [[nodiscard]] std::optional<Value> footprintCall(const FootprintEntry* footprint, std::string_view name, std::span<const Value> arguments) const {
                const std::string* argument = !arguments.empty() && arguments[0].kind == Value::Kind::String ? &arguments[0].text : nullptr;
                if (name == "memberofsheet") {
                    return Value::of(footprint && argument && wildcardMatch(sheetPath(*argument), sheetPath(footprint->item->sheetname.value_or(""))));
                }
                if (name == "memberofsheetorchildren") {
                    if (!footprint || !argument) {
                        return Value::of(false);
                    }
                    const auto wanted = components(*argument);
                    // Named, as the components are views of it.
                    const std::string sheet = footprint->item->sheetname.value_or("");
                    const auto path = components(sheet);
                    bool matches = wanted.size() <= path.size();
                    for (std::size_t i = 0; matches && i < wanted.size(); ++i) {
                        matches = wildcardMatch(wanted[i], path[i]);
                    }
                    return Value::of(matches);
                }
                if (name == "hascomponentclass") {
                    if (!footprint || !argument) {
                        return Value::of(false);
                    }
                    const auto& classes = componentClasses(*footprint);
                    return Value::of(classes && std::ranges::any_of(*classes, [&](const std::string& c) { return wildcardMatch(*argument, c); }));
                }
                return std::nullopt;
            }

            [[nodiscard]] static const CustomProperty* customProperty(const CustomProperties& properties, std::string_view name) {
                const auto it = std::ranges::find_if(properties, [&](const CustomProperty& p) { return lower(p.name) == lower(name); });
                return it == properties.end() ? nullptr : &*it;
            }
        };

        Value FootprintSubject::property(std::string_view name, std::string_view) const {
            const FootprintEntry& footprint = _data->footprints[_footprint];
            const auto& item = *footprint.item;
            if (name == "type") {
                return Value::of(std::string("Footprint"));
            }
            if (name == "layer") {
                return Value::of(item.layer());
            }
            if (name == "library_link") {
                return Value::of(item.footprint.libraryId);
            }
            if (name == "orientation") {
                double degrees = std::fmod(item.position().angle.degrees() + 180.0, 360.0);
                if (degrees < 0.0) {
                    degrees += 360.0;
                }
                return Value::of(degrees - 180.0);
            }
            if (name == "clearance_override") {
                return item.footprint.clearance ? length(*item.footprint.clearance) : Value::null();
            }
            if (const auto found = footprint.fields.find(std::string(name)); found != footprint.fields.end()) {
                return Value::of(found->second);
            }
            return Value::undefined();
        }

        Value FootprintSubject::call(std::string_view name, std::span<const Value> arguments, std::string_view, const Subject*) const {
            const FootprintEntry& footprint = _data->footprints[_footprint];
            if (auto out = _data->footprintCall(&footprint, name, arguments)) {
                return *out;
            }
            const std::string* argument = !arguments.empty() && arguments[0].kind == Value::Kind::String ? &arguments[0].text : nullptr;
            if (name == "getfield") {
                if (!argument) {
                    return Value::of(std::string());
                }
                const auto found = footprint.fields.find(conditionName(*argument));
                return Value::of(found == footprint.fields.end() ? std::string() : found->second);
            }
            if (name == "memberofgroup") {
                return Value::of(argument && _data->inGroup(footprint.item->uuid(), *argument));
            }
            if (name == "customproperty" || name == "hascustomproperty") {
                const auto* found = argument ? ClearanceData::customProperty(footprint.item->footprint.customProperties, *argument) : nullptr;
                return name == "hascustomproperty" ? Value::of(found != nullptr) : found ? Value::of(found->value) : Value::of(std::string());
            }
            if (supported(name)) {
                return Value::of(false);  // a copper-item predicate
            }
            return Value::undefined();
        }

        const customRules::Subject* CopperSubject::parent() const {
            const std::size_t index = _data->entries[_entry].footprint;
            return index == none ? nullptr : &_data->footprintSubjects[index];
        }

        Value CopperSubject::property(std::string_view name, std::string_view layer) const {
            const CopperEntry& e = _data->entries[_entry];
            if (name == "type") {
                // A teardrop area, of either kind, is a track to every condition, filling and
                // checking alike; for all else it stays a zone.
                const bool teardrop = e.zone && e.zone->attributes && e.zone->attributes->teardrop;
                return Value::of(std::string(teardrop ? "Track" : typeName(e.kind)));
            }
            if (name == "layer") {
                return Value::of(e.layer ? *e.layer : std::string(layer));
            }
            if (name == "net") {
                return Value::of(static_cast<double>(e.netCode));
            }
            if (name == "netname") {
                return Value::of(e.net);
            }
            if (name == "netclass") {
                return e.netClasses ? Value::of(e.netClass, *e.netClasses) : Value::of(e.netClass);
            }
            if (e.zone && name == "name") {
                // A zone's, rule area's, stored name.
                return Value::of(e.zone->name);
            }
            if (e.pad) {
                if (name == "pad_number") {
                    return Value::of(e.pad->number);
                }
                if (name == "pad_type") {
                    return Value::of(std::string(padTypeName(e.pad->type)));
                }
                if (name == "pad_shape") {
                    return Value::of(std::string(padShapeName(e.pad->shape, e.pad->chamfer)));
                }
                if (name == "hole_size_x" || name == "hole_size_y") {
                    if (!e.pad->drill) {
                        return Value::null();
                    }
                    const auto& drill = *e.pad->drill;
                    const auto size = drill.oval ? (name == "hole_size_x" ? drill.width : drill.height) : drill.diameter;
                    return size ? length(*size) : Value::null();
                }
                if (name == "clearance_override") {
                    return e.pad->clearance ? length(*e.pad->clearance) : Value::null();
                }
            }
            if (e.via) {
                if (name == "via_type") {
                    return Value::of(std::string(viaTypeName(e.via->type)));
                }
                if (name == "hole_size_x" || name == "hole_size_y") {
                    return e.via->drill ? length(*e.via->drill) : Value::null();
                }
            }
            if (name == "line_width") {
                const auto& width = e.segment ? e.segment->width : e.arc ? e.arc->width : std::optional<double>{};
                if (e.segment || e.arc) {
                    return width ? length(*width) : Value::null();
                }
                if (e.shape) {
                    return e.shape->stroke && e.shape->stroke->width ? length(*e.shape->stroke->width) : Value::null();
                }
            }
            if (const auto* fp = parent()) {
                return fp->property(name, layer);
            }
            return Value::undefined();
        }

        Value CopperSubject::call(std::string_view name, std::span<const Value> arguments, std::string_view layer, const Subject* other) const {
            const CopperEntry& e = _data->entries[_entry];
            const FootprintEntry* footprint = _data->footprintOf(_entry);
            if (auto out = _data->footprintCall(footprint, name, arguments)) {
                return *out;
            }
            const std::string* argument = !arguments.empty() && arguments[0].kind == Value::Kind::String ? &arguments[0].text : nullptr;
            const auto isVia = [&](auto predicate) {
                return Value::of(e.via != nullptr && predicate(e.via->type));
            };
            // Each class it is made of, against a wildcard; the whole name, exactly.
            if (name == "hasnetclass") {
                return Value::of(argument && (e.netClasses ? std::ranges::any_of(*e.netClasses, [&](const std::string& part) { return wildcardMatch(*argument, part); })
                                                           : wildcardMatch(*argument, e.netClass)));
            }
            if (name == "hasexactnetclass") {
                return Value::of(argument && *argument == e.netClass);
            }
            if (name == "indiffpair" || name == "iscoupleddiffpair") {
                const auto pair = detail::pairName(e.net);
                if (!pair || !_data->netCodes.contains(pair->partner)) {
                    return Value::of(false);
                }
                if (name == "indiffpair") {
                    return Value::of(argument && wildcardMatch(*argument, pair->base));
                }
                // Of two items, whether they are on its two nets; of one alone, whether it is on either.
                if (!other) {
                    return Value::of(true);
                }
                const Value net = other->property("netname", layer);
                return Value::of(net.kind == Value::Kind::String && net.text == pair->partner);
            }
            if (name == "innetchain" || name == "hasnetchain" || name == "innetchainclass") {
                const auto chain = _data->chainOf.find(e.net);
                if (chain == _data->chainOf.end()) {
                    return Value::of(false);
                }
                if (name == "innetchainclass") {
                    // Its class is the component class `net_chain_classes` maps it to.
                    const auto& classes = _data->fallbacks.netSettings.netChainClasses;
                    const auto mapped = classes.find(chain->second);
                    return Value::of(argument && mapped != classes.end() && wildcardMatch(*argument, mapped->second));
                }
                return Value::of(name == "hasnetchain" || (argument && wildcardMatch(*argument, chain->second)));
            }
            if (name == "isplated") {
                return Value::of(e.via != nullptr || (e.pad && e.pad->type == board::PadType::ThroughHole));
            }
            if (name == "ismicrovia") {
                return isVia([](board::ViaType t) { return t == board::ViaType::Micro; });
            }
            if (name == "isblindvia") {
                return isVia([](board::ViaType t) { return t == board::ViaType::Blind; });
            }
            if (name == "isburiedvia") {
                return isVia([](board::ViaType t) { return t == board::ViaType::Buried; });
            }
            if (name == "isblindburiedvia") {
                return isVia([](board::ViaType t) { return t == board::ViaType::Blind || t == board::ViaType::Buried; });
            }
            if (name == "existsonlayer") {
                if (!argument) {
                    return Value::of(false);
                }
                for (std::size_t i = 0; i < _data->stack.size(); ++i) {
                    if (e.layers[i] && wildcardMatch(*argument, _data->stack[i])) {
                        return Value::of(true);
                    }
                }
                // Non-copper layers a pad or zone lists, `*.Mask` style included.
                const StringList* listed = e.pad ? &e.pad->layers : e.zone ? &e.zone->layers : nullptr;
                for (const auto& definition : _data->board->layers()) {
                    if (definition.name.ends_with(".Cu") || !wildcardMatch(*argument, definition.name)) {
                        continue;
                    }
                    const auto dot = definition.name.find('.');
                    const std::string suffix = dot == std::string::npos ? std::string() : "*" + definition.name.substr(dot);
                    if ((listed && std::ranges::any_of(*listed, [&](const std::string& n) { return n == definition.name || n == suffix; })) ||
                        (e.layer && *e.layer == definition.name)) {
                        return Value::of(true);
                    }
                }
                return Value::of(false);
            }
            if (name == "memberoffootprint") {
                return Value::of(footprint && argument && _data->selects(*footprint, *argument));
            }
            if (name == "memberofgroup") {
                return Value::of(argument &&
                                 ((e.uuid && _data->inGroup(*e.uuid, *argument)) || (footprint && _data->inGroup(footprint->item->uuid(), *argument))));
            }
            if (name == "getfield") {
                return Value::of(std::string());
            }
            if (name == "customproperty" || name == "hascustomproperty") {
                const CustomProperty* found = nullptr;
                if (argument) {
                    if (e.pad) {
                        found = ClearanceData::customProperty(e.pad->customProperties, *argument);
                    } else if (e.zone) {
                        found = ClearanceData::customProperty(e.zone->customProperties, *argument);
                    }
                    if (!found && footprint) {
                        found = ClearanceData::customProperty(footprint->item->footprint.customProperties, *argument);
                    }
                }
                return name == "hascustomproperty" ? Value::of(found != nullptr) : found ? Value::of(found->value) : Value::of(std::string());
            }
            return Value::undefined();
        }

    }  // namespace detail

    namespace {

        using detail::ClearanceData;
        using detail::CopperEntry;

        geo::Box2d anywhere() {
            const double nan = std::numeric_limits<double>::quiet_NaN();
            return geo::Box2d{Point2d{nan, nan}, Point2d{nan, nan}};
        }

        /// The bounding box of `item` on the board: its own, or, for a
        /// footprint child, its own placed by the footprint.
        geo::Box2d boxOf(const Item& item, const board::FootprintInstanceItem* footprint, const Environment& environment) {
            const auto box = item.boundingBox(environment);
            if (!box) {
                return anywhere();
            }
            return footprint ? box->transformed(footprint->transform().matrix()).boundingBox() : *box;
        }

        /// Whether the zone is a rule area rather than copper.
        bool ruleArea(const board::ZoneItem& zone) {
            return zone.keepout.has_value() || (zone.placement && zone.placement->enabled);
        }

        /// Whether `pad` has a hole, which rules may ask about whatever copper it has.
        bool drilled(const board::PadItem* pad) {
            return pad && pad->drill;
        }

        /// Whether `entry`, on no copper layer, is one that a rule needs known.
        bool knownOffCopper(const ClearanceData& data, const CopperEntry& entry) {
            return data.everyItem || (data.physicalRules && entry.layer && detail::physicalLayer(*entry.layer)) ||
                   (data.silkRules && entry.layer && (entry.layer->ends_with(".CrtYd") || entry.layer->ends_with(".Fab")));
        }

        void addEntry(ClearanceData& data, CopperEntry entry) {
            // Edge.Cuts and Margin shapes are known for edge_clearance rules, and a drilled pad
            // with no copper or what is on another physical layer for hole rules, but they are
            // no copper items.
            const bool edgeCut = entry.shape && entry.layer && (*entry.layer == "Edge.Cuts" || *entry.layer == "Margin");
            const bool holeAlone = entry.layers.none() && drilled(entry.pad);
            if (entry.layers.none() && !edgeCut && !holeAlone && !entry.knownOnly && !knownOffCopper(data, entry)) {
                return;
            }
            const auto& info = data.netClass(entry.net);
            entry.netClass = info.name;
            entry.netClasses = info.classes;
            entry.netClassClearance = info.clearance;
            entry.netClassClearanceFrom = info.clearanceFrom;
            if (const auto code = data.netCodes.find(entry.net); code != data.netCodes.end()) {
                entry.netCode = code->second;
            }
            if (entry.zone) {
                entry.zoneClearance = entry.zone->connectPads && entry.zone->connectPads->clearance ? entry.zone->connectPads->clearance : data.zoneDefault;
            }
            if (entry.pad) {
                const auto* footprint = data.footprints[entry.footprint].item;
                if (entry.pad->clearance) {
                    entry.padOverride = {*entry.pad->clearance, board::ClearanceSource::Pad, {}};
                } else if (footprint->footprint.clearance) {
                    entry.padOverride = {*footprint->footprint.clearance, board::ClearanceSource::Footprint, {}};
                }
                if (entry.pad->padstack) {
                    for (const auto& layer : entry.pad->padstack->layers) {
                        if (layer.clearance) {
                            data.largest = std::max(data.largest, *layer.clearance);
                        }
                    }
                }
            }
            data.largest = std::max(
                {data.largest, entry.netClassClearance.value_or(0.0), entry.padOverride.value, entry.zoneClearance.value_or(0.0),
                 data.boardMinimum.value_or(0.0)});
            data.entryOf.emplace(entry.reference, data.entries.size());
            if (entry.layers.any()) {
                data.references.push_back(entry.reference);
            }
            data.entries.push_back(std::move(entry));
        }

        std::string netOf(const std::optional<NetName>& net) {
            return net ? net->name : std::string();
        }

        /// The entry for a copper item, if it is one; `footprint` is the
        /// index of the footprint it is in, if any.
        void addItem(ClearanceData& data, const board::ItemReference& reference, std::size_t footprint, const auto& item) {
            const auto* placement = footprint == none ? nullptr : data.footprints[footprint].item;
            const Environment& environment = data.environment;
            CopperEntry entry;
            entry.reference = reference;
            entry.footprint = footprint;
            using T = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<T, board::SegmentItem>) {
                entry.kind = Kind::Track;
                entry.segment = &item;
                entry.net = netOf(item.net);
            } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                entry.kind = Kind::Arc;
                entry.arc = &item;
                entry.net = netOf(item.net);
            } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                entry.kind = Kind::Graphic;
                entry.shape = &item;
                entry.net = netOf(item.net);
            } else if constexpr (std::is_same_v<T, board::TextItem>) {
                entry.kind = Kind::Text;
            } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                entry.kind = Kind::Via;
                entry.via = &item;
                entry.net = netOf(item.net);
                if (item.layers) {
                    const auto start = data.stackIndex.find(item.layers->start);
                    const auto end = data.stackIndex.find(item.layers->end);
                    if (start != data.stackIndex.end() && end != data.stackIndex.end()) {
                        for (std::size_t i = std::min(start->second, end->second); i <= std::max(start->second, end->second); ++i) {
                            entry.layers[i] = true;
                        }
                    }
                } else {
                    for (std::size_t i = 0; i < data.stack.size(); ++i) {
                        entry.layers[i] = true;
                    }
                }
            } else if constexpr (std::is_same_v<T, board::PadItem>) {
                entry.kind = Kind::Pad;
                entry.pad = &item;
                entry.net = netOf(item.net);
                entry.layers = data.listed(item.layers);
            } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                if (ruleArea(item) && !data.everyItem) {
                    return;
                }
                entry.kind = Kind::Zone;
                entry.zone = &item;
                entry.net = netOf(item.effectiveNet());
                entry.layers = data.listed(item.layers);
                if (ruleArea(item)) {
                    entry.knownOnly = true;
                    entry.testedOn = entry.layers;
                    entry.layers.reset();
                }
            } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                entry.kind = Kind::TextBox;
            } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                entry.kind = Kind::Barcode;
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                entry.kind = item.type == board::DimensionType::Leader ? Kind::Leader : Kind::Dimension;
                entry.layer = &item.layer;
                entry.layers = data.single(item.layer);
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                entry.kind = Kind::Table;
                if (item.layer) {
                    entry.layer = &*item.layer;
                    entry.layers = data.single(*item.layer);
                }
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                    if (!item.drawn()) {
                        return;
                    }
                }
                entry.kind = Kind::Text;
                entry.layer = item.attributes.layer ? &*item.attributes.layer : &placement->layer();
                entry.layers = data.single(*entry.layer);
            }
            if constexpr (std::is_base_of_v<PlacedItem, T>) {
                entry.layer = &item.layer();
                entry.layers = data.single(item.layer());
            }
            // No other item is known but on a copper layer, and laying out text to
            // find its box is worth sparing.
            if (entry.layers.none() && !entry.shape && !drilled(entry.pad) && !knownOffCopper(data, entry)) {
                return;
            }
            if constexpr (requires { item.uuid(); }) {
                entry.uuid = &item.uuid();
            } else if constexpr (requires { item.uuid; }) {
                entry.uuid = &item.uuid;
            } else if constexpr (requires { item.attributes.uuid; }) {
                entry.uuid = &item.attributes.uuid;
            }
            if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                const auto box = detail::footprintTextBox(item.attributes, item.position, *placement, environment);
                // Hidden, it is no copper, but still what a rule on every item asks about.
                if (!box && !data.everyItem) {
                    return;
                }
                if (!box) {
                    entry.knownOnly = true;
                    entry.testedOn = entry.layers;
                    entry.layers.reset();
                }
                entry.box = box && *box ? (*box)->transformed(placement->transform().matrix()).boundingBox() : anywhere();
            } else {
                entry.box = boxOf(item, placement, environment);
            }
            addEntry(data, std::move(entry));
            if constexpr (std::is_same_v<T, board::TableItem>) {
                for (std::size_t cell = 0; cell < item.cells.size(); ++cell) {
                    CopperEntry ofCell;
                    ofCell.reference = {reference.item, reference.child, cell};
                    ofCell.footprint = footprint;
                    ofCell.kind = Kind::TableCell;
                    ofCell.knownOnly = true;
                    ofCell.layer = item.cells[cell].layer().empty() ? &*item.layer : &item.cells[cell].layer();
                    ofCell.uuid = &item.cells[cell].uuid();
                    ofCell.box = boxOf(item.cells[cell], placement, environment);
                    addEntry(data, std::move(ofCell));
                }
            }
        }

        /// Whether a `T`, a board item or a footprint's child, is a copper item.
        template <class T>
        inline constexpr bool isCopperItem =
            std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem> || std::is_same_v<T, board::ViaItem> || std::is_same_v<T, board::PadItem> ||
            std::is_same_v<T, board::ZoneItem> || std::is_same_v<T, board::ShapeItem> || std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem> ||
            std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty> || std::is_same_v<T, board::BarcodeItem> ||
            std::is_same_v<T, board::DimensionItem> || std::is_same_v<T, board::TableItem>;

        void addGroup(ClearanceData& data, const GroupItem& group) {
            for (const auto& member : group.members) {
                data.groupsOf.emplace(member, std::make_pair(group.name, group.uuid));
            }
        }

        /// Add a footprint's entry, returning its index.
        std::size_t addFootprint(ClearanceData& data, std::size_t index, const board::FootprintInstanceItem& item) {
            detail::FootprintEntry footprint;
            footprint.item = &item;
            footprint.index = index;
            const board::FootprintVariant* variant = nullptr;
            for (const auto& child : item.footprint.items) {
                if (const auto* property = qicad::getIf<board::FootprintProperty>(&child)) {
                    footprint.fields.emplace(conditionName(property->name), property->attributes.text.text);
                } else if (const auto* candidate = qicad::getIf<board::FootprintVariant>(&child)) {
                    if (data.environment.variant && candidate->name == *data.environment.variant) {
                        variant = candidate;
                    }
                }
            }
            if (variant) {
                for (const auto& field : variant->fields) {
                    footprint.fields.insert_or_assign(conditionName(field.name), field.value);
                }
            }
            data.footprints.push_back(std::move(footprint));
            return data.footprints.size() - 1;
        }

        /// Whether a constraint's bounds are kept apart, a later rule replacing only
        /// what it states, rather than being one value.
        bool hasBounds(customRules::ConstraintType type) {
            using customRules::ConstraintType;
            return type == ConstraintType::HoleToHole || type == ConstraintType::HoleSize || type == ConstraintType::HoleAspectRatio ||
                   type == ConstraintType::AnnularWidth || type == ConstraintType::ViaDiameter || type == ConstraintType::MicroviaStackDepth ||
                   type == ConstraintType::TrackWidth || type == ConstraintType::TrackSegmentLength || type == ConstraintType::TrackAngle ||
                   type == ConstraintType::TextHeight || type == ConstraintType::LineWidth || type == ConstraintType::ConnectionWidth ||
                   type == ConstraintType::SolderMaskExpansion || type == ConstraintType::Length || type == ConstraintType::Skew ||
                   type == ConstraintType::ViaCount || type == ConstraintType::DifferentialPairGap || type == ConstraintType::DifferentialPairUncoupled ||
                   type == ConstraintType::NetChainLength || type == ConstraintType::StubLength || type == ConstraintType::SolderPasteAbsoluteMargin ||
                   type == ConstraintType::SolderPasteRelativeMargin;
        }

        /// Whether a constraint's values are plain numbers rather than lengths.
        bool unitless(customRules::ConstraintType type) {
            using customRules::ConstraintType;
            return type == ConstraintType::HoleAspectRatio || type == ConstraintType::MicroviaStackDepth || type == ConstraintType::TrackAngle ||
                   type == ConstraintType::ViaCount || type == ConstraintType::SolderPasteRelativeMargin;
        }

        void addRules(ClearanceData& data, const CustomRules& rules) {
            for (const auto& item : rules.items()) {
                if (const auto* unexpanded = qicad::getIf<customRules::UnexpandedRuleItem>(&item)) {
                    data.warnings.push_back(
                        {ErrorCode::InvalidValue,
                         "a rule uses text variables that were not expanded, so is skipped: " + std::string(unexpanded->rule.text().substr(0, 60))});
                    continue;
                }
                const auto* rule = qicad::getIf<customRules::RuleItem>(&item);
                if (!rule) {
                    continue;
                }
                // The constraints applied: lengths by their `min` (`opt` for
                // spoke widths), zone connections, those with bounds, and those
                // that are found by the rule alone.
                using customRules::ConstraintType;
                std::vector<const customRules::Constraint*> applied;
                for (const auto& constraint : rule->constraints) {
                    if (hasBounds(constraint.type)) {
                        if (constraint.min || constraint.opt || constraint.max) {
                            applied.push_back(&constraint);
                        }
                        continue;
                    }
                    switch (constraint.type) {
                        case ConstraintType::Clearance:
                        case ConstraintType::PhysicalClearance:
                        case ConstraintType::HoleClearance:
                        case ConstraintType::PhysicalHoleClearance:
                        case ConstraintType::EdgeClearance:
                        case ConstraintType::CourtyardClearance:
                        case ConstraintType::SilkscreenClearance:
                        case ConstraintType::ThermalReliefGap:
                            if (constraint.min) {
                                applied.push_back(&constraint);
                            }
                            break;
                        case ConstraintType::ThermalSpokeWidth:
                            if (constraint.opt) {
                                applied.push_back(&constraint);
                            }
                            break;
                        case ConstraintType::ZoneConnection:
                            if (constraint.zoneConnection) {
                                applied.push_back(&constraint);
                            }
                            break;
                        case ConstraintType::MinResolvedSpokes:
                            if (constraint.resolvedSpokes) {
                                applied.push_back(&constraint);
                            }
                            break;
                        case ConstraintType::Disallow:
                        case ConstraintType::ViaDangling:
                        case ConstraintType::BridgedMask:
                        case ConstraintType::Assertion:
                            applied.push_back(&constraint);
                            break;
                        case ConstraintType::ReturnPath:
                            if (constraint.layer) {
                                applied.push_back(&constraint);
                            } else {
                                data.warnings.push_back({ErrorCode::InvalidValue, "rule \"" + rule->name + "\": its return_path names no layer, so it is skipped"});
                            }
                            break;
                        default:
                            break;
                    }
                }
                if (applied.empty()) {
                    continue;
                }
                const auto warn = [&](const std::string& detail) {
                    data.warnings.push_back({ErrorCode::InvalidValue, "rule \"" + rule->name + "\": " + detail});
                };
                auto condition = customRules::Condition::compile(rule->condition.value_or(""));
                if (!condition) {
                    warn("its condition is not valid, so it is skipped: " + condition.error().message);
                    continue;
                }
                for (const auto& function : condition->functions()) {
                    if (!supported(function)) {
                        warn(function + "() cannot be evaluated here, so is taken as false");
                    }
                }
                LayerSet layers;
                for (std::size_t i = 0; i < data.stack.size(); ++i) {
                    if (!rule->layer) {
                        layers[i] = true;
                    } else if (rule->layer->kind == customRules::LayerKind::Outer) {
                        layers[i] = data.outer(i);
                    } else if (rule->layer->kind == customRules::LayerKind::Inner) {
                        layers[i] = !data.outer(i);
                    } else {
                        layers[i] = rule->layer->name == data.stack[i];
                    }
                }
                for (const auto* constraint : applied) {
                    detail::ClearanceRule out{rule->name, *condition, layers, constraint->type, 0.0, constraint->zoneConnection, rule->severity, {}, {}, {}, false, {}, true};
                    out.restricted = rule->layer.has_value();
                    out.withinDifferentialPairs = constraint->withinDifferentialPairs;
                    if (rule->layer && rule->layer->kind == customRules::LayerKind::Named) {
                        out.namedLayer = rule->layer->name;
                    }
                    if (rule->layer) {
                        out.selectsSomething = layers.any() || std::ranges::find(data.board->layers(), out.namedLayer, &board::LayerDefinition::name) != data.board->layers().end();
                    }
                    // A value's meaning, if it is fixed: for `length` and `skew` a time, in picoseconds,
                    // or a length, but not both in one constraint.
                    const bool timed = constraint->type == ConstraintType::Length || constraint->type == ConstraintType::Skew ||
                                       constraint->type == ConstraintType::NetChainLength || constraint->type == ConstraintType::StubLength;
                    std::optional<bool> inTime;
                    bool mixed = false;
                    const auto fixed = [&](const std::string& text) -> std::optional<double> {
                        const auto value = customRules::checkValue(constraint->type, text);
                        const bool plain = unitless(constraint->type);
                        const auto dimension = plain ? customRules::Dimension::None : customRules::Dimension::Length;
                        if (constraint->type == ConstraintType::TrackAngle && value && value->value && value->dimension == customRules::Dimension::Angle) {
                            return value->value;
                        }
                        const bool time = timed && value && value->value && value->dimension == customRules::Dimension::Time;
                        if (!time && (!value || !value->value || value->dimension != dimension)) {
                            warn("its " + std::string(customRules::to_string(constraint->type)) + " is not a fixed " + (plain ? "number" : "length") +
                                 ", so it is skipped");
                            return std::nullopt;
                        }
                        mixed = mixed || (inTime && *inTime != time);
                        inTime = time;
                        return value->value;
                    };
                    if (constraint->type == ConstraintType::Disallow) {
                        out.disallow = constraint->disallow;
                    } else if (constraint->type == ConstraintType::Assertion) {
                        out.expression = constraint->expression.value_or("");
                        auto assertion = customRules::Condition::compile(out.expression);
                        if (!assertion) {
                            warn("its assertion is not valid, so it is skipped: " + assertion.error().message);
                            continue;
                        }
                        // What cannot be evaluated makes it neither pass nor fail, in what selects
                        // it as much as in what it asserts.
                        const auto unknownIn = [](const customRules::Condition& expression) {
                            return std::ranges::find_if(expression.functions(), [](const std::string& function) { return !supported(function); });
                        };
                        const auto unknown = unknownIn(*assertion);
                        const auto unknownSelecting = unknownIn(*condition);
                        if (unknown != assertion->functions().end() || unknownSelecting != condition->functions().end()) {
                            const std::string& function = unknown != assertion->functions().end() ? *unknown : *unknownSelecting;
                            warn("its assertion \"" + out.expression + "\" needs " + function + "(), which cannot be evaluated here, so it is not tested");
                            data.untestableAssertion = true;
                            continue;
                        }
                        out.assertion = std::move(*assertion);
                    } else if (constraint->type == ConstraintType::ViaDangling || constraint->type == ConstraintType::BridgedMask) {
                        // Found by the rule alone.
                    } else if (constraint->type == ConstraintType::ReturnPath) {
                        out.referenceLayer = *constraint->layer;
                        out.referenceNet = constraint->net;
                    } else if (constraint->type == ConstraintType::MinResolvedSpokes) {
                        // A count, its only bound a minimum.
                        out.minimum = static_cast<double>(*constraint->resolvedSpokes);
                    } else if (hasBounds(constraint->type)) {
                        if (constraint->min) {
                            out.minimum = fixed(*constraint->min);
                        }
                        if (constraint->opt) {
                            out.optimum = fixed(*constraint->opt);
                        }
                        if (constraint->max) {
                            out.maximum = fixed(*constraint->max);
                        }
                        if ((constraint->min && !out.minimum) || (constraint->opt && !out.optimum) || (constraint->max && !out.maximum)) {
                            continue;
                        }
                        if (mixed) {
                            warn("its " + std::string(customRules::to_string(constraint->type)) + " gives both lengths and times, which one test cannot mix, so it is skipped");
                            continue;
                        }
                        out.time = inTime.value_or(false);
                    } else if (constraint->type != ConstraintType::ZoneConnection) {
                        const auto value = fixed(constraint->type == ConstraintType::ThermalSpokeWidth ? *constraint->opt : *constraint->min);
                        if (!value) {
                            continue;
                        }
                        out.value = *value;
                        data.largestRule = std::max(data.largestRule, out.value);
                        if (constraint->type == ConstraintType::Clearance) {
                            data.largest = std::max(data.largest, out.value);
                        }
                        if (constraint->type == ConstraintType::HoleClearance || constraint->type == ConstraintType::PhysicalHoleClearance ||
                            constraint->type == ConstraintType::EdgeClearance || constraint->type == ConstraintType::PhysicalClearance ||
                            constraint->type == ConstraintType::CourtyardClearance || constraint->type == ConstraintType::SilkscreenClearance) {
                            out.minimum = out.value;
                        }
                    }
                    if (out.minimum || out.optimum || out.maximum) {
                        double& largest = data.largestBounds.try_emplace(constraint->type, -std::numeric_limits<double>::infinity()).first->second;
                        // A margin's one bound is its `opt`.
                        const double optimum = constraint->type == ConstraintType::SolderMaskExpansion ? out.optimum.value_or(largest) : largest;
                        largest = std::max({largest, out.minimum.value_or(largest), out.maximum.value_or(largest), optimum});
                    }
                    data.ruled.insert(out.type);
                    data.rules.push_back(std::move(out));
                }
            }
        }

        /// A pad's clearance on one padstack layer, if it sets one there.
        std::optional<double> padstackClearance(const board::PadItem& pad, const ClearanceData& data, std::size_t layer) {
            if (!pad.padstack) {
                return std::nullopt;
            }
            for (const auto& entry : pad.padstack->layers) {
                if (entry.clearance && (entry.name == data.stack[layer] || (entry.name == "Inner" && !data.outer(layer)))) {
                    return entry.clearance;
                }
            }
            return std::nullopt;
        }

        /// A pad's override on `layer`, if it has one.
        board::Clearance padOverride(const CopperEntry& entry, const ClearanceData& data, std::size_t layer) {
            if (entry.pad) {
                if (const auto value = padstackClearance(*entry.pad, data, layer)) {
                    return {*value, board::ClearanceSource::Pad, {}};
                }
            }
            return entry.padOverride;
        }

        /// Whether `x` and `y` are tied: of one net-tie footprint, each a pad
        /// in the same group or a copper shape.
        bool netTied(const ClearanceData& data, const CopperEntry& x, const CopperEntry& y) {
            if (x.footprint == none || x.footprint != y.footprint || (!x.pad && !x.shape) || (!y.pad && !y.shape)) {
                return false;
            }
            const auto groups = detail::netTieGroups(*data.footprints[x.footprint].item);
            return std::ranges::any_of(groups, [&](const std::vector<std::string>& group) {
                const auto in = [&](const CopperEntry& e) {
                    return !e.pad || std::ranges::find(group, e.pad->number) != group.end();
                };
                return in(x) && in(y);
            });
        }

        /// `clearance` raised to the board minimum.
        board::Clearance atLeastMinimum(board::Clearance clearance, const ClearanceData& data) {
            if (data.boardMinimum && (clearance.source == board::ClearanceSource::None || *data.boardMinimum > clearance.value)) {
                return {*data.boardMinimum, board::ClearanceSource::Board, {}};
            }
            return clearance;
        }

        /// The larger of `clearance` and `value` (taken from `source`, called `name`).
        void raise(board::Clearance& clearance, const std::optional<double>& value, board::ClearanceSource source, const std::string& name = {}) {
            if (value && (clearance.source == board::ClearanceSource::None || *value > clearance.value)) {
                clearance = {*value, source, name};
            }
        }

        std::optional<board::Clearance> between(const ClearanceData& data, std::size_t a, std::size_t b, std::size_t layer) {
            const CopperEntry& x = data.entries[a];
            const CopperEntry& y = data.entries[b];
            if (a == b || !x.layers[layer] || !y.layers[layer] || (!x.net.empty() && x.net == y.net)) {
                return std::nullopt;
            }
            if (netTied(data, x, y)) {
                return board::Clearance{0.0, board::ClearanceSource::NetTie, {}};
            }
            board::Clearance out = padOverride(x, data, layer);
            if (const auto other = padOverride(y, data, layer); other.source != board::ClearanceSource::None) {
                raise(out, other.value, other.source);
            }
            if (out.source != board::ClearanceSource::None) {
                return atLeastMinimum(std::move(out), data);
            }
            const std::string& name = data.stack[layer];
            for (const auto& rule : data.rules | std::views::reverse) {
                if (rule.type == customRules::ConstraintType::Clearance && rule.layers[layer] &&
                    (rule.condition.test(data.subjects[a], &data.subjects[b], name) || rule.condition.test(data.subjects[b], &data.subjects[a], name))) {
                    return board::Clearance{rule.value, board::ClearanceSource::Rule, rule.name, rule.severity};
                }
            }
            // Against an item with a net, a netless one brings no net class of its own.
            if (!x.net.empty() || y.net.empty()) {
                raise(out, x.netClassClearance, board::ClearanceSource::NetClass, x.netClassClearanceFrom);
            }
            if (!y.net.empty() || x.net.empty()) {
                raise(out, y.netClassClearance, board::ClearanceSource::NetClass, y.netClassClearanceFrom);
            }
            raise(out, x.zoneClearance, board::ClearanceSource::Zone);
            raise(out, y.zoneClearance, board::ClearanceSource::Zone);
            return atLeastMinimum(std::move(out), data);
        }

    }  // namespace

    ClearanceResolver::ClearanceResolver(const Board& board, const Environment& environment, const CustomRules* rules)
        : ClearanceResolver(board, environment, detail::fallbacksOf(environment.project), rules) {}

    ClearanceResolver::ClearanceResolver(const Board& board, const Environment& environment, const drc::Fallbacks& fallbacks, const CustomRules* rules)
        : _data(std::make_unique<ClearanceData>()) {
        ClearanceData& data = *_data;
        data.board = &board;
        data.environment = environment;
        data.fallbacks = fallbacks;
        for (const auto& layer : board.layers()) {
            if (layer.name.ends_with(".Cu") && data.stack.size() < maxCopperLayers) {
                data.stackIndex.emplace(layer.name, data.stack.size());
                data.stack.push_back(layer.name);
            }
        }
        if (fallbacks.zoneClearance) {
            data.zoneDefault = *fallbacks.zoneClearance;
        }
        if (const auto found = fallbacks.projectLimits.minLimits.find("min_clearance"); found != fallbacks.projectLimits.minLimits.end()) {
            data.boardMinimum = found->second;
        }
        for (const auto& net : board.nets()) {
            if (!net.name.empty()) {
                data.netCodes.emplace(net.name, data.netCodes.size() + 1);
            }
        }
        for (const auto& chain : detail::netChainsOf(board)) {
            for (const auto& member : chain.members) {
                data.chainOf.insert_or_assign(member, chain.name);
            }
        }
        if (rules) {
            for (const auto& item : rules->items()) {
                const auto* rule = qicad::getIf<customRules::RuleItem>(&item);
                data.physicalRules = data.physicalRules || (rule && std::ranges::any_of(rule->constraints, [](const customRules::Constraint& constraint) {
                                                               return constraint.type == customRules::ConstraintType::PhysicalHoleClearance ||
                                                                      constraint.type == customRules::ConstraintType::PhysicalClearance ||
                                                                      constraint.type == customRules::ConstraintType::SilkscreenClearance ||
                                                                      constraint.type == customRules::ConstraintType::BridgedMask;
                                                           }));
                data.silkRules = data.silkRules || (rule && std::ranges::any_of(rule->constraints, [](const customRules::Constraint& constraint) {
                                                        return constraint.type == customRules::ConstraintType::SilkscreenClearance;
                                                    }));
                data.everyItem = data.everyItem || (rule && std::ranges::any_of(rule->constraints, [](const customRules::Constraint& constraint) {
                                                        return constraint.type == customRules::ConstraintType::TextHeight ||
                                                               constraint.type == customRules::ConstraintType::LineWidth ||
                                                               constraint.type == customRules::ConstraintType::Disallow ||
                                                               constraint.type == customRules::ConstraintType::Assertion;
                                                    }));
            }
        }
        const auto& items = board.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const board::ItemReference reference{i, std::nullopt};
            qicad::visit(
                [&](const auto& item) {
                    using T = std::decay_t<decltype(item)>;
                    if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        const std::size_t footprint = addFootprint(data, i, item);
                        const auto& children = item.footprint.items;
                        for (std::size_t c = 0; c < children.size(); ++c) {
                            qicad::visit(
                                [&](const auto& child) {
                                    using C = std::decay_t<decltype(child)>;
                                    if constexpr (isCopperItem<C>) {
                                        addItem(data, board::ItemReference{i, c}, footprint, child);
                                    } else if constexpr (std::is_same_v<C, GroupItem>) {
                                        addGroup(data, child);
                                    }
                                },
                                children[c]);
                        }
                    } else if constexpr (isCopperItem<T>) {
                        addItem(data, reference, none, item);
                    } else if constexpr (std::is_same_v<T, GroupItem>) {
                        addGroup(data, item);
                    }
                },
                items[i]);
        }
        if (rules) {
            addRules(data, *rules);
        }
        data.footprintSubjects.reserve(data.footprints.size());
        for (std::size_t i = 0; i < data.footprints.size(); ++i) {
            data.footprintSubjects.emplace_back(data, i);
        }
        data.subjects.reserve(data.entries.size());
        std::vector<geo::Box2d> boxes;
        boxes.reserve(data.entries.size());
        for (std::size_t i = 0; i < data.entries.size(); ++i) {
            data.subjects.emplace_back(data, i);
            boxes.push_back(data.entries[i].box);
        }
        data.tree = geo::BoxTree<2, double>(boxes);
    }

    ClearanceResolver::ClearanceResolver(ClearanceResolver&&) noexcept = default;
    ClearanceResolver& ClearanceResolver::operator=(ClearanceResolver&&) noexcept = default;
    ClearanceResolver::~ClearanceResolver() = default;

    const std::vector<board::ItemReference>& ClearanceResolver::copperItems() const noexcept {
        return _data->references;
    }

    double ClearanceResolver::largestClearance() const noexcept {
        return _data->largest;
    }

    const std::vector<Error>& ClearanceResolver::warnings() const noexcept {
        return _data->warnings;
    }

    std::optional<board::Clearance> ClearanceResolver::clearance(const board::ItemReference& a, const board::ItemReference& b, const std::string& layer) const {
        const auto x = _data->entryOf.find(a);
        const auto y = _data->entryOf.find(b);
        const auto l = _data->stackIndex.find(layer);
        if (x == _data->entryOf.end() || y == _data->entryOf.end() || l == _data->stackIndex.end()) {
            return std::nullopt;
        }
        return between(*_data, x->second, y->second, l->second);
    }

    namespace {

        /// The last rule giving a `type` constraint whose layer selector
        /// takes `layer` and whose condition holds for `a` and `b` in either
        /// order.
        const detail::ClearanceRule* lastRule(const ClearanceData& data, customRules::ConstraintType type, const board::ItemReference& a,
                                              const board::ItemReference& b, const std::string& layer) {
            const auto x = data.entryOf.find(a);
            const auto y = data.entryOf.find(b);
            const auto l = data.stackIndex.find(layer);
            if (x == data.entryOf.end() || y == data.entryOf.end() || l == data.stackIndex.end()) {
                return nullptr;
            }
            const auto& first = data.subjects[x->second];
            const auto& second = data.subjects[y->second];
            for (const auto& rule : data.rules | std::views::reverse) {
                if (rule.type == type && rule.layers[l->second] && (rule.condition.test(first, &second, layer) || rule.condition.test(second, &first, layer))) {
                    return &rule;
                }
            }
            return nullptr;
        }

        /// Whether `rule`'s layer selector takes `layer`.  A test made without a layer,
        /// `layer` empty, has none to test it against, so any rule selecting a layer the
        /// board has is eligible.  Of the layers that are not copper, only one named takes
        /// any but a rule with no selector.
        bool takesLayer(const ClearanceData& data, const detail::ClearanceRule& rule, const std::string& layer) {
            if (layer.empty()) {
                return rule.selectsSomething;
            }
            if (const auto at = data.stackIndex.find(layer); at != data.stackIndex.end()) {
                return rule.layers[at->second];
            }
            return !rule.restricted || rule.namedLayer == layer;
        }

        /// The bounds of the rules giving a `type` constraint whose layer selector
        /// takes `layer` and for which `holds` says so.
        template <class Holds>
        board::RuleBounds boundsFrom(const ClearanceData& data, customRules::ConstraintType type, const std::string& layer, const Holds& holds) {
            board::RuleBounds out;
            for (const auto& rule : data.rules | std::views::reverse) {
                const bool takesMinimum = rule.minimum && !out.min;
                const bool takesOptimum = rule.optimum && !out.opt;
                const bool takesMaximum = rule.maximum && !out.max;
                if (rule.type != type || (!takesMinimum && !takesOptimum && !takesMaximum) || !takesLayer(data, rule, layer) || !holds(rule)) {
                    continue;
                }
                if (takesMinimum) {
                    out.min = board::RuleBound{*rule.minimum, rule.name, rule.severity};
                }
                if (takesOptimum) {
                    out.opt = board::RuleBound{*rule.optimum, rule.name, rule.severity};
                }
                if (takesMaximum) {
                    out.max = board::RuleBound{*rule.maximum, rule.name, rule.severity};
                }
            }
            return out;
        }

        /// The footprint at the top-level item `reference`, if that is one.
        const detail::FootprintEntry* footprintAt(const ClearanceData& data, const board::ItemReference& reference) {
            if (reference.child) {
                return nullptr;
            }
            const auto footprint = std::ranges::lower_bound(data.footprints, reference.item, {}, &detail::FootprintEntry::index);
            return footprint != data.footprints.end() && footprint->index == reference.item ? &*footprint : nullptr;
        }

        /// What rules know of an item: as one of those here, or as a footprint.
        const customRules::Subject* subjectOf(const ClearanceData& data, const board::ItemReference& reference) {
            if (const auto found = data.entryOf.find(reference); found != data.entryOf.end()) {
                return &data.subjects[found->second];
            }
            const detail::FootprintEntry* footprint = footprintAt(data, reference);
            return footprint ? &data.footprintSubjects[static_cast<std::size_t>(footprint - data.footprints.data())] : nullptr;
        }

        /// The layers an item alone is tested on: those of the stack it is on, else the one it
        /// names, else none, which is a test made without a layer.
        std::vector<std::string> layersTested(const ClearanceData& data, const board::ItemReference& reference) {
            std::vector<std::string> out;
            if (const auto found = data.entryOf.find(reference); found != data.entryOf.end()) {
                const CopperEntry& entry = data.entries[found->second];
                for (std::size_t i = 0; i < data.stack.size(); ++i) {
                    if (entry.layers[i] || entry.testedOn[i]) {
                        out.push_back(data.stack[i]);
                    }
                }
                if (out.empty()) {
                    out.push_back(entry.layer ? *entry.layer : std::string());
                }
            } else if (const detail::FootprintEntry* footprint = footprintAt(data, reference)) {
                out.push_back(footprint->item->layer());
            }
            return out;
        }

        /// The layer among `layers` on which `rule` selects `subject`, if any.
        const std::string* selectedOn(const ClearanceData& data, const detail::ClearanceRule& rule, const customRules::Subject& subject, const std::vector<std::string>& layers) {
            const auto selected = std::ranges::find_if(layers, [&](const std::string& layer) { return takesLayer(data, rule, layer) && rule.condition.test(subject, nullptr, layer); });
            return selected == layers.end() ? nullptr : &*selected;
        }

    }  // namespace

    board::RuleBounds ClearanceResolver::ruleBounds(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return {};
        }
        return boundsFrom(data, type, layer, [&](const detail::ClearanceRule& rule) { return rule.condition.test(*subject, nullptr, layer); });
    }

    board::RuleBounds ClearanceResolver::ruleBounds(customRules::ConstraintType type, const board::ItemReference& a, const board::ItemReference& b,
                                                    const std::string& layer) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* first = subjectOf(data, a);
        const customRules::Subject* second = subjectOf(data, b);
        if (!first || !second) {
            return {};
        }
        return boundsFrom(data, type, layer, [&](const detail::ClearanceRule& rule) {
            return rule.condition.test(*first, second, layer) || rule.condition.test(*second, first, layer);
        });
    }

    std::optional<double> ClearanceResolver::largestRuleValue(customRules::ConstraintType type) const {
        const auto found = _data->largestBounds.find(type);
        return found == _data->largestBounds.end() ? std::nullopt : std::optional(found->second);
    }

    bool ClearanceResolver::hasRule(customRules::ConstraintType type) const noexcept {
        return _data->ruled.contains(type);
    }

    std::optional<board::RuleMatch> ClearanceResolver::disallowing(customRules::ItemKind kind, const board::ItemReference& item) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return std::nullopt;
        }
        const std::vector<std::string> layers = layersTested(data, item);
        for (const auto& rule : data.rules | std::views::reverse) {
            if (rule.type == customRules::ConstraintType::Disallow && std::ranges::find(rule.disallow, kind) != rule.disallow.end() && selectedOn(data, rule, *subject, layers)) {
                return board::RuleMatch{rule.name, rule.severity};
            }
        }
        return std::nullopt;
    }

    std::optional<board::RuleMatch> ClearanceResolver::ruleSelecting(customRules::ConstraintType type, const board::ItemReference& item) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return std::nullopt;
        }
        const std::vector<std::string> layers = layersTested(data, item);
        for (const auto& rule : data.rules | std::views::reverse) {
            if (rule.type == type && selectedOn(data, rule, *subject, layers)) {
                return board::RuleMatch{rule.name, rule.severity};
            }
        }
        return std::nullopt;
    }

    std::optional<board::SelectedRule> ClearanceResolver::selectedRule(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return std::nullopt;
        }
        const std::vector<std::string> layers{layer};
        for (std::size_t k = data.rules.size(); k-- > 0;) {
            const auto& rule = data.rules[k];
            if (rule.type == type && selectedOn(data, rule, *subject, layers)) {
                return board::SelectedRule{k,         rule.name, rule.severity, rule.minimum, rule.optimum, rule.maximum, rule.time, rule.withinDifferentialPairs,
                                           rule.referenceLayer, rule.referenceNet};
            }
        }
        return std::nullopt;
    }

    std::optional<board::RuleMatch> ClearanceResolver::ruleSelecting(customRules::ConstraintType type, const board::ItemReference& item, const std::string& layer) const {
        const ClearanceData& data = *_data;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return std::nullopt;
        }
        const std::vector<std::string> layers{layer};
        for (const auto& rule : data.rules | std::views::reverse) {
            if (rule.type == type && selectedOn(data, rule, *subject, layers)) {
                return board::RuleMatch{rule.name, rule.severity};
            }
        }
        return std::nullopt;
    }

    std::vector<board::BrokenAssertion> ClearanceResolver::brokenAssertions(const board::ItemReference& item) const {
        const ClearanceData& data = *_data;
        std::vector<board::BrokenAssertion> out;
        const customRules::Subject* subject = subjectOf(data, item);
        if (!subject) {
            return out;
        }
        const std::vector<std::string> layers = layersTested(data, item);
        for (const auto& rule : data.rules) {
            if (rule.type != customRules::ConstraintType::Assertion) {
                continue;
            }
            if (std::ranges::any_of(layers, [&](const std::string& layer) { return takesLayer(data, rule, layer) && rule.condition.test(*subject, nullptr, layer) && !rule.assertion->test(*subject, nullptr, layer); })) {
                out.push_back({rule.expression, {rule.name, rule.severity}});
            }
        }
        return out;
    }

    bool ClearanceResolver::assertionsUntestable() const noexcept {
        return _data->untestableAssertion && !_data->ruled.contains(customRules::ConstraintType::Assertion);
    }

    std::vector<double> ClearanceResolver::ruleMinimums(customRules::ConstraintType type) const {
        std::vector<double> out;
        for (const auto& rule : _data->rules) {
            if (rule.type == type && rule.minimum && *rule.minimum > 0.0) {
                out.push_back(*rule.minimum);
            }
        }
        std::ranges::sort(out);
        out.erase(std::ranges::unique(out).begin(), out.end());
        return out;
    }

    bool ClearanceResolver::netTied(const board::ItemReference& a, const board::ItemReference& b) const {
        const auto x = _data->entryOf.find(a);
        const auto y = _data->entryOf.find(b);
        return x != _data->entryOf.end() && y != _data->entryOf.end() && qicad::netTied(*_data, _data->entries[x->second], _data->entries[y->second]);
    }

    std::optional<double> ClearanceResolver::ruleValue(customRules::ConstraintType type, const board::ItemReference& a, const board::ItemReference& b,
                                                       const std::string& layer) const {
        const auto* rule = lastRule(*_data, type, a, b, layer);
        return rule ? std::optional(rule->value) : std::nullopt;
    }

    std::optional<customRules::ZoneConnection> ClearanceResolver::ruleConnection(const board::ItemReference& a, const board::ItemReference& b,
                                                                                 const std::string& layer) const {
        const auto* rule = lastRule(*_data, customRules::ConstraintType::ZoneConnection, a, b, layer);
        return rule ? rule->connection : std::nullopt;
    }

    double ClearanceResolver::largestRuleValue() const noexcept {
        return _data->largestRule;
    }

    std::optional<board::Clearance> ClearanceResolver::ownClearance(const board::ItemReference& item, const std::string& layer) const {
        const auto x = _data->entryOf.find(item);
        const auto l = _data->stackIndex.find(layer);
        if (x == _data->entryOf.end() || l == _data->stackIndex.end() || !_data->entries[x->second].layers[l->second]) {
            return std::nullopt;
        }
        const CopperEntry& entry = _data->entries[x->second];
        board::Clearance out;
        raise(out, entry.netClassClearance, board::ClearanceSource::NetClass, entry.netClassClearanceFrom);
        raise(out, entry.zoneClearance, board::ClearanceSource::Zone);
        return atLeastMinimum(std::move(out), *_data);
    }

    std::vector<board::ZoneClearance> ClearanceResolver::zoneClearances(const board::ItemReference& zone) const {
        const ClearanceData& data = *_data;
        std::vector<board::ZoneClearance> out;
        const auto found = data.entryOf.find(zone);
        if (found == data.entryOf.end() || data.entries[found->second].kind != Kind::Zone || data.entries[found->second].knownOnly) {
            return out;
        }
        const std::size_t z = found->second;
        const geo::Box2d& box = data.entries[z].box;
        const Vector2d margin{data.largest, data.largest};
        auto near = data.tree.overlapping(geo::Box2d{box.min() - margin, box.max() + margin});
        std::ranges::sort(near);
        for (std::size_t layer = 0; layer < data.stack.size(); ++layer) {
            if (!data.entries[z].layers[layer]) {
                continue;
            }
            for (const std::size_t other : near) {
                if (auto clearance = between(data, z, other, layer)) {
                    out.push_back({data.entries[other].reference, data.stack[layer], std::move(*clearance)});
                }
            }
        }
        return out;
    }

    std::vector<std::pair<board::ItemReference, std::vector<board::ZoneClearance>>> ClearanceResolver::zoneClearances() const {
        std::vector<std::pair<board::ItemReference, std::vector<board::ZoneClearance>>> out;
        for (const auto& entry : _data->entries) {
            if (entry.kind == Kind::Zone && !entry.knownOnly) {
                out.emplace_back(entry.reference, zoneClearances(entry.reference));
            }
        }
        return out;
    }

}  // namespace qicad
