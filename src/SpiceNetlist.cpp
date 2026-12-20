/// @file
/// The SPICE circuit and subcircuit exports of a schematic hierarchy, as
/// `docs/SPICE Netlist Export.md` describes them: each simulated component's
/// model written as an element, with the model definitions and libraries it
/// needs, the schematic's own directives, and for a subcircuit its ports.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Netlist.hpp"
#include "Detail/Paths.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/Spice.hpp"
#include "Detail/SpiceExpansion.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    namespace {

        bool sameText(std::string_view a, std::string_view b) { return asciiLowered(a) == asciiLowered(b); }

        bool allDigits(std::string_view text) { return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }); }

        /// The names of the fields a model can be described by.
        constexpr const char* simulationFields[] = {
            "Sim.Device",      "Sim.Type",        "Sim.Library",         "Sim.Name",              "Sim.Params",     "Sim.Pins",
            "Sim.Enable",      "Sim.NodesFormat", "Sim.Decomposition",   "Sim_Device",            "Sim_Type",       "Sim_Params",
            "Sim_Pins",        "Spice_Primitive", "Spice_Model",         "Spice_Node_Sequence",   "Spice_Netlist_Enabled", "Spice_Lib_File",
        };

        /// An automatic net name, which an explicit one is preferred to.
        bool automaticName(std::string_view name) { return name.empty() || name.starts_with("Net-") || name.starts_with("unconnected-"); }

        /// A component's terminal: a pad of one of its pins, on a net.
        struct Terminal {
            std::string pad;
            std::string pin;
            /// Its net (an index into the connectivity's nets), if it has one.
            std::optional<std::size_t> net;
        };

        /// The value of `name` among `parameters`, the last assignment
        /// winning; none when absent or empty.
        std::optional<std::string> valueOf(const std::vector<SimParameter>& parameters, std::string_view name) {
            std::optional<std::string> out;
            for (const auto& p : parameters) {
                if (sameText(p.name, name)) {
                    out = p.value;
                }
            }
            if (out && out->empty()) {
                return std::nullopt;
            }
            return out;
        }

        /// `parameters`, each name once: in the place of its first
        /// assignment, with its last value.
        std::vector<SimParameter> lastAssignments(const std::vector<SimParameter>& parameters) {
            std::vector<SimParameter> out;
            for (const auto& p : parameters) {
                const auto found = std::ranges::find_if(out, [&](const SimParameter& q) { return sameText(q.name, p.name); });
                if (found == out.end()) {
                    out.push_back(p);
                } else {
                    found->value = p.value;
                }
            }
            return out;
        }

        /// Whether a flag's value sets it.
        bool flagSet(std::string_view value) {
            if (sameText(value, "on") || sameText(value, "true") || sameText(value, "yes")) {
                return true;
            }
            const auto number = spiceNumberValue(value);
            return number && *number != 0.0;
        }

        bool isFlagName(std::string_view name) { return sameText(name, "off") || sameText(name, "thermal") || sameText(name, "xpart"); }

        /// A field name as SPICE spells it: without a trailing underscore.
        std::string spiceParameterName(std::string name) {
            if (name.size() > 1 && name.back() == '_') {
                name.pop_back();
            }
            return name;
        }

        std::string forwardSlashes(std::string text) {
            std::ranges::replace(text, '\\', '/');
            return text;
        }

        std::string_view direction(std::optional<schematic::LabelShape> shape) {
            using S = schematic::LabelShape;
            switch (shape.value_or(S::Passive)) {
                case S::Input: return "input";
                case S::Output: return "output";
                case S::Bidirectional: return "inout";
                case S::TriState: return "tristate";
                default: return "passive";
            }
        }

        /// UTF-8 text with only its ASCII letters and digits kept, each other
        /// byte as `_` and two capital hexadecimal digits.
        std::string encodedName(std::string_view text) {
            std::string out;
            for (const char c : text) {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
                    out += c;
                } else {
                    out += std::format("_{:02X}", static_cast<unsigned char>(c));
                }
            }
            return out;
        }

        /// A subcircuit's port: its name in the header, its name on the
        /// terminals, and its direction.
        struct Port {
            std::string header;
            std::string terminal;
            std::string_view direction;
        };

        /// One of a model's terminals, once its element is written: its name,
        /// the component's terminal (an index) it is assigned, and which of a
        /// repeated model's copies it is of, from 1.
        struct ModelTerminal {
            std::string name;
            std::optional<std::size_t> terminal;
            std::size_t copy = 0;
        };

        /// An element line written for a component: its name, its nets and the
        /// model terminal (an index) each is of, and what follows them.
        struct WrittenElement {
            /// Where it is, when not at the component's reference.
            std::string path;
            std::string name;
            std::vector<std::string> nets;
            std::vector<std::optional<std::size_t>> terminals;
            std::string rest;
        };

        /// A component collected for simulation (disabled ones too).
        struct Item {
            std::size_t representative;
            std::vector<std::size_t> units;
            std::vector<Terminal> terminals;
            SimulationInputs inputs;
            SimulationModel model;
            /// What element() makes of it.
            std::vector<ModelTerminal> modelTerminals;
            std::vector<WrittenElement> written;
        };

        /// Writes the SPICE netlist of a design.
        class SpiceWriter {
        public:
            SpiceWriter(const NetlistDesign& design, const netlist::Options& options)
            : _design(design), _options(options.spice), _subcircuit(options.format == netlist::Format::SpiceModel),
              _libraries(design.active, options.spice.embeddedFileDirectory)
            {}

            Result<SpiceFiles> write() {
                if (auto selected = selectPages(); !selected) {
                    return std::unexpected(selected.error());
                }
                findPinNets();
                findEmbeddedFiles();
                if (_subcircuit) {
                    findPorts();
                }
                for (const std::size_t i : representatives(_pages)) {
                    // Those excluded, and those whose model cannot be made
                    // (errors), are left out.
                    if (_design.placements[i].active.excludeFromSim) {
                        continue;
                    }
                    Item item = itemOf(i);
                    auto model = simulationModel(item.inputs, _libraries);
                    if (!model) {
                        fail(_design.placements[i].reference, model.error());
                    } else if (*model) {
                        item.model = std::move(**model);
                        _items.push_back(std::move(item));
                    }
                }
                for (const auto& item : _items) {
                    if (const auto name = probeName(item)) {
                        _probes.push_back(*name);
                    }
                    includeLibraries(item);
                }
                for (auto& item : _items) {
                    if (item.model.disabled) {
                        continue;
                    }
                    if (auto written = element(item); !written) {
                        fail(_design.placements[item.representative].reference, written.error());
                    }
                }
                // The libraries' own problems (includes they lack) once each
                // model is loaded, their other models used.
                const auto problems = _libraries.problems();
                _errors.insert(_errors.end(), problems.begin(), problems.end());
                directives();

                SpiceFiles out;
                out.files.text = text();
                out.files.warnings = _design.warnings;
                out.files.warnings.insert(out.files.warnings.end(), _warnings.begin(), _warnings.end());
                out.errors = std::move(_errors);
                return out;
            }

            /// Every component's model, as write() has them: made in the same
            /// order by the same functions, then expanded from the elements
            /// written.
            std::vector<simulation::ComponentModel> models(const std::optional<StringList>& references) {
                (void)selectPages();
                findPinNets();
                findEmbeddedFiles();
                // Those on sheets excluded from simulation too, after the
                // rest: the first unit met represents a component.
                std::vector<std::size_t> pages = _pages;
                for (std::size_t page = 0; page < _design.pages.size(); ++page) {
                    if (std::ranges::find(_pages, page) == _pages.end()) {
                        pages.push_back(page);
                    }
                }
                std::vector<simulation::ComponentModel> out;
                // Which of `out` each item is.
                std::vector<std::size_t> places;
                for (const std::size_t i : representatives(pages)) {
                    const NetlistPlacement& p = _design.placements[i];
                    Item item = itemOf(i);
                    simulation::ComponentModel& entry = out.emplace_back();
                    entry.reference = p.reference;
                    for (const std::size_t unit : item.units) {
                        entry.symbolPaths.push_back(_design.uuidPrefix(_design.placements[unit].page) + _design.placements[unit].uuid);
                    }
                    if (p.active.excludeFromSim) {
                        entry.status = simulation::Status::Excluded;
                        continue;
                    }
                    auto model = simulationModel(item.inputs, _libraries);
                    if (!model) {
                        if (simulationDisabled(item.inputs)) {
                            entry.status = simulation::Status::Excluded;
                            continue;
                        }
                        const auto field = [&](const char* name) {
                            const auto found = item.inputs.fields.find(name);
                            return found == item.inputs.fields.end() ? std::string() : found->second;
                        };
                        entry.status = simulation::Status::Error;
                        entry.error = model.error();
                        entry.device = field("Sim.Device");
                        entry.type = field("Sim.Type");
                        entry.modelName = field("Sim.Name");
                        if (const std::string library = field("Sim.Library"); !library.empty()) {
                            entry.library = simulation::Library{library, {}, {}};
                            if (auto found = _libraries.resolve(library, std::nullopt, item.inputs.embeddedFiles)) {
                                entry.library->path = std::move(*found);
                            }
                        }
                        continue;
                    }
                    if (!*model) {
                        continue;
                    }
                    item.model = std::move(**model);
                    places.push_back(out.size() - 1);
                    _items.push_back(std::move(item));
                }
                for (std::size_t k = 0; k < _items.size(); ++k) {
                    Item& item = _items[k];
                    simulation::ComponentModel& entry = out[places[k]];
                    entry.status = item.model.disabled ? simulation::Status::Excluded : simulation::Status::Resolved;
                    if (!item.model.disabled) {
                        if (auto written = element(item); !written) {
                            entry.status = simulation::Status::Error;
                            entry.error = written.error();
                        }
                    }
                }
                describe(references, places, out);
                if (references) {
                    std::erase_if(out, [&](const simulation::ComponentModel& entry) { return !listed(*references, entry.reference); });
                }
                std::ranges::stable_sort(out, [](const simulation::ComponentModel& a, const simulation::ComponentModel& b) {
                    return naturalCompare(a.reference, b.reference, true) < 0;
                });
                return out;
            }

        private:
            const NetlistDesign& _design;
            const netlist::SpiceOptions& _options;
            bool _subcircuit;
            SpiceLibraries _libraries;
            /// The pages exported, in page order: those of the chosen
            /// subtree, less those excluded from simulation.
            std::vector<std::size_t> _pages;
            /// The net of each pin of each placement.
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> _pinNets;
            /// The subcircuit's ports, by full net name.
            std::map<std::string, Port> _ports;
            std::vector<Item> _items;

            /// What is written: includes (library models' by resolved path,
            /// then raw elements' by their `lib` as given), then model
            /// definitions, power probes, directives and elements.
            std::map<std::string, std::string> _includes;
            std::map<std::string, std::string> _rawIncludes;
            std::vector<std::string> _models;
            std::vector<std::string> _probes;
            std::vector<std::string> _directives;
            std::vector<std::string> _elements;
            /// The names of the models this export declares (exactly).
            std::set<std::string> _generatedNames;
            /// The repeat wrappers written, by name.
            std::set<std::string> _wrappers;
            EmbeddedFileSources _embedded;
            int _unnamed = 0;
            std::vector<Error> _warnings;
            std::vector<Error> _errors;

            const schematic::Connectivity& connectivity() const { return _design.graph.connectivity; }

            void warn(const std::string& reference, const Error& error) { _warnings.push_back({error.code, reference + ": " + error.message}); }

            void fail(const std::string& reference, const Error& error) { _errors.push_back({error.code, reference + ": " + error.message}); }

            // --- what is exported -------------------------------------------------------

            Result<void> selectPages() {
                const auto& pages = _design.pages;
                if (_options.currentSheet &&
                    std::ranges::none_of(pages, [&](const SchematicPage& page) { return page.sheet.path == *_options.currentSheet; })) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "the sheet " + *_options.currentSheet + " is not in the hierarchy"});
                }
                for (std::size_t page = 0; page < pages.size(); ++page) {
                    const std::string& path = pages[page].sheet.path;
                    if (_options.currentSheet && path != *_options.currentSheet && !path.starts_with(*_options.currentSheet + "/")) {
                        continue;
                    }
                    if (!_design.sheetFlags(page, _design.variant).excludeFromSim) {
                        _pages.push_back(page);
                    }
                }
                return {};
            }

            void findPinNets() {
                for (std::size_t page = 0; page < _design.pages.size(); ++page) {
                    const GraphPage& graph = _design.graph.pages[page];
                    for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                        if (graph.nodes[n].kind != NodeKind::Pin) {
                            continue;
                        }
                        if (const auto found = _design.placementAt.find({page, graph.nodes[n].item}); found != _design.placementAt.end()) {
                            _pinNets[{found->second, graph.nodes[n].sub}] = _design.graph.netOfIsland[_design.graph.islandOf(page, n)];
                        }
                    }
                }
            }

            /// The hierarchical labels of the exported sheets, the first for
            /// each net: their expanded text in the header, and as SPICE spells
            /// it on the terminals.
            void findPorts() {
                for (const std::size_t page : _pages) {
                    const std::string& path = _design.pathOf(page);
                    const auto& items = _design.documentOf(page).items();
                    const schematic::SheetConnections* sheet = connectivity().sheet(path);
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        const auto* label = qicad::getIf<schematic::TextItem>(&items[i]);
                        if (!label || label->kind != schematic::TextKind::HierarchicalLabel) {
                            continue;
                        }
                        const schematic::ConnectedNet* net = connectivity().netOf(path, i);
                        if (!net || net->name.empty() || _ports.contains(net->name)) {
                            continue;
                        }
                        std::string local;
                        if (sheet) {
                            if (const auto found = sheet->itemLocalNames.find(i); found != sheet->itemLocalNames.end()) {
                                local = found->second;
                            }
                        }
                        const Environment scope = inFieldScope(_design.sheetScope(page), label->properties).withTextScope(netValues(net, local, label->shape));
                        _ports[net->name] = {scope.shownText(decodedBraceEscapes(label->text.text)), spiceNetName(scope.shownText(label->text.text)),
                                             direction(label->shape)};
                    }
                }
            }

            // --- components ------------------------------------------------------------

            /// A placement of each component on `pages`, in page then UUID
            /// order.
            std::vector<std::size_t> representatives(const std::vector<std::size_t>& pages) const {
                std::vector<std::size_t> out;
                std::set<std::string> seen;
                for (const std::size_t page : pages) {
                    std::vector<std::size_t> here;
                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        if (_design.placements[i].page == page) {
                            here.push_back(i);
                        }
                    }
                    std::ranges::stable_sort(here, {}, [&](std::size_t i) -> const std::string& { return _design.placements[i].uuid; });
                    for (const std::size_t i : here) {
                        const NetlistPlacement& p = _design.placements[i];
                        if (p.isVirtual || !p.resolved->definition) {
                            continue;
                        }
                        // A multi-unit component once, its first unit met representing it.
                        if (p.units > 1 && !seen.insert(p.reference).second) {
                            continue;
                        }
                        out.push_back(i);
                    }
                }
                return out;
            }

            /// A component, before its model is made.
            Item itemOf(std::size_t representative) const {
                Item out;
                out.representative = representative;
                out.units = unitsOf(representative);
                out.terminals = terminalsOf(out.units);
                out.inputs = inputsOf(representative, out.units);
                return out;
            }

            /// The placements of a component: its units throughout the
            /// design, outside the exported subtree and on sheets excluded
            /// from simulation too, by unit then UUID.
            std::vector<std::size_t> unitsOf(std::size_t representative) const {
                const NetlistPlacement& rep = _design.placements[representative];
                std::vector<std::size_t> out;
                if (rep.units > 1) {
                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        const NetlistPlacement& p = _design.placements[i];
                        if (p.key == rep.key && !p.isVirtual) {
                            out.push_back(i);
                        }
                    }
                } else {
                    out.push_back(representative);
                }
                std::ranges::stable_sort(out, {}, [&](std::size_t i) { return std::tie(_design.placements[i].unit, _design.placements[i].uuid); });
                return out;
            }

            /// A component's terminals: each pad of each pin of its units, in
            /// natural pad order; one source pin on one pad once, an explicitly
            /// named net preferred.
            std::vector<Terminal> terminalsOf(const std::vector<std::size_t>& units) const {
                std::vector<Terminal> out;
                const auto nameOf = [&](const std::optional<std::size_t>& net) -> std::string_view {
                    return net ? std::string_view(connectivity().nets[*net].name) : std::string_view();
                };
                for (const std::size_t i : units) {
                    const NetlistPlacement& unit = _design.placements[i];
                    for (std::size_t sub = 0; sub < unit.resolved->pins.size(); ++sub) {
                        const auto found = _pinNets.find({i, sub});
                        const std::optional<std::size_t> net = found == _pinNets.end() ? std::nullopt : std::optional<std::size_t>(found->second);
                        const std::string& pin = unit.resolved->pins[sub].number;
                        for (const auto& pad : _design.pads(i, sub, _design.variant)) {
                            const auto same = std::ranges::find_if(out, [&](const Terminal& t) { return t.pad == pad && t.pin == pin; });
                            if (same == out.end()) {
                                out.push_back({pad, pin, net});
                            } else if (automaticName(nameOf(same->net)) && !automaticName(nameOf(net))) {
                                same->net = net;
                            }
                        }
                    }
                }
                std::ranges::stable_sort(out, [](const Terminal& a, const Terminal& b) { return naturalCompare(a.pad, b.pad, true) < 0; });
                return out;
            }

            /// A placement's simulation fields present, as shown.  They are
            /// `Sim.*` and the older names.
            std::map<std::string, std::string> simulationFieldsOf(std::size_t placement) const {
                std::map<std::string, std::string> out;
                for (const char* name : simulationFields) {
                    if (_design.storedField(placement, name, _design.variant)) {
                        out[name] = _design.shownField(placement, name, _design.variant);
                    }
                }
                return out;
            }

            /// What a component's model is made from: its representative's
            /// fields, the simulation fields of its other units anywhere in
            /// the hierarchy, and its units' pins.
            SimulationInputs inputsOf(std::size_t representative, const std::vector<std::size_t>& units) const {
                const NetlistPlacement& rep = _design.placements[representative];
                const auto& variant = _design.variant;
                SimulationInputs out;
                out.reference = rep.reference;
                out.value = _design.shownField(representative, "Value", variant);
                out.fields = simulationFieldsOf(representative);
                out.multiUnit = rep.units > 1;
                if (rep.units > 1) {
                    std::vector<std::size_t> others;
                    for (std::size_t i = 0; i < _design.placements.size(); ++i) {
                        if (i != representative && _design.placements[i].key == rep.key && !_design.placements[i].isVirtual) {
                            others.push_back(i);
                        }
                    }
                    std::ranges::stable_sort(others, {}, [&](std::size_t i) { return std::tie(_design.placements[i].unit, _design.placements[i].uuid); });
                    for (const std::size_t i : others) {
                        out.otherUnits.push_back({_design.shownField(i, "Value", variant), simulationFieldsOf(i)});
                    }
                }
                for (const std::size_t i : units) {
                    for (const auto& pin : _design.placements[i].resolved->pins) {
                        if (std::ranges::find(out.activePins, pin.number) == out.activePins.end()) {
                            out.activePins.push_back(pin.number);
                        }
                    }
                }
                const std::int64_t version = _design.documentOf(rep.page).version();
                for (const auto* pin : definitionPins(*rep.resolved->definition, std::nullopt)) {
                    std::string number = shownPinText(pin->number, version);
                    if (std::ranges::find(out.libraryPins, number) == out.libraryPins.end()) {
                        out.libraryPins.push_back(std::move(number));
                    }
                }
                std::ranges::stable_sort(out.libraryPins, [](const std::string& a, const std::string& b) { return naturalCompare(a, b, true) < 0; });
                out.embeddedFiles = _embedded;
                return out;
            }

            /// The schematic-wide embedded files, which alone embedded
            /// libraries are found in: each sheet file's, as a fresh load reaches
            /// them (the first of a name is found).
            void findEmbeddedFiles() {
                for (const SchematicPage* page : pagesAsWalked(_design.pages)) {
                    const auto* files = &page->document->embeddedFiles();
                    if (std::ranges::find(_embedded, files) == _embedded.end()) {
                        _embedded.push_back(files);
                    }
                }
            }

            /// The name a component's power is probed by: its element's, when
            /// it has two model terminals or more and is not a code model.
            std::optional<std::string> probeName(const Item& item) const {
                const SimulationModel& model = item.model;
                const std::string& reference = _design.placements[item.representative].reference;
                std::string name;
                std::size_t terminals = 0;
                const auto collectedCount = [&] {
                    std::size_t count = 0;
                    for (const auto& assignment : model.pins) {
                        if (allDigits(assignment.modelPin) && assignment.modelPin.size() < 9) {
                            count = std::max<std::size_t>(count, std::stoul(assignment.modelPin));
                        }
                    }
                    return model.pins.empty() ? item.terminals.size() : count;
                };
                switch (model.kind) {
                    case SimulationKind::MutualInductance:
                    case SimulationKind::CodeModel:
                    case SimulationKind::Ibis: return std::nullopt;
                    case SimulationKind::Subcircuit:
                        name = elementName("X", reference);
                        terminals = model.definition ? model.definition->pins.size() : collectedCount();
                        break;
                    case SimulationKind::Raw:
                        name = elementName(model.rawType, reference);
                        terminals = collectedCount();
                        break;
                    case SimulationKind::Fallback:
                        // The terminals made, those without a net among them.
                        name = model.fallbackType ? elementName(model.fallbackType->prefix, reference) : reference;
                        terminals = fallbackTerminals(item).size();
                        break;
                    default:
                        if (!model.type) {
                            return std::nullopt;
                        }
                        name = elementName(model.type->prefix, reference);
                        terminals = madeTerminals(*model.type, item.inputs.libraryPins.size());
                        break;
                }
                if (terminals < 2 || name.starts_with('A') || name.starts_with('a')) {
                    return std::nullopt;
                }
                return name;
            }

            /// The libraries a component's model is from.
            void includeLibraries(const Item& item) {
                const SimulationModel& model = item.model;
                if (model.library) {
                    const std::string key = toGenericUtf8(*model.library);
                    const bool embedded = std::string_view(_libraries.expanded(model.libraryText)).starts_with("kicad_embed://");
                    _includes.try_emplace(key, _options.adjustIncludePaths || embedded ? key : forwardSlashes(_libraries.expanded(model.libraryText)));
                }
                // A raw element's by its `lib` as given, written as the first
                // so given is (so two spellings of a file are two includes,
                // and one a library model has is included again).
                if (model.kind == SimulationKind::Raw && !model.rawLibrary.empty() && !_rawIncludes.contains(model.rawLibrary)) {
                    const std::string& reference = _design.placements[item.representative].reference;
                    const std::string expanded = forwardSlashes(_libraries.expanded(model.rawLibrary));
                    if (!_options.adjustIncludePaths && !expanded.starts_with("kicad_embed://")) {
                        _rawIncludes.emplace(model.rawLibrary, expanded);
                    } else if (auto found = _libraries.resolve(model.rawLibrary, std::nullopt, item.inputs.embeddedFiles)) {
                        _rawIncludes.emplace(model.rawLibrary, toGenericUtf8(*found));
                    } else {
                        warn(reference, found.error());
                        _rawIncludes.emplace(model.rawLibrary, expanded);
                    }
                }
            }

            // --- terminals and nets ----------------------------------------------------------

            /// A terminal's net as SPICE spells it: a port's name, the converted
            /// full name, or a fresh `NC-N` each time for a net with none.
            std::string netName(const Terminal& terminal) {
                if (terminal.net) {
                    const std::string& name = connectivity().nets[*terminal.net].name;
                    if (!name.empty()) {
                        if (const auto port = _ports.find(name); port != _ports.end()) {
                            return port->second.terminal;
                        }
                        return spiceNetName(name);
                    }
                }
                return "NC-" + std::to_string(++_unnamed);
            }

            /// The terminal for symbol pin `number`: the first whose resolved
            /// pad has that number.
            static const Terminal* terminalFor(const std::vector<Terminal>& terminals, const std::string& number) {
                const auto found = std::ranges::find(terminals, number, &Terminal::pad);
                return found == terminals.end() ? nullptr : &*found;
            }

            /// Which symbol pin each model terminal named in `names` is
            /// assigned: by default the library's pins in natural order, then
            /// each explicit assignment (by name or one-based ordinal) in place
            /// of its terminal's.
            static Result<std::vector<std::optional<std::string>>> assigned(const std::vector<std::string>& names, const std::vector<SimPinAssignment>& pins,
                                                                             const std::vector<std::string>& libraryPins) {
                std::vector<std::optional<std::string>> out(names.size());
                for (std::size_t k = 0; k < names.size() && k < libraryPins.size(); ++k) {
                    out[k] = libraryPins[k];
                }
                for (const auto& assignment : pins) {
                    const auto index = namedTerminal(names, assignment.modelPin);
                    if (!index) {
                        return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.Pins: the model has no terminal " + assignment.modelPin});
                    }
                    out[*index] = assignment.symbolPin;
                }
                return out;
            }

            /// The net of the terminal assigned symbol pin `pin`, or a
            /// missing-terminal net when it has none or the pin is not found.
            /// It is recorded as the model's next terminal, `name`.
            std::string netOf(Item& item, const std::string& name, const std::optional<std::string>& pin, int& missing, std::size_t copy = 0) {
                const Terminal* terminal = pin ? terminalFor(item.terminals, *pin) : nullptr;
                item.modelTerminals.push_back({name, terminal ? std::optional(static_cast<std::size_t>(terminal - item.terminals.data())) : std::nullopt, copy});
                return terminal ? netName(*terminal) : "NC-" + item.inputs.reference + "-" + std::to_string(missing++);
            }

            /// The nets of a built-in type's terminals: those it makes for the
            /// symbol's pins (madeTerminals()), each written.
            Result<std::vector<std::string>> netsOf(const SimulationType& type, Item& item, int& missing) {
                const std::vector<std::string> names(type.terminals.begin(),
                                                     type.terminals.begin() + static_cast<std::ptrdiff_t>(madeTerminals(type, item.inputs.libraryPins.size())));
                return netsOf(names, item, missing);
            }

            /// The nets of the terminals named `names`, each written.
            Result<std::vector<std::string>> netsOf(const std::vector<std::string>& names, Item& item, int& missing) {
                auto pins = assigned(names, item.model.pins, item.inputs.libraryPins);
                if (!pins) {
                    return std::unexpected(pins.error());
                }
                std::vector<std::string> out;
                for (std::size_t k = 0; k < names.size(); ++k) {
                    out.push_back(netOf(item, names[k], (*pins)[k], missing));
                }
                return out;
            }

            /// A raw model's terminal ordinal in a `Sim.Pins` model pin: its
            /// leading signed decimal integer (`3x` and `+3` are 3), if
            /// positive.  One too large for a std::size_t is refused.
            static Result<std::optional<std::size_t>> rawOrdinal(std::string_view text) {
                std::size_t i = 0;
                bool negative = false;
                if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
                    negative = text[i++] == '-';
                }
                std::size_t value = 0;
                bool digits = false;
                bool overflow = false;
                constexpr std::size_t most = std::numeric_limits<std::size_t>::max();
                for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
                    const auto digit = static_cast<std::size_t>(text[i] - '0');
                    overflow = overflow || value > (most - digit) / 10;
                    value = overflow ? value : value * 10 + digit;
                    digits = true;
                }
                if (!digits || negative) {
                    return std::optional<std::size_t>{};
                }
                if (overflow) {
                    return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.Pins: the terminal ordinal " + std::string(text) + " is too large"});
                }
                return value == 0 ? std::nullopt : std::optional(value);
            }

            /// The nets of a model whose terminals are its symbol's (raw SPICE).
            /// An explicit mapping's ordinals make the terminals, as many as
            /// the highest, each assigned the pin its last assignment gives
            /// (those none does without a net); another model pin is passed
            /// over.  Without terminals so made, the symbol's in collected order.
            Result<std::vector<std::string>> collectedNets(Item& item, int& missing) {
                std::vector<std::optional<std::string>> pins;
                for (const auto& assignment : item.model.pins) {
                    const auto ordinal = rawOrdinal(assignment.modelPin);
                    if (!ordinal) {
                        return std::unexpected(ordinal.error());
                    }
                    if (*ordinal) {
                        if (**ordinal > pins.max_size()) {
                            return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.Pins: the terminal ordinal " + assignment.modelPin + " is too large"});
                        }
                        pins.resize(std::max(pins.size(), **ordinal));
                        pins[**ordinal - 1] = assignment.symbolPin;
                    }
                }
                std::vector<std::string> out;
                if (pins.empty()) {
                    for (std::size_t k = 0; k < item.terminals.size(); ++k) {
                        item.modelTerminals.push_back({std::to_string(k + 1), k, 0});
                        out.push_back(netName(item.terminals[k]));
                    }
                    return out;
                }
                for (std::size_t k = 0; k < pins.size(); ++k) {
                    out.push_back(netOf(item, std::to_string(k + 1), pins[k], missing));
                }
                return out;
            }

            /// A fallback model's terminal, and the symbol pin assigned it.
            struct FallbackTerminal {
                std::string name;
                std::optional<std::string> pin;
            };

            /// A fallback model's terminals: its built-in type's, if it has
            /// one, as that type makes and maps them (madeTerminals(),
            /// assigned()), except that an explicit assignment naming no
            /// terminal (by name or ordinal among those so far) adds one of
            /// that name.
            static std::vector<FallbackTerminal> fallbackTerminals(const Item& item) {
                const SimulationModel& model = item.model;
                const auto& libraryPins = item.inputs.libraryPins;
                std::vector<std::string> names;
                std::vector<std::optional<std::string>> pins;
                if (const SimulationType* type = model.fallbackType) {
                    for (std::size_t k = 0; k < madeTerminals(*type, libraryPins.size()); ++k) {
                        names.push_back(type->terminals[k]);
                        pins.push_back(k < libraryPins.size() ? std::optional(libraryPins[k]) : std::nullopt);
                    }
                }
                for (const auto& assignment : model.pins) {
                    if (const auto index = namedTerminal(names, assignment.modelPin)) {
                        pins[*index] = assignment.symbolPin;
                    } else {
                        names.push_back(assignment.modelPin);
                        pins.push_back(assignment.symbolPin);
                    }
                }
                std::vector<FallbackTerminal> out;
                for (std::size_t k = 0; k < names.size(); ++k) {
                    out.push_back({names[k], pins[k]});
                }
                return out;
            }

            /// The nets of a fallback model's terminals, each written.
            Result<std::vector<std::string>> fallbackNets(Item& item, int& missing) {
                std::vector<std::string> out;
                for (const auto& terminal : fallbackTerminals(item)) {
                    out.push_back(netOf(item, terminal.name, terminal.pin, missing));
                }
                return out;
            }

            /// Writes an element line of `item`: its name, its nets (those of
            /// the model's terminals, in `order` when that is not theirs) and
            /// what follows.  `text`: the nets as laid out, when not just
            /// separated.
            void addElement(Item& item, const std::string& name, const std::vector<std::string>& nets, const std::string& rest,
                            std::vector<std::optional<std::size_t>> order = {}, const std::optional<std::string>& text = std::nullopt) {
                if (order.empty()) {
                    for (std::size_t k = 0; k < nets.size(); ++k) {
                        order.emplace_back(k);
                    }
                }
                _elements.push_back(name + text.value_or(joined(nets)) + rest);
                item.written.push_back({{}, name, nets, std::move(order), rest});
            }

            static std::string joined(const std::vector<std::string>& nets) {
                std::string out;
                for (const auto& net : nets) {
                    out += " " + net;
                }
                return out;
            }

            // --- names and models ----------------------------------------------------------------

            static std::string elementName(const std::string& prefix, const std::string& reference) {
                return reference.starts_with(prefix) ? reference : prefix + reference;
            }

            /// `name`, or `name#1`, `name#2`, ... when this export has declared
            /// it already.
            std::string claimModelName(const std::string& name) {
                std::string candidate = name;
                for (int n = 1; _generatedNames.contains(candidate); ++n) {
                    candidate = name + "#" + std::to_string(n);
                }
                _generatedNames.insert(candidate);
                return candidate;
            }

            /// `.model NAME TYPE [level=N] [version=V]` and its parameters on
            /// continuation lines (an assigned `level` or `version` among
            /// them, the header's notwithstanding).
            void declareModel(const std::string& name, const std::string& type, std::optional<std::string> level, std::optional<std::string> version,
                              const std::vector<SimParameter>& parameters) {
                std::string header = ".model " + name + " " + type;
                if (level) {
                    header += " level=" + *level;
                }
                if (version) {
                    header += " version=" + *version;
                }
                _models.push_back(header);
                for (const auto& p : parameters) {
                    if (p.value.empty()) {
                        _models.push_back("+           " + spiceParameterName(p.name));
                    } else if (isFlagName(p.name)) {
                        if (flagSet(p.value)) {
                            _models.push_back("+           " + spiceParameterName(p.name));
                        }
                    } else {
                        _models.push_back("+           " + spiceParameterName(p.name) + "=" + p.value);
                    }
                }
            }

            /// The `.model` of a built-in type: its fixed level (unless the
            /// default) and version on the header, then its model parameters
            /// with values, in declared order, each as SPICE spells it, a flag
            /// bare when set (a superfluous one as `d=1`).  `values` are the
            /// type's parameters', in SI.
            void declareBuiltIn(const std::string& name, const SimulationType& type, const std::vector<std::string>& values) {
                std::vector<SimParameter> parameters;
                for (std::size_t k = 0; k < type.parameters.size(); ++k) {
                    const SimulationParameter& known = type.parameters[k];
                    if (known.role != SimulationParameter::Role::Model || values[k].empty()) {
                        continue;
                    }
                    const std::string spelling = known.spiceName.empty() ? known.name : known.spiceName;
                    // A polarity flag (the diode's `d` among them) is written
                    // as any other assignment.
                    if (!known.flag || known.superfluous) {
                        parameters.push_back({spelling, spiceValue(values[k])});
                    } else if (flagSet(values[k])) {
                        parameters.push_back({spelling, ""});
                    }
                }
                declareModel(name, type.spiceType, type.level != 0 && !type.defaultLevel ? std::optional(std::to_string(type.level)) : std::nullopt,
                             type.version.empty() ? std::nullopt : std::optional(type.version), parameters);
            }

            /// The instance parameters of a model written on its element line,
            /// in the type's declared order; a switch's initial state alone,
            /// unless `none`.
            static std::string instanceText(const SimulationType& type, const std::vector<SimParameter>& parameters) {
                std::string out;
                const auto write = [&](const std::string& name, const std::string& spiceName, bool flag) {
                    const auto value = valueOf(parameters, name);
                    if (!value) {
                        return;
                    }
                    if (type.kind == SimulationKind::Switch && name == "ic") {
                        if (!sameText(*value, "none")) {
                            out += " " + *value;
                        }
                    } else if (flag || isFlagName(name)) {
                        if (flagSet(*value)) {
                            out += " " + spiceName;
                        }
                    } else {
                        out += " " + spiceName + "=" + spiceValue(*value);
                    }
                };
                for (const auto& p : type.parameters) {
                    if (p.role == SimulationParameter::Role::Instance) {
                        write(p.name, p.spiceName.empty() ? p.name : p.spiceName, p.flag);
                    }
                }
                return out;
            }

            /// Whether `name` is one of a type's instance or positional parameters.
            static bool elementParameter(const SimulationType* type, std::string_view name) {
                if (!type) {
                    return false;
                }
                return std::ranges::any_of(type->parameters, [&](const SimulationParameter& p) {
                    return sameText(p.name, name) && p.role != SimulationParameter::Role::Model;
                });
            }

            // --- elements ----------------------------------------------------------------

            Result<void> element(Item& item) {
                const SimulationModel& model = item.model;
                const std::string& reference = _design.placements[item.representative].reference;
                const SimulationType* type = model.type;
                int missing = 0;
                switch (model.kind) {
                    case SimulationKind::Passive:
                    case SimulationKind::BehavioralPassive: {
                        auto nets = netsOf(*type, item, missing);
                        if (!nets) {
                            return std::unexpected(nets.error());
                        }
                        const auto value = valueOf(model.parameters, type->parameters.front().name);
                        if (!value) {
                            return {};  // An empty ideal value writes no element.
                        }
                        const std::string text = model.kind == SimulationKind::Passive ? spiceValue(*value) : *value;
                        addElement(item, elementName(type->prefix, reference), *nets, " " + text);
                        return {};
                    }
                    case SimulationKind::MutualInductance: {
                        const auto l1 = valueOf(model.parameters, "l1");
                        const auto l2 = valueOf(model.parameters, "l2");
                        const auto k = valueOf(model.parameters, "k");
                        if (!l1 || !l2 || !k) {
                            return std::unexpected(Error{ErrorCode::InvalidValue, "a mutual inductance needs l1, l2 and k"});
                        }
                        addElement(item, elementName(type->prefix, reference), {}, " " + *l1 + " " + *l2 + " " + spiceValue(*k));
                        return {};
                    }
                    case SimulationKind::Source: return source(item);
                    case SimulationKind::BehavioralSource: {
                        auto nets = netsOf(*type, item, missing);
                        if (!nets) {
                            return std::unexpected(nets.error());
                        }
                        const std::string name = type->parameters.front().name;
                        const auto expression = valueOf(model.parameters, name);
                        if (!expression) {
                            return std::unexpected(Error{ErrorCode::InvalidValue, "a behavioral source needs its expression, " + name});
                        }
                        addElement(item, elementName(type->prefix, reference), *nets, " " + type->device + "=" + *expression);
                        return {};
                    }
                    case SimulationKind::Dependent: {
                        auto nets = netsOf(*type, item, missing);
                        if (!nets) {
                            return std::unexpected(nets.error());
                        }
                        std::string rest;
                        if (type->terminals.size() == 2) {
                            const auto control = valueOf(model.parameters, "control");
                            if (!control) {
                                return std::unexpected(Error{ErrorCode::InvalidValue, "a current-controlled source needs its controlling source, control"});
                            }
                            rest = " " + *control;
                        }
                        const auto gain = valueOf(model.parameters, "gain");
                        rest += " " + (gain ? spiceValue(*gain) : std::string("1.0"));
                        addElement(item, elementName(type->prefix, reference), *nets, rest);
                        return {};
                    }
                    case SimulationKind::Subcircuit: return subcircuit(item);
                    case SimulationKind::Raw: {
                        auto nets = collectedNets(item, missing);
                        if (!nets) {
                            return std::unexpected(nets.error());
                        }
                        addElement(item, elementName(model.rawType, reference), *nets, " " + model.rawModel);
                        return {};
                    }
                    case SimulationKind::Ibis: return std::unexpected(Error{ErrorCode::InvalidValue, "IBIS models are not supported"});
                    case SimulationKind::Potentiometer:
                    case SimulationKind::TransmissionLine:
                    case SimulationKind::Switch:
                    case SimulationKind::Semiconductor:
                    case SimulationKind::CodeModel:
                    case SimulationKind::Fallback: return modelBased(item);
                }
                return {};
            }

            /// An element referring to a `.model`: its own, a library's, or
            /// one derived from a library's.
            Result<void> modelBased(Item& item) {
                const SimulationModel& model = item.model;
                const std::string& reference = _design.placements[item.representative].reference;
                const SimulationType* type = model.type;
                int missing = 0;
                auto nets = type ? netsOf(*type, item, missing) : fallbackNets(item, missing);
                if (!nets) {
                    return std::unexpected(nets.error());
                }
                // A code model's terminals as its pattern lays them out.
                std::optional<std::string> terminalText;
                if (model.kind == SimulationKind::CodeModel && !model.nodesFormat.empty()) {
                    if (static_cast<std::size_t>(std::ranges::count(model.nodesFormat, '?')) != nets->size()) {
                        return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.NodesFormat needs one ? for each of the " + std::to_string(nets->size()) + " terminals"});
                    }
                    terminalText = " ";
                    std::size_t next = 0;
                    for (const char c : model.nodesFormat) {
                        *terminalText += c == '?' ? (*nets)[next++] : std::string(1, c);
                    }
                }

                // The model parameters assigned, in order, each once.
                std::vector<SimParameter> assignedModel;
                for (const auto& p : lastAssignments(model.parameters)) {
                    if (!elementParameter(type, p.name)) {
                        assignedModel.push_back(p);
                    }
                }

                std::string modelName;
                if (model.kind == SimulationKind::Fallback) {
                    // Its library's definition, as it is.
                    modelName = model.modelName;
                } else if (model.definition) {
                    // A library's model, derived when an assigned parameter
                    // differs from its card's: the card's parameters as the
                    // type knows them (an alias as the parameter it stands
                    // for), the assignments over them.
                    std::vector<std::optional<std::string>> base(type->parameters.size());
                    std::vector<std::string> values(type->parameters.size());
                    const auto indexOf = [&](const SimulationParameter* known) { return static_cast<std::size_t>(known - type->parameters.data()); };
                    for (const auto& q : model.definition->parameters) {
                        if (libraryCardSelector(q.name)) {
                            continue;
                        }
                        // (An alias standing for an instance parameter sets
                        // nothing a declaration writes.)
                        if (const auto* known = libraryCardParameter(*type, q.name); known && known->role == SimulationParameter::Role::Model) {
                            // A flag written bare is set.
                            base[indexOf(known)] = known->flag && q.value.empty() ? std::string("1") : q.value;
                            values[indexOf(known)] = siFromSpice(*base[indexOf(known)]);
                        }
                    }
                    bool differs = false;
                    for (const auto& p : assignedModel) {
                        const SimulationParameter* known = findParameter(*type, p.name);
                        if (!known) {
                            continue;
                        }
                        if (!keepsLibraryValue(base[indexOf(known)].value_or(""), p.value)) {
                            values[indexOf(known)] = p.value;
                            differs = true;
                        }
                    }
                    if (differs) {
                        // Named as Sim.Name spells it.
                        modelName = claimModelName(reference + "." + model.modelName);
                        declareBuiltIn(modelName, *type, values);
                    } else {
                        modelName = model.modelName;
                    }
                } else if (type->kind == SimulationKind::CodeModel) {
                    // A code model without a library: a name of its own, its
                    // empty declaration not written.
                    modelName = claimModelName("__" + reference);
                } else if (type->kind == SimulationKind::TransmissionLine && type->subtype.empty()) {
                    // Without both numbers, an empty LTRA(); the element still
                    // calls it.
                    modelName = claimModelName("__" + reference);
                    if (const auto converted = lineParameters(assignedModel)) {
                        declareModel(modelName, type->spiceType, std::nullopt, std::nullopt, *converted);
                    } else {
                        _models.push_back(".model " + modelName + " " + type->spiceType + "()");
                    }
                } else {
                    // A built-in model, declared under a name of its own.
                    std::vector<std::string> values(type->parameters.size());
                    for (std::size_t k = 0; k < type->parameters.size(); ++k) {
                        values[k] = valueOf(assignedModel, type->parameters[k].name).value_or("");
                    }
                    modelName = claimModelName("__" + reference);
                    declareBuiltIn(modelName, *type, values);
                }

                // Positional parameters come before the model.
                std::string positional;
                if (type) {
                    for (const auto& p : type->parameters) {
                        if (p.role == SimulationParameter::Role::Positional) {
                            const auto value = valueOf(model.parameters, p.name);
                            if (!value) {
                                return std::unexpected(Error{ErrorCode::InvalidValue, "the model needs " + p.name});
                            }
                            positional += " " + *value;
                        }
                    }
                }
                const std::string instance = type ? instanceText(*type, model.parameters) : std::string();
                if (type && type->kind == SimulationKind::Switch) {
                    // The switched pair, then the control: a voltage switch's
                    // terminals, a current switch's zero-volt source between them.
                    const std::vector<std::string>& n = *nets;
                    if (n.size() != 4) {
                        return std::unexpected(Error{ErrorCode::InvalidValue, "a switch needs its four terminals"});
                    }
                    if (type->subtype == "V") {
                        addElement(item, elementName(type->prefix, reference), {n[2], n[3], n[0], n[1]}, " " + modelName + instance, {2, 3, 0, 1});
                    } else {
                        // Between the first two collected terminals, by pin
                        // number: not necessarily ctrl+ and ctrl-.
                        if (item.terminals.size() < 2) {
                            return std::unexpected(Error{ErrorCode::InvalidValue, "a current-controlled switch needs two pins"});
                        }
                        const std::string control = "V__" + reference;
                        const auto mapped = [&](std::size_t terminal) -> std::optional<std::size_t> {
                            const auto found = std::ranges::find(item.modelTerminals, std::optional(terminal), &ModelTerminal::terminal);
                            return found == item.modelTerminals.end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - item.modelTerminals.begin()));
                        };
                        const std::string from = netName(item.terminals[0]);
                        const std::string to = netName(item.terminals[1]);
                        addElement(item, control, {from, to}, " 0", {mapped(0), mapped(1)});
                        item.written.back().path = control;
                        addElement(item, elementName(type->prefix, reference), {n[2], n[3]}, " " + control + " " + modelName + instance, {2, 3});
                    }
                    return {};
                }
                // A fallback model's element is prefixed as its built-in type's,
                // if it has one, else is its reference unchanged.
                const SimulationType* named = type ? type : model.fallbackType;
                addElement(item, elementName(named ? named->prefix : "", reference), *nets, positional + " " + modelName + instance, {}, terminalText);
                return {};
            }

            /// An LTRA line's quantities from its impedance and delay: l = td·z0,
            /// c = td/z0 (as plain numbers, six significant digits, no check
            /// for a zero impedance), no losses, unit length.  None unless both
            /// are numbers in the strict grammar.
            static std::optional<std::vector<SimParameter>> lineParameters(const std::vector<SimParameter>& assigned) {
                const auto z0 = valueOf(assigned, "z0");
                const auto td = valueOf(assigned, "td");
                const auto z = z0 ? siParameterValue(*z0) : std::nullopt;
                const auto t = td ? siParameterValue(*td) : std::nullopt;
                if (!z || !t) {
                    return std::nullopt;
                }
                return std::vector<SimParameter>{{"r", "0"}, {"l", std::format("{:.6g}", *t * *z)}, {"g", "0"}, {"c", std::format("{:.6g}", *t / *z)}, {"len", "1"}};
            }

            /// An independent source: its DC value, transient function and AC
            /// clause, in that order.
            Result<void> source(Item& item) {
                const SimulationModel& model = item.model;
                const SimulationType& type = *model.type;
                int missing = 0;
                auto nets = netsOf(type, item, missing);
                if (!nets) {
                    return std::unexpected(nets.error());
                }
                const auto get = [&](std::string_view name) { return valueOf(model.parameters, name); };
                const bool current = type.device == "I";
                const std::string level1 = current ? "i1" : "v1";
                const std::string level2 = current ? "i2" : "v2";
                std::string rest;
                if (const auto dc = get("dc")) {
                    rest += " DC " + spiceValue(*dc);
                }
                // Every function is written alike: its name, `( `, each
                // argument followed by a space, then `)`.  An empty one too
                // (`SIN( )`).
                const auto function = [&](std::string_view head, const std::vector<std::string>& arguments) {
                    rest += " " + std::string(head) + "( ";
                    for (const auto& argument : arguments) {
                        rest += argument + " ";
                    }
                    rest += ")";
                };
                // An ordinary function: its nonempty arguments, in order, gaps
                // not filled (so later ones shift): `PULSE( 0 1 2u )`.
                const auto ordinary = [&](std::string_view head, const std::vector<std::string>& names, const std::vector<std::string>& trailing = {}) {
                    std::vector<std::string> arguments;
                    for (const auto& name : names) {
                        if (const auto value = get(name); value && !value->empty()) {
                            arguments.push_back(spiceValue(*value));
                        }
                    }
                    arguments.insert(arguments.end(), trailing.begin(), trailing.end());
                    function(head, arguments);
                };
                // A noise or random function: every argument, each one still
                // empty its default here (not the setter's: pink noise's
                // slope is 0); the fixed ones (no name) as given.
                struct Argument {
                    std::string name;
                    std::string otherwise;
                };
                const auto filled = [&](std::string_view head, const std::vector<Argument>& arguments) {
                    std::vector<std::string> values;
                    for (const auto& argument : arguments) {
                        const auto value = argument.name.empty() ? std::nullopt : get(argument.name);
                        values.push_back(value ? spiceValue(*value) : argument.otherwise);
                    }
                    function(head, values);
                };
                const std::string& subtype = type.subtype;
                if (subtype == "SIN") {
                    ordinary("SIN", {"dc", "ampl", "f", "td", "theta", "phase"});
                } else if (subtype == "PULSE") {
                    // A pulse without period and count is a single one: 0 and 1
                    // (alone, `PULSE( 0 1 )`).
                    const bool single = get("per").value_or("").empty() && get("np").value_or("").empty();
                    ordinary("PULSE", {level1, level2, "td", "tr", "tf", "tw", "per", "np"}, single ? std::vector<std::string>{"0", "1"} : std::vector<std::string>{});
                } else if (subtype == "EXP") {
                    ordinary("EXP", {level1, level2, "td1", "tau1", "td2", "tau2"});
                } else if (subtype == "AM") {
                    ordinary("AM", {"vo", "vmo", "vma", "fm", "fc", "td", "phasem", "phasec"});
                } else if (subtype == "SFFM") {
                    ordinary("SFFM", {"vo", "va", "fm", "mdi", "fc", "phasem", "phasec"});
                } else if (subtype == "PWL") {
                    std::vector<std::string> points;
                    for (const auto& token : pwlTokens(get("pwl").value_or(""))) {
                        // A number in SPICE notation; an expression's numbers.
                        points.push_back(token.starts_with('{') ? spiceExpression(token) : spiceValue(token));
                    }
                    function("PWL", points);
                } else if (subtype == "WHITENOISE") {
                    filled("TRNOISE", {{"rms", "0"}, {"dt", "0"}, {"", "0"}, {"", "0"}, {"", "0"}, {"", "0"}, {"", "0"}});
                } else if (subtype == "PINKNOISE") {
                    filled("TRNOISE", {{"", "0"}, {"dt", "0"}, {"slope", "0"}, {"rms", "0"}, {"", "0"}, {"", "0"}, {"", "0"}});
                } else if (subtype == "BURSTNOISE") {
                    filled("TRNOISE", {{"", "0"}, {"", "0"}, {"", "0"}, {"", "0"}, {"ampl", "0"}, {"tcapt", "0"}, {"temit", "0"}});
                } else if (subtype == "RANDUNIFORM") {
                    filled("TRRANDOM", {{"", "1"}, {"ts", "0"}, {"td", "0"}, {"range", "1"}, {"offset", "0"}});
                } else if (subtype == "RANDGAUSSIAN") {
                    filled("TRRANDOM", {{"", "2"}, {"ts", "0"}, {"td", "0"}, {"stddev", "1"}, {"mean", "0"}});
                } else if (subtype == "RANDEXP") {
                    filled("TRRANDOM", {{"", "3"}, {"ts", "0"}, {"td", "0"}, {"mean", "1"}, {"offset", "0"}});
                } else if (subtype == "RANDPOISSON") {
                    filled("TRRANDOM", {{"", "4"}, {"ts", "0"}, {"td", "0"}, {"lambda", "1"}, {"offset", "0"}});
                }
                if (const auto ac = get("ac")) {
                    rest += " AC " + spiceValue(*ac);
                    if (const auto phase = get("ph")) {
                        rest += " " + spiceValue(*phase);
                    }
                }
                if (const auto port = get("portnum")) {
                    rest += " portnum " + spiceValue(*port);
                }
                if (const auto impedance = get("z0")) {
                    rest += " z0 " + spiceValue(*impedance);
                }
                addElement(item, elementName(type.prefix, _design.placements[item.representative].reference), *nets, rest);
                return {};
            }

            /// A PWL list's tokens: white space separates them, a `{...}`
            /// expression is one.
            static std::vector<std::string> pwlTokens(std::string_view text) {
                std::vector<std::string> out;
                std::string current;
                int braces = 0;
                for (const char c : text) {
                    if (braces == 0 && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
                        if (!current.empty()) {
                            out.push_back(std::move(current));
                            current.clear();
                        }
                        continue;
                    }
                    braces += c == '{' ? 1 : (c == '}' && braces > 0) ? -1 : 0;
                    current += c;
                }
                if (!current.empty()) {
                    out.push_back(std::move(current));
                }
                return out;
            }

            /// The parameters a subcircuit call passes: those it declares that
            /// are assigned, in its order; without its definition, all assigned.
            static std::string subcircuitParameters(const SpiceLibraryModel* definition, const std::vector<SimParameter>& parameters) {
                std::string out;
                if (!definition) {
                    for (const auto& p : lastAssignments(parameters)) {
                        out += " " + p.name + "=" + spiceValue(p.value);
                    }
                    return out;
                }
                for (const auto& declared : definition->parameters) {
                    if (const auto value = valueOf(parameters, declared.name)) {
                        out += " " + declared.name + "=" + spiceValue(*value);
                    }
                }
                return out;
            }

            Result<void> subcircuit(Item& item) {
                const SimulationModel& model = item.model;
                const std::string& reference = _design.placements[item.representative].reference;
                int missing = 0;
                if (!model.definition) {
                    // Without its library it knows no terminals or parameters:
                    // the subcircuit named alone.
                    addElement(item, elementName("X", reference), {}, " " + model.modelName);
                    return {};
                }
                if (!model.decomposition.empty()) {
                    auto decomposition = parseSimParameters(model.decomposition);
                    if (!decomposition) {
                        return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.Decomposition: " + decomposition.error().message});
                    }
                    if (const auto mode = valueOf(*decomposition, "mode"); mode && sameText(*mode, "repeat")) {
                        return repeated(item, *decomposition);
                    }
                }
                const SpiceLibraryModel& definition = *model.definition;
                auto nets = netsOf(definition.pins, item, missing);
                if (!nets) {
                    return std::unexpected(nets.error());
                }
                addElement(item, elementName("X", reference), *nets, " " + model.modelName + subcircuitParameters(&definition, model.parameters));
                return {};
            }

            /// A multi-unit component whose units each call the library
            /// subcircuit: a wrapper subcircuit calling it once per unit.
            Result<void> repeated(Item& item, const std::vector<SimParameter>& decomposition) {
                const SimulationModel& model = item.model;
                const std::string& reference = _design.placements[item.representative].reference;
                const SpiceLibraryModel& definition = *model.definition;
                const std::vector<std::string>& names = definition.pins;
                const auto failure = [](std::string message) { return std::unexpected(Error{ErrorCode::InvalidValue, "Sim.Decomposition: " + std::move(message)}); };

                // Its parameters could not reach the units: a subcircuit that
                // declares any cannot be repeated, assigned or not.
                if (!definition.parameters.empty()) {
                    return failure("the subcircuit " + definition.name + " declares parameters, so it cannot be repeated");
                }

                // The shared terminals, which must be the model's.
                std::set<std::size_t> shared;
                std::string list = valueOf(decomposition, "shared").value_or("");
                std::ranges::replace(list, ',', ' ');
                for (const auto& word : pwlTokens(list)) {
                    const auto found = std::ranges::find(names, word);
                    if (found == names.end()) {
                        return failure("the subcircuit " + definition.name + " has no terminal " + word);
                    }
                    shared.insert(static_cast<std::size_t>(found - names.begin()));
                }

                // Each unit's own mapping, in unit order; those mapping a terminal
                // of their own take part.
                std::vector<std::vector<std::optional<std::string>>> maps;
                std::set<std::int64_t> unitNumbers;
                for (const std::size_t i : item.units) {
                    if (!unitNumbers.insert(_design.placements[i].unit).second) {
                        continue;
                    }
                    // (Its own fields migrated as the merge's are.)
                    auto pins = parseSimPins(migratedPins({_design.shownField(i, "Value", _design.variant), simulationFieldsOf(i)}, item.inputs, _libraries));
                    if (!pins) {
                        return std::unexpected(pins.error());
                    }
                    if (pins->empty()) {
                        continue;
                    }
                    // Taken as written: a repeated assignment is one; a pin
                    // given two model pins, or a model pin two pins, is
                    // refused; a model pin must name a terminal exactly (an
                    // ordinal only if that is its name).
                    std::vector<std::optional<std::string>> map(names.size());
                    for (std::size_t a = 0; a < pins->size(); ++a) {
                        const SimPinAssignment& assignment = (*pins)[a];
                        for (std::size_t b = 0; b < a; ++b) {
                            const SimPinAssignment& earlier = (*pins)[b];
                            if (earlier.symbolPin == assignment.symbolPin && earlier.modelPin != assignment.modelPin) {
                                return failure("unit " + std::to_string(_design.placements[i].unit) + " maps the pin " + assignment.symbolPin + " to two terminals");
                            }
                            if (earlier.modelPin == assignment.modelPin && earlier.symbolPin != assignment.symbolPin) {
                                return failure("unit " + std::to_string(_design.placements[i].unit) + " maps the terminal " + assignment.modelPin + " to two pins");
                            }
                        }
                        const auto found = std::ranges::find(names, assignment.modelPin);
                        if (found == names.end()) {
                            return failure("unit " + std::to_string(_design.placements[i].unit) + " maps no terminal of " + definition.name + " named " +
                                           assignment.modelPin);
                        }
                        map[static_cast<std::size_t>(found - names.begin())] = assignment.symbolPin;
                    }
                    bool own = false;
                    for (std::size_t k = 0; k < names.size(); ++k) {
                        own = own || (!shared.contains(k) && map[k]);
                    }
                    if (!own) {
                        continue;
                    }
                    for (std::size_t k = 0; k < names.size(); ++k) {
                        if (!shared.contains(k) && !map[k]) {
                            return failure("unit " + std::to_string(_design.placements[i].unit) + " does not map the terminal " + names[k]);
                        }
                    }
                    maps.push_back(std::move(map));
                }
                if (maps.empty()) {
                    return failure("no unit maps a terminal of its own");
                }
                std::map<std::size_t, std::string> sharedPins;
                for (const std::size_t k : shared) {
                    std::set<std::string> pins;
                    for (const auto& map : maps) {
                        if (map[k]) {
                            pins.insert(*map[k]);
                        }
                    }
                    if (pins.size() != 1) {
                        return failure("the shared terminal " + names[k] + " must map to one pin, not " + std::to_string(pins.size()));
                    }
                    sharedPins[k] = *pins.begin();
                }

                // Each unit's nodes in the base's terminal order; the header's
                // nodes: the units' own, then the shared, each once.
                std::vector<std::vector<std::string>> unitNodes;
                std::vector<std::string> header;
                std::vector<std::string> headerPins;
                const auto addToHeader = [&](const std::string& pin) {
                    const std::string node = repeatNode(pin);
                    if (std::ranges::find(header, node) == header.end()) {
                        header.push_back(node);
                        headerPins.push_back(pin);
                    }
                };
                for (const auto& map : maps) {
                    std::vector<std::string> nodes;
                    for (std::size_t k = 0; k < names.size(); ++k) {
                        nodes.push_back(repeatNode(shared.contains(k) ? sharedPins[k] : *map[k]));
                        if (!shared.contains(k)) {
                            addToHeader(*map[k]);
                        }
                    }
                    unitNodes.push_back(std::move(nodes));
                }
                for (const auto& [k, pin] : sharedPins) {
                    addToHeader(pin);
                }

                const std::string name = repeatWrapperName(model.modelName, header, unitNodes);
                if (_wrappers.insert(name).second) {
                    std::string line = ".subckt " + name;
                    for (const auto& node : header) {
                        line += " " + node;
                    }
                    _models.push_back(line);
                    for (std::size_t unit = 0; unit < unitNodes.size(); ++unit) {
                        std::string call = "X" + std::to_string(unit + 1);
                        for (const auto& node : unitNodes[unit]) {
                            call += " " + node;
                        }
                        _models.push_back(call + " " + model.modelName);
                    }
                    _models.push_back(".ends");
                }
                std::vector<std::string> nets;
                int missing = 0;
                for (const auto& pin : headerPins) {
                    const Terminal* terminal = terminalFor(item.terminals, pin);
                    nets.push_back(terminal ? netName(*terminal) : "NC-" + item.inputs.reference + "-" + std::to_string(missing++));
                }
                _elements.push_back(elementName("X", reference) + joined(nets) + " " + name);

                // What it stands for: a call of the base for each unit.
                for (std::size_t unit = 0; unit < maps.size(); ++unit) {
                    WrittenElement call;
                    call.path = reference + "." + std::to_string(unit + 1);
                    call.name = "X" + std::to_string(unit + 1);
                    call.rest = " " + model.modelName;
                    for (std::size_t k = 0; k < names.size(); ++k) {
                        const std::string& pin = shared.contains(k) ? sharedPins[k] : *maps[unit][k];
                        const Terminal* terminal = terminalFor(item.terminals, pin);
                        call.terminals.emplace_back(item.modelTerminals.size());
                        item.modelTerminals.push_back(
                            {names[k], terminal ? std::optional(static_cast<std::size_t>(terminal - item.terminals.data())) : std::nullopt, unit + 1});
                        call.nets.push_back(nets[static_cast<std::size_t>(std::ranges::find(header, repeatNode(pin)) - header.begin())]);
                    }
                    item.written.push_back(std::move(call));
                }
                return {};
            }

            // --- what it says of each component ------------------------------------------------

            static bool listed(const StringList& references, const std::string& reference) {
                return std::ranges::any_of(references, [&](const std::string& wanted) { return sameText(wanted, reference); });
            }

            /// Fills in, from each item and its elements, the component of
            /// `out` it is (`places`): those `references` lists.
            void describe(const std::optional<StringList>& references, const std::vector<std::size_t>& places, std::vector<simulation::ComponentModel>& out) {
                // What the netlist declares itself, its directives (which are
                // not written without an element), then the files it includes,
                // in the order it does.
                directives();
                std::string own;
                for (const auto* lines : {&_models, &_directives}) {
                    for (const auto& line : *lines) {
                        own += line + "\n";
                    }
                }
                const SpiceScope declared = spiceDefinitions(own);
                std::map<std::filesystem::path, std::vector<SpiceScope>> files;
                const auto read = [&](const std::filesystem::path& path) {
                    if (files.contains(path)) {
                        return;
                    }
                    auto& scopes = files[path];
                    if (const auto& library = _libraries.library(path, false)) {
                        for (const auto& [file, text] : library->files) {
                            scopes.push_back(spiceDefinitions(text));
                        }
                    }
                };
                for (const auto& name : spiceIncludes(own)) {
                    if (const auto found = _libraries.resolve(name)) {
                        read(*found);
                    }
                }
                std::vector<std::optional<std::filesystem::path>> libraries(_items.size());
                for (std::size_t k = 0; k < _items.size(); ++k) {
                    const SimulationModel& model = _items[k].model;
                    libraries[k] = model.library;
                    if (model.kind == SimulationKind::Raw && !model.rawLibrary.empty()) {
                        if (auto found = _libraries.resolve(model.rawLibrary, std::nullopt, _items[k].inputs.embeddedFiles)) {
                            libraries[k] = std::move(*found);
                        }
                    }
                    if (libraries[k]) {
                        read(*libraries[k]);
                    }
                }
                for (std::size_t k = 0; k < _items.size(); ++k) {
                    simulation::ComponentModel& entry = out[places[k]];
                    if (references && !listed(*references, entry.reference)) {
                        continue;
                    }
                    // Its own library's definitions first.
                    std::vector<const SpiceScope*> sources;
                    const auto add = [&](const std::vector<SpiceScope>& scopes) {
                        for (const auto& scope : scopes) {
                            sources.push_back(&scope);
                        }
                    };
                    if (libraries[k]) {
                        add(files.at(*libraries[k]));
                    }
                    sources.push_back(&declared);
                    for (const auto& [path, scopes] : files) {
                        if (!libraries[k] || path != *libraries[k]) {
                            add(scopes);
                        }
                    }
                    const SpiceExpander expander(std::move(sources));
                    describe(_items[k], libraries[k], expander, entry);
                }
            }

            void describe(const Item& item, const std::optional<std::filesystem::path>& library, const SpiceExpander& expander,
                          simulation::ComponentModel& entry) {
                const SimulationModel& model = item.model;
                if (model.kind == SimulationKind::Raw) {
                    entry.device = "SPICE";
                } else if (model.type) {
                    entry.device = model.type->device;
                    entry.type = model.type->subtype;
                } else if (model.definition) {
                    entry.device = model.fallbackType ? model.fallbackType->device : std::string();
                    entry.type = model.fallbackType ? model.fallbackType->subtype : model.definition->type;
                }
                entry.modelName = model.modelName;
                entry.inferred = model.inferred;
                const std::string& named = model.kind == SimulationKind::Raw ? model.rawLibrary : model.libraryText;
                if (!named.empty()) {
                    entry.library = simulation::Library{named, library.value_or(std::filesystem::path()), model.definition ? model.definition->file : std::filesystem::path()};
                }
                for (const auto& terminal : item.modelTerminals) {
                    simulation::Terminal& of = entry.terminals.emplace_back();
                    of.name = terminal.name;
                    of.copy = terminal.copy;
                    if (!terminal.terminal) {
                        continue;
                    }
                    const Terminal& assigned = item.terminals[*terminal.terminal];
                    for (const auto& other : item.terminals) {
                        if (other.pin == assigned.pin) {
                            of.pins.push_back(other.pad);
                        }
                    }
                    if (assigned.net && !connectivity().nets[*assigned.net].name.empty()) {
                        of.net = NetName{connectivity().nets[*assigned.net].name};
                    }
                }
                entry.parameters = parametersOf(model, expander);
                if (entry.status != simulation::Status::Resolved) {
                    return;
                }

                const auto unexpanded = [&](Error error) {
                    entry.elements.clear();
                    entry.expansionError = std::move(error);
                };
                if (item.written.empty()) {
                    return unexpanded({ErrorCode::InvalidValue, "it has no value, so the netlist has no element for it"});
                }
                for (const auto& written : item.written) {
                    SpiceExpander::Line line{written.path.empty() ? entry.reference : written.path, written.name, written.nets, {}, written.rest};
                    for (std::size_t n = 0; n < written.nets.size(); ++n) {
                        simulation::Node& node = line.nodes.emplace_back();
                        if (const auto terminal = written.terminals[n]) {
                            const ModelTerminal& of = item.modelTerminals[*terminal];
                            node = {simulation::Node::Kind::Terminal, *terminal, of.copy ? std::to_string(of.copy) + "." + of.name : of.name};
                        } else {
                            node.name = written.nets[n];
                        }
                    }
                    if (auto expanded = expander.expand(line, entry.elements); !expanded) {
                        Error error = expanded.error();
                        // What its library lacks may be why.
                        if (library) {
                            if (const auto& read = _libraries.library(*library, false); !read) {
                                error.message += " (" + read.error().message + ")";
                            } else {
                                for (const auto& problem : read->problems) {
                                    error.message += " (" + problem.message + ")";
                                }
                            }
                        }
                        return unexpanded(std::move(error));
                    }
                }
                // Raw SPICE standing in for fields that cannot be read, when
                // it makes no sense as an element either.
                if (model.fallback && std::ranges::any_of(entry.elements, [](const simulation::Element& element) {
                        return std::string_view("RLC").find(element.letter) != std::string_view::npos && !element.value;
                    })) {
                    unexpanded({ErrorCode::InvalidValue, *model.fallback});
                }
            }

            /// A model's parameters: its definition's, the fields' values over
            /// its own, then the others the fields assign.
            static std::vector<simulation::Parameter> parametersOf(const SimulationModel& model, const SpiceExpander& expander) {
                std::vector<simulation::Parameter> out;
                const std::vector<SimParameter> assigned = lastAssignments(model.parameters);
                if (model.kind == SimulationKind::Raw) {
                    out.push_back({"model", model.rawModel, std::nullopt});
                    if (!model.rawType.empty()) {
                        out.insert(out.begin(), {"type", model.rawType, std::nullopt});
                    }
                    return out;
                }
                // (As the netlist has it, when no SI number, in full.)
                const auto fieldValue = [&](const std::string& text) {
                    const auto number = siParameterValue(text);
                    return number ? number : text.empty() ? std::nullopt : expander.value(spiceValue(text));
                };
                std::map<std::string, std::optional<double>> called;
                if (model.definition && model.definition->subcircuit) {
                    std::vector<std::pair<std::string, std::string>> passed;
                    for (const auto& p : assigned) {
                        if (!p.value.empty()) {
                            passed.emplace_back(p.name, spiceValue(p.value));
                        }
                    }
                    called = expander.callParameters(model.definition->name, passed);
                }
                std::vector<bool> used(assigned.size());
                if (model.definition) {
                    for (const auto& declared : model.definition->parameters) {
                        simulation::Parameter& p = out.emplace_back();
                        p.name = declared.name;
                        p.text = declared.value;
                        if (const auto found = called.find(asciiLowered(declared.name)); found != called.end()) {
                            p.value = found->second;
                        } else if (!declared.value.empty()) {
                            p.value = expander.value(declared.value);
                        }
                        for (std::size_t k = 0; k < assigned.size(); ++k) {
                            const bool same = sameText(assigned[k].name, declared.name) ||
                                              (model.type && !model.definition->subcircuit && !libraryCardSelector(declared.name) &&
                                               findParameter(*model.type, assigned[k].name) == libraryCardParameter(*model.type, declared.name));
                            if (same && !assigned[k].value.empty()) {
                                p.text = assigned[k].value;
                                p.value = fieldValue(p.text);
                            }
                            used[k] = used[k] || same;
                        }
                    }
                }
                for (std::size_t k = 0; k < assigned.size(); ++k) {
                    if (!used[k]) {
                        out.push_back({assigned[k].name, assigned[k].value, fieldValue(assigned[k].value)});
                    }
                }
                return out;
            }

            // --- directives -------------------------------------------------------------------

            void directives() {
                for (const std::size_t page : _pages) {
                    for (const auto& item : _design.documentOf(page).items()) {
                        const std::string* stored = nullptr;
                        if (const auto* text = qicad::getIf<schematic::TextItem>(&item); text && text->kind == schematic::TextKind::Text && !text->excludeFromSimulation) {
                            stored = &text->text.text;
                        } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(&item); box && !box->excludeFromSimulation) {
                            stored = &box->text.text;
                        }
                        if (!stored) {
                            continue;
                        }
                        const std::string shown = _design.sheetScope(page).shownText(*stored);
                        bool directive = false;
                        std::size_t start = 0;
                        while (start <= shown.size() && !directive) {
                            const std::size_t end = shown.find('\n', start);
                            std::string line = shown.substr(start, end == std::string::npos ? std::string::npos : end - start);
                            start = end == std::string::npos ? shown.size() + 1 : end + 1;
                            if (!line.empty() && line.back() == '\r') {
                                line.pop_back();
                            }
                            directive = !line.empty() && spiceDirectiveLine(line);
                        }
                        if (!directive) {
                            continue;
                        }
                        // An analysis block is tested from its very first character.
                        if (!_options.simulationCommands) {
                            std::string first = shown.substr(0, shown.find('\n'));
                            if (!first.empty() && first.back() == '\r') {
                                first.pop_back();
                            }
                            if (spiceAnalysisLine(first)) {
                                continue;
                            }
                        }
                        _directives.push_back(shown);
                    }
                }
            }

            // --- the file ------------------------------------------------------------------------

            std::string projectName() const {
                if (_design.base.projectPath) {
                    return _design.base.projectPath->stem().string();
                }
                if (_design.base.schematicPath) {
                    return _design.base.schematicPath->stem().string();
                }
                return "kicad";
            }

            /// The project's valid simulator options, each after a space, in the order
            /// the project format lists them.
            std::string simulatorOptions() const {
                const Project* project = _design.base.project;
                if (!project || !project->schematicSettings() || !project->schematicSettings()->ngspiceSettings ||
                    !project->schematicSettings()->ngspiceSettings->options) {
                    return {};
                }
                const StringMap& options = *project->schematicSettings()->ngspiceSettings->options;
                static const std::regex number(R"([+-]?([0-9]+\.?[0-9]*|\.[0-9]+)([eE][+-]?[0-9]+)?[A-Za-z]*)");
                static const std::regex count(R"(\+?0*[1-9][0-9]*)");
                std::string out;
                for (const char* name :
                     {"method", "reltol", "abstol", "vntol", "chgtol", "trtol", "gmin", "gshunt", "rshunt", "itl1", "itl4", "temp", "tnom"}) {
                    const auto found = options.find(name);
                    if (found == options.end()) {
                        continue;
                    }
                    const std::string& value = found->second;
                    const std::string_view key = name;
                    const bool valid = key == "method"                  ? value == "trap" || value == "gear"
                                       : key == "itl1" || key == "itl4" ? std::regex_match(value, count)
                                                                        : std::regex_match(value, number);
                    if (valid) {
                        out += " " + std::string(key) + "=" + value;
                    }
                }
                return out;
            }

            std::string text() const {
                std::string out;
                if (_subcircuit) {
                    out += "*\n\n.subckt " + projectName() + "\n";
                    for (const auto& [net, port] : _ports) {
                        out += "+       " + port.header + " ; " + std::string(port.direction) + "\n";
                    }
                    out += "\n\n";
                } else {
                    out += ".title KiCad schematic\n";
                }
                for (const auto& includes : {&_includes, &_rawIncludes}) {
                    for (const auto& [key, path] : *includes) {
                        out += ".include \"" + path + "\"\n";
                    }
                }
                for (const auto& line : _models) {
                    out += line + "\n";
                }
                if (_options.projectOptions && !_subcircuit && !_items.empty()) {
                    if (const std::string options = simulatorOptions(); !options.empty()) {
                        out += ".options" + options + "\n";
                    }
                }
                if (_options.saveAllVoltages) {
                    out += ".save all\n";
                }
                if (_options.saveAllCurrents) {
                    out += ".probe alli\n";
                }
                if (_options.saveAllDissipations) {
                    for (const auto& name : _probes) {
                        out += ".probe p(" + name + ")\n";
                    }
                }
                // Nothing collected to simulate: no directives either.
                if (!_items.empty()) {
                    for (const auto& block : _directives) {
                        out += block + "\n";
                    }
                }
                for (const auto& line : _elements) {
                    out += line + "\n";
                }
                out += _subcircuit ? "\n.ends\n" : ".end\n";
                return out;
            }
        };

    }  // namespace

    std::string repeatNode(std::string_view pin) { return "n" + encodedName(pin); }

    std::string repeatWrapperName(std::string_view base, const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& units) {
        std::string signature = std::string(base) + "|";
        for (const auto& node : header) {
            signature += node + ",";
        }
        signature += "|";
        for (const auto& nodes : units) {
            for (const auto& node : nodes) {
                signature += node + ",";
            }
            signature += ";";
        }
        // FNV-1a, 64 bits.
        std::uint64_t hash = 14695981039346656037ULL;
        for (const char c : signature) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        return std::format("kicad_mu_{}_{}u_{:016x}", encodedName(base), units.size(), hash);
    }

    Result<SpiceFiles> spiceNetlist(const NetlistDesign& design, const netlist::Options& options) { return SpiceWriter(design, options).write(); }

    std::vector<simulation::ComponentModel> simulationModels(const NetlistDesign& design, const simulation::Options& options) {
        netlist::Options circuit;
        circuit.format = netlist::Format::Spice;
        circuit.spice.embeddedFileDirectory = options.embeddedFileDirectory;
        return SpiceWriter(design, circuit).models(options.references);
    }

}  // namespace qicad::detail
