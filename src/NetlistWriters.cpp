/// @file
/// The netlist formats: the version-E tree as a native S-expression or XML
/// file, and the legacy PCB text formats (OrCAD PCB II, CADSTAR, PADS-PCB and
/// Allegro/Telesis) made from a design, as `docs/Netlist Export.md` lays them
/// out.
#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Netlist.hpp"
#include "Detail/SExpression.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::netlist {

    namespace {

        /// An element of the version-E tree: its attributes (strings), its
        /// text and its children, in order.  A text that is empty is left out.
        struct Element {
            std::string name;
            std::vector<std::pair<std::string, std::string>> attributes;
            StringList texts;
            std::vector<Element> children;

            explicit Element(std::string elementName) : name(std::move(elementName)) {}

            Element& attribute(std::string key, std::string value) {
                attributes.emplace_back(std::move(key), std::move(value));
                return *this;
            }

            Element& text(std::string value) {
                if (!value.empty()) {
                    texts.push_back(std::move(value));
                }
                return *this;
            }

            Element& child(Element element) {
                children.push_back(std::move(element));
                return *this;
            }
        };

        /// An element holding only `value` as its text.
        Element textElement(std::string name, std::string value) { return std::move(Element(std::move(name)).text(std::move(value))); }

        Element fieldsElement(const std::vector<Field>& fields) {
            Element out("fields");
            for (const auto& field : fields) {
                out.child(std::move(Element("field").attribute("name", field.name).text(field.text)));
            }
            return out;
        }

        Element propertyElement(const Property& property) {
            Element out("property");
            out.attribute("name", property.name);
            if (property.value) {
                out.attribute("value", *property.value);
            }
            return out;
        }

        /// The tree of `netlist`; for XML, several texts of one element are one.
        Element tree(const Netlist& netlist, bool xml) {
            Element root("export");
            root.attribute("version", "E");

            Element design("design");
            design.child(textElement("source", netlist.design.source));
            design.child(textElement("date", netlist.design.date));
            design.child(textElement("tool", netlist.design.tool));
            for (const auto& [name, value] : netlist.design.textVariables) {
                design.child(std::move(Element("textvar").attribute("name", name).text(value)));
            }
            for (const auto& sheet : netlist.design.sheets) {
                Element block("title_block");
                block.child(textElement("title", sheet.title));
                block.child(textElement("company", sheet.company));
                block.child(textElement("rev", sheet.revision));
                block.child(textElement("date", sheet.date));
                block.child(textElement("source", sheet.source));
                for (std::size_t i = 0; i < sheet.comments.size(); ++i) {
                    block.child(std::move(Element("comment").attribute("number", std::to_string(i + 1)).attribute("value", sheet.comments[i])));
                }
                design.child(std::move(Element("sheet")
                                           .attribute("number", std::to_string(sheet.number))
                                           .attribute("name", sheet.names)
                                           .attribute("tstamps", sheet.tstamps)
                                           .child(std::move(block))));
            }
            root.child(std::move(design));

            Element components("components");
            for (const auto& component : netlist.components) {
                Element comp("comp");
                comp.attribute("ref", component.reference);
                comp.child(textElement("value", component.value));
                if (!component.footprint.empty()) {
                    comp.child(textElement("footprint", component.footprint));
                }
                if (!component.datasheet.empty()) {
                    comp.child(textElement("datasheet", component.datasheet));
                }
                if (!component.description.empty()) {
                    comp.child(textElement("description", component.description));
                }
                comp.child(fieldsElement(component.fields));
                comp.child(std::move(Element("libsource")
                                         .attribute("lib", component.library)
                                         .attribute("part", component.part)
                                         .attribute("description", component.libraryDescription)));
                for (const auto& property : component.properties) {
                    comp.child(propertyElement(property));
                }
                if (!component.variants.empty()) {
                    Element variants("variants");
                    for (const auto& variant : component.variants) {
                        Element entry("variant");
                        entry.attribute("name", variant.name);
                        for (const auto& property : variant.properties) {
                            entry.child(propertyElement(property));
                        }
                        if (!variant.fields.empty()) {
                            entry.child(fieldsElement(variant.fields));
                        }
                        variants.child(std::move(entry));
                    }
                    comp.child(std::move(variants));
                }
                for (const auto& property : component.libraryProperties) {
                    comp.child(propertyElement(property));
                }
                if (component.duplicatePinNumbersAreJumpers) {
                    comp.child(textElement("duplicate_pin_numbers_are_jumpers", "1"));
                }
                if (!component.jumperPinGroups.empty()) {
                    Element groups("jumper_pin_groups");
                    for (const auto& group : component.jumperPinGroups) {
                        Element entry("group");
                        for (const auto& pin : group) {
                            entry.child(textElement("pin", pin));
                        }
                        groups.child(std::move(entry));
                    }
                    comp.child(std::move(groups));
                }
                comp.child(std::move(Element("sheetpath").attribute("names", component.sheetNames).attribute("tstamps", component.sheetPath)));
                if (!component.componentClasses.empty()) {
                    Element classes("component_classes");
                    for (const auto& name : component.componentClasses) {
                        classes.child(textElement("class", name));
                    }
                    comp.child(std::move(classes));
                }
                Element tstamps("tstamps");
                if (xml) {
                    std::string joined;
                    for (const auto& uuid : component.uuids) {
                        joined += (joined.empty() ? "" : " ") + uuid;
                    }
                    tstamps.text(joined);
                } else {
                    for (const auto& uuid : component.uuids) {
                        tstamps.text(uuid);
                    }
                }
                comp.child(std::move(tstamps));
                Element units("units");
                for (const auto& unit : component.units) {
                    Element pins("pins");
                    for (const auto& pin : unit.pins) {
                        pins.child(std::move(Element("pin").attribute("num", pin)));
                    }
                    units.child(std::move(Element("unit").attribute("name", unit.name).child(std::move(pins))));
                }
                comp.child(std::move(units));
                components.child(std::move(comp));
            }
            root.child(std::move(components));

            if (netlist.boardTransfer) {
                Element groups("groups");
                for (const auto& group : netlist.groups) {
                    Element members("members");
                    for (const auto& member : group.members) {
                        members.child(std::move(Element("member").attribute("uuid", member)));
                    }
                    groups.child(std::move(Element("group")
                                               .attribute("name", group.name)
                                               .attribute("uuid", group.uuid)
                                               .attribute("lib_id", group.libraryId)
                                               .child(std::move(members))));
                }
                root.child(std::move(groups));
                Element variants("variants");
                for (const auto& variant : netlist.variants) {
                    Element entry("variant");
                    entry.attribute("name", variant.name);
                    if (!variant.description.empty()) {
                        entry.attribute("description", variant.description);
                    }
                    variants.child(std::move(entry));
                }
                root.child(std::move(variants));
            }

            Element parts("libparts");
            for (const auto& part : netlist.libraryParts) {
                Element entry("libpart");
                entry.attribute("lib", part.library).attribute("part", part.part);
                if (!part.description.empty()) {
                    entry.child(textElement("description", part.description));
                }
                if (!part.docs.empty()) {
                    entry.child(textElement("docs", part.docs));
                }
                if (!part.footprints.empty()) {
                    Element footprints("footprints");
                    for (const auto& filter : part.footprints) {
                        footprints.child(textElement("fp", filter));
                    }
                    entry.child(std::move(footprints));
                }
                entry.child(fieldsElement(part.fields));
                if (!part.pins.empty()) {
                    Element pins("pins");
                    for (const auto& pin : part.pins) {
                        pins.child(std::move(Element("pin").attribute("num", pin.number).attribute("name", pin.name).attribute("type", pin.type)));
                    }
                    entry.child(std::move(pins));
                }
                parts.child(std::move(entry));
            }
            root.child(std::move(parts));

            Element libraries("libraries");
            for (const auto& library : netlist.libraries) {
                libraries.child(std::move(Element("library").attribute("logical", library.logical).child(textElement("uri", library.uri))));
            }
            root.child(std::move(libraries));

            Element nets("nets");
            for (const auto& net : netlist.nets) {
                Element entry("net");
                entry.attribute("code", std::to_string(net.code)).attribute("name", net.name).attribute("class", net.netClass);
                for (const auto& node : net.nodes) {
                    Element n("node");
                    n.attribute("ref", node.reference).attribute("pin", node.pin);
                    if (node.pinFunction) {
                        n.attribute("pinfunction", *node.pinFunction);
                    }
                    n.attribute("pintype", node.pinType);
                    entry.child(std::move(n));
                }
                nets.child(std::move(entry));
            }
            root.child(std::move(nets));

            if (netlist.boardTransfer && !netlist.netChains.empty()) {
                Element chains("net_chains");
                for (const auto& chain : netlist.netChains) {
                    Element entry("net_chain");
                    entry.attribute("name", chain.name);
                    if (!chain.netClass.empty()) {
                        entry.attribute("net_class", chain.netClass);
                    }
                    if (!chain.chainClass.empty()) {
                        entry.attribute("net_chain_class", chain.chainClass);
                    }
                    if (chain.color) {
                        entry.attribute("color", *chain.color);
                    }
                    Element members("members");
                    for (const auto& member : chain.members) {
                        members.child(std::move(Element("member").attribute("net", member)));
                    }
                    entry.child(std::move(members));
                    if (!chain.terminals.empty()) {
                        Element terminals("terminal_pins");
                        for (const auto& terminal : chain.terminals) {
                            terminals.child(std::move(Element("terminal_pin").attribute("ref", terminal.reference).attribute("pin", terminal.pin)));
                        }
                        entry.child(std::move(terminals));
                    }
                    chains.child(std::move(entry));
                }
                root.child(std::move(chains));
            }
            return root;
        }

        sexpr::List sexprOf(const Element& element) {
            sexpr::List out(element.name);
            for (const auto& [key, value] : element.attributes) {
                out.add(std::move(sexpr::List(key).string(value)));
            }
            for (const auto& text : element.texts) {
                out.string(text);
            }
            for (const auto& child : element.children) {
                out.add(sexprOf(child));
            }
            return out;
        }

        std::string xmlEscaped(std::string_view text, bool attribute) {
            std::string out;
            for (const char c : text) {
                switch (c) {
                    case '&': out += "&amp;"; break;
                    case '<': out += "&lt;"; break;
                    case '>': out += "&gt;"; break;
                    case '"': out += attribute ? "&quot;" : "\""; break;
                    case '\'': out += attribute ? "&apos;" : "'"; break;
                    case '\n': out += attribute ? "&#10;" : "\n"; break;
                    case '\r': out += "&#13;"; break;
                    case '\t': out += attribute ? "&#9;" : "\t"; break;
                    default: out += c; break;
                }
            }
            return out;
        }

        void writeXml(const Element& element, std::size_t depth, std::string& out) {
            const std::string indent(depth * 2, ' ');
            out += indent + "<" + element.name;
            for (const auto& [key, value] : element.attributes) {
                out += " " + key + "=\"" + xmlEscaped(value, true) + "\"";
            }
            std::string text;
            for (const auto& t : element.texts) {
                text += (text.empty() ? "" : " ") + t;
            }
            if (text.empty() && element.children.empty()) {
                out += "/>\n";
                return;
            }
            if (element.children.empty()) {
                out += ">" + xmlEscaped(text, false) + "</" + element.name + ">\n";
                return;
            }
            out += ">\n";
            if (!text.empty()) {
                out += indent + "  " + xmlEscaped(text, false) + "\n";
            }
            for (const auto& child : element.children) {
                writeXml(child, depth + 1, out);
            }
            out += indent + "</" + element.name + ">\n";
        }

    }  // namespace

    Result<std::string> kicadText(const Netlist& netlist) {
        auto text = sexpr::write({sexprOf(tree(netlist, false))});
        if (!text) {
            return std::unexpected(text.error());
        }
        if (text->empty() || text->back() != '\n') {
            *text += '\n';
        }
        return text;
    }

    std::string xmlText(const Netlist& netlist) {
        std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
        writeXml(tree(netlist, true), 0, out);
        return out;
    }

}  // namespace qicad::netlist

namespace qicad::detail {

    namespace {

        std::string spacesToUnderscores(std::string text) {
            std::ranges::replace(text, ' ', '_');
            return text;
        }

        std::string trimmed(std::string_view text) {
            constexpr std::string_view space = " \t\r\n";
            const std::size_t first = text.find_first_not_of(space);
            if (first == std::string_view::npos) {
                return {};
            }
            return std::string(text.substr(first, text.find_last_not_of(space) - first + 1));
        }

        /// The components of the legacy formats: page by page in hierarchy
        /// order, by UUID within a page, leaving out virtual symbols and those
        /// excluded from the board themselves, and the later units of a
        /// multi-unit reference (by its exact spelling).
        std::vector<std::size_t> legacyComponents(const NetlistDesign& design) {
            std::vector<std::size_t> out;
            std::set<std::string> seen;
            for (std::size_t page = 0; page < design.pages.size(); ++page) {
                std::vector<std::size_t> here;
                for (std::size_t i = 0; i < design.placements.size(); ++i) {
                    if (design.placements[i].page == page) {
                        here.push_back(i);
                    }
                }
                std::ranges::stable_sort(here, {}, [&](std::size_t i) -> const std::string& { return design.placements[i].uuid; });
                for (const std::size_t i : here) {
                    const NetlistPlacement& p = design.placements[i];
                    if (p.isVirtual || p.activeOwn.excludeFromBoard || (p.units > 1 && !seen.insert(p.reference).second)) {
                        continue;
                    }
                    out.push_back(i);
                }
            }
            return out;
        }

        /// Whether a pin is a terminal in the legacy formats: not a virtual
        /// symbol's, nor (when `boardOnly`) one excluded from the board itself.
        bool legacyPin(const NetlistDesign& design, const NetlistPin& pin, bool boardOnly) {
            const NetlistPlacement& p = design.placements[pin.placement];
            return !p.isVirtual && !(boardOnly && p.activeOwn.excludeFromBoard);
        }

        const std::string& pinNumber(const NetlistDesign& design, const NetlistPin& pin) {
            return design.placements[pin.placement].resolved->pins[pin.sub].number;
        }

        /// A net's legacy members: sorted by reference then shown number, each once.
        std::vector<const NetlistPin*> legacyMembers(const NetlistDesign& design, const NetlistNet& net, bool boardOnly) {
            std::vector<const NetlistPin*> out;
            for (const auto& pin : net.pins) {
                if (legacyPin(design, pin, boardOnly)) {
                    out.push_back(&pin);
                }
            }
            const auto key = [&](const NetlistPin* pin) { return std::tie(design.placements[pin->placement].reference, pinNumber(design, *pin)); };
            std::ranges::stable_sort(out, [&](const NetlistPin* a, const NetlistPin* b) { return key(a) < key(b); });
            out.erase(std::unique(out.begin(), out.end(), [&](const NetlistPin* a, const NetlistPin* b) { return key(a) == key(b); }), out.end());
            return out;
        }

        /// The nets, lexically by name.
        std::vector<const NetlistNet*> netsByName(const NetlistDesign& design) {
            std::vector<const NetlistNet*> out;
            for (const auto& net : design.nets) {
                out.push_back(&net);
            }
            std::ranges::stable_sort(out, {}, [&](const NetlistNet* net) -> const std::string& { return design.graph.connectivity.nets[net->net].name; });
            return out;
        }

        const std::string& netName(const NetlistDesign& design, const NetlistNet& net) { return design.graph.connectivity.nets[net.net].name; }

        /// The full name of the net each pin of each placement is on.
        std::map<std::pair<std::size_t, std::size_t>, std::string> pinNets(const NetlistDesign& design) {
            std::map<std::pair<std::size_t, std::size_t>, std::string> out;
            for (std::size_t page = 0; page < design.pages.size(); ++page) {
                const GraphPage& graph = design.graph.pages[page];
                for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
                    const GraphNode& node = graph.nodes[n];
                    if (node.kind != NodeKind::Pin) {
                        continue;
                    }
                    if (const auto found = design.placementAt.find({page, node.item}); found != design.placementAt.end()) {
                        out[{found->second, node.sub}] = design.graph.netOf(page, n).name;
                    }
                }
            }
            return out;
        }

    }  // namespace

    std::string orcadNetlist(const NetlistDesign& design) {
        const auto nets = pinNets(design);
        std::string out = "( { EESchema Netlist Version 1.1 created  " + design.date + " }\n";
        for (const std::size_t component : legacyComponents(design)) {
            const NetlistPlacement& p = design.placements[component];
            std::string footprint = spacesToUnderscores(design.shownField(component, "Footprint", design.variant));
            if (footprint.empty()) {
                footprint = "$noname";
            }
            const std::string value = spacesToUnderscores(design.shownField(component, "Value", design.variant));
            out += " ( " + design.uuidPrefix(p.page) + p.uuid + " " + footprint + "  " + p.reference + " " + value + "\n";

            // Every pin of every unit of the reference (excluded from the board
            // or not), by pad; one source pin on one pad once, an explicitly
            // named net preferred.
            struct Row {
                std::string pad;
                std::string pin;
                std::string net;
            };
            std::vector<Row> rows;
            const auto automatic = [](const std::string& name) { return name.starts_with("Net-") || name.starts_with("unconnected-"); };
            for (std::size_t i = 0; i < design.placements.size(); ++i) {
                const NetlistPlacement& unit = design.placements[i];
                if (i != component && (p.units <= 1 || unit.key != p.key)) {
                    continue;
                }
                for (std::size_t sub = 0; sub < unit.resolved->pins.size(); ++sub) {
                    const auto found = nets.find({i, sub});
                    const std::string net = found == nets.end() ? std::string() : found->second;
                    for (const auto& pad : design.pads(i, sub, design.variant)) {
                        const std::string& pin = unit.resolved->pins[sub].number;
                        const auto same = std::ranges::find_if(rows, [&](const Row& row) { return row.pad == pad && row.pin == pin; });
                        if (same == rows.end()) {
                            rows.push_back({pad, pin, net});
                        } else if (automatic(same->net) && !automatic(net)) {
                            same->net = net;
                        }
                    }
                }
            }
            std::ranges::stable_sort(rows, [](const Row& a, const Row& b) { return naturalCompare(a.pad, b.pad, true) < 0; });
            for (const auto& row : rows) {
                out += std::format("  ( {:>4} {} )\n", row.pad, spacesToUnderscores(row.net));
            }
            out += " )\n";
        }
        out += ")\n*\n";
        return out;
    }

    std::string cadstarNetlist(const NetlistDesign& design) {
        std::string out = ".HEA\n.TIM " + design.date + "\n.APP \"" + design.tool + "\"\n.TYP FULL\n\n";
        for (const std::size_t component : legacyComponents(design)) {
            std::string footprint = design.shownField(component, "Footprint", design.variant);
            if (footprint.empty()) {
                footprint = "$noname";
            }
            const std::string value = spacesToUnderscores(design.shownField(component, "Value", design.variant));
            out += ".ADD_COM     " + design.placements[component].reference + "     \"" + value + "\"     \"" + footprint + "\"\n";
        }
        out += "\n";
        for (const NetlistNet* net : netsByName(design)) {
            const auto members = legacyMembers(design, *net, false);
            if (members.size() < 2) {
                continue;
            }
            for (std::size_t i = 0; i < members.size(); ++i) {
                const std::string terminal = design.placements[members[i]->placement].reference + "   " + pinNumber(design, *members[i]);
                if (i == 0) {
                    out += ".ADD_TER   " + terminal + "     \"" + netName(design, *net) + "\"\n";
                } else if (i == 1) {
                    out += ".TER       " + terminal + "\n";
                } else {
                    out += "            " + terminal + "\n";
                }
            }
        }
        out += "\n.END\n";
        return out;
    }

    std::string padsNetlist(const NetlistDesign& design) {
        std::string out = "*PADS-PCB*\n*PART*\n";
        for (const std::size_t component : legacyComponents(design)) {
            std::string footprint = spacesToUnderscores(trimmed(design.shownField(component, "Footprint", design.variant)));
            if (footprint.empty()) {
                footprint = spacesToUnderscores(design.shownField(component, "Value", design.variant));
            }
            out += std::format("{:<16} {}\n", design.placements[component].reference, footprint);
        }
        out += "\n*NET*\n";
        for (const NetlistNet* net : netsByName(design)) {
            const auto members = legacyMembers(design, *net, false);
            if (members.size() < 2) {
                continue;
            }
            out += "*SIGNAL* " + netName(design, *net) + "\n";
            for (std::size_t i = 0; i < members.size(); ++i) {
                out += design.placements[members[i]->placement].reference + "." + pinNumber(design, *members[i]);
                out += i > 0 && i % 6 == 0 ? "\n" : " ";
            }
            out += "\n";
        }
        out += "*END*\n";
        return out;
    }

    namespace {

        /// Text as the Telesis files take it: a micro sign or Greek mu `u`, an
        /// apostrophe, an exclamation mark and anything else outside printable
        /// ASCII `?` (a character at a time).
        std::string telesisText(std::string_view text) {
            std::string out;
            for (std::size_t i = 0; i < text.size();) {
                const auto c = static_cast<unsigned char>(text[i]);
                std::size_t length = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
                length = std::min(length, text.size() - i);
                const std::string_view character = text.substr(i, length);
                i += length;
                if (character == "\xC2\xB5" || character == "\xCE\xBC") {
                    out += 'u';
                } else if (length > 1 || c < 0x20 || c > 0x7E || c == '\'' || c == '!') {
                    out += '?';
                } else {
                    out += static_cast<char>(c);
                }
            }
            return out;
        }

        /// Telesis text, single-quoted when it has more than ASCII letters,
        /// digits, `_` and `/`.
        std::string telesisQuoted(std::string_view text) {
            std::string out = telesisText(text);
            const bool plain = std::ranges::all_of(out, [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '/';
            });
            return plain ? out : "'" + out + "'";
        }

        /// A net name as Allegro takes it: upper case, then quoted Telesis text.
        std::string allegroNetName(std::string_view name) {
            std::string upper(name);
            for (char& c : upper) {
                if (c >= 'a' && c <= 'z') {
                    c = static_cast<char>(c - 'a' + 'A');
                }
            }
            return telesisQuoted(upper);
        }

        /// `text` with ASCII letters lowered and anything but `[a-z0-9_-]`
        /// made `_`.
        std::string deviceSanitized(std::string text) {
            for (char& c : text) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                } else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
                    c = '_';
                }
            }
            return text;
        }

        /// A reference split into its prefix and trailing decimal number.
        std::pair<std::string, std::optional<std::uint64_t>> splitReference(const std::string& reference) {
            std::size_t digits = reference.size();
            while (digits > 0 && reference[digits - 1] >= '0' && reference[digits - 1] <= '9') {
                --digits;
            }
            if (digits == reference.size() || reference.size() - digits > 18) {
                return {reference.substr(0, digits), std::nullopt};
            }
            return {reference.substr(0, digits), std::stoull(reference.substr(digits))};
        }

        /// Numerically by trailing number when the prefixes match, else lexically.
        bool referenceBefore(const std::string& a, const std::string& b) {
            const auto [pa, na] = splitReference(a);
            const auto [pb, nb] = splitReference(b);
            if (pa == pb && na && nb && *na != *nb) {
                return *na < *nb;
            }
            return a < b;
        }

        std::string joined(const StringList& items, std::string_view separator) {
            std::string out;
            for (std::size_t i = 0; i < items.size(); ++i) {
                out += (i == 0 ? std::string() : std::string(separator)) + items[i];
            }
            return out;
        }

        /// The item of a library identifier, its nickname stripped.
        std::string itemOf(const std::string& id) {
            const std::size_t colon = id.find(':');
            return colon == std::string::npos ? id : id.substr(colon + 1);
        }

        /// A footprint filter naming one footprint: no `*` or `?`.
        bool concrete(const std::string& filter) { return filter.find_first_of("*?") == std::string::npos; }

    }  // namespace

    netlist::Files allegroNetlist(const NetlistDesign& design) {
        // Packages: components grouped by raw Value, raw Footprint and
        // reference prefix; virtual, board-excluded and pinless ones left out.
        struct Package {
            std::vector<std::size_t> placements;
            std::string device;
            std::string package;
            StringList alternates;
        };
        std::vector<Package> packages;
        std::map<std::tuple<std::string, std::string, std::string>, std::size_t> packageOf;
        for (const std::size_t component : legacyComponents(design)) {
            const NetlistPlacement& p = design.placements[component];
            if (definitionPins(*p.resolved->definition, std::nullopt).empty()) {
                continue;
            }
            const auto key = std::tuple{design.storedField(component, "Value", design.variant).value_or(""),
                                        design.storedField(component, "Footprint", design.variant).value_or(""), splitReference(p.reference).first};
            const auto [found, fresh] = packageOf.emplace(key, packages.size());
            if (fresh) {
                packages.emplace_back();
            }
            packages[found->second].placements.push_back(component);
        }

        // The first nonempty shown value of the first of `names` (without
        // regard to case), placement by placement: their fields, then their
        // cached definitions'.
        const auto search = [&](const Package& package, std::initializer_list<std::string_view> names) -> std::optional<std::string> {
            for (const std::size_t i : package.placements) {
                for (const auto name : names) {
                    for (const auto& property : design.placements[i].symbol->properties) {
                        if (asciiLowered(property.name) == asciiLowered(name)) {
                            if (std::string shown = design.shownField(i, property.name, design.variant); !shown.empty()) {
                                return shown;
                            }
                        }
                    }
                }
            }
            for (const std::size_t i : package.placements) {
                const Symbol& definition = *design.placements[i].resolved->definition;
                for (const auto name : names) {
                    for (const auto& item : definition.items()) {
                        if (const auto* property = std::get_if<schematic::Property>(&item); property && asciiLowered(property->name) == asciiLowered(name)) {
                            if (std::string shown = design.symbolScope(i, design.variant).shownText(property->text.text); !shown.empty()) {
                                return shown;
                            }
                        }
                    }
                }
            }
            return std::nullopt;
        };

        for (auto& package : packages) {
            std::ranges::stable_sort(package.placements, referenceBefore, [&](std::size_t i) -> const std::string& { return design.placements[i].reference; });
            const std::size_t first = package.placements.front();
            const std::string value = design.storedField(first, "Value", design.variant).value_or("");
            const std::string footprint = itemOf(design.storedField(first, "Footprint", design.variant).value_or(""));
            std::string device = footprint.empty() ? value : value + "_" + footprint;
            while (!device.empty() && device.back() == '_') {
                device.pop_back();
            }
            package.device = deviceSanitized(std::move(device));
            // Concrete filters: the package's name when it has no footprint,
            // the rest alternates.
            std::optional<std::string> filter;
            for (const auto& candidate : footprintFilters(*design.placements[first].resolved->definition)) {
                if (!concrete(candidate)) {
                    continue;
                }
                if (footprint.empty() && !filter) {
                    filter = itemOf(candidate);
                } else {
                    package.alternates.push_back(itemOf(candidate));
                }
            }
            package.package = !footprint.empty() ? footprint : filter.value_or(package.device);
        }
        std::ranges::stable_sort(packages, {}, &Package::device);

        netlist::Files out;
        out.text = "(NETLIST)\n(Source: " + design.source + ")\n(Date: " + design.date + ")\n$PACKAGES\n";
        const auto references = [&](const std::vector<std::size_t>& placements) {
            StringList list;
            for (const std::size_t i : placements) {
                list.push_back(design.placements[i].reference);
            }
            return joined(list, ",\n\t");
        };
        // A device name taken twice: its first package's row.
        std::set<std::string> rows;
        for (const auto& package : packages) {
            if (!rows.insert(package.device).second) {
                continue;
            }
            const auto value = search(package, {"Spice_Model", "VALUE"});
            const auto tolerance = search(package, {"TOLERANCE", "TOL"});
            out.text += "! '" + package.device + "'";
            if (value || tolerance) {
                out.text += " ! '" + telesisText(value.value_or("")) + "'";
            }
            if (tolerance) {
                out.text += " ! " + telesisText(*tolerance);
            }
            out.text += " ; " + references(package.placements) + "\n";
        }

        // Rooms: each component's sheet path.
        out.text += "$A_PROPERTIES\n";
        std::map<std::string, std::vector<std::size_t>> rooms;
        for (const auto& package : packages) {
            for (const std::size_t i : package.placements) {
                const NetlistPlacement& p = design.placements[i];
                std::string room;
                if (design.humanPaths[p.page] == "/") {
                    room = design.base.schematicPath ? design.base.schematicPath->stem().string() : std::string();
                } else {
                    std::string path = design.humanPaths[p.page];
                    while (!path.empty() && path.front() == '/') {
                        path.erase(path.begin());
                    }
                    while (!path.empty() && path.back() == '/') {
                        path.pop_back();
                    }
                    std::ranges::replace(path, '/', '-');
                    room = std::move(path);
                }
                for (char& c : room) {
                    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
                        c = '_';
                    }
                }
                rooms[room].push_back(i);
            }
        }
        for (auto& [room, placements] : rooms) {
            std::ranges::stable_sort(placements, referenceBefore, [&](std::size_t i) -> const std::string& { return design.placements[i].reference; });
            out.text += "'ROOM' '" + room + "' ; " + references(placements) + "\n";
        }

        // Nets, by their original names, their members' pads mapped.
        out.text += "$NETS\n";
        for (const NetlistNet* net : netsByName(design)) {
            StringList members;
            for (const NetlistPin* pin : legacyMembers(design, *net, true)) {
                for (const auto& pad : design.pads(pin->placement, pin->sub, design.variant)) {
                    members.push_back(design.placements[pin->placement].reference + "." + pad);
                }
            }
            if (!members.empty()) {
                out.text += allegroNetName(netName(design, *net)) + "; " + joined(members, ",\n\t") + "\n";
            }
        }
        out.text += "$END\n";

        // A device file for each package; a device name taken twice is
        // written again, the last package's replacing the first's.
        for (const auto& package : packages) {
            const std::size_t first = package.placements.front();
            const NetlistPlacement& p = design.placements[first];
            const std::int64_t version = design.documentOf(p.page).version();
            std::vector<const schematic::LibraryPin*> pins = definitionPins(*p.resolved->definition, std::nullopt);
            std::ranges::stable_sort(pins, [&](const schematic::LibraryPin* a, const schematic::LibraryPin* b) {
                return naturalCompare(shownPinText(a->number, version), shownPinText(b->number, version), true) < 0;
            });
            std::set<std::string> seen;
            StringList functions;
            StringList numbers;
            for (const auto* pin : pins) {
                if (!seen.insert(pin->number ? pin->number->text.text : std::string()).second) {
                    continue;
                }
                const std::string number = shownPinText(pin->number, version);
                std::string function = shownPinText(pin->name, version) + "__" + number;
                for (char& c : function) {
                    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '+' || c == '?' || c == '/' || c == '-')) {
                        c = '?';
                    }
                }
                functions.push_back(function);
                numbers.push_back(number);
            }
            std::string text = "PACKAGE '" + package.package + "'\nCLASS IC\nPINCOUNT " + std::to_string(numbers.size()) + "\n";
            text += "PINORDER MAIN " + joined(functions, ",\n\t") + "\n";
            text += "FUNCTION MAIN MAIN " + joined(numbers, ",\n\t") + "\n";
            const auto property = [&](const char* name, const std::optional<std::string>& value) {
                if (value) {
                    text += std::string("PACKAGEPROP ") + name + " " + telesisQuoted(*value) + "\n";
                }
            };
            property("VALUE", search(package, {"Spice_Model", "VALUE"}));
            property("TOL", search(package, {"TOLERANCE", "TOL"}));
            if (!package.alternates.empty()) {
                text += "PACKAGEPROP ALT_SYMBOLS '(" + joined(package.alternates, ",") + ")'\n";
            }
            property("PART_NUMBER", search(package, {"PART_NUMBER", "mpn", "mfr_pn"}));
            property("HEIGHT", search(package, {"HEIGHT"}));
            text += "END\n";
            const std::string name = package.device + ".txt";
            if (const auto same = std::ranges::find(out.devices, name, &std::pair<std::string, std::string>::first); same != out.devices.end()) {
                same->second = std::move(text);
            } else {
                out.devices.emplace_back(name, std::move(text));
            }
        }
        return out;
    }

}  // namespace qicad::detail
