/// @file
/// Schematic::netlist, netlistFiles and exportNetlist: a schematic hierarchy's
/// components and the nets joining their pins, selected and gathered as
/// `docs/Netlist Export.md` describes, and the version-E tree made of them.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Files.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/Spice.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad::netlist {

    namespace {

        /// A netlist format, its name and its files' extension.
        struct FormatInfo {
            Format format;
            std::string_view name;
            std::string_view extension;
        };

        constexpr FormatInfo formats[] = {
            {Format::KiCad, "kicad", ".net"},    {Format::Xml, "xml", ".xml"},       {Format::OrcadPcb2, "orcadpcb2", ".net"},
            {Format::Cadstar, "cadstar", ".frp"}, {Format::Pads, "pads", ".asc"},     {Format::Allegro, "allegro", ".txt"},
            {Format::Spice, "spice", ".cir"},     {Format::SpiceModel, "spicemodel", ".cir"},
        };

    }  // namespace

    std::string_view to_string(Format format) noexcept {
        for (const auto& info : formats) {
            if (info.format == format) {
                return info.name;
            }
        }
        return {};
    }

    std::optional<Format> formatNamed(std::string_view name) noexcept {
        for (const auto& info : formats) {
            if (info.name == name) {
                return info.format;
            }
        }
        return std::nullopt;
    }

    std::string_view extension(Format format) noexcept {
        for (const auto& info : formats) {
            if (info.format == format) {
                return info.extension;
            }
        }
        return {};
    }

    std::filesystem::path defaultOutputPath(const std::filesystem::path& schematicPath, Format format) {
        std::filesystem::path out = schematicPath;
        out.replace_extension(std::string(extension(format)));
        return out;
    }

    std::optional<std::string> jobVariant(const StringList& variantNames, std::optional<std::string> current) {
        if (variantNames.empty() || variantNames.front() == "all") {
            return current;
        }
        return variantNames.front();
    }

}  // namespace qicad::netlist

namespace qicad::detail {

    namespace {

        constexpr const char* mandatoryNames[] = {"Reference", "Value", "Footprint", "Datasheet", "Description"};

        /// Whether `name` is a mandatory field of a placed symbol (exactly).
        bool mandatory(std::string_view name) {
            return std::ranges::any_of(mandatoryNames, [&](const char* m) { return name == m; });
        }

        /// The library names a definition consumes into its own attributes
        /// rather than keeping as fields.
        bool reserved(std::string_view name) { return name == "ki_keywords" || name == "ki_fp_filters" || name == "ki_description" || name == "ki_locked"; }

        /// The instance `symbol` records for the use of its sheet at `path`, in any project.
        const schematic::SymbolSheetInstance* instanceAt(const schematic::SymbolInstanceItem& symbol, std::string_view path) {
            for (const auto& project : symbol.instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == path) {
                        return &instance;
                    }
                }
            }
            return nullptr;
        }

        /// The records of `variant` among `variants`, in order.
        std::vector<const schematic::Variant*> recordsOf(const std::vector<schematic::Variant>& variants, const std::optional<std::string>& variant) {
            std::vector<const schematic::Variant*> out;
            if (variant) {
                for (const auto& record : variants) {
                    if (record.name == *variant) {
                        out.push_back(&record);
                    }
                }
            }
            return out;
        }

        /// The records of `variant` a symbol has for the use of its sheet at `path`.
        std::vector<const schematic::Variant*> symbolRecords(const schematic::SymbolInstanceItem& symbol, std::string_view path,
                                                             const std::optional<std::string>& variant) {
            const auto* instance = instanceAt(symbol, path);
            return instance ? recordsOf(instance->variants, variant) : std::vector<const schematic::Variant*>{};
        }

        /// The records of `variant` the sheet symbol placing `pages[page]` has for that use.
        std::vector<const schematic::Variant*> sheetRecords(const std::vector<SchematicPage>& pages, std::size_t page, const std::optional<std::string>& variant) {
            const SchematicPage& here = pages[page];
            if (!here.placing || !here.parent) {
                return {};
            }
            for (const auto& project : here.placing->instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == pages[*here.parent].sheet.path) {
                        return recordsOf(instance.variants, variant);
                    }
                }
            }
            return {};
        }

        /// A symbol's own flags for the use of its sheet at `path`, under `variant`.
        AssemblyFlags ownFlags(const schematic::SymbolInstanceItem& symbol, std::string_view path, const std::optional<std::string>& variant) {
            AssemblyFlags out{symbol.doNotPopulate, !symbol.inBom, !symbol.onBoard, symbol.excludeFromSimulation, !symbol.inPositionFiles};
            for (const auto* record : symbolRecords(symbol, path, variant)) {
                out.dnp = record->dnp.value_or(out.dnp);
                out.excludeFromBom = record->inBom ? !*record->inBom : out.excludeFromBom;
                out.excludeFromBoard = record->onBoard ? !*record->onBoard : out.excludeFromBoard;
                out.excludeFromSim = record->excludeFromSimulation.value_or(out.excludeFromSim);
                out.excludeFromPositionFiles = record->inPositionFiles ? !*record->inPositionFiles : out.excludeFromPositionFiles;
            }
            return out;
        }

        /// `own` with the status what is around it gives it (not the position-file flag, which that has not).
        AssemblyFlags withSheets(AssemblyFlags own, const SheetStatus& sheets) {
            own.dnp = own.dnp || sheets.dnp;
            own.excludeFromBom = own.excludeFromBom || sheets.excludeFromBom;
            own.excludeFromBoard = own.excludeFromBoard || sheets.excludeFromBoard;
            own.excludeFromSim = own.excludeFromSim || sheets.excludeFromSim;
            return own;
        }

        /// The last of a definition's pin maps named `name`.
        const schematic::SymbolPinMap* namedMap(const Symbol& definition, const std::string& name) {
            const schematic::SymbolPinMap* out = nullptr;
            if (definition.pinMaps()) {
                for (const auto& map : definition.pinMaps()->maps) {
                    if (map.name == name) {
                        out = &map;
                    }
                }
            }
            return out;
        }

        /// The current local date and time, ISO-8601.
        std::string now() {
            const std::time_t t = std::time(nullptr);
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &t);
#else
            localtime_r(&t, &local);
#endif
            char buffer[64];
            return std::string(buffer, std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S", &local));
        }

        /// A unit's display name: its body's `unit_name`, else its letter
        /// (`A`, `B`, ... `Z`, `AA`, ...).
        std::string unitName(const Symbol& definition, std::int64_t unit) {
            for (const auto& item : definition.items()) {
                if (const auto* body = std::get_if<schematic::SymbolBody>(&item); body && body->unitName) {
                    if (const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body); unitAndStyle && unitAndStyle->first == unit) {
                        return *body->unitName;
                    }
                }
            }
            std::string letters;
            for (std::int64_t n = std::max<std::int64_t>(unit, 1); n > 0; n = (n - 1) / 26) {
                letters.insert(letters.begin(), static_cast<char>('A' + (n - 1) % 26));
            }
            return letters;
        }

        /// A stacked pin number's contacts, or the number itself.
        std::vector<std::string> contactsOf(const std::string& number, std::int64_t version) {
            return pinContacts(number, version).value_or(std::vector<std::string>{number});
        }

        /// `#RRGGBBAA` for a file colour (red, green and blue 0 to 255, alpha 0 to 1).
        std::string hexColour(const Color4f& colour) {
            const auto byte = [](double value) { return static_cast<int>(std::clamp(std::round(value), 0.0, 255.0)); };
            const int bytes[] = {byte(colour[0]), byte(colour[1]), byte(colour[2]), byte(static_cast<double>(colour[3]) * 255.0)};
            static constexpr char digits[] = "0123456789ABCDEF";
            std::string out = "#";
            for (const int b : bytes) {
                out += digits[b >> 4];
                out += digits[b & 15];
            }
            return out;
        }

    }  // namespace

    // --- shared helpers ----------------------------------------------------------

    std::string asciiLowered(std::string_view text) {
        std::string out(text);
        for (char& c : out) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return out;
    }

    int naturalCompare(std::string_view a, std::string_view b, bool foldCase) {
        const auto digit = [](char c) { return c >= '0' && c <= '9'; };
        const auto fold = [&](char c) { return foldCase && c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < a.size() && j < b.size()) {
            if (digit(a[i]) && digit(b[j])) {
                const std::size_t si = i;
                const std::size_t sj = j;
                while (i < a.size() && digit(a[i])) {
                    ++i;
                }
                while (j < b.size() && digit(b[j])) {
                    ++j;
                }
                std::string_view x = a.substr(si, i - si);
                std::string_view y = b.substr(sj, j - sj);
                x.remove_prefix(std::min(x.find_first_not_of('0'), x.size()));
                y.remove_prefix(std::min(y.find_first_not_of('0'), y.size()));
                if (x.size() != y.size()) {
                    return x.size() < y.size() ? -1 : 1;
                }
                if (const int c = x.compare(y); c != 0) {
                    return c < 0 ? -1 : 1;
                }
                continue;
            }
            const auto x = static_cast<unsigned char>(fold(a[i]));
            const auto y = static_cast<unsigned char>(fold(b[j]));
            if (x != y) {
                return x < y ? -1 : 1;
            }
            ++i;
            ++j;
        }
        if (i == a.size() && j == b.size()) {
            return 0;
        }
        return i == a.size() ? -1 : 1;
    }

    std::string_view pinTypeName(schematic::PinElectricalType type) noexcept {
        using T = schematic::PinElectricalType;
        switch (type) {
            case T::Input: return "input";
            case T::Output: return "output";
            case T::Bidirectional: return "bidirectional";
            case T::TriState: return "tri_state";
            case T::Passive: return "passive";
            case T::Unspecified: return "unspecified";
            case T::PowerIn: return "power_in";
            case T::PowerOut: return "power_out";
            case T::OpenCollector: return "open_collector";
            case T::OpenEmitter: return "open_emitter";
            case T::Free: return "free";
            case T::NoConnect: return "no_connect";
        }
        return "unspecified";
    }

    std::int64_t unitCount(const Symbol& definition) {
        std::int64_t out = 1;
        for (const auto& item : definition.items()) {
            if (const auto* body = std::get_if<schematic::SymbolBody>(&item)) {
                if (const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body)) {
                    out = std::max(out, unitAndStyle->first);
                }
            }
        }
        return out;
    }

    std::vector<const schematic::LibraryPin*> definitionPins(const Symbol& definition, std::optional<std::int64_t> unit) {
        std::vector<const schematic::LibraryPin*> out;
        for (const auto& item : definition.items()) {
            const auto* body = std::get_if<schematic::SymbolBody>(&item);
            if (!body) {
                continue;
            }
            const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body);
            if (!unitAndStyle || (unit && unitAndStyle->first != 0 && unitAndStyle->first != *unit)) {
                continue;
            }
            for (const auto& child : body->items) {
                if (const auto* pin = std::get_if<schematic::LibraryPin>(&child)) {
                    out.push_back(pin);
                }
            }
        }
        return out;
    }

    std::string shownPinText(const std::optional<schematic::PinText>& text, std::int64_t version) {
        if (!text || (version < 20250318 && text->text.text == "~")) {
            return {};
        }
        return text->text.text;
    }

    std::optional<std::string> definitionField(const Symbol& definition, std::string_view name) {
        const bool isMandatory = std::ranges::any_of(mandatoryNames, [&](const char* m) { return asciiLowered(name) == asciiLowered(m); });
        std::optional<std::string> out;
        for (const auto& item : definition.items()) {
            const auto* property = std::get_if<schematic::Property>(&item);
            if (!property) {
                continue;
            }
            if (isMandatory) {
                // The last of a mandatory name, in any case, wins; a legacy
                // `ki_description` sets the description's text in its place.
                if (asciiLowered(property->name) == asciiLowered(name) || (asciiLowered(name) == "description" && property->name == "ki_description")) {
                    out = property->text.text;
                }
            } else if (property->name == name) {
                return property->text.text;
            }
        }
        return out;
    }

    StringList footprintFilters(const Symbol& definition) {
        StringList out;
        const auto text = definitionField(definition, "ki_fp_filters");
        if (!text) {
            return out;
        }
        std::string current;
        for (const char c : *text + " ") {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                if (!current.empty()) {
                    out.push_back(decodedBraceEscapes(current));
                    current.clear();
                }
            } else {
                current += c;
            }
        }
        return out;
    }

    // --- the design -----------------------------------------------------------------

    std::string NetlistDesign::uuidPrefix(std::size_t page) const {
        std::vector<std::string> parts;
        const std::string& path = pathOf(page);
        std::size_t start = 0;
        while (start <= path.size()) {
            const std::size_t end = path.find('/', start);
            const std::string part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!part.empty()) {
                parts.push_back(part);
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
        // The top-level sheet's own UUID is left out.
        if (!parts.empty() && pages[pageAncestry(pages, page).front()].sheet.sheetId) {
            parts.erase(parts.begin());
        }
        std::string out = "/";
        for (const auto& part : parts) {
            out += part + "/";
        }
        return out;
    }

    const Environment& NetlistDesign::symbolScope(std::size_t placement, const std::optional<std::string>& variantName) const {
        const std::pair<std::size_t, std::string> key{placement, variantName ? "=" + *variantName : std::string()};
        if (const auto found = _symbolScopes.find(key); found != _symbolScopes.end()) {
            return found->second;
        }
        const NetlistPlacement& p = placements[placement];
        Environment environment = base;
        environment.variant = variantName;
        const Environment sheet = inSheetScope(environment, pages, p.page);
        const SheetStatus status = flagsAround(p, variantName);
        return _symbolScopes.emplace(key, inSymbolScope(sheet, documentOf(p.page), *p.symbol, pathOf(p.page), status)).first->second;
    }

    const Environment& NetlistDesign::sheetScope(std::size_t page) const {
        if (const auto found = _sheetScopes.find(page); found != _sheetScopes.end()) {
            return found->second;
        }
        return _sheetScopes.emplace(page, inSheetScope(active, pages, page)).first->second;
    }

    std::optional<std::string> NetlistDesign::storedField(std::size_t placement, std::string_view name, const std::optional<std::string>& variantName) const {
        const NetlistPlacement& p = placements[placement];
        std::optional<std::string> out;
        for (const auto* record : symbolRecords(*p.symbol, pathOf(p.page), variantName)) {
            for (const auto& field : record->fields) {
                if (field.name == name) {
                    out = field.value;
                }
            }
        }
        if (out) {
            return out;
        }
        for (const auto& property : p.symbol->properties) {
            if (property.name == name) {
                return property.text.text;
            }
        }
        return std::nullopt;
    }

    std::string NetlistDesign::shownField(std::size_t placement, std::string_view name, const std::optional<std::string>& variantName) const {
        const auto stored = storedField(placement, name, variantName);
        return stored ? symbolScope(placement, variantName).shownText(*stored) : std::string();
    }

    std::string NetlistDesign::referenceFootprint(const std::string& key, const std::optional<std::string>& variantName) const {
        const std::pair<std::string, std::string> cacheKey{key, variantName ? "=" + *variantName : std::string()};
        if (const auto found = _referenceFootprints.find(cacheKey); found != _referenceFootprints.end()) {
            return found->second;
        }
        std::vector<std::size_t> units;
        for (std::size_t i = 0; i < placements.size(); ++i) {
            if (placements[i].key == key) {
                units.push_back(i);
            }
        }
        std::ranges::stable_sort(units, {}, [&](std::size_t i) { return std::tie(placements[i].unit, placements[i].uuid); });
        std::string out;
        for (const std::size_t i : units) {
            if (out = shownField(i, "Footprint", variantName); !out.empty()) {
                break;
            }
        }
        return _referenceFootprints.emplace(cacheKey, out).first->second;
    }

    const std::optional<std::set<std::string>>& NetlistDesign::footprintPads(const std::string& id) const {
        if (const auto found = _footprintPads.find(id); found != _footprintPads.end()) {
            return found->second;
        }
        std::optional<std::set<std::string>> pads;
        if (base.footprintLibraries) {
            if (const auto lookup = base.footprintLibraries->find(id)) {
                std::set<std::string> numbers;
                for (auto pad = (*lookup)->pads(); pad != FootprintPadIterator(); ++pad) {
                    if (!pad->number.empty()) {
                        numbers.insert(pad->number);
                    }
                }
                if (!numbers.empty()) {
                    pads = std::move(numbers);
                }
            }
        }
        return _footprintPads.emplace(id, std::move(pads)).first->second;
    }

    std::vector<std::string> NetlistDesign::pads(std::size_t placement, std::size_t sub, const std::optional<std::string>& variantName) const {
        const NetlistPlacement& p = placements[placement];
        const ResolvedPin& pin = p.resolved->pins[sub];
        const std::int64_t version = documentOf(p.page).version();
        const Symbol* definition = p.resolved->definition;

        // The override in effect: the variant's, else the base's; a delegating
        // one on a later unit takes unit 1's of the same reference, the first
        // in page order.
        const auto ownOverride = [&](const NetlistPlacement& of) {
            schematic::PinMapOverride out = of.symbol->pinMapOverride.value_or(schematic::PinMapOverride{});
            for (const auto* record : symbolRecords(*of.symbol, pathOf(of.page), variantName)) {
                if (record->pinMapOverride) {
                    out = *record->pinMapOverride;
                }
            }
            return out;
        };
        schematic::PinMapOverride mapping = ownOverride(p);
        if (mapping.mode == schematic::PinMapMode::Delegate) {
            mapping = {};
            if (p.unit != 1) {
                for (const auto& other : placements) {
                    if (other.unit == 1 && other.key == p.key) {
                        const schematic::PinMapOverride first = ownOverride(other);
                        if (first.mode != schematic::PinMapMode::Delegate) {
                            mapping = first;
                        }
                        break;
                    }
                }
            }
        }

        const std::string footprint = referenceFootprint(p.key, variantName);
        const std::set<std::string>* available = nullptr;
        if (!footprint.empty()) {
            if (const auto& found = footprintPads(footprint)) {
                available = &*found;
            }
        }
        std::optional<std::string> mapped;
        if (mapping.mode != schematic::PinMapMode::Identity) {
            for (const auto& edit : mapping.edits) {
                if (edit.pin == pin.number) {
                    mapped = edit.pad;
                    break;
                }
            }
            if (!mapped && definition) {
                const schematic::SymbolPinMap* map = mapping.mode == schematic::PinMapMode::NamedMap ? namedMap(*definition, mapping.map) : nullptr;
                if (!map && definition->associatedFootprints()) {
                    for (const auto& association : definition->associatedFootprints()->footprints) {
                        if (association.footprint == footprint) {
                            map = association.map ? namedMap(*definition, *association.map) : nullptr;
                            break;
                        }
                    }
                }
                if (map) {
                    for (const auto& entry : map->entries) {
                        if (entry.pin == pin.number) {
                            mapped = entry.pad;
                            break;
                        }
                    }
                }
            }
        }
        if (mapped) {
            return contactsOf(*mapped, version);
        }
        // Identity: with pads to check against, the number itself or any of
        // its expansion must be a pad, and then all of its expansion is taken.
        std::vector<std::string> contacts = contactsOf(pin.number, version);
        if (available && !available->contains(pin.number) && std::ranges::none_of(contacts, [&](const std::string& c) { return available->contains(c); })) {
            return {};
        }
        return contacts;
    }

    SheetStatus NetlistDesign::sheetFlags(std::size_t page, const std::optional<std::string>& variantName) const {
        SheetStatus out = sheetStatus(pages, page, variantName);
        for (std::optional<std::size_t> at = page; at; at = pages[*at].parent) {
            for (const auto* area : sheetAreas[*at]) {
                out.add(areaFlags(*area, pathOf(*pages[*at].parent), base, variantName));
            }
        }
        return out;
    }

    SheetStatus NetlistDesign::flagsAround(const NetlistPlacement& placement, const std::optional<std::string>& variantName) const {
        SheetStatus out = sheetFlags(placement.page, variantName);
        for (const auto* area : placement.areas) {
            out.add(areaFlags(*area, pathOf(placement.page), base, variantName));
        }
        return out;
    }

    AssemblyFlags NetlistDesign::effectiveFlags(const NetlistPlacement& placement, const std::optional<std::string>& variantName) const {
        return withSheets(ownFlags(*placement.symbol, pathOf(placement.page), variantName), flagsAround(placement, variantName));
    }

    const PageMarks& NetlistDesign::marks(std::size_t page, std::vector<Error>& problems) const {
        const auto [found, fresh] = _marks.try_emplace(page);
        if (fresh) {
            const OwnFlagsScope measuring;
            ImageSet images;
            if (auto drawn = drawSchematicItems(pages, page, active, images, &found->second, &graph.connectivity); !drawn) {
                problems.push_back(
                    {drawn.error().code, "the page " + humanPaths[page] + " cannot be drawn to find what its rule areas touch, so " +
                                             "only anchors and sheet boxes were used: " + drawn.error().message});
            }
        }
        return found->second;
    }

    Result<std::unique_ptr<NetlistDesign>> netlistDesign(const Schematic& root, const Environment& environment, const netlist::Options& options) {
        auto design = std::make_unique<NetlistDesign>();
        design->root = &root;

        // The job's text variables, over the project's.
        if (!options.textVariables.empty()) {
            auto project = environment.project ? std::make_shared<Project>(*environment.project) : std::make_shared<Project>();
            StringMap variables = project->textVariables().value_or(StringMap{});
            for (const auto& [name, value] : options.textVariables) {
                variables[name] = value;
            }
            if (auto changed = project->transaction("Set text variables", [&](Mutable<Project>& m) { m.setTextVariables(variables); }); !changed) {
                return std::unexpected(changed.error());
            }
            design->project = std::move(project);
        }
        Environment shown = environment;
        shown.schematic = &root;
        if (design->project) {
            shown.project = design->project.get();
        }
        design->variant = options.variant ? options.variant : environment.variant;
        shown.variant = design->variant;

        // The hierarchy, every sheet of which must be read.
        std::optional<Error> failure;
        design->pages = byPageNumber(schematicPages(
            root, shown,
            [&](const std::string& parentPath, const Error& error) {
                if (!failure) {
                    failure = Error{error.code, unreadSheetName(parentPath) + " cannot be read: " + error.message};
                }
            },
            &design->warnings));
        if (failure) {
            return std::unexpected(*failure);
        }

        // Connectivity, derived afresh under the active variant.
        auto graph = schematicGraph(design->pages, shown);
        if (!graph) {
            return std::unexpected(graph.error());
        }
        design->graph = std::move(*graph);
        shown.connectivity = &design->graph.connectivity;
        design->active = shown;
        design->base = shown;
        design->base.variant = std::nullopt;

        // Human paths: each sheet's name shown where it is placed, after the
        // top-level sheet's if it is one of several, shown by the project alone.
        StringList shownNames;
        for (const SchematicPage& page : design->pages) {
            const std::string name = page.sheet.name.value_or("");
            if (page.parent) {
                shownNames.push_back(design->sheetScope(*page.parent).shownText(name) + "/");
            } else {
                shownNames.push_back(page.sheet.name ? projectShownText(name, design->active) + "/" : std::string());
            }
        }
        for (std::size_t page = 0; page < design->pages.size(); ++page) {
            std::string path = "/";
            for (const std::size_t at : pageAncestry(design->pages, page)) {
                path += shownNames[at];
            }
            design->humanPaths.push_back(std::move(path));
        }

        // The variants the project declares; a repeated name's last description wins.
        if (const Project* project = shown.project; project && project->schematicSettings() && project->schematicSettings()->variants) {
            for (const auto& declared : *project->schematicSettings()->variants) {
                design->variants[declared.name] = declared.description.value_or("");
            }
        }

        // The placed symbols with definitions, page by page.
        for (std::size_t page = 0; page < design->pages.size(); ++page) {
            const Schematic& document = design->documentOf(page);
            const std::string& path = design->pathOf(page);
            for (const auto& [item, resolved] : design->graph.pages[page].symbols) {
                const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(document.items()[item]);
                NetlistPlacement p;
                p.page = page;
                p.item = item;
                p.symbol = &symbol;
                p.resolved = &resolved;
                p.reference = design->pages[page].packageReferenceOf(symbol, recordedReference(symbol, path));
                p.key = asciiLowered(p.reference);
                p.unit = resolved.unit;
                p.uuid = symbol.uuid() ? symbol.uuid()->str() : std::string();
                p.isVirtual = p.reference.starts_with('#');
                p.units = resolved.definition ? unitCount(*resolved.definition) : 1;
                p.baseOwn = ownFlags(symbol, path, std::nullopt);
                p.activeOwn = ownFlags(symbol, path, design->variant);
                design->placementAt[{page, item}] = design->placements.size();
                design->placements.push_back(std::move(p));
                if (const auto* instance = instanceAt(symbol, path)) {
                    for (const auto& record : instance->variants) {
                        design->variants.try_emplace(record.name);
                    }
                }
            }
            const SchematicPage& here = design->pages[page];
            if (here.placing && here.parent) {
                for (const auto& project : here.placing->instances) {
                    for (const auto& instance : project.paths) {
                        if (instance.path == design->pathOf(*here.parent)) {
                            for (const auto& record : instance.variants) {
                                design->variants.try_emplace(record.name);
                            }
                        }
                    }
                }
            }
        }

        // What the rule areas touch, which takes their pages drawn, and so the flags in effect.
        design->sheetAreas.assign(design->pages.size(), {});
        for (std::size_t page = 0; page < design->pages.size(); ++page) {
            bool some = false;
            for (const auto& item : design->documentOf(page).items()) {
                const auto* area = qicad::getIf<schematic::RuleAreaItem>(&item);
                if (!area || !givesFlags(*area)) {
                    continue;
                }
                for (const auto& project : area->instances) {
                    for (const auto& use : project.paths) {
                        if (use.path == design->pathOf(page)) {
                            for (const auto& record : use.variants) {
                                design->variants.try_emplace(record.name);
                            }
                        }
                    }
                }
                some = true;
            }
            if (!some) {
                continue;
            }
            const RuleAreaReach reach = ruleAreaReach(design->documentOf(page), design->marks(page, design->warnings));
            for (auto& p : design->placements) {
                if (const auto found = reach.symbols.find(p.symbol); p.page == page && found != reach.symbols.end()) {
                    p.areas = found->second;
                }
            }
            for (std::size_t child = 0; child < design->pages.size(); ++child) {
                if (const auto found = reach.sheets.find(design->pages[child].placing); design->pages[child].parent == page && found != reach.sheets.end()) {
                    design->sheetAreas[child] = found->second;
                }
            }
        }
        for (auto& p : design->placements) {
            p.base = design->effectiveFlags(p, std::nullopt);
            p.active = design->effectiveFlags(p, design->variant);
        }

        // The named scalar nets, their pins and their no-connect flags.
        const auto& connectivity = design->graph.connectivity;
        std::vector<std::optional<std::size_t>> slot(connectivity.nets.size());
        for (std::size_t net = 0; net < connectivity.nets.size(); ++net) {
            if (!connectivity.nets[net].bus && !connectivity.nets[net].name.empty()) {
                slot[net] = design->nets.size();
                design->nets.push_back({net, {}, false});
            }
        }
        for (std::size_t page = 0; page < design->pages.size(); ++page) {
            const GraphPage& graphPage = design->graph.pages[page];
            std::map<std::size_t, ConnectionPoint> at;
            for (const auto& port : graphPage.ports) {
                at.emplace(port.node, port.at);
            }
            for (std::size_t n = 0; n < graphPage.nodes.size(); ++n) {
                const GraphNode& node = graphPage.nodes[n];
                if (node.kind != NodeKind::Pin) {
                    continue;
                }
                const auto placement = design->placementAt.find({page, node.item});
                const auto netSlot = slot[design->graph.netOfIsland[design->graph.islandOf(page, n)]];
                if (placement == design->placementAt.end() || !netSlot) {
                    continue;
                }
                design->nets[*netSlot].pins.push_back({placement->second, node.sub, at.contains(n) ? at.at(n) : ConnectionPoint{}});
            }
            // A flag marks what connects where it stands: ports that join, and lines passing through.
            for (const auto& item : design->documentOf(page).items()) {
                const auto* flag = qicad::getIf<schematic::NoConnectItem>(&item);
                if (!flag) {
                    continue;
                }
                const ConnectionPoint point = connectionPoint(flag->position().position);
                std::set<std::size_t> islands;
                for (const auto& port : graphPage.ports) {
                    if (port.at == point && port.contact != Contact::Inert) {
                        islands.insert(design->graph.islandOf(page, port.node));
                    }
                }
                for (const auto& segment : graphPage.segments) {
                    if (onSegment(point, segment.a, segment.b)) {
                        islands.insert(design->graph.islandOf(page, segment.node));
                    }
                }
                for (const std::size_t island : islands) {
                    if (const auto netSlot = slot[design->graph.netOfIsland[island]]) {
                        design->nets[*netSlot].noConnect = true;
                    }
                }
            }
        }

        // The preflight: annotation, and sheet names repeated among siblings.
        std::map<std::pair<std::string, std::int64_t>, std::size_t> units;
        for (const auto& p : design->placements) {
            const std::string where = design->humanPaths[p.page];
            if (p.reference.empty() || p.reference.ends_with('?')) {
                design->warnings.push_back(
                    {ErrorCode::InvalidValue, "the symbol " + p.symbol->libraryId + " (" + p.uuid + ") on " + where + " is not annotated"});
            } else if (const auto [found, fresh] = units.emplace(std::pair{p.key, p.unit}, 0); !fresh) {
                if (++found->second == 1) {
                    design->warnings.push_back({ErrorCode::DuplicateEntry, "the reference " + p.reference + (p.units > 1 ? " unit " + std::to_string(p.unit) : std::string()) +
                                                                            " is used more than once (again on " + where + ")"});
                }
            }
        }
        std::map<std::pair<std::optional<std::size_t>, std::string>, std::size_t> names;
        for (const auto& page : design->pages) {
            if (++names[{page.parent, page.sheet.name.value_or("")}] == 2) {
                design->warnings.push_back(
                    {ErrorCode::DuplicateEntry, "the sheet name \"" + page.sheet.name.value_or("") + "\" is used more than once " +
                                                    (page.parent ? "on " + design->humanPaths[*page.parent] : "in the project")});
            }
        }

        if (environment.schematicPath) {
            std::error_code error;
            const auto absolute = std::filesystem::absolute(*environment.schematicPath, error);
            design->source = (error ? *environment.schematicPath : absolute).lexically_normal().string();
        }
        design->date = options.date ? *options.date : now();
        design->tool = options.tool ? *options.tool : Generator::currentLibQiCad.name + " " + Generator::currentLibQiCad.version.value_or("");
        return design;
    }

    // --- the version-E tree ------------------------------------------------------------

    namespace {

        /// What makes the tree: the design and the export's choices.
        class TreeBuilder {
        public:
            TreeBuilder(const NetlistDesign& design, bool boardTransfer, bool bom)
            : _design(design), _boardTransfer(boardTransfer), _bom(bom), _fieldVariant(boardTransfer ? std::nullopt : design.variant)
            {}

            netlist::Netlist build() {
                netlist::Netlist out;
                out.boardTransfer = _boardTransfer;
                out.warnings = _design.warnings;
                out.design = design();
                componentClasses(out.warnings);
                out.components = components();
                if (_boardTransfer) {
                    out.groups = groups();
                    for (const auto& [name, description] : _design.variants) {
                        out.variants.push_back({name, description});
                    }
                }
                out.libraryParts = libraryParts();
                out.libraries = libraries(out.libraryParts);
                out.nets = nets();
                if (_boardTransfer) {
                    out.netChains = netChains();
                }
                return out;
            }

        private:
            const NetlistDesign& _design;
            bool _boardTransfer;
            bool _bom;
            /// The variant whose fields are written: none (base) for board transfer.
            std::optional<std::string> _fieldVariant;
            /// The definitions the selected components use, by library identifier.
            std::map<std::pair<std::string, std::string>, std::pair<const Symbol*, std::int64_t>> _parts;
            /// The component classes of each placement.
            std::vector<std::set<std::string>> _placementClasses;

            // --- design ----------------------------------------------------------------

            netlist::Design design() const {
                netlist::Design out;
                out.source = _design.source;
                out.date = _design.date;
                out.tool = _design.tool;
                if (_design.base.project && _design.base.project->textVariables()) {
                    out.textVariables = *_design.base.project->textVariables();
                }
                for (std::size_t page = 0; page < _design.pages.size(); ++page) {
                    const SchematicPage& here = _design.pages[page];
                    netlist::Sheet sheet;
                    sheet.number = static_cast<std::int64_t>(page) + 1;
                    sheet.names = _design.humanPaths[page];
                    sheet.tstamps = _design.uuidPrefix(page);
                    // Shown by the project alone: no sheet values.
                    const auto& block = here.document->titleBlock();
                    const auto shown = [&](const std::optional<std::string>& text) { return text ? projectShownText(*text, _design.active) : std::string(); };
                    if (block) {
                        sheet.title = shown(block->title);
                        sheet.company = shown(block->company);
                        sheet.revision = shown(block->revision);
                        sheet.date = shown(block->date);
                        for (const auto& [index, comment] : block->comments) {
                            if (index >= 1 && index <= 9) {
                                sheet.comments[static_cast<std::size_t>(index - 1)] = projectShownText(comment, _design.active);
                            }
                        }
                    }
                    if (here.sheet.filePath) {
                        sheet.source = here.sheet.filePath->filename().string();
                    } else if (_design.base.schematicPath) {
                        sheet.source = _design.base.schematicPath->filename().string();
                    }
                    out.sheets.push_back(std::move(sheet));
                }
                return out;
            }

            // --- component classes -----------------------------------------------------

            /// The component classes of each placement: its own `Component
            /// Class` field, and the directives of rule areas touching its
            /// drawn extent, or that of a sheet symbol above it.
            void componentClasses(std::vector<Error>& warnings) {
                const auto& pages = _design.pages;
                std::vector<std::set<std::string>> pageClasses(pages.size());
                _placementClasses.assign(_design.placements.size(), {});
                constexpr double edgeTolerance = 5.0 / schematicUnitsPerMillimetre;
                for (std::size_t page = 0; page < pages.size(); ++page) {
                    const auto& items = pages[page].document->items();
                    // The areas with class directives attached.
                    std::vector<std::pair<RuleAreaOutline, std::set<std::string>>> areas;
                    for (const auto& item : items) {
                        const auto* area = qicad::getIf<schematic::RuleAreaItem>(&item);
                        if (!area) {
                            continue;
                        }
                        RuleAreaOutline outline = ruleAreaOutline(area->boundary.shape);
                        if (outline.points.size() < 3) {
                            continue;
                        }
                        std::set<std::string> classes;
                        for (const auto& other : items) {
                            const auto* label = qicad::getIf<schematic::TextItem>(&other);
                            if (!label || label->kind != schematic::TextKind::DirectiveLabel || outline.distance(label->position().position) > edgeTolerance) {
                                continue;
                            }
                            const Environment scope = inFieldScope(_design.sheetScope(page), label->properties);
                            for (const auto& field : label->properties) {
                                if (field.name == "Component Class") {
                                    if (std::string name = decodedBraceEscapes(scope.shownText(field.text.text)); !name.empty()) {
                                        classes.insert(std::move(name));
                                    }
                                }
                            }
                        }
                        if (!classes.empty()) {
                            areas.emplace_back(std::move(outline), std::move(classes));
                        }
                    }
                    if (areas.empty()) {
                        continue;
                    }

                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        const NetlistPlacement& p = _design.placements[i];
                        if (p.page != page) {
                            continue;
                        }
                        const geo::Box2d box = _design.marks(page, warnings).extentOf(*p.symbol);
                        for (const auto& [outline, classes] : areas) {
                            if (outline.touches(box)) {
                                _placementClasses[i].insert(classes.begin(), classes.end());
                            }
                        }
                    }
                    for (std::size_t child = 0; child < pages.size(); ++child) {
                        if (pages[child].parent != page || !pages[child].placing) {
                            continue;
                        }
                        const geo::Box2d box = _design.marks(page, warnings).extentOf(*pages[child].placing);
                        for (const auto& [outline, classes] : areas) {
                            if (outline.touches(box)) {
                                pageClasses[child].insert(classes.begin(), classes.end());
                            }
                        }
                    }
                }
                for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                    for (const std::size_t page : pageAncestry(pages, _design.placements[i].page)) {
                        _placementClasses[i].insert(pageClasses[page].begin(), pageClasses[page].end());
                    }
                    if (std::string own = decodedBraceEscapes(_design.shownField(i, "Component Class", _fieldVariant)); !own.empty()) {
                        _placementClasses[i].insert(std::move(own));
                    }
                }
            }

            // --- components ----------------------------------------------------------

            /// The library identifier a placement's libsource gives.
            static std::pair<std::string, std::string> libraryIdOf(const NetlistPlacement& p) {
                if (p.symbol->libraryName) {
                    return {std::string(), *p.symbol->libraryName};
                }
                const std::size_t colon = p.symbol->libraryId.find(':');
                if (colon == std::string::npos) {
                    return {std::string(), p.symbol->libraryId};
                }
                return {p.symbol->libraryId.substr(0, colon), p.symbol->libraryId.substr(colon + 1)};
            }

            void recordPart(std::size_t placement) {
                const NetlistPlacement& p = _design.placements[placement];
                if (p.resolved->definition) {
                    _parts.emplace(libraryIdOf(p), std::pair{p.resolved->definition, _design.documentOf(p.page).version()});
                }
            }

            std::vector<netlist::Component> components() {
                std::vector<netlist::Component> out;
                std::set<std::string> emitted;
                for (std::size_t page = 0; page < _design.pages.size(); ++page) {
                    std::vector<std::size_t> here;
                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        if (_design.placements[i].page == page && !_design.placements[i].isVirtual) {
                            here.push_back(i);
                        }
                    }
                    // References equal by the natural comparator, without regard
                    // to case, are one component, its lowest UUID representing it.
                    const auto same = [&](std::size_t a, std::size_t b) {
                        return naturalCompare(_design.placements[a].reference, _design.placements[b].reference, true);
                    };
                    std::ranges::stable_sort(here, [&](std::size_t a, std::size_t b) {
                        if (const int c = same(a, b); c != 0) {
                            return c < 0;
                        }
                        return _design.placements[a].uuid < _design.placements[b].uuid;
                    });
                    std::set<std::string> emittedHere;
                    for (std::size_t first = 0; first < here.size();) {
                        std::size_t last = first + 1;
                        while (last < here.size() && same(here[last], here[first]) == 0) {
                            ++last;
                        }
                        const std::size_t representative = here[first];
                        const std::vector<std::size_t> extras(here.begin() + static_cast<std::ptrdiff_t>(first) + 1, here.begin() + static_cast<std::ptrdiff_t>(last));
                        first = last;
                        // A multi-unit reference selected on an earlier sheet, exactly.
                        const NetlistPlacement& rep = _design.placements[representative];
                        if (rep.units > 1 && emitted.contains(rep.reference)) {
                            continue;
                        }
                        emittedHere.insert(rep.reference);
                        recordPart(representative);
                        for (const std::size_t extra : extras) {
                            recordPart(extra);
                        }
                        const AssemblyFlags& flags = _design.flags(representative, true);
                        if (_boardTransfer ? flags.excludeFromBoard : (_bom && flags.excludeFromBom)) {
                            continue;
                        }
                        out.push_back(component(representative, extras));
                    }
                    emitted.insert(emittedHere.begin(), emittedHere.end());
                }
                return out;
            }

            /// The placements a component's fields are gathered from, by unit then UUID.
            std::vector<std::size_t> unitsOf(std::size_t representative) const {
                const NetlistPlacement& rep = _design.placements[representative];
                std::vector<std::size_t> out;
                if (rep.units > 1) {
                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        if (_design.placements[i].key == rep.key && !_design.placements[i].isVirtual) {
                            out.push_back(i);
                        }
                    }
                } else {
                    out.push_back(representative);
                }
                std::ranges::stable_sort(out, {}, [&](std::size_t i) { return std::tie(_design.placements[i].unit, _design.placements[i].uuid); });
                return out;
            }

            /// The names of a placement's user fields, then its variant's new ones.
            std::vector<std::string> userFieldNames(std::size_t placement, const std::optional<std::string>& variant) const {
                const NetlistPlacement& p = _design.placements[placement];
                std::vector<std::string> out;
                for (const auto& property : p.symbol->properties) {
                    if (!property.isPrivate && !mandatory(property.name) && std::ranges::find(out, property.name) == out.end()) {
                        out.push_back(property.name);
                    }
                }
                for (const auto* record : symbolRecords(*p.symbol, _design.pathOf(p.page), variant)) {
                    for (const auto& field : record->fields) {
                        const bool own = std::ranges::any_of(p.symbol->properties, [&](const schematic::Property& property) { return property.name == field.name; });
                        if (!own && !mandatory(field.name) && std::ranges::find(out, field.name) == out.end()) {
                            out.push_back(field.name);
                        }
                    }
                }
                return out;
            }

            /// The Description of a placement's cached definition, else of the
            /// definitions it derives from, in the same cache.
            std::string cachedDescription(const NetlistPlacement& p) const {
                const Schematic& document = _design.documentOf(p.page);
                const std::string nickname = libraryIdOf(p).first;
                const Symbol* definition = p.resolved->definition;
                for (int depth = 0; definition && depth < 16; ++depth) {
                    if (auto description = definitionField(*definition, "Description"); description && !description->empty()) {
                        return *description;
                    }
                    if (!definition->extends()) {
                        break;
                    }
                    const Symbol* parent = document.librarySymbol(nickname.empty() ? *definition->extends() : nickname + ":" + *definition->extends());
                    definition = parent ? parent : document.librarySymbol(*definition->extends());
                }
                return {};
            }

            netlist::Component component(std::size_t representative, const std::vector<std::size_t>& extras) const {
                const NetlistPlacement& rep = _design.placements[representative];
                const Symbol& definition = *rep.resolved->definition;
                const std::vector<std::size_t> units = unitsOf(representative);
                netlist::Component out;
                out.reference = rep.reference;

                // Value, Footprint, Datasheet and Description: each from the lowest
                // unit (then UUID) with one.
                const auto gathered = [&](std::string_view name) {
                    for (const std::size_t i : units) {
                        if (std::string text = _design.shownField(i, name, _fieldVariant); !text.empty()) {
                            return decodedBraceEscapes(text);
                        }
                    }
                    return std::string();
                };
                out.value = gathered("Value");
                if (out.value.empty()) {
                    out.value = "~";
                }
                out.footprint = gathered("Footprint");
                out.datasheet = gathered("Datasheet");
                out.description = gathered("Description");

                // User fields in the order they are met (page order, then
                // UUID); each value nonempty first, then from the lowest unit
                // and UUID.
                std::vector<std::size_t> visited = units;
                std::ranges::stable_sort(visited, {}, [&](std::size_t i) { return std::tie(_design.placements[i].page, _design.placements[i].uuid); });
                struct Choice {
                    std::string name;
                    std::string text;
                    std::size_t placement;
                };
                std::vector<Choice> chosen;
                const auto better = [&](const std::string& text, std::size_t i, const Choice& than) {
                    const NetlistPlacement& a = _design.placements[i];
                    const NetlistPlacement& b = _design.placements[than.placement];
                    return std::tuple(text.empty(), a.unit, a.uuid) < std::tuple(than.text.empty(), b.unit, b.uuid);
                };
                for (const std::size_t i : visited) {
                    for (const auto& name : userFieldNames(i, _fieldVariant)) {
                        std::string text = decodedBraceEscapes(_design.shownField(i, name, _fieldVariant));
                        const auto found = std::ranges::find(chosen, name, &Choice::name);
                        if (found == chosen.end()) {
                            chosen.push_back({name, std::move(text), i});
                        } else if (better(text, i, *found)) {
                            found->text = std::move(text);
                            found->placement = i;
                        }
                    }
                }
                for (auto& choice : chosen) {
                    out.fields.push_back({decodedBraceEscapes(choice.name), std::move(choice.text)});
                }
                out.fields.push_back({"Footprint", out.footprint});
                out.fields.push_back({"Datasheet", out.datasheet});
                out.fields.push_back({"Description", out.description});

                const auto [library, part] = libraryIdOf(rep);
                out.library = library;
                out.part = part;
                out.libraryDescription = _design.symbolScope(representative, _fieldVariant).shownText(cachedDescription(rep));

                // The representative's fields, its sheet's, then its flags.
                for (const auto& name : userFieldNames(representative, _fieldVariant)) {
                    out.properties.push_back({name, _design.shownField(representative, name, _fieldVariant)});
                }
                const SchematicPage& page = _design.pages[rep.page];
                if (page.placing && page.parent) {
                    const Environment scope = inSheetScope(_fieldVariant ? _design.active : _design.base, _design.pages, rep.page);
                    const auto records = sheetRecords(_design.pages, rep.page, _fieldVariant);
                    for (const auto& field : page.placing->properties) {
                        std::string text = field.text.text;
                        for (const auto* record : records) {
                            for (const auto& changed : record->fields) {
                                if (changed.name == field.name) {
                                    text = changed.value;
                                }
                            }
                        }
                        out.properties.push_back({field.name, scope.shownText(text)});
                    }
                }
                const AssemblyFlags& flags = _design.flags(representative, !_boardTransfer);
                const AssemblyFlags& own = _boardTransfer ? rep.baseOwn : rep.activeOwn;
                const auto flag = [&](bool set, const char* name) {
                    if (set) {
                        out.properties.push_back({name, std::nullopt});
                    }
                };
                flag(flags.excludeFromBom, "exclude_from_bom");
                flag(flags.excludeFromSim, "exclude_from_sim");
                flag(flags.excludeFromBoard, "exclude_from_board");
                flag(own.excludeFromPositionFiles, "exclude_from_pos_files");
                flag(flags.dnp, "dnp");

                if (_boardTransfer) {
                    out.variants = variants(representative);
                }
                if (const auto keywords = definitionField(definition, "ki_keywords"); keywords && !keywords->empty()) {
                    out.libraryProperties.push_back({"ki_keywords", *keywords});
                }
                if (const StringList filters = footprintFilters(definition); !filters.empty()) {
                    std::string joined;
                    for (const auto& filter : filters) {
                        joined += (joined.empty() ? "" : " ") + filter;
                    }
                    out.libraryProperties.push_back({"ki_fp_filters", joined});
                }
                out.duplicatePinNumbersAreJumpers = definition.duplicatePinNumbersAreJumpers().value_or(false);
                out.jumperPinGroups = definition.jumperPinGroups();

                out.sheetNames = _design.humanPaths[rep.page];
                out.sheetPath = _design.uuidPrefix(rep.page);
                std::set<std::string> classes;
                for (const std::size_t i : unitsOf(representative)) {
                    classes.insert(_placementClasses[i].begin(), _placementClasses[i].end());
                }
                for (const auto& name : classes) {
                    out.componentClasses.push_back(name);
                }
                for (const std::size_t extra : extras) {
                    out.uuids.push_back(_design.placements[extra].uuid);
                }
                out.uuids.push_back(rep.uuid);
                out.units = unitSlots(representative, extras);
                return out;
            }

            /// Each logical unit of a component, its pins by place.
            std::vector<netlist::Unit> unitSlots(std::size_t representative, const std::vector<std::size_t>& extras) const {
                const NetlistPlacement& rep = _design.placements[representative];
                std::vector<netlist::Unit> out;
                for (std::int64_t unit = 1; unit <= rep.units; ++unit) {
                    const NetlistPlacement* placed = rep.unit == unit ? &rep : nullptr;
                    for (const std::size_t extra : extras) {
                        if (!placed && _design.placements[extra].unit == unit) {
                            placed = &_design.placements[extra];
                        }
                    }
                    const NetlistPlacement& source = placed ? *placed : rep;
                    const Symbol& definition = *source.resolved->definition;
                    const std::int64_t version = _design.documentOf(source.page).version();
                    std::vector<const schematic::LibraryPin*> pins = definitionPins(definition, unit);
                    const auto anchor = [](const schematic::LibraryPin* pin) {
                        const Point2d at = pin->at ? pin->at->position : Point2d();
                        return std::pair{at.x(), -at.y()};
                    };
                    std::ranges::stable_sort(pins, {}, anchor);
                    netlist::Unit slot;
                    slot.name = unitName(definition, unit);
                    for (const auto* pin : pins) {
                        for (auto& number : contactsOf(shownPinText(pin->number, version), version)) {
                            if (std::ranges::find(slot.pins, number) == slot.pins.end()) {
                                slot.pins.push_back(std::move(number));
                            }
                        }
                    }
                    out.push_back(std::move(slot));
                }
                return out;
            }

            /// The variants in which a component differs from base.
            std::vector<netlist::ComponentVariant> variants(std::size_t representative) const {
                const NetlistPlacement& rep = _design.placements[representative];
                const std::string& path = _design.pathOf(rep.page);
                std::vector<netlist::ComponentVariant> out;
                for (const auto& name : std::views::keys(_design.variants)) {
                    netlist::ComponentVariant variant{name, {}, {}};
                    const AssemblyFlags own = ownFlags(*rep.symbol, path, name);
                    const AssemblyFlags flags = _design.effectiveFlags(rep, name);
                    const auto changed = [&](bool base, bool now, const char* property) {
                        if (base != now) {
                            variant.properties.push_back({property, now ? "1" : "0"});
                        }
                    };
                    changed(rep.base.dnp, flags.dnp, "dnp");
                    changed(rep.base.excludeFromBom, flags.excludeFromBom, "exclude_from_bom");
                    changed(rep.base.excludeFromSim, flags.excludeFromSim, "exclude_from_sim");
                    changed(rep.baseOwn.excludeFromPositionFiles, own.excludeFromPositionFiles, "exclude_from_pos_files");

                    const auto records = symbolRecords(*rep.symbol, path, name);
                    std::optional<std::string> symbolOverride;
                    std::vector<std::pair<std::string, std::string>> explicitFields;
                    for (const auto* record : records) {
                        if (record->symbolOverride) {
                            symbolOverride = record->symbolOverride;
                        }
                        for (const auto& field : record->fields) {
                            if (const auto found = std::ranges::find(explicitFields, field.name, &std::pair<std::string, std::string>::first); found != explicitFields.end()) {
                                found->second = field.value;
                            } else {
                                explicitFields.emplace_back(field.name, field.value);
                            }
                        }
                    }
                    if (symbolOverride) {
                        variant.properties.push_back({"symbol_override", *symbolOverride});
                    }
                    const Environment& scope = _design.symbolScope(representative, name);
                    for (const auto& [field, value] : explicitFields) {
                        if (value != _design.storedField(representative, field, std::nullopt).value_or("")) {
                            variant.fields.push_back({decodedBraceEscapes(field), decodedBraceEscapes(scope.shownText(value))});
                        }
                    }
                    // Fields the alternate definition brings that the symbol has not.
                    if (symbolOverride && _design.base.symbolLibraries) {
                        if (const auto alternate = _design.base.symbolLibraries->find(*symbolOverride)) {
                            for (const auto& item : (*alternate)->items()) {
                                const auto* property = std::get_if<schematic::Property>(&item);
                                if (!property || property->text.text.empty() || reserved(property->name)) {
                                    continue;
                                }
                                const bool onBase = std::ranges::any_of(rep.symbol->properties, [&](const schematic::Property& p) { return p.name == property->name; });
                                const bool overridden = std::ranges::any_of(explicitFields, [&](const auto& f) { return f.first == property->name; });
                                if (!onBase && !overridden) {
                                    variant.fields.push_back({decodedBraceEscapes(property->name), decodedBraceEscapes(scope.shownText(property->text.text))});
                                }
                            }
                        }
                    }
                    if (!variant.properties.empty() || !variant.fields.empty()) {
                        out.push_back(std::move(variant));
                    }
                }
                return out;
            }

            // --- groups ------------------------------------------------------------------

            std::vector<netlist::Group> groups() const {
                const auto& pages = _design.pages;
                std::vector<netlist::Group> out;
                for (std::size_t page = 0; page < pages.size(); ++page) {
                    const Schematic& document = _design.documentOf(page);
                    const std::string prefix = _design.uuidPrefix(page);
                    const bool reused = std::ranges::count_if(pages, [&](const SchematicPage& other) { return other.document == pages[page].document; }) > 1;
                    for (const auto& item : document.items()) {
                        const auto* group = qicad::getIf<GroupItem>(&item);
                        if (!group) {
                            continue;
                        }
                        netlist::Group entry;
                        entry.name = group->name + (reused ? " (" + _design.humanPaths[page] + ")" : std::string());
                        entry.uuid = prefix + (group->uuid ? group->uuid->str() : std::string());
                        entry.libraryId = group->libraryId.value_or("");
                        for (const Uuid& member : group->members) {
                            const auto found = std::ranges::find_if(document.items(), [&](const schematic::Item& candidate) { return schematicItemUuid(candidate) == member.str(); });
                            if (found == document.items().end()) {
                                continue;
                            }
                            if (qicad::getIf<schematic::SymbolInstanceItem>(&*found) || qicad::getIf<GroupItem>(&*found)) {
                                entry.members.push_back(prefix + member.str());
                            } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&*found)) {
                                for (std::size_t child = 0; child < pages.size(); ++child) {
                                    if (pages[child].parent == page && pages[child].placing == sheet) {
                                        symbolsBelow(child, entry.members);
                                    }
                                }
                            }
                        }
                        out.push_back(std::move(entry));
                    }
                }
                return out;
            }

            /// Every symbol on `page` and the pages below it, by full placement identity.
            void symbolsBelow(std::size_t page, StringList& out) const {
                const std::string prefix = _design.uuidPrefix(page);
                for (const auto& item : _design.documentOf(page).items()) {
                    if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item); symbol && symbol->uuid()) {
                        out.push_back(prefix + symbol->uuid()->str());
                    }
                }
                for (std::size_t child = 0; child < _design.pages.size(); ++child) {
                    if (_design.pages[child].parent == page) {
                        symbolsBelow(child, out);
                    }
                }
            }

            // --- library parts ------------------------------------------------------------

            std::vector<netlist::LibraryPart> libraryParts() const {
                std::vector<netlist::LibraryPart> out;
                for (const auto& [id, used] : _parts) {
                    const auto& [definition, version] = used;
                    netlist::LibraryPart part;
                    part.library = id.first;
                    part.part = id.second;
                    part.description = definitionField(*definition, "Description").value_or("");
                    part.docs = definitionField(*definition, "Datasheet").value_or("");
                    part.footprints = footprintFilters(*definition);
                    for (const char* name : mandatoryNames) {
                        part.fields.push_back({name, definitionField(*definition, name).value_or("")});
                    }
                    for (const auto& item : definition->items()) {
                        const auto* property = std::get_if<schematic::Property>(&item);
                        const bool isMandatory =
                            property && std::ranges::any_of(mandatoryNames, [&](const char* m) { return asciiLowered(property->name) == asciiLowered(m); });
                        if (property && !isMandatory && !reserved(property->name)) {
                            part.fields.push_back({property->name, property->text.text});
                        }
                    }
                    std::vector<const schematic::LibraryPin*> pins = definitionPins(*definition, std::nullopt);
                    std::ranges::stable_sort(pins, [&](const schematic::LibraryPin* a, const schematic::LibraryPin* b) {
                        return naturalCompare(shownPinText(a->number, version), shownPinText(b->number, version), true) < 0;
                    });
                    std::set<std::string> seen;
                    for (const auto* pin : pins) {
                        if (!seen.insert(pin->number ? pin->number->text.text : std::string()).second) {
                            continue;
                        }
                        const std::string name = shownPinText(pin->name, version);
                        for (auto& number : contactsOf(shownPinText(pin->number, version), version)) {
                            part.pins.push_back({std::move(number), name, std::string(pinTypeName(pin->type))});
                        }
                    }
                    out.push_back(std::move(part));
                }
                return out;
            }

            std::vector<netlist::Library> libraries(const std::vector<netlist::LibraryPart>& parts) const {
                std::set<std::string> nicknames;
                for (const auto& part : parts) {
                    if (!part.library.empty()) {
                        nicknames.insert(part.library);
                    }
                }
                std::vector<netlist::Library> out;
                if (!_design.base.symbolLibraries) {
                    return out;
                }
                for (const auto& nickname : nicknames) {
                    const auto* library = _design.base.symbolLibraries->libraries().find(nickname);
                    if (library && library->row.uri) {
                        out.push_back({nickname, *library->row.uri});
                    }
                }
                return out;
            }

            // --- nets ------------------------------------------------------------------

            std::vector<netlist::Net> nets() const {
                const auto& connectivity = _design.graph.connectivity;
                std::vector<const NetlistNet*> sorted;
                for (const auto& net : _design.nets) {
                    sorted.push_back(&net);
                }
                std::ranges::stable_sort(sorted, [&](const NetlistNet* a, const NetlistNet* b) {
                    const std::string& x = connectivity.nets[a->net].name;
                    const std::string& y = connectivity.nets[b->net].name;
                    if (const int c = naturalCompare(x, y, false); c != 0) {
                        return c < 0;
                    }
                    return x < y;
                });
                const std::optional<std::string> padVariant = _boardTransfer ? std::nullopt : _design.variant;
                std::vector<netlist::Net> out;
                for (std::size_t index = 0; index < sorted.size(); ++index) {
                    const NetlistNet& net = *sorted[index];
                    const schematic::ConnectedNet& connected = connectivity.nets[net.net];

                    // The pins chosen, sorted, each (reference, number) once.
                    std::vector<const NetlistPin*> pins;
                    for (const auto& pin : net.pins) {
                        const bool excluded = _boardTransfer ? _design.flags(pin.placement, false).excludeFromBoard
                                                             : (_bom && _design.flags(pin.placement, true).excludeFromBom);
                        if (!excluded) {
                            pins.push_back(&pin);
                        }
                    }
                    const auto number = [&](const NetlistPin* pin) -> const std::string& { return _design.placements[pin->placement].resolved->pins[pin->sub].number; };
                    const auto reference = [&](const NetlistPin* pin) -> const std::string& { return _design.placements[pin->placement].reference; };
                    std::ranges::stable_sort(pins, [&](const NetlistPin* a, const NetlistPin* b) {
                        return std::tie(reference(a), number(a)) < std::tie(reference(b), number(b));
                    });
                    pins.erase(std::unique(pins.begin(), pins.end(),
                                           [&](const NetlistPin* a, const NetlistPin* b) { return reference(a) == reference(b) && number(a) == number(b); }),
                               pins.end());

                    // An explicit flag marks a pin that stands alone (stacked pins count as one).
                    bool alone = !pins.empty();
                    for (const auto* pin : pins) {
                        const auto* first = pins.front();
                        const auto& name = _design.placements[pin->placement].resolved->pins[pin->sub].name;
                        const auto& firstName = _design.placements[first->placement].resolved->pins[first->sub].name;
                        if (pin->placement != first->placement || pin->at != first->at || name != firstName) {
                            alone = false;
                        }
                    }
                    const bool noConnect = net.noConnect && alone;

                    netlist::Net entry;
                    entry.code = static_cast<std::int64_t>(index) + 1;
                    entry.name = _boardTransfer ? connected.name : decodedBraceEscapes(connected.name);
                    entry.netClass = decodedBraceEscapes(connected.netClass);
                    for (const auto* pin : pins) {
                        const NetlistPlacement& placement = _design.placements[pin->placement];
                        if (placement.isVirtual) {
                            continue;
                        }
                        const ResolvedPin& resolved = placement.resolved->pins[pin->sub];
                        const std::vector<std::string> pads = _design.pads(pin->placement, pin->sub, padVariant);
                        for (const auto& pad : pads) {
                            netlist::Node node;
                            node.reference = placement.reference;
                            node.pin = pad;
                            if (!resolved.name.empty()) {
                                node.pinFunction = resolved.name + "_" + pad;
                            } else if (pads.size() > 1) {
                                node.pinFunction = pad;
                            }
                            node.pinType = std::string(pinTypeName(resolved.type)) + (noConnect ? "+no_connect" : "");
                            entry.nodes.push_back(std::move(node));
                        }
                    }
                    if (!entry.nodes.empty()) {
                        out.push_back(std::move(entry));
                    }
                }
                return out;
            }

            // --- net chains ----------------------------------------------------------------

            /// The committed chains the top-level sheets' files declare, each name
            /// once.
            std::vector<netlist::NetChain> netChains() const {
                std::vector<netlist::NetChain> out;
                std::set<std::string> names;
                const project::NetSettings* settings =
                    _design.base.project && _design.base.project->netSettings() ? &*_design.base.project->netSettings() : nullptr;
                std::vector<const schematic::NetChainItem*> chains;
                for (const SchematicPage* page : pagesAsWalked(_design.pages)) {
                    if (page->parent) {
                        continue;
                    }
                    for (const auto& item : page->document->items()) {
                        if (const auto* chain = qicad::getIf<schematic::NetChainItem>(&item)) {
                            chains.push_back(chain);
                        }
                    }
                }
                for (const auto* chain : chains) {
                    if (!names.insert(chain->name).second) {
                        continue;
                    }
                    netlist::NetChain entry;
                    entry.name = chain->name;
                    entry.netClass = chain->netClass.value_or("");
                    if (settings) {
                        if (const auto found = settings->netChainClasses.find(chain->name); found != settings->netChainClasses.end()) {
                            entry.chainClass = found->second;
                        }
                    }
                    if (chain->color) {
                        entry.color = hexColour(*chain->color);
                    }
                    for (const auto& member : chain->nets) {
                        if (!member.empty() && !member.starts_with("__SG_")) {
                            entry.members.push_back(member);
                        }
                    }
                    for (const auto* end : {&chain->from, &chain->to}) {
                        if (*end && !(*end)->reference.empty()) {
                            entry.terminals.push_back({(*end)->reference, (*end)->pin});
                        }
                    }
                    out.push_back(std::move(entry));
                }
                return out;
            }
        };

    }  // namespace

    netlist::Netlist netlistTree(const NetlistDesign& design, bool boardTransfer, bool bom) { return TreeBuilder(design, boardTransfer, bom).build(); }

}  // namespace qicad::detail

namespace qicad {

    Result<netlist::Netlist> Schematic::netlist(const Environment& environment, const netlist::Options& options) const {
        if (options.format != netlist::Format::KiCad && options.format != netlist::Format::Xml) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "only the kicad and xml netlist formats have a version-E tree, not " +
                                                                         std::string(netlist::to_string(options.format))});
        }
        auto design = detail::netlistDesign(*this, environment, options);
        if (!design) {
            return std::unexpected(design.error());
        }
        return detail::netlistTree(**design, options.format == netlist::Format::KiCad, options.bom);
    }

    namespace {

        /// A netlist's files, and the problems that leave it incomplete.
        Result<detail::SpiceFiles> netlistOutput(const Schematic& schematic, const Environment& environment, const netlist::Options& options) {
            auto design = detail::netlistDesign(schematic, environment, options);
            if (!design) {
                return std::unexpected(design.error());
            }
            if (options.format == netlist::Format::Spice || options.format == netlist::Format::SpiceModel) {
                return detail::spiceNetlist(**design, options);
            }
            netlist::Files out;
            switch (options.format) {
                case netlist::Format::KiCad: {
                    auto text = netlist::kicadText(detail::netlistTree(**design, true, false));
                    if (!text) {
                        return std::unexpected(text.error());
                    }
                    out.text = std::move(*text);
                    break;
                }
                case netlist::Format::Xml: out.text = netlist::xmlText(detail::netlistTree(**design, false, options.bom)); break;
                case netlist::Format::OrcadPcb2: out.text = detail::orcadNetlist(**design); break;
                case netlist::Format::Cadstar: out.text = detail::cadstarNetlist(**design); break;
                case netlist::Format::Pads: out.text = detail::padsNetlist(**design); break;
                case netlist::Format::Allegro: out = detail::allegroNetlist(**design); break;
                case netlist::Format::Spice:
                case netlist::Format::SpiceModel: break;
            }
            out.warnings = (*design)->warnings;
            return detail::SpiceFiles{std::move(out), {}};
        }

        /// The failure of an export some components were left out of.
        Error incomplete(const std::vector<Error>& errors) {
            std::string message = "the netlist is incomplete, as " + std::to_string(errors.size()) + (errors.size() == 1 ? " component" : " components") +
                                  " cannot be written: ";
            for (std::size_t i = 0; i < errors.size(); ++i) {
                message += (i ? "; " : "") + errors[i].message;
            }
            return Error{ErrorCode::InvalidValue, std::move(message)};
        }

    }  // namespace

    Result<netlist::Files> Schematic::netlistFiles(const Environment& environment, const netlist::Options& options) const {
        auto output = netlistOutput(*this, environment, options);
        if (!output) {
            return std::unexpected(output.error());
        }
        if (!output->errors.empty()) {
            return std::unexpected(incomplete(output->errors));
        }
        return std::move(output->files);
    }

    Result<std::vector<simulation::ComponentModel>> Schematic::simulationModels(const Environment& environment, const simulation::Options& options) const {
        netlist::Options circuit;
        circuit.format = netlist::Format::Spice;
        circuit.variant = options.variant;
        auto design = detail::netlistDesign(*this, environment, circuit);
        if (!design) {
            return std::unexpected(design.error());
        }
        return detail::simulationModels(**design, options);
    }

    Result<std::vector<Error>> Schematic::exportNetlist(const std::filesystem::path& outPath, const Environment& environment, const netlist::Options& options) const {
        auto output = netlistOutput(*this, environment, options);
        if (!output) {
            return std::unexpected(output.error());
        }
        // An incomplete netlist is still written, and the export fails.
        netlist::Files& files = output->files;
        if (auto written = detail::writeFileAtomically(outPath, files.text); !written) {
            return std::unexpected(written.error());
        }
        if (!files.devices.empty()) {
            const std::filesystem::path directory = outPath.parent_path() / "devices";
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (error) {
                return std::unexpected(Error{ErrorCode::IoError, "cannot make " + directory.string() + ": " + error.message()});
            }
            for (const auto& [name, text] : files.devices) {
                if (auto written = detail::writeFileAtomically(directory / name, text); !written) {
                    return std::unexpected(written.error());
                }
            }
        }
        if (!output->errors.empty()) {
            return std::unexpected(incomplete(output->errors));
        }
        return std::move(files.warnings);
    }

}  // namespace qicad
