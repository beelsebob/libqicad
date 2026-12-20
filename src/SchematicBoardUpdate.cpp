/// @file
/// Schematic::updateFromBoard(): back annotation, as `docs/Schematic and Board
/// Synchronization.md` describes it, with the conventions Schematic.hpp gives
/// where it leaves the choice.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/FootprintReplacement.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/ProjectSheets.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace {

        using board::FootprintInstanceItem;
        using schematic::BoardUpdateAction;
        using schematic::BoardUpdateChange;
        using schematic::SymbolInstanceItem;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        UpdateWarning warning(std::string message, std::string reference = {}) {
            return UpdateWarning{ErrorCode::InvalidArgument, std::move(message), std::move(reference), std::nullopt};
        }

        /// A placed symbol on one use of its sheet.
        struct Use {
            std::size_t page = 0;
            std::size_t file = 0;
            std::size_t item = 0;
            /// The footprint path that names it: the sheet path below the
            /// top-level sheet, then the symbol's UUID.
            std::string path;
            /// The reference of its component, and its unit.
            std::string reference;
            std::int64_t unit = 1;
            /// The reference of its own, that its instance records, and what that and
            /// its component's end in.
            std::string own = {};
            std::string suffix = {};
            std::string packageSuffix = {};
        };

        /// The UUID prefix of `pages[page]`: `/`, then each sheet UUID below
        /// its top-level sheet followed by `/`.
        std::string uuidPrefix(const std::vector<detail::SchematicPage>& pages, std::size_t page) {
            std::size_t top = page;
            while (pages[top].parent) {
                top = *pages[top].parent;
            }
            std::vector<std::string> parts;
            const std::string& path = pages[page].sheet.path;
            std::size_t start = 0;
            while (start <= path.size()) {
                const std::size_t end = path.find('/', start);
                std::string part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
                if (!part.empty()) {
                    parts.push_back(std::move(part));
                }
                if (end == std::string::npos) {
                    break;
                }
                start = end + 1;
            }
            if (!parts.empty() && pages[top].sheet.sheetId) {
                parts.erase(parts.begin());
            }
            std::string out = "/";
            for (const auto& part : parts) {
                out += part + "/";
            }
            return out;
        }

        std::string lowered(std::string_view text) {
            return detail::asciiLowered(text);
        }

        std::optional<std::string> fieldOf(const SymbolInstanceItem& symbol, std::string_view name) {
            const auto found = std::ranges::find(symbol.properties, name, &schematic::Property::name);
            return found == symbol.properties.end() ? std::nullopt : std::optional(found->text.text);
        }

        std::optional<std::string> footprintField(const FootprintInstanceItem& footprint, std::string_view name) {
            const board::FootprintProperty* field = detail::footprintField(footprint.footprint, name);
            return field != nullptr ? std::optional(field->attributes.text.text) : std::nullopt;
        }

        bool mandatoryField(std::string_view name) {
            return name == "Reference" || name == "Value" || name == "Footprint" || name == "Datasheet" || name == "Description";
        }

        bool hasAtom(const StringList& atoms, std::string_view atom) {
            return std::ranges::find(atoms, atom) != atoms.end();
        }

        /// The size of a new field's and label's text, in millimetres: the
        /// project's default text size, 50 mil without one.
        double newTextSize(const Environment& environment) {
            constexpr double mil = 0.0254;
            if (environment.project != nullptr) {
                const auto& settings = environment.project->schematicSettings();
                if (settings && settings->drawing && settings->drawing->defaultTextSize) {
                    return *settings->drawing->defaultTextSize * mil;
                }
            }
            return 50.0 * mil;
        }

        /// The angle of a label at a pin, its text running away from the
        /// symbol's body: against the pin's direction in its library, placed
        /// as the symbol is.
        double labelAngle(const detail::ResolvedSymbol& resolved, const detail::ResolvedPin& pin) {
            if (pin.library == nullptr || !pin.library->at) {
                return 0.0;
            }
            const double radians = pin.library->at->angle.radians();
            // Library coordinates have y up; the matrix takes them to the page's.
            const Point2d origin = geo::transformPoint(resolved.matrix, Point2d(0.0, 0.0));
            const Point2d toward = geo::transformPoint(resolved.matrix, Point2d(std::cos(radians), std::sin(radians)));
            const double dx = origin.x() - toward.x();
            const double dy = origin.y() - toward.y();
            if (std::abs(dx) >= std::abs(dy)) {
                return dx >= 0.0 ? 0.0 : 180.0;
            }
            return dy < 0.0 ? 90.0 : 270.0;
        }

        bool holdsVariable(const std::string& text) {
            return text.find("${") != std::string::npos;
        }

        /// The number of sheets in an instance path.
        std::size_t depthOf(const std::string& path) {
            return static_cast<std::size_t>(std::ranges::count(path, '/'));
        }

        /// The short name of a board net: what follows its last `/`.
        std::string shortName(const std::string& net) {
            const std::size_t slash = net.rfind('/');
            return slash == std::string::npos ? net : net.substr(slash + 1);
        }

        /// A pin whose connection is to take another name.
        struct Rename {
            std::size_t placement = 0;
            std::size_t sub = 0;
            std::string pad;
            std::string current;
            std::string wanted;
        };

        /// The node of a design's graph that is pin `sub` of the symbol at
        /// `item` on page `page`.
        std::optional<std::size_t> pinNode(const detail::SchematicGraph& graph, std::size_t page, std::size_t item, std::size_t sub) {
            const auto& nodes = graph.pages[page].nodes;
            for (std::size_t at = 0; at < nodes.size(); ++at) {
                if (nodes[at].kind == detail::NodeKind::Pin && nodes[at].item == item && nodes[at].sub == sub) {
                    return at;
                }
            }
            return std::nullopt;
        }

        std::optional<Point2d> portOf(const detail::SchematicGraph& graph, std::size_t page, std::size_t node) {
            for (const auto& port : graph.pages[page].ports) {
                if (port.node == node) {
                    return port.where;
                }
            }
            return std::nullopt;
        }

        /// `definition` with its pins numbered `a` and `b` swapping places
        /// and lengths: for each body style, the first pin of each number
        /// among the bodies of unit `unit` and those common to every unit.
        /// None when no body style has both.
        std::optional<Symbol> pinsExchanged(const Symbol& definition, const std::string& a, const std::string& b, std::int64_t unit) {
            Symbol out = definition;
            std::map<std::int64_t, std::pair<schematic::LibraryPin*, schematic::LibraryPin*>> byStyle;
            for (auto& child : out.items()) {
                auto* body = qicad::getIf<schematic::SymbolBody>(&child);
                const auto unitAndStyle = body != nullptr ? schematic::bodyUnitAndStyle(out, *body) : std::nullopt;
                if (!unitAndStyle || (unitAndStyle->first != 0 && unitAndStyle->first != unit)) {
                    continue;
                }
                auto& [first, second] = byStyle[unitAndStyle->second];
                for (auto& item : body->items) {
                    if (auto* pin = std::get_if<schematic::LibraryPin>(&item); pin != nullptr && pin->number) {
                        if (pin->number->text.text == a && first == nullptr) {
                            first = pin;
                        } else if (pin->number->text.text == b && second == nullptr) {
                            second = pin;
                        }
                    }
                }
            }
            bool any = false;
            for (auto& [style, pins] : byStyle) {
                if (pins.first != nullptr && pins.second != nullptr) {
                    std::swap(pins.first->at, pins.second->at);
                    std::swap(pins.first->length, pins.second->length);
                    any = true;
                }
            }
            return any ? std::optional(std::move(out)) : std::nullopt;
        }

        /// Whether `symbol`'s stored instances say it is shared: more than
        /// one sheet path, or a project other than `projectName` (any, when
        /// that is empty).
        bool sharedInstances(const SymbolInstanceItem& symbol, const std::string& projectName) {
            std::set<std::string> paths;
            for (const auto& project : symbol.instances) {
                if (!project.name.empty() && project.name != projectName) {
                    return true;
                }
                for (const auto& each : project.paths) {
                    paths.insert(each.path);
                }
            }
            return paths.size() > 1;
        }

        /// Whether a pin of `symbol` can take part in a pin swap: not a
        /// power input of a power symbol, nor a hidden one of another.
        bool swappablePin(const detail::ResolvedSymbol& symbol, const detail::ResolvedPin& pin) {
            if (pin.type != schematic::PinElectricalType::PowerIn) {
                return true;
            }
            const bool power = symbol.definition != nullptr && symbol.definition->power();
            const bool hidden = pin.library != nullptr && pin.library->hide.value_or(false);
            return !power && !hidden;
        }

    }  // namespace

    Result<schematic::BoardUpdateReport> Schematic::updateFromBoard(const Board& board, const Environment& environment,
                                                                    const schematic::BoardUpdateOptions& options) {
        if (options.relinkByReference) {
            return failure(ErrorCode::InvalidArgument, "relinking by reference changes the board too, so needs it to be changeable");
        }
        // The board is not changed without relinking.
        return updateFromBoard(const_cast<Board&>(board), environment, options);
    }

    Result<schematic::BoardUpdateReport> Schematic::updateFromBoard(Board& board, const Environment& environment,
                                                                    const schematic::BoardUpdateOptions& options) {
        if (options.dryRun) {
            Schematic copy{*this};
            Environment separate = environment;
            separate.schematicCache = environment.schematicCache ? std::make_shared<SchematicCache>(*environment.schematicCache)
                                                                 : std::make_shared<SchematicCache>();
            schematic::BoardUpdateOptions applied = options;
            applied.dryRun = false;
            applied.relinkByReference = false;
            auto report = copy.updateFromBoard(board, separate, applied);
            if (!report) {
                return report;
            }
            report->applied = false;
            report->sheets.clear();
            if (options.relinkByReference) {
                board::SchematicUpdateOptions relink;
                relink.relinkByReference = true;
                relink.replaceFootprints = false;
                relink.deleteUnusedFootprints = false;
                relink.groupFootprints = false;
                relink.updateFields = false;
                relink.removeExtraFields = false;
                relink.dryRun = true;
                auto relinked = board.updateFromSchematic(*this, environment, relink);
                if (!relinked) {
                    return std::unexpected(std::move(relinked.error()));
                }
                report->board = std::move(*relinked);
            }
            return report;
        }

        auto read = detail::ProjectSheets::read(*this, environment);
        if (!read) {
            return std::unexpected(std::move(read.error()));
        }
        detail::ProjectSheets& project = *read;
        schematic::BoardUpdateReport report;
        report.warnings = detail::updateWarnings(project.warnings);

        // Every placed symbol on every use, a sheet placed twice with one
        // UUID being one use.
        std::vector<Use> uses;
        std::set<std::pair<const Schematic*, std::string>> seen;
        for (std::size_t page = 0; page < project.pages.size(); ++page) {
            const detail::SchematicPage& here = project.pages[page];
            if (!seen.emplace(here.document, here.sheet.path).second) {
                continue;
            }
            const std::string prefix = uuidPrefix(project.pages, page);
            const auto& list = here.document->items();
            for (std::size_t item = 0; item < list.size(); ++item) {
                const auto* symbol = qicad::getIf<SymbolInstanceItem>(&list[item]);
                if (symbol == nullptr || !symbol->uuid()) {
                    continue;
                }
                Use use{page, project.fileOf.at(here.document), item, prefix + symbol->uuid()->str(), {}, symbol->unit.value_or(1)};
                const std::string recorded = schematic::SymbolUse(*symbol, here.sheet.path, project.projectName).field("Reference", true);
                use.reference = here.packageReferenceOf(*symbol, recorded);
                use.own = here.referenceOf(*symbol, recorded);
                use.suffix = here.referenceSuffix;
                use.packageSuffix = use.reference.substr(std::min(here.baseOf(*symbol, recorded).size(), use.reference.size()));
                for (const auto& each : symbol->instances) {
                    for (const auto& instance : each.paths) {
                        if (instance.path == here.sheet.path && instance.unit) {
                            use.unit = *instance.unit;
                        }
                    }
                }
                if (use.reference.starts_with('#')) {
                    continue;
                }
                uses.push_back(std::move(use));
            }
        }
        // Components: the uses sharing a reference (an unannotated one alone).
        std::map<std::string, std::vector<std::size_t>> components;
        std::map<std::string, std::size_t> usesByPath;
        for (std::size_t at = 0; at < uses.size(); ++at) {
            const std::string key = uses[at].reference.ends_with('?') ? "?" + uses[at].path : lowered(uses[at].reference);
            components[key].push_back(at);
            usesByPath.try_emplace(uses[at].path, at);
        }
        const auto componentOf = [&](std::size_t use) -> const std::vector<std::size_t>& {
            const std::string key = uses[use].reference.ends_with('?') ? "?" + uses[use].path : lowered(uses[use].reference);
            return components.at(key);
        };

        // Footprints matched to components, by the key of their first use;
        // of two with one key, the first.
        struct Match {
            const FootprintInstanceItem* footprint = nullptr;
            std::size_t use = 0;
        };
        std::vector<Match> matches;
        std::set<std::string> matchedKeys;
        for (const auto& item : board.items()) {
            const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item);
            if (footprint == nullptr || hasAtom(footprint->footprint.attributes, "board_only")) {
                continue;
            }
            const std::string reference = footprintField(*footprint, "Reference").value_or("");
            std::optional<std::size_t> use;
            if (options.relinkByReference) {
                const auto found = components.find(lowered(reference));
                if (found != components.end() && !reference.ends_with('?')) {
                    use = found->second.front();
                }
            } else if (footprint->path) {
                if (const auto found = usesByPath.find(*footprint->path); found != usesByPath.end()) {
                    use = found->second;
                }
            }
            if (!use) {
                report.warnings.push_back(warning(std::format("{}: no symbol matches the footprint", detail::footprintName(*footprint)), reference));
                continue;
            }
            const std::vector<std::size_t>& component = componentOf(*use);
            const std::string key = uses[component.front()].path;
            if (!matchedKeys.insert(key).second) {
                report.warnings.push_back(
                    warning(std::format("{}: another footprint already matches its symbol, so this one is not used", detail::footprintName(*footprint)),
                            reference));
                continue;
            }
            matches.push_back({footprint, *use});
        }
        // Applied in order of sheet depth, then sheet path, then symbol UUID,
        // a later write to a shared symbol overwriting an earlier.
        std::ranges::stable_sort(matches, [&](const Match& a, const Match& b) {
            const std::string& first = project.pages[uses[a.use].page].sheet.path;
            const std::string& second = project.pages[uses[b.use].page].sheet.path;
            if (depthOf(first) != depthOf(second)) {
                return depthOf(first) < depthOf(second);
            }
            if (first != second) {
                return first < second;
            }
            return uses[a.use].path < uses[b.use].path;
        });

        const auto changeOf = [&](BoardUpdateAction action, const Use& use, std::string type, const std::optional<Uuid>& uuid, std::string name,
                                  std::string field, std::optional<std::string> before, std::optional<std::string> after) {
            const detail::ProjectSheets::File& file = project.files[use.file];
            const detail::SchematicPage& page = project.pages[use.page];
            return BoardUpdateChange{action,          file.document == this ? std::nullopt : file.path,
                                     std::move(type), uuid,
                                     page.sheet.path, page.sheetPath,
                                     std::move(name), std::move(field),
                                     std::move(before), std::move(after)};
        };
        const auto symbolAt = [&](const Use& use) -> SymbolInstanceItem& {
            return qicad::get<SymbolInstanceItem>(project.editable(project.files[use.file], use.item));
        };
        const auto symbolAsIs = [&](const Use& use) -> const SymbolInstanceItem& {
            return qicad::get<SymbolInstanceItem>(project.itemOf(project.files[use.file], use.item));
        };
        const auto usesOfSheet = [&](const Use& use) {
            return std::ranges::count_if(project.pages, [&](const detail::SchematicPage& page) { return page.document == project.pages[use.page].document; });
        };
        // A symbol's Reference text and unit are those of its ordinal use, the
        // first of its sheet in the hierarchy, else of its first record.
        const auto settleOrdinal = [&](const Use& use, SymbolInstanceItem& symbol) {
            const auto first = std::ranges::find_if(project.pages, [&](const detail::SchematicPage& page) { return page.document == project.pages[use.page].document; });
            const schematic::SymbolSheetInstance* ordinal = nullptr;
            for (const auto& each : symbol.instances) {
                for (const auto& instance : each.paths) {
                    if (ordinal == nullptr || (first != project.pages.end() && instance.path == first->sheet.path && ordinal->path != first->sheet.path)) {
                        ordinal = &instance;
                    }
                }
            }
            if (ordinal == nullptr) {
                return;
            }
            if (ordinal->reference) {
                if (const auto field = std::ranges::find(symbol.properties, "Reference", &schematic::Property::name); field != symbol.properties.end()) {
                    field->text.text = *ordinal->reference;
                }
            }
            if (ordinal->unit) {
                symbol.unit = *ordinal->unit;
            }
        };
        const double textSize = newTextSize(project.environment);

        // References, values, footprints, attributes and fields.
        for (const Match& match : matches) {
            const FootprintInstanceItem& footprint = *match.footprint;
            const std::vector<std::size_t>& component = componentOf(match.use);
            const std::string oldReference = uses[match.use].reference;
            // Each placed symbol once, though its sheet is used more than once.
            std::vector<std::size_t> symbols;
            std::set<std::pair<std::size_t, std::size_t>> placed;
            for (const std::size_t at : component) {
                if (placed.emplace(uses[at].file, uses[at].item).second) {
                    symbols.push_back(at);
                }
            }
            if (options.references && !options.relinkByReference) {
                const std::string reference = footprintField(footprint, "Reference").value_or("");
                if (!reference.empty() && reference != oldReference) {
                    for (const std::size_t at : component) {
                        const Use& use = uses[at];
                        if (uses[at].reference != oldReference || holdsVariable(fieldOf(symbolAsIs(use), "Reference").value_or(""))) {
                            continue;
                        }
                        SymbolInstanceItem& symbol = symbolAt(use);
                        const std::string& path = project.pages[use.page].sheet.path;
                        auto& projects = symbol.instances;
                        const auto isUse = [&path](const schematic::SymbolSheetInstance& instance) { return instance.path == path; };
                        const auto [own, index] = project.recordOf(projects, path, isUse);
                        // A unit on a sheet of another suffix than its package's records its own.
                        const std::string base = detail::withoutReferenceSuffix(reference, use.packageSuffix);
                        projects[own].paths[index].reference = use.suffix != use.packageSuffix && (use.packageSuffix.empty() || base != reference)
                                                                   ? detail::withReferenceSuffix(base, use.suffix)
                                                                   : reference;
                        if (!projects[own].paths[index].unit) {
                            projects[own].paths[index].unit = use.unit;
                        }
                        settleOrdinal(use, symbol);
                        report.changes.push_back(changeOf(BoardUpdateAction::Change, use, "SymbolInstance", symbol.uuid(), oldReference, "Reference",
                                                          oldReference, reference));
                    }
                }
            }
            const auto setText = [&](std::size_t at, const std::string& name, const std::string& value) {
                const SymbolInstanceItem& was = symbolAsIs(uses[at]);
                const auto field = std::ranges::find(was.properties, name, &schematic::Property::name);
                if (field == was.properties.end()) {
                    SymbolInstanceItem& symbol = symbolAt(uses[at]);
                    schematic::Property made;
                    made.name = name;
                    made.position = geo::RigidTransform(symbol.position().position, Angled::degrees(0.0));
                    made.text.text = value;
                    made.text.font.height = textSize;
                    made.text.font.width = textSize;
                    made.text.hidden = true;
                    symbol.properties.push_back(std::move(made));
                    report.changes.push_back(changeOf(BoardUpdateAction::AddField, uses[at], "SymbolInstance", symbol.uuid(), oldReference, name,
                                                      std::nullopt, value));
                    return;
                }
                if (field->text.text == value || holdsVariable(field->text.text)) {
                    return;
                }
                SymbolInstanceItem& symbol = symbolAt(uses[at]);
                auto& text = std::ranges::find(symbol.properties, name, &schematic::Property::name)->text.text;
                report.changes.push_back(changeOf(BoardUpdateAction::Change, uses[at], "SymbolInstance", symbol.uuid(), oldReference, name, text, value));
                text = value;
            };
            for (const std::size_t at : symbols) {
                if (options.values) {
                    setText(at, "Value", footprintField(footprint, "Value").value_or(""));
                }
                if (options.footprints) {
                    setText(at, "Footprint", footprint.footprint.libraryId);
                }
                if (options.attributes) {
                    const SymbolInstanceItem& was = symbolAsIs(uses[at]);
                    const bool dnp = hasAtom(footprint.footprint.attributes, "dnp");
                    const bool inBom = !hasAtom(footprint.footprint.attributes, "exclude_from_bom");
                    const bool inPositionFiles = !hasAtom(footprint.footprint.attributes, "exclude_from_pos_files");
                    if (was.doNotPopulate != dnp || was.inBom != inBom || was.inPositionFiles != inPositionFiles) {
                        SymbolInstanceItem& symbol = symbolAt(uses[at]);
                        const auto flag = [](bool value) { return std::string(value ? "true" : "false"); };
                        if (symbol.doNotPopulate != dnp) {
                            report.changes.push_back(changeOf(BoardUpdateAction::Change, uses[at], "SymbolInstance", symbol.uuid(), oldReference,
                                                              "@doNotPopulate", flag(symbol.doNotPopulate), flag(dnp)));
                            symbol.doNotPopulate = dnp;
                        }
                        if (symbol.inBom != inBom) {
                            report.changes.push_back(changeOf(BoardUpdateAction::Change, uses[at], "SymbolInstance", symbol.uuid(), oldReference,
                                                              "@excludeFromBoM", flag(!symbol.inBom), flag(!inBom)));
                            symbol.inBom = inBom;
                        }
                        if (symbol.inPositionFiles != inPositionFiles) {
                            report.changes.push_back(changeOf(BoardUpdateAction::Change, uses[at], "SymbolInstance", symbol.uuid(), oldReference,
                                                              "@excludeFromPositionFiles", flag(!symbol.inPositionFiles), flag(!inPositionFiles)));
                            symbol.inPositionFiles = inPositionFiles;
                        }
                    }
                }
                if (options.otherFields) {
                    // The footprint's fields but Reference and Value (Footprint
                    // having its own option), and its filters, which are no field.
                    std::vector<std::string> names;
                    for (const auto& name : detail::footprintFieldNames(footprint.footprint)) {
                        if (name != "Reference" && name != "Value" && name != "Footprint" && name != "ki_fp_filters") {
                            names.push_back(name);
                        }
                    }
                    for (const auto& name : names) {
                        setText(at, name, footprintField(footprint, name).value_or(""));
                    }
                    const SymbolInstanceItem& was = symbolAsIs(uses[at]);
                    std::vector<std::string> removed;
                    for (const auto& field : was.properties) {
                        if (!mandatoryField(field.name) && std::ranges::find(names, field.name) == names.end() &&
                            std::ranges::find(removed, field.name) == removed.end()) {
                            removed.push_back(field.name);
                        }
                    }
                    if (!removed.empty()) {
                        SymbolInstanceItem& symbol = symbolAt(uses[at]);
                        for (const auto& name : removed) {
                            report.changes.push_back(changeOf(BoardUpdateAction::RemoveField, uses[at], "SymbolInstance", symbol.uuid(), oldReference,
                                                              name, fieldOf(symbol, name), std::nullopt));
                            std::erase_if(symbol.properties, [&](const schematic::Property& property) { return property.name == name; });
                        }
                    }
                }
            }
        }

        // Net names, from the schematic as it was read.
        if (options.netNames && !matches.empty()) {
            netlist::Options chosen;
            auto made = detail::netlistDesign(*this, project.environment, chosen);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            const detail::NetlistDesign& design = **made;
            const detail::SchematicGraph& graph = design.graph;
            // The project's use of each of the design's pages.
            std::map<std::string, std::size_t> pageOfPath;
            for (std::size_t page = 0; page < project.pages.size(); ++page) {
                pageOfPath.try_emplace(project.pages[page].sheet.path, page);
            }
            std::map<std::pair<std::string, std::size_t>, std::size_t> placementOf;
            for (std::size_t at = 0; at < design.placements.size(); ++at) {
                placementOf.try_emplace({design.pathOf(design.placements[at].page), design.placements[at].item}, at);
            }
            const auto useOfPlacement = [&](std::size_t placement) -> std::optional<std::size_t> {
                const auto& each = design.placements[placement];
                const auto page = pageOfPath.find(design.pathOf(each.page));
                if (page == pageOfPath.end()) {
                    return std::nullopt;
                }
                for (std::size_t at = 0; at < uses.size(); ++at) {
                    if (uses[at].page == page->second && uses[at].item == each.item) {
                        return at;
                    }
                }
                return std::nullopt;
            };

            std::vector<Rename> renames;
            for (const Match& match : matches) {
                // The board's net of each pad number.
                std::map<std::string, std::string> padNets;
                for (const auto& child : match.footprint->footprint.items) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&child); pad != nullptr && !pad->number.empty() && pad->net && !pad->net->name.empty()) {
                        padNets.try_emplace(pad->number, pad->net->name);
                    }
                }
                std::vector<std::size_t> placements;
                for (const std::size_t at : componentOf(match.use)) {
                    const Use& use = uses[at];
                    const auto found = placementOf.find({project.pages[use.page].sheet.path, use.item});
                    if (found != placementOf.end()) {
                        placements.push_back(found->second);
                    }
                }
                // The name the board gives a pin, by its pads, and that it has.
                const auto boardName = [&](std::size_t placement, std::size_t sub) -> std::optional<std::string> {
                    for (const auto& pad : design.pads(placement, sub, std::nullopt)) {
                        if (const auto net = padNets.find(pad); net != padNets.end()) {
                            return shortName(net->second);
                        }
                    }
                    return std::nullopt;
                };
                const auto localName = [&](std::size_t placement, std::size_t sub) {
                    const auto& each = design.placements[placement];
                    const auto* connections = graph.connectivity.sheet(design.pathOf(each.page));
                    if (connections == nullptr) {
                        return std::string();
                    }
                    const auto local = connections->symbolPinLocalNames.find({each.item, sub});
                    return local != connections->symbolPinLocalNames.end() ? local->second : std::string();
                };
                std::vector<Rename> wanted;
                for (const std::size_t placement : placements) {
                    const auto& each = design.placements[placement];
                    if (each.resolved == nullptr) {
                        continue;
                    }
                    for (std::size_t sub = 0; sub < each.resolved->pins.size(); ++sub) {
                        const std::string current = localName(placement, sub);
                        for (const auto& pad : design.pads(placement, sub, std::nullopt)) {
                            const auto net = padNets.find(pad);
                            if (net == padNets.end()) {
                                continue;
                            }
                            const std::string name = shortName(net->second);
                            if (name != current) {
                                wanted.push_back({placement, sub, pad, current, name});
                            }
                            break;
                        }
                    }
                }
                if (wanted.empty()) {
                    continue;
                }

                // Units swapped: the placements whose nets, pin by pin in
                // their unit's order, are what the board gives another's unit,
                // one to one.
                if (options.preferUnitSwaps && placements.size() > 1) {
                    const auto sequence = [&](std::size_t placement, bool onBoard) {
                        std::vector<std::optional<std::string>> out;
                        const auto& each = design.placements[placement];
                        for (std::size_t sub = 0; sub < each.resolved->pins.size(); ++sub) {
                            out.push_back(onBoard ? boardName(placement, sub) : std::optional(localName(placement, sub)));
                        }
                        return out;
                    };
                    std::map<std::size_t, std::size_t> becomes;
                    std::set<std::size_t> taken;
                    for (const std::size_t from : placements) {
                        if (design.placements[from].resolved == nullptr ||
                            std::ranges::none_of(wanted, [&](const Rename& rename) { return rename.placement == from; })) {
                            continue;
                        }
                        const auto current = sequence(from, false);
                        for (const std::size_t to : placements) {
                            if (to == from || taken.contains(to) || design.placements[to].resolved == nullptr) {
                                continue;
                            }
                            if (!current.empty() && sequence(to, true) == current) {
                                becomes.emplace(from, to);
                                taken.insert(to);
                                break;
                            }
                        }
                    }
                    std::set<std::size_t> from;
                    for (const auto& [source, target] : becomes) {
                        from.insert(source);
                    }
                    if (!becomes.empty() && from == taken) {
                        for (const auto& [source, target] : becomes) {
                            const auto use = useOfPlacement(source);
                            if (!use) {
                                continue;
                            }
                            const std::int64_t unit = design.placements[target].unit;
                            SymbolInstanceItem& symbol = symbolAt(uses[*use]);
                            const std::string& path = project.pages[uses[*use].page].sheet.path;
                            auto& projects = symbol.instances;
                            const auto isUse = [&path](const schematic::SymbolSheetInstance& instance) { return instance.path == path; };
                            const auto [own, index] = project.recordOf(projects, path, isUse);
                            auto& record = projects[own].paths[index];
                            if (!record.reference) {
                                record.reference = uses[*use].own;
                            }
                            record.unit = unit;
                            if (!symbol.unit || usesOfSheet(uses[*use]) == 1) {
                                symbol.unit = unit;
                            }
                            settleOrdinal(uses[*use], symbol);
                            report.changes.push_back(changeOf(BoardUpdateAction::SwapUnit, uses[*use], "SymbolInstance", symbol.uuid(), uses[*use].reference,
                                                              "@unit", std::to_string(design.placements[source].unit), std::to_string(unit)));
                            std::erase_if(wanted, [&](const Rename& rename) { return rename.placement == source; });
                        }
                    }
                }

                // Pins swapped: two pins of a symbol, each to take the other's
                // name, change places in the symbol's own cached definition.
                if (options.preferPinSwaps && options.allowUnconstrainedPinSwaps) {
                    std::set<std::size_t> done;
                    for (std::size_t a = 0; a < wanted.size(); ++a) {
                        for (std::size_t b = a + 1; b < wanted.size() && !done.contains(a); ++b) {
                            const Rename& first = wanted[a];
                            const Rename& second = wanted[b];
                            if (done.contains(b) || first.placement != second.placement || first.current.empty() || second.current.empty() ||
                                first.wanted != second.current || second.wanted != first.current) {
                                continue;
                            }
                            const auto use = useOfPlacement(first.placement);
                            if (!use) {
                                continue;
                            }
                            const SymbolInstanceItem& was = symbolAsIs(uses[*use]);
                            // Edited independently: its instances name one sheet path, in this project.
                            if (sharedInstances(was, project.projectName)) {
                                continue;
                            }
                            // The pins are found by the pads' numbers, as they are.
                            const auto& each = design.placements[first.placement];
                            const auto pinNumbered = [&](const std::string& number) -> const detail::ResolvedPin* {
                                const auto found = std::ranges::find(each.resolved->pins, number, &detail::ResolvedPin::number);
                                return found == each.resolved->pins.end() ? nullptr : &*found;
                            };
                            const detail::ResolvedPin* foundA = pinNumbered(first.pad);
                            const detail::ResolvedPin* foundB = pinNumbered(second.pad);
                            if (foundA == nullptr || foundB == nullptr || foundA == foundB || !swappablePin(*each.resolved, *foundA) || !swappablePin(*each.resolved, *foundB)) {
                                continue;
                            }
                            const std::string& pinA = foundA->number;
                            const std::string& pinB = foundB->number;
                            detail::ProjectSheets::File& file = project.files[uses[*use].file];
                            if (!file.librarySymbols) {
                                file.librarySymbols = file.document->librarySymbols();
                            }
                            auto& cache = *file.librarySymbols;
                            const std::string cachedName = was.libraryName.value_or(was.libraryId);
                            const auto entryNamed = [&cache](std::string_view name) {
                                return std::ranges::find_if(cache, [name](const schematic::LibraryEntry& entry) {
                                    const auto* definition = std::get_if<Symbol>(&entry);
                                    return definition != nullptr && definition->libraryId() == name;
                                });
                            };
                            const auto entry = entryNamed(cachedName);
                            if (entry == cache.end()) {
                                continue;
                            }
                            auto swapped = pinsExchanged(std::get<Symbol>(*entry), pinA, pinB, each.unit);
                            if (!swapped) {
                                continue;
                            }
                            // Its own definition: edited in place if no other
                            // symbol of the file uses it, else cached anew.
                            const auto& items = file.document->items();
                            const bool shared = std::ranges::any_of(items, [&](const schematic::Item& item) {
                                const auto* other = qicad::getIf<SymbolInstanceItem>(&item);
                                return other != nullptr && other->uuid() != was.uuid() && other->libraryName.value_or(other->libraryId) == cachedName;
                            });
                            SymbolInstanceItem& symbol = symbolAt(uses[*use]);
                            if (!shared) {
                                *entry = std::move(*swapped);
                            } else {
                                // An equivalent copy cached already, under
                                // the first free ITEM-NAME_N, is reused.
                                const auto renamedAs = [&](const std::string& name) {
                                    Symbol renamed = *swapped;
                                    for (auto& child : renamed.items()) {
                                        if (auto* body = qicad::getIf<schematic::SymbolBody>(&child)) {
                                            if (const auto unitAndStyle = schematic::bodyUnitAndStyle(renamed, *body)) {
                                                body->name = std::format("{}_{}_{}", name, unitAndStyle->first, unitAndStyle->second);
                                            }
                                        }
                                    }
                                    renamed.setLibraryId(name);
                                    return renamed;
                                };
                                const std::string stem = symbolLibraries::splitLibraryId(was.libraryId).item;
                                std::string name;
                                for (std::size_t n = 1;; ++n) {
                                    name = std::format("{}_{}", stem, n);
                                    const auto there = entryNamed(name);
                                    if (there == cache.end()) {
                                        cache.emplace_back(renamedAs(name));
                                        break;
                                    }
                                    if (std::get<Symbol>(*there) == renamedAs(name)) {
                                        break;
                                    }
                                }
                                symbol.libraryName = name;
                            }
                            report.changes.push_back(changeOf(BoardUpdateAction::SwapPins, uses[*use], "SymbolInstance", symbol.uuid(), uses[*use].reference,
                                                              "@pins", std::format("{} {}", pinA, pinB), std::format("{} {}", pinB, pinA)));
                            done.insert(a);
                            done.insert(b);
                        }
                    }
                    std::vector<Rename> rest;
                    for (std::size_t at = 0; at < wanted.size(); ++at) {
                        if (!done.contains(at)) {
                            rest.push_back(std::move(wanted[at]));
                        }
                    }
                    wanted = std::move(rest);
                }
                renames.insert(renames.end(), wanted.begin(), wanted.end());
            }

            // The rest rename what names each connection, request by request.
            std::map<std::size_t, std::string> islandNames;
            for (const Rename& rename : renames) {
                const auto& placement = design.placements[rename.placement];
                const auto node = pinNode(graph, placement.page, placement.item, rename.sub);
                const auto use = useOfPlacement(rename.placement);
                if (!node || !use) {
                    continue;
                }
                const std::size_t island = graph.islandOf(placement.page, *node);
                const auto named = islandNames.find(island);
                const std::string current = named != islandNames.end() ? named->second : rename.current;
                if (current == rename.wanted) {
                    continue;
                }
                // First what names the pin's own piece of wire; a power pin
                // there cannot be renamed.  An ordinary pin (or nothing)
                // there falls back on what names the whole connection, if it
                // is a label or power pin as strong as a local label.
                const auto pageOfClaim = [&](const detail::NameClaim& claim) { return pageOfPath.find(design.pathOf(claim.page)); };
                const auto& driver = graph.islandDriver[island];
                const detail::NameClaim* claim = driver && !graph.claims[*driver].synthetic ? &graph.claims[*driver] : nullptr;
                if (claim != nullptr && pageOfClaim(*claim) == pageOfPath.end()) {
                    claim = nullptr;
                }
                const auto nodeOfClaim = [&](const detail::NameClaim& each) { return &graph.pages[each.page].nodes[each.node]; };
                if (claim != nullptr && nodeOfClaim(*claim)->kind == detail::NodeKind::Pin) {
                    report.warnings.push_back(
                        warning(std::format("{}: {} is named by a power pin, so cannot be renamed {}", placement.reference, current, rename.wanted),
                                placement.reference));
                    continue;
                }
                bool powerValue = false;
                if (claim == nullptr) {
                    const std::size_t net = graph.netOfIsland[island];
                    const auto& resolved = graph.netDriver[net];
                    const detail::NameClaim* fallback = resolved ? &graph.claims[*resolved] : nullptr;
                    constexpr int localLabel = 5;
                    if (fallback != nullptr && !fallback->synthetic && fallback->priority <= localLabel && pageOfClaim(*fallback) != pageOfPath.end()) {
                        const auto* fallbackNode = nodeOfClaim(*fallback);
                        if (fallbackNode->kind == detail::NodeKind::Label) {
                            claim = fallback;
                        } else if (fallbackNode->kind == detail::NodeKind::Pin) {
                            // A power input, of a power symbol or hidden on
                            // another: its symbol takes the name as its Value.
                            claim = fallback;
                            powerValue = true;
                        }
                    }
                }
                const auto page = claim != nullptr ? pageOfClaim(*claim) : pageOfPath.end();
                const auto* driverNode = claim != nullptr ? nodeOfClaim(*claim) : nullptr;
                islandNames[island] = rename.wanted;
                if (powerValue) {
                    const std::size_t file = project.fileOf.at(project.pages[page->second].document);
                    Use at{page->second, file, driverNode->item, {}, {}, 1};
                    auto& power = qicad::get<SymbolInstanceItem>(project.editable(project.files[file], driverNode->item));
                    const auto value = std::ranges::find(power.properties, "Value", &schematic::Property::name);
                    if (value == power.properties.end() || holdsVariable(value->text.text)) {
                        continue;
                    }
                    const std::string before = value->text.text;
                    value->text.text = rename.wanted;
                    report.changes.push_back(changeOf(BoardUpdateAction::RenameNet, at, "SymbolInstance", power.uuid(), before, "Value", before, rename.wanted));
                    continue;
                }
                if (claim != nullptr) {
                    const std::size_t file = project.fileOf.at(project.pages[page->second].document);
                    Use at{page->second, file, driverNode->item, {}, {}, 1};
                    if (driverNode->kind == detail::NodeKind::Label) {
                        auto& label = qicad::get<schematic::TextItem>(project.editable(project.files[file], driverNode->item));
                        const std::string before = label.text.text;
                        label.text.text = rename.wanted;
                        report.changes.push_back(changeOf(BoardUpdateAction::RenameNet, at, "Text", label.uuid(), before, "@text", before, rename.wanted));
                    } else {
                        auto& sheet = qicad::get<schematic::SheetItem>(project.editable(project.files[file], driverNode->item));
                        auto& pin = sheet.pins[driverNode->sub];
                        const std::string before = pin.text.text;
                        pin.text.text = rename.wanted;
                        const auto name = std::ranges::find(sheet.properties, "Sheetname", &schematic::Property::name);
                        report.changes.push_back(changeOf(BoardUpdateAction::RenameNet, at, "Sheet", sheet.uuid(),
                                                          name != sheet.properties.end() ? name->text.text : std::string(), "pin " + before, before, rename.wanted));
                    }
                    continue;
                }
                // A local label at the pin, running away from the symbol.
                const auto where = portOf(graph, placement.page, *node);
                if (!where || placement.resolved == nullptr) {
                    continue;
                }
                schematic::TextItem label{geo::RigidTransform(*where, Angled::degrees(labelAngle(*placement.resolved, placement.resolved->pins[rename.sub])))};
                label.kind = schematic::TextKind::Label;
                label.text.text = rename.wanted;
                label.text.font.height = textSize;
                label.text.font.width = textSize;
                label.uuid() = newUuid();
                project.files[uses[*use].file].added.emplace_back(schematic::TextItemPtr(std::move(label)));
                report.changes.push_back(changeOf(BoardUpdateAction::AddLabel, uses[*use], "Text", std::nullopt, rename.wanted, "@text",
                                                  current.empty() ? std::nullopt : std::optional(current), rename.wanted));
            }
        }

        bool changed = false;
        for (const auto& file : project.files) {
            changed = changed || file.changes();
        }
        if (changed) {
            auto sheets = project.commit("Update schematic from PCB");
            if (!sheets) {
                return std::unexpected(std::move(sheets.error()));
            }
            report.sheets = std::move(*sheets);
            report.applied = true;
        }

        if (options.relinkByReference) {
            board::SchematicUpdateOptions relink;
            relink.relinkByReference = true;
            relink.replaceFootprints = false;
            relink.deleteUnusedFootprints = false;
            relink.groupFootprints = false;
            relink.updateFields = false;
            relink.removeExtraFields = false;
            auto relinked = board.updateFromSchematic(*this, project.environment, relink);
            if (!relinked) {
                return std::unexpected(std::move(relinked.error()));
            }
            report.board = std::move(*relinked);
        }
        detail::placeWarnings(report.warnings, board);
        return report;
    }

}  // namespace qicad
