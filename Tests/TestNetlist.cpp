/// @file
/// Netlists, in each format.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "NumberedSheets.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Netlist.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::netlist::Format;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    constexpr const char* rootUuid = "a0000000-0000-4000-8000-000000000001";
    constexpr const char* date = "2026-01-02T03:04:05";
    constexpr const char* tool = "test tool";

    int nextId = 100;

    std::string uuid() { return "(uuid \"e0000000-0000-4000-8000-000000" + std::to_string(100000 + nextId++) + "\")"; }

    /// The UUID of placed symbol `n`: `c0000000-0000-4000-8000-00000000000n`.
    std::string symbolUuid(int n) { return "c0000000-0000-4000-8000-0000000000" + std::string(n < 10 ? "0" : "") + std::to_string(n); }

    std::string num(double v) { return std::to_string(v); }

    std::string property(const std::string& name, const std::string& value) {
        return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
    }

    std::string wire(double x0, double y0, double x1, double y1) {
        return "(wire (pts (xy " + num(x0) + " " + num(y0) + ") (xy " + num(x1) + " " + num(y1) + ")) (stroke (width 0) (type default)) " + uuid() + ")";
    }

    std::string label(const std::string& kind, const std::string& text, double x, double y) {
        const std::string shape = kind == "global_label" || kind == "hierarchical_label" ? " (shape input)" : "";
        return "(" + kind + " \"" + text + "\"" + shape + " (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + ")";
    }

    std::string noConnect(double x, double y) { return "(no_connect (at " + num(x) + " " + num(y) + ") " + uuid() + ")"; }

    std::string pin(const std::string& type, double x, double angle, const std::string& name, const std::string& number) {
        return " (pin " + type + " line (at " + num(x) + " 0 " + num(angle) + ") (length 1) (name \"" + name + "\" " + effects + ") (number \"" + number +
               "\" " + effects + "))";
    }

    /// `L:R` (pins 1 and 2), `L:U` (two units: pin 1 `A`, pin 2 `B`), `L:S`
    /// (stacked `[3,1]` named `~`, and unnamed `[A1-A3]`) and `P:GND`.
    std::string library() {
        const std::string flags = " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)";
        return "(lib_symbols"
               " (symbol \"L:R\"" + flags + property("Reference", "R") + property("Value", "R") + property("Footprint", "") +
               property("Datasheet", "") + property("Description", "Resistor") + property("ki_keywords", "res") + property("ki_fp_filters", "R_* Resistor*") +
               "  (symbol \"R_1_1\"" + pin("passive", -2.54, 0, "", "1") + pin("passive", 2.54, 180, "", "2") + "))"
               " (symbol \"L:U\"" + flags + property("Reference", "U") + property("Value", "U") + property("Description", "Dual") +
               "  (symbol \"U_1_1\"" + pin("input", -2.54, 0, "A", "1") + ")"
               "  (symbol \"U_2_1\"" + pin("output", -2.54, 0, "B", "2") + "))"
               " (symbol \"L:S\"" + flags + property("Reference", "S") + property("Value", "S") +
               "  (symbol \"S_1_1\"" + pin("passive", -2.54, 0, "~", "[3,1]") + pin("passive", 2.54, 180, "", "[A1-A3]") + "))"
               " (symbol \"P:GND\" (power global)" + flags + property("Reference", "#PWR") + property("Value", "GND") +
               "  (symbol \"GND_1_1\" (pin power_in line (at 0 0 0) (length 0) (hide yes) (name \"GND\" " + effects + ") (number \"1\" " + effects + ")))))";
    }

    /// A placed symbol: its library ID, reference and unit for `path`, where,
    /// its UUID, its fields beyond the reference, and more instance members.
    std::string symbol(const std::string& libraryId, const std::string& reference, int unit, double x, double y, const std::string& id,
                       const std::string& fields, const std::string& path = std::string("/") + rootUuid, const std::string& instanceMore = "") {
        return "(symbol (lib_id \"" + libraryId + "\") (at " + num(x) + " " + num(y) + " 0) (unit " + std::to_string(unit) +
               ") (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"" + id + "\")" +
               property("Reference", reference) + fields + " (instances (project \"p\" (path \"" + path + "\" (reference \"" + reference + "\") (unit " +
               std::to_string(unit) + ")" + instanceMore + "))))";
    }

    std::string resistor(const std::string& reference, double x, double y, int n, const std::string& value, const std::string& more = "") {
        return symbol("L:R", reference, 1, x, y, symbolUuid(n), property("Value", value) + property("Footprint", "R:R_0603") + more);
    }

    std::string ground(double x, double y, int n) { return symbol("P:GND", "#PWR01", 1, x, y, symbolUuid(n), property("Value", "GND")); }

    /// A root schematic of `items`, `head` (a title block) before its library.
    qicad::Schematic schematic(const std::string& items, const std::string& head = "") {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" + head +
                                              library() + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    /// R1 (1k) pin 2 and R2 (10 k) pin 1 wired and labelled MID; R1 pin 1
    /// on GND; R2 pin 2 flagged as not connected.
    std::string basic() {
        return resistor("R1", 10, 10, 1, "1k") + resistor("R2", 30, 10, 2, "10 k") + wire(12.54, 10, 27.46, 10) + label("label", "MID", 20, 10) +
               ground(7.46, 10, 3) + noConnect(32.54, 10);
    }

    std::string replaced(std::string text, const std::string& from, const std::string& to) {
        text.replace(text.find(from), from.size(), to);
        return text;
    }

    fs::path scratch(const std::string& name) {
        const fs::path directory = fs::temp_directory_path() / ("qicad_netlist_test_" + name);
        fs::remove_all(directory);
        fs::create_directories(directory);
        return directory;
    }

    qicad::netlist::Options options(Format format = Format::KiCad) {
        qicad::netlist::Options out;
        out.format = format;
        out.date = date;
        out.tool = tool;
        return out;
    }

    qicad::netlist::Netlist tree(const qicad::Schematic& root, const qicad::netlist::Options& chosen = options(), const qicad::Environment& base = {}) {
        const qicad::Environment environment = base.forSchematic(root, "/work/root.kicad_sch");
        auto made = root.netlist(environment, chosen);
        REQUIRE_OK(made);
        return std::move(*made);
    }

    std::string text(const qicad::Schematic& root, Format format, const qicad::Environment& base = {}) {
        const qicad::Environment environment = base.forSchematic(root, "/work/root.kicad_sch");
        auto files = root.netlistFiles(environment, options(format));
        REQUIRE_OK(files);
        return std::move(files->text);
    }

    const qicad::netlist::Net& net(const qicad::netlist::Netlist& netlist, const std::string& name) {
        const auto found = std::ranges::find(netlist.nets, name, &qicad::netlist::Net::name);
        REQUIRE(found != netlist.nets.end());
        return *found;
    }

    const qicad::netlist::Component& component(const qicad::netlist::Netlist& netlist, std::string_view reference) {
        const auto found = std::ranges::find(netlist.components, reference, &qicad::netlist::Component::reference);
        REQUIRE(found != netlist.components.end());
        return *found;
    }

    qicad::Project projectWith(const std::string& json) {
        auto parsed = qicad::Project::parse(json);
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    std::string footprintWithPads(const std::string& name, const std::vector<std::string>& pads) {
        std::string out = "(footprint \"" + name + "\" (version 20260206) (layer \"F.Cu\")";
        for (std::size_t i = 0; i < pads.size(); ++i) {
            out += " (pad \"" + pads[i] + "\" smd rect (at " + std::to_string(i) + " 0) (size 1 1) (layers \"F.Cu\"))";
        }
        return out + ")";
    }

    std::string slurp(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

}  // namespace

TEST_CASE("netlist: formats, extensions and the job's variant") {
    CHECK(qicad::netlist::to_string(Format::OrcadPcb2) == "orcadpcb2");
    CHECK(qicad::netlist::formatNamed("spicemodel") == Format::SpiceModel);
    CHECK(!qicad::netlist::formatNamed("KiCad").has_value());
    CHECK(qicad::netlist::extension(Format::Cadstar) == ".frp");
    CHECK(qicad::netlist::extension(Format::Pads) == ".asc");
    CHECK(qicad::netlist::defaultOutputPath("/a/board.kicad_sch", Format::Xml) == fs::path("/a/board.xml"));
    CHECK(qicad::netlist::jobVariant({"Lite", "Full"}, "Full") == "Lite");
    CHECK(qicad::netlist::jobVariant({"all"}, "Full") == "Full");
    CHECK(qicad::netlist::jobVariant({}, std::nullopt) == std::nullopt);
}

TEST_CASE("netlist: components and nets of a flat design") {
    const auto netlist = tree(schematic(basic()));
    CHECK(netlist.boardTransfer);
    CHECK(netlist.warnings.empty());
    CHECK(netlist.design.source == test::rooted("/work/root.kicad_sch").string());
    CHECK(netlist.design.date == date);
    CHECK(netlist.design.tool == tool);
    REQUIRE(netlist.design.sheets.size() == 1);
    CHECK(netlist.design.sheets[0].names == "/");
    CHECK(netlist.design.sheets[0].tstamps == "/");
    CHECK(netlist.design.sheets[0].source == "root.kicad_sch");

    // The power symbol is not a component.
    REQUIRE(netlist.components.size() == 2);
    const auto& r1 = netlist.components[0];
    CHECK(r1.reference == "R1");
    CHECK(r1.value == "1k");
    CHECK(r1.footprint == "R:R_0603");
    CHECK(r1.library == "L");
    CHECK(r1.part == "R");
    CHECK((r1.fields == std::vector<qicad::netlist::Field>{{"Footprint", "R:R_0603"}, {"Datasheet", ""}, {"Description", ""}}));
    CHECK((r1.libraryProperties == std::vector<qicad::netlist::Property>{{"ki_keywords", "res"}, {"ki_fp_filters", "R_* Resistor*"}}));
    CHECK(r1.sheetNames == "/");
    CHECK(r1.sheetPath == "/");
    CHECK((r1.uuids == qicad::StringList{symbolUuid(1)}));
    REQUIRE(r1.units.size() == 1);
    CHECK((r1.units[0].pins == qicad::StringList{"1", "2"}));
    CHECK(netlist.components[1].value == "10 k");

    // Nets: named scalars, by name, coded from 1; the power pin is not a node.
    REQUIRE(netlist.nets.size() == 3);
    CHECK(netlist.nets[0].name == "/MID");
    CHECK(netlist.nets[0].code == 1);
    CHECK((netlist.nets[0].nodes == std::vector<qicad::netlist::Node>{{"R1", "2", std::nullopt, "passive"}, {"R2", "1", std::nullopt, "passive"}}));
    CHECK(netlist.nets[1].name == "GND");
    CHECK((netlist.nets[1].nodes == std::vector<qicad::netlist::Node>{{"R1", "1", std::nullopt, "passive"}}));
    // A flagged lone pin's type says so.
    CHECK(netlist.nets[2].code == 3);
    CHECK((netlist.nets[2].nodes == std::vector<qicad::netlist::Node>{{"R2", "2", std::nullopt, "passive+no_connect"}}));

    REQUIRE(netlist.libraryParts.size() == 1);
    const auto& part = netlist.libraryParts[0];
    CHECK(part.library == "L");
    CHECK(part.part == "R");
    CHECK(part.description == "Resistor");
    CHECK((part.footprints == qicad::StringList{"R_*", "Resistor*"}));
    CHECK((part.pins == std::vector<qicad::netlist::LibraryPartPin>{{"1", "", "passive"}, {"2", "", "passive"}}));
    REQUIRE(!part.fields.empty());
    CHECK(part.fields[0].name == "Reference");
}

TEST_CASE("netlist: native and XML text") {
    const auto root = schematic(basic());
    const std::string native = text(root, Format::KiCad);
    CHECK(native.starts_with("(export\n"));
    CHECK(native.ends_with(")\n"));
    const std::string flat = test::flat(native);
    std::string source;
    for (const char c : test::rooted("/work/root.kicad_sch").string()) {
        source += c == '\\' ? std::string("\\\\") : std::string(1, c);
    }
    CHECK(flat.starts_with("(export (version \"E\") (design (source \"" + source + "\") (date \"2026-01-02T03:04:05\") (tool \"test tool\")"));
    CHECK(flat.find("(comp (ref \"R1\") (value \"1k\") (footprint \"R:R_0603\") (fields (field (name \"Footprint\") \"R:R_0603\") (field (name \"Datasheet\")) "
                    "(field (name \"Description\"))) (libsource (lib \"L\") (part \"R\")") != std::string::npos);
    CHECK(flat.find("(tstamps \"" + symbolUuid(1) + "\")") != std::string::npos);
    CHECK(flat.find("(net (code \"1\") (name \"/MID\") (class \"Default\") (node (ref \"R1\") (pin \"2\") (pintype \"passive\")) (node (ref \"R2\") (pin \"1\") (pintype \"passive\")))") !=
          std::string::npos);
    // Native always has groups and variants, but net chains only when there are some.
    CHECK(flat.find("(groups) (variants) (libparts") != std::string::npos);
    CHECK(flat.find("net_chains") == std::string::npos);

    const std::string xml = text(root, Format::Xml);
    CHECK(xml.starts_with("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<export version=\"E\">\n"));
    CHECK(xml.find("<node ref=\"R1\" pin=\"2\" pintype=\"passive\"/>") != std::string::npos);
    CHECK(xml.find("<field name=\"Footprint\">R:R_0603</field>") != std::string::npos);
    CHECK(xml.find("<field name=\"Datasheet\"/>") != std::string::npos);
    CHECK(xml.find("<groups") == std::string::npos);
    CHECK(xml.find("<variants") == std::string::npos);
    CHECK(xml.ends_with("</export>\n"));
}

TEST_CASE("netlist: units of one reference make one component") {
    // U1 unit 2 placed first (lower UUID) with an empty value; unit 1 gives it.
    const std::string items = symbol("L:U", "U1", 2, 40, 40, symbolUuid(1), property("Value", "") + property("Description", "second") + property("Grade", "B")) +
                              symbol("L:U", "U1", 1, 10, 10, symbolUuid(2), property("Value", "LM358") + property("Note", "") + property("Description", "first") +
                                                                                 property("Grade", "A")) +
                              symbol("L:U", "U1", 2, 40, 80, symbolUuid(3), property("Value", "") + property("Note", "late")) + wire(0, 10, 7.46, 10) +
                              label("label", "IN", 0, 10);
    const auto netlist = tree(schematic(items));
    REQUIRE(netlist.components.size() == 1);
    const auto& u1 = netlist.components[0];
    CHECK(u1.value == "LM358");
    // The lowest unit's description, but libsource's is the cached definition's.
    CHECK(u1.description == "first");
    CHECK(u1.libraryDescription == "Dual");
    // The lowest UUID represents it; the other placements come first.
    CHECK((u1.uuids == qicad::StringList{symbolUuid(2), symbolUuid(3), symbolUuid(1)}));
    // User fields in the order met (by UUID here); values nonempty first,
    // then from the lowest unit.
    CHECK((u1.fields == std::vector<qicad::netlist::Field>{
                            {"Grade", "A"}, {"Note", "late"}, {"Footprint", ""}, {"Datasheet", ""}, {"Description", "first"}}));
    REQUIRE(u1.units.size() == 2);
    CHECK(u1.units[0].name == "A");
    CHECK((u1.units[0].pins == qicad::StringList{"1"}));
    CHECK(u1.units[1].name == "B");
    CHECK((u1.units[1].pins == qicad::StringList{"2"}));
    // A named pin's function is its name and pad.
    CHECK((net(netlist, "/IN").nodes == std::vector<qicad::netlist::Node>{{"U1", "1", "A_1", "input"}}));
    // The duplicate unit 2 is reported, but the export goes on.
    CHECK(netlist.warnings.size() == 1);
}

TEST_CASE("netlist: stacked pin numbers give a node for each pad") {
    const auto netlist = tree(schematic(symbol("L:S", "S1", 1, 10, 10, symbolUuid(1), property("Value", "S")) + wire(0, 10, 7.46, 10) +
                                        label("label", "P", 0, 10) + wire(12.54, 10, 20, 10) + label("label", "Q", 20, 10)));
    CHECK((net(netlist, "/P").nodes == std::vector<qicad::netlist::Node>{{"S1", "3", "~_3", "passive"}, {"S1", "1", "~_1", "passive"}}));
    CHECK((net(netlist, "/Q").nodes ==
           std::vector<qicad::netlist::Node>{{"S1", "A1", "A1", "passive"}, {"S1", "A2", "A2", "passive"}, {"S1", "A3", "A3", "passive"}}));
    REQUIRE(netlist.components.size() == 1);
    CHECK((netlist.components[0].units[0].pins == qicad::StringList{"3", "1", "A1", "A2", "A3"}));
}

TEST_CASE("netlist: preflight warnings do not stop the export") {
    const auto netlist = tree(schematic(resistor("R?", 10, 10, 1, "1k") + resistor("R5", 10, 30, 2, "1k") + resistor("R5", 10, 50, 3, "2k")));
    REQUIRE(netlist.warnings.size() == 2);
    CHECK(netlist.warnings[0].code == qicad::ErrorCode::InvalidValue);
    CHECK(netlist.warnings[1].code == qicad::ErrorCode::DuplicateEntry);
    // Equal references are one component, the lowest UUID representing it.
    CHECK(netlist.components.size() == 2);
    CHECK(component(netlist, "R5").value == "1k");
}

TEST_CASE("netlist: board exclusion and BOM-oriented XML") {
    // R2 is excluded from the BOM, R3 (also on MID) from the board.
    const std::string items = resistor("R1", 10, 10, 1, "1k") + replaced(resistor("R2", 30, 10, 2, "10 k"), "(in_bom yes)", "(in_bom no)") +
                              wire(12.54, 10, 27.46, 10) + label("label", "MID", 20, 10) +
                              replaced(resistor("R3", 50, 10, 4, "1M"), "(on_board yes)", "(on_board no)") + wire(52.54, 10, 60, 10) +
                              label("label", "MID", 60, 10);
    const auto root = schematic(items);
    // Native: R3 is not a component, nor a node; its library part stays.
    const auto native = tree(root);
    CHECK(native.components.size() == 2);
    CHECK(native.libraryParts.size() == 1);
    CHECK(net(native, "/MID").nodes.size() == 2);
    CHECK(std::ranges::find(component(native, "R2").properties, qicad::netlist::Property{"exclude_from_bom", std::nullopt}) !=
          component(native, "R2").properties.end());
    // XML keeps both; for a BOM it drops what is excluded from it.
    auto xml = options(Format::Xml);
    const auto generic = tree(root, xml);
    CHECK(!generic.boardTransfer);
    CHECK(generic.components.size() == 3);
    CHECK(net(generic, "/MID").nodes.size() == 3);
    xml.bom = true;
    const auto bom = tree(root, xml);
    CHECK(bom.components.size() == 2);
    CHECK(std::ranges::none_of(bom.components, [](const auto& c) { return c.reference == "R2"; }));
    CHECK(net(bom, "/MID").nodes.size() == 2);
}

TEST_CASE("netlist: OrCAD PCB II") {
    CHECK(text(schematic(basic()), Format::OrcadPcb2) == "( { EESchema Netlist Version 1.1 created  2026-01-02T03:04:05 }\n"
                                                         " ( /" + symbolUuid(1) + " R:R_0603  R1 1k\n"
                                                         "  (    1 GND )\n"
                                                         "  (    2 /MID )\n"
                                                         " )\n"
                                                         " ( /" + symbolUuid(2) + " R:R_0603  R2 10_k\n"
                                                         "  (    1 /MID )\n"
                                                         "  (    2 unconnected-(R2-Pad2) )\n"
                                                         " )\n"
                                                         ")\n"
                                                         "*\n");
}

TEST_CASE("netlist: CADSTAR") {
    CHECK(text(schematic(basic()), Format::Cadstar) == ".HEA\n"
                                                       ".TIM 2026-01-02T03:04:05\n"
                                                       ".APP \"test tool\"\n"
                                                       ".TYP FULL\n"
                                                       "\n"
                                                       ".ADD_COM     R1     \"1k\"     \"R:R_0603\"\n"
                                                       ".ADD_COM     R2     \"10_k\"     \"R:R_0603\"\n"
                                                       "\n"
                                                       ".ADD_TER   R1   2     \"/MID\"\n"
                                                       ".TER       R2   1\n"
                                                       "\n"
                                                       ".END\n");
}

TEST_CASE("netlist: PADS-PCB") {
    // Eight resistors on one net: seven tokens on the first line.
    std::string items;
    for (int i = 1; i <= 8; ++i) {
        items += resistor("R" + std::to_string(i), 10, 10.0 * i, i, "1k") + label("label", "BUS", 7.46, 10.0 * i);
    }
    CHECK(text(schematic(items), Format::Pads) == "*PADS-PCB*\n"
                                                  "*PART*\n"
                                                  "R1               R:R_0603\n"
                                                  "R2               R:R_0603\n"
                                                  "R3               R:R_0603\n"
                                                  "R4               R:R_0603\n"
                                                  "R5               R:R_0603\n"
                                                  "R6               R:R_0603\n"
                                                  "R7               R:R_0603\n"
                                                  "R8               R:R_0603\n"
                                                  "\n"
                                                  "*NET*\n"
                                                  "*SIGNAL* /BUS\n"
                                                  "R1.1 R2.1 R3.1 R4.1 R5.1 R6.1 R7.1\n"
                                                  "R8.1 \n"
                                                  "*END*\n");
}

TEST_CASE("netlist: Allegro and its device files") {
    const auto root = schematic(basic() + resistor("R10", 50, 10, 4, "1k", property("Tolerance", "5%")));
    const qicad::Environment environment = qicad::Environment{}.forSchematic(root, "/work/root.kicad_sch");
    const auto files = root.netlistFiles(environment, options(Format::Allegro));
    REQUIRE_OK(files);
    CHECK(files->text == "(NETLIST)\n"
                         "(Source: " + test::rooted("/work/root.kicad_sch").string() + ")\n"
                         "(Date: 2026-01-02T03:04:05)\n"
                         "$PACKAGES\n"
                         "! '10_k_r_0603' ! '10 k' ; R2\n"
                         "! '1k_r_0603' ! '1k' ! 5% ; R1,\n\tR10\n"
                         "$A_PROPERTIES\n"
                         "'ROOM' 'root' ; R1,\n\tR2,\n\tR10\n"
                         "$NETS\n"
                         "/MID; R1.2,\n\tR2.1\n"
                         "GND; R1.1\n"
                         "'UNCONNECTED-(R10-PAD1)'; R10.1\n"
                         "'UNCONNECTED-(R10-PAD2)'; R10.2\n"
                         "'UNCONNECTED-(R2-PAD2)'; R2.2\n"
                         "$END\n");
    REQUIRE(files->devices.size() == 2);
    CHECK(files->devices[0].first == "10_k_r_0603.txt");
    CHECK(files->devices[1].second == "PACKAGE 'R_0603'\n"
                                      "CLASS IC\n"
                                      "PINCOUNT 2\n"
                                      "PINORDER MAIN __1,\n\t__2\n"
                                      "FUNCTION MAIN MAIN 1,\n\t2\n"
                                      "PACKAGEPROP VALUE 1k\n"
                                      "PACKAGEPROP TOL '5%'\n"
                                      "END\n");

    // Written beside the main file.
    const fs::path directory = scratch("allegro");
    const auto warnings = root.exportNetlist(directory / "out.txt", environment, options(Format::Allegro));
    REQUIRE_OK(warnings);
    CHECK(slurp(directory / "out.txt") == files->text);
    CHECK(slurp(directory / "devices" / "1k_r_0603.txt") == files->devices[1].second);
    fs::remove_all(directory);
}

TEST_CASE("netlist: SPICE is written as text, and the tree only for version-E formats") {
    const auto root = schematic(basic());
    const qicad::Environment environment = qicad::Environment{}.forSchematic(root, "/work/root.kicad_sch");
    CHECK(text(root, Format::Spice) ==
          ".title KiCad schematic\n"
          "R1 GND /MID 1k\n"
          "R2 /MID unconnected-_R2-Pad2_ 10k\n"
          ".end\n");
    const auto pads = root.netlist(environment, options(Format::Pads));
    REQUIRE(!pads.has_value());
    CHECK(pads.error().code == qicad::ErrorCode::InvalidArgument);
    const auto spice = root.netlist(environment, options(Format::Spice));
    REQUIRE(!spice.has_value());
    CHECK(spice.error().code == qicad::ErrorCode::InvalidArgument);
    const fs::path directory = scratch("spice");
    REQUIRE_OK(root.exportNetlist(directory / "out.cir", environment, options(Format::SpiceModel)));
    CHECK(slurp(directory / "out.cir").starts_with("*\n\n.subckt root\n"));
    // A current sheet not in the hierarchy.
    auto chosen = options(Format::Spice);
    chosen.spice.currentSheet = "/nowhere";
    const auto nowhere = root.netlistFiles(environment, chosen);
    REQUIRE(!nowhere.has_value());
    CHECK(nowhere.error().code == qicad::ErrorCode::InvalidArgument);
    fs::remove_all(directory);
}

TEST_CASE("netlist: text variables, as the job overrides them") {
    auto chosen = options();
    chosen.textVariables = {{"PART", "LM7805"}};
    const auto netlist = tree(schematic(resistor("R1", 10, 10, 1, "${PART}")), chosen);
    CHECK(netlist.components[0].value == "LM7805");
    CHECK((netlist.design.textVariables == qicad::StringMap{{"PART", "LM7805"}}));
}

namespace {

    /// A root placing `child.kicad_sch` twice (S1, S2); the child holds a
    /// resistor, R1 in S1 and R2 in S2, its pin 1 on hierarchical label IN
    /// and pin 2 on local label Q.  A rule area on the root covers S1 and
    /// gives it the component class Analog.  More items for the child and
    /// the root may be given.
    struct Hierarchy {
        fs::path directory = scratch("hierarchy");
        qicad::Schematic root;
        qicad::Environment environment;
        static constexpr const char* s1 = "b0000000-0000-4000-8000-000000000001";
        static constexpr const char* s2 = "b0000000-0000-4000-8000-000000000002";

        explicit Hierarchy(const std::string& childMore = "", const std::string& rootMore = "") {
            const std::string prefix = std::string("/") + rootUuid + "/";
            std::string child = symbol("L:R", "R1", 1, 10, 10, symbolUuid(1), property("Value", "1k") + property("Footprint", "R:R_0603"), prefix + s1);
            const std::string second = " (path \"" + prefix + s2 + "\" (reference \"R2\") (unit 1))";
            child.insert(child.rfind(")))"), second);
            const auto document = schematic(child + wire(0, 10, 7.46, 10) + label("hierarchical_label", "IN", 0, 10) + wire(12.54, 10, 20, 10) +
                                            label("label", "Q", 20, 10) + childMore);
            REQUIRE_OK(document.write(directory / "child.kicad_sch"));
            const auto sheet = [&](const std::string& id, const std::string& name, double y, const std::string& page) {
                return "(sheet (at 50 " + num(y) + ") (size 20 10) (uuid \"" + id + "\")"
                       " (pin \"IN\" input (at 50 " + num(y + 5) + " 180) " + effects + " " + uuid() + ")"
                       " (property \"Sheetname\" \"" + name + "\" (at 50 " + num(y) + " 0) " + effects + ")"
                       " (property \"Sheetfile\" \"child.kicad_sch\" (at 50 " + num(y + 10) + " 0) " + effects + ")"
                       " (property \"Supplier\" \"Acme\" (at 50 " + num(y) + " 0) " + effects + ")"
                       " (instances (project \"p\" (path \"/" + rootUuid + "\" (page \"" + page + "\")))))";
            };
            const std::string area = "(rule_area (polyline (pts (xy 45 -5) (xy 75 -5) (xy 75 15) (xy 45 15)) (stroke (width 0) (type dash)) (fill (type none)) " +
                                     uuid() + "))";
            const std::string directive = "(directive_label \"\" (at 45 0 0) (shape round) (length 2.54) " + std::string(effects) + " " + uuid() +
                                          property("Component Class", "Analog") + ")";
            root = schematic(sheet(s1, "S1", 0, "2") + sheet(s2, "S2", 40, "3") + wire(30, 5, 50, 5) + label("label", "TOP", 30, 5) + area + directive +
                             rootMore);
            environment.projectPath = directory / "p.kicad_pro";
            environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
        }
        ~Hierarchy() { fs::remove_all(directory); }
    };

}  // namespace

TEST_CASE("netlist: each use of a sheet, its paths, properties and classes") {
    Hierarchy hierarchy;
    auto made = hierarchy.root.netlist(hierarchy.environment, options());
    REQUIRE_OK(made);
    const auto& netlist = *made;
    REQUIRE(netlist.design.sheets.size() == 3);
    CHECK(netlist.design.sheets[1].number == 2);
    CHECK(netlist.design.sheets[1].names == "/S1/");
    CHECK(netlist.design.sheets[1].tstamps == std::string("/") + Hierarchy::s1 + "/");
    CHECK(netlist.design.sheets[2].names == "/S2/");
    CHECK(netlist.design.sheets[2].source == "child.kicad_sch");

    REQUIRE(netlist.components.size() == 2);
    const auto& r1 = component(netlist, "R1");
    const auto& r2 = component(netlist, "R2");
    CHECK(r1.sheetNames == "/S1/");
    CHECK(r2.sheetPath == std::string("/") + Hierarchy::s2 + "/");
    CHECK((r1.uuids == qicad::StringList{symbolUuid(1)}));
    // Its sheet's fields are its properties.
    CHECK(std::ranges::find(r1.properties, qicad::netlist::Property{"Supplier", "Acme"}) != r1.properties.end());
    CHECK((r1.componentClasses == qicad::StringList{"Analog"}));
    CHECK(r2.componentClasses.empty());

    // S1's IN joins the root's TOP; S2's is its own.
    CHECK((net(netlist, "/TOP").nodes == std::vector<qicad::netlist::Node>{{"R1", "1", std::nullopt, "passive"}}));
    CHECK((net(netlist, "/S2/IN").nodes == std::vector<qicad::netlist::Node>{{"R2", "1", std::nullopt, "passive"}}));
    CHECK((net(netlist, "/S1/Q").nodes == std::vector<qicad::netlist::Node>{{"R1", "2", std::nullopt, "passive"}}));

    // OrCAD names each by its full placement identity.
    auto files = hierarchy.root.netlistFiles(hierarchy.environment, options(Format::OrcadPcb2));
    REQUIRE_OK(files);
    CHECK(files->text.find(" ( /" + std::string(Hierarchy::s1) + "/" + symbolUuid(1) + " R:R_0603  R1 1k\n") != std::string::npos);
    CHECK(files->text.find(" ( /" + std::string(Hierarchy::s2) + "/" + symbolUuid(1) + " R:R_0603  R2 1k\n") != std::string::npos);
}

TEST_CASE("netlist: sheets and components are in the order of their page numbers") {
    const test::NumberedSheets sheets("netlist");
    auto made = sheets.root.netlist(sheets.environment, options());
    REQUIRE_OK(made);
    // N is before the sheet placing it, and the root last.
    std::vector<std::string> names;
    for (const auto& sheet : made->design.sheets) {
        CHECK(sheet.number == static_cast<std::int64_t>(names.size()) + 1);
        names.push_back(sheet.names);
    }
    CHECK((names == std::vector<std::string>{"/B/N/", "/B/", "/A/", "/"}));
    CHECK(made->design.sheets[0].tstamps == sheets.pathN.substr(std::string(sheets.rootPath).size()) + "/");
    CHECK(made->design.sheets[3].tstamps == "/");

    std::vector<std::string> components;
    for (const auto& c : made->components) {
        components.push_back(c.reference + " " + c.value + " " + c.sheetNames);
    }
    CHECK((components == std::vector<std::string>{"R1 1k /B/N/", "R9 on N /B/N/", "R3 1k /B/", "R2 1k /A/", "R9 on A /A/", "R4 1k /"}));

    // What a sheet takes from those placing it does not depend on the order.
    CHECK((net(*made, "/B/N/X").nodes == std::vector<qicad::netlist::Node>{{"R1", "1", std::nullopt, "passive"}}));
    CHECK((component(*made, "R1").componentClasses == qicad::StringList{"Analog"}));
    CHECK((component(*made, "R3").componentClasses == qicad::StringList{"Analog"}));
    CHECK(component(*made, "R2").componentClasses.empty());
    CHECK(component(*made, "R4").componentClasses.empty());

    // The legacy formats take them in the same order.
    auto files = sheets.root.netlistFiles(sheets.environment, options(Format::OrcadPcb2));
    REQUIRE_OK(files);
    std::vector<std::size_t> at;
    for (const char* reference : {"  R1 1k", "  R3 1k", "  R2 1k", "  R4 1k"}) {
        at.push_back(files->text.find(reference));
    }
    CHECK(at.back() != std::string::npos);
    CHECK(std::ranges::is_sorted(at));

    // With A's page number, or none, B has the first one free: 2.
    for (const char* page : {"3", ""}) {
        const test::NumberedSheets repaired("netlist", page);
        const auto again = repaired.root.netlist(repaired.environment, options());
        REQUIRE_OK(again);
        names.clear();
        for (const auto& sheet : again->design.sheets) {
            names.push_back(sheet.names);
        }
        CHECK((names == std::vector<std::string>{"/B/N/", "/B/", "/A/", "/"}));
    }
}

TEST_CASE("netlist: variants record what differs from base") {
    const std::string lite = " (variant (name \"Lite\") (dnp yes) (field (name \"Value\") (value \"2k\")))";
    const std::string same = " (variant (name \"Same\") (field (name \"Value\") (value \"1k\")))";
    const std::string items = symbol("L:R", "R1", 1, 10, 10, symbolUuid(1), property("Value", "1k"), std::string("/") + rootUuid, lite + same) +
                              resistor("R2", 10, 30, 2, "1k");
    const auto root = schematic(items);
    const auto native = tree(root);
    CHECK((native.variants == std::vector<qicad::netlist::Variant>{{"Lite", ""}, {"Same", ""}}));
    const auto& r1 = component(native, "R1");
    // Native keeps base values and records the difference; an equal value is none.
    CHECK(r1.value == "1k");
    REQUIRE(r1.variants.size() == 1);
    CHECK(r1.variants[0].name == "Lite");
    CHECK((r1.variants[0].properties == std::vector<qicad::netlist::Property>{{"dnp", "1"}}));
    CHECK((r1.variants[0].fields == std::vector<qicad::netlist::Field>{{"Value", "2k"}}));
    CHECK(component(native, "R2").variants.empty());
    // XML shows the active variant's values.
    auto xml = options(Format::Xml);
    xml.variant = "Lite";
    const auto generic = tree(root, xml);
    CHECK(component(generic, "R1").value == "2k");
    CHECK(component(generic, "R1").variants.empty());
    CHECK(std::ranges::find(component(generic, "R1").properties, qicad::netlist::Property{"dnp", std::nullopt}) != component(generic, "R1").properties.end());
}

TEST_CASE("netlist: same-sheet references match without regard to case, the skip across sheets exactly") {
    // On the root, R1 and r1 are one component; U1 (two units) is selected there.
    const std::string prefix = std::string("/") + rootUuid + "/";
    std::string unit2 = symbol("L:U", "U1", 2, 10, 40, symbolUuid(7), property("Value", ""), prefix + Hierarchy::s1);
    unit2.insert(unit2.rfind(")))"), " (path \"" + prefix + Hierarchy::s2 + "\" (reference \"u1\") (unit 2))");
    Hierarchy hierarchy(unit2, resistor("R1", 100, 100, 5, "1k") + resistor("r1", 100, 120, 6, "2k") +
                                   symbol("L:U", "U1", 1, 100, 140, symbolUuid(8), property("Value", "LM358")));
    auto made = hierarchy.root.netlist(hierarchy.environment, options());
    REQUIRE_OK(made);
    qicad::StringList references;
    for (const auto& c : made->components) {
        references.push_back(c.reference);
    }
    // The root's R1 (r1 an extra unit of it), its U1; S1's R1 is its own
    // single-unit component; S1's U1 is skipped, but S2's u1 is not.
    CHECK((references == qicad::StringList{"R1", "U1", "R1", "R2", "u1"}));
    CHECK((made->components[0].uuids == qicad::StringList{symbolUuid(6), symbolUuid(5)}));
    // Units are gathered across the hierarchy without regard to case.
    CHECK(component(*made, "u1").value == "LM358");
}

TEST_CASE("netlist: placed fields are kept whatever their names, and title blocks see only the project") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "text_variables": {"PART": "LM7805"}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto root = schematic(resistor("R1", 10, 10, 1, "1k", property("ki_keywords", "placed")),
                                "(title_block (title \"${PART}\") (comment 2 \"page ${#} of ${SHEETNAME}\"))");
    const auto netlist = tree(root, options(), environment);
    CHECK(netlist.design.sheets[0].title == "LM7805");
    CHECK(netlist.design.sheets[0].comments[1].find("page 1") == std::string::npos);
    CHECK(netlist.design.sheets[0].comments[1].find("Root") == std::string::npos);
    const auto& r1 = netlist.components[0];
    CHECK(r1.fields[0] == (qicad::netlist::Field{"ki_keywords", "placed"}));
    CHECK(r1.properties[0] == (qicad::netlist::Property{"ki_keywords", "placed"}));
    // The libsource description is the cached definition's.
    CHECK(r1.libraryDescription == "Resistor");
}

TEST_CASE("netlist: component classes from symbols' own fields and rule areas touching them") {
    // R1 says Power itself; a rule area with an Analog directive covers R2.
    const std::string area = "(rule_area (polyline (pts (xy 25 5) (xy 35 5) (xy 35 15) (xy 25 15)) (stroke (width 0) (type dash)) (fill (type none)) " +
                             uuid() + "))";
    const std::string directive =
        "(directive_label \"\" (at 25 8 0) (shape round) (length 2.54) " + std::string(effects) + " " + uuid() + property("Component Class", "Analog") + ")";
    const auto netlist = tree(schematic(resistor("R1", 10, 60, 1, "1k", property("Component Class", "Power")) + resistor("R2", 30, 10, 2, "1k") + area + directive));
    CHECK((component(netlist, "R1").componentClasses == qicad::StringList{"Power"}));
    CHECK((component(netlist, "R2").componentClasses == qicad::StringList{"Analog"}));
    CHECK(netlist.warnings.empty());
}

TEST_CASE("netlist: rule areas leave out and mark what they touch, each variant clearing only its own area's flags") {
    const auto area = [](const std::string& flags, double x, const std::string& variant) {
        const std::string path = std::string("/") + rootUuid;
        return "(rule_area " + flags +
               (variant.empty() ? "" : " (instances (project \"p\" (path \"" + path + "\" (variant (name \"Full\") " + variant + "))))") +
               " (polyline (pts (xy " + num(x) + " 5) (xy " + num(x + 10) + " 5) (xy " + num(x + 10) + " 15) (xy " + num(x) +
               " 15)) (stroke (width 0) (type dash)) (fill (type none)) " + uuid() + "))";
    };
    const std::string full = " (variant (name \"Full\") (dnp no))";
    // Their fields, which are all at the origin, would count if they were shown.
    std::string resistors = resistor("R1", 10, 10, 1, "1k") + resistor("R2", 30, 10, 2, "1k") + resistor("R3", 50, 10, 3, "1k") +
                            replaced(resistor("R4", 70, 10, 4, "1k"), "(dnp no)", "(dnp yes)") + resistor("R5", 90, 10, 5, "1k");
    for (std::size_t at = resistors.find("(effects"); at != std::string::npos; at = resistors.find("(effects", at + 20)) {
        resistors.insert(at, "(hide yes) ");
    }
    const auto root = schematic(resistors + area("(dnp yes)", 5, "(dnp no)") + area("(in_bom no)", 25, "") + area("(on_board no)", 45, "") +
                                area("(dnp yes)", 65, "(dnp no)"));
    const auto has = [](const qicad::netlist::Component& c, const char* name) {
        return std::ranges::any_of(c.properties, [&](const auto& p) { return p.name == name; });
    };
    const auto base = tree(root);
    // On the board-transfer netlist R3 is left out.
    REQUIRE(base.components.size() == 4);
    CHECK(has(component(base, "R1"), "dnp"));
    CHECK(has(component(base, "R2"), "exclude_from_bom"));
    CHECK(has(component(base, "R4"), "dnp"));
    CHECK(!has(component(base, "R5"), "dnp"));
    CHECK((base.variants == std::vector<qicad::netlist::Variant>{{"Full", ""}}));
    // Full clears the area's flag on R1, but not R4's own.
    REQUIRE(component(base, "R1").variants.size() == 1);
    CHECK((component(base, "R1").variants[0].properties == std::vector<qicad::netlist::Property>{{"dnp", "0"}}));
    CHECK(component(base, "R4").variants.empty());

    auto bom = options(Format::Xml);
    bom.bom = true;
    bom.variant = "Full";
    const auto listed = tree(root, bom);
    CHECK(listed.components.size() == 4);
    CHECK(!has(component(listed, "R1"), "dnp"));
    CHECK(has(component(listed, "R4"), "dnp"));
    CHECK(std::ranges::none_of(listed.components, [](const auto& c) { return c.reference == "R2"; }));
}

TEST_CASE("netlist: a rule area touching a sheet symbol gives its flags to the whole branch") {
    // Outside the first sheet's box but for its edge, and clear of the second's.
    const std::string area = "(rule_area (dnp yes) (instances (project \"p\" (path \"/" + std::string(rootUuid) +
                             "\" (variant (name \"Full\") (dnp no) (exclude_from_sim yes))))) (polyline (pts (xy 70 2) (xy 80 2) (xy 80 8) (xy 70 8))"
                             " (stroke (width 0) (type dash)) (fill (type none)) " +
                             uuid() + "))";
    Hierarchy hierarchy("", area);
    auto made = hierarchy.root.netlist(hierarchy.environment, options());
    REQUIRE_OK(made);
    const auto has = [&](const char* reference) {
        const auto& properties = component(*made, reference).properties;
        return std::ranges::any_of(properties, [](const auto& p) { return p.name == "dnp"; });
    };
    CHECK(has("R1"));
    CHECK(!has("R2"));
    REQUIRE(component(*made, "R1").variants.size() == 1);
    CHECK((component(*made, "R1").variants[0].properties == std::vector<qicad::netlist::Property>{{"dnp", "0"}, {"exclude_from_sim", "1"}}));
}

TEST_CASE("netlist: text shows the flags of the rule areas, but not that nets are named by") {
    const auto area = [](const std::string& at, const std::string& flags) {
        return "(rule_area (dnp yes) " + flags + " (instances (project \"p\" (path \"/" + std::string(rootUuid) +
               "\" (variant (name \"Full\") (dnp no))))) (polyline (pts " + at + ") (stroke (width 0) (type dash)) (fill (type none)) " + uuid() + "))";
    };
    // One touches the first sheet, the other a symbol of the root, outside it.
    std::string near = symbol("L:R", "R9", 1, 200, 100, symbolUuid(9), property("Value", "1k") + property("Note", "[${DNP}] [${EXCLUDE_FROM_BOM}]"));
    for (std::size_t at = near.find("(effects"); at != std::string::npos; at = near.find("(effects", at + 20)) {
        near.insert(at, "(hide yes) ");
    }
    // Pin 1 is named by what the symbol says of itself alone.
    Hierarchy hierarchy("", near + wire(190, 100, 197.46, 100) + label("label", "N${R9:DNP}", 190, 100) + area("(xy 70 2) (xy 80 2) (xy 80 8) (xy 70 8)", "") +
                                area("(xy 195 95) (xy 205 95) (xy 205 105) (xy 195 105)", "(in_bom no)"));
    const auto shown = [&](const std::optional<std::string>& variant, const std::string& text) {
        qicad::Environment environment = hierarchy.environment;
        environment.variant = variant;
        const auto pages = qicad::detail::schematicPages(hierarchy.root, environment);
        return qicad::detail::schematicCrossReference(pages, environment, text).value_or("(none)");
    };
    CHECK_EQ(shown(std::nullopt, "R9:DNP"), std::string("DNP"));
    CHECK_EQ(shown(std::nullopt, "R9:EXCLUDE_FROM_BOM"), std::string("Excluded from BOM"));
    CHECK_EQ(shown(std::nullopt, "R9:Note"), std::string("[DNP] [Excluded from BOM]"));
    CHECK_EQ(shown("Full", "R9:DNP"), std::string());
    // From the area touching the sheet it is on, and not the other's.
    CHECK_EQ(shown(std::nullopt, "R1:DNP"), std::string("DNP"));
    CHECK_EQ(shown(std::nullopt, "R2:DNP"), std::string());

    auto made = hierarchy.root.netlist(hierarchy.environment, options(Format::Xml));
    REQUIRE_OK(made);
    const auto& fields = component(*made, "R9").fields;
    const auto field = std::ranges::find(fields, "Note", &qicad::netlist::Field::name);
    REQUIRE(field != fields.end());
    CHECK_EQ(field->text, std::string("[DNP] [Excluded from BOM]"));
    CHECK(std::ranges::any_of(made->nets, [](const auto& net) { return net.name == "/N"; }));
    CHECK(std::ranges::none_of(made->nets, [](const auto& net) { return net.name == "/NDNP"; }));
}

TEST_CASE("netlist: units on sheets of different suffixes are one component") {
    Hierarchy hierarchy;
    const std::string prefix = std::string("/") + rootUuid + "/";
    // Unit 1 is U8 on S1 and U7 on S2, and unit 2 the other way about.
    const auto unit = [&](int n, const std::string& first, const std::string& second) {
        std::string out = symbol("L:U", first, n, 100, 40.0 * n, symbolUuid(20 + n), property("Value", "LM358"), prefix + Hierarchy::s1);
        out.insert(out.rfind(")))"), " (path \"" + prefix + Hierarchy::s2 + "\" (reference \"" + second + "\") (unit " + std::to_string(n) + "))");
        return out;
    };
    const auto made = [&](const std::string& items, bool named = true) {
        const auto child = schematic(items).serialize();
        REQUIRE_OK(child);
        std::ofstream(hierarchy.directory / "child.kicad_sch") << (named ? *child : replaced(*child, "(name \"A\"", "(name \"\""));
        const auto written = hierarchy.root.serialize();
        REQUIRE_OK(written);
        std::string text = *written;
        for (const std::string suffix : {"_A", "_B"}) {
            const auto at = text.find("\"Supplier\" \"Acme\"");
            REQUIRE(at != std::string::npos);
            text.replace(at, std::string("\"Supplier\" \"Acme\"").size(), "\"Reference Suffix\" \"" + suffix + "\"");
        }
        auto root = qicad::Schematic::parse(text);
        REQUIRE_OK(root);
        return std::move(*root);
    };
    const auto references = [](const qicad::netlist::Netlist& netlist) {
        std::set<std::string> out;
        for (const auto& each : netlist.components) {
            out.insert(each.reference);
        }
        return out;
    };
    // As KiCad 11 writes them, and as older files do, with the package's suffix.
    const auto nets = [](const qicad::netlist::Netlist& netlist) {
        std::set<std::string> out;
        for (const auto& each : netlist.nets) {
            out.insert(each.name);
        }
        return out;
    };
    for (const auto& items : {unit(1, "U8_A", "U7_B") + unit(2, "U7_A", "U8_B"), unit(1, "U8_A", "U7_A") + unit(2, "U7_A", "U8_A")}) {
        const qicad::Schematic root = made(items);
        qicad::Environment environment;
        environment.projectPath = hierarchy.environment.projectPath;
        environment = environment.forSchematic(root, (hierarchy.directory / "p.kicad_sch").string());
        const auto netlist = root.netlist(environment, options());
        REQUIRE_OK(netlist);
        CHECK((references(*netlist) == std::set<std::string>{"U7_A", "U8_A"}));
        // A net is named by its unit and a pin's name, or without one by the package and the pad.
        CHECK((nets(*netlist) ==
               std::set<std::string>{"unconnected-(U7A_B-A-Pad1)", "unconnected-(U7B_A-B-Pad2)", "unconnected-(U8A_A-A-Pad1)", "unconnected-(U8B_B-B-Pad2)"}));
        const qicad::Schematic nameless = made(items, false);
        qicad::Environment afresh;
        afresh.projectPath = hierarchy.environment.projectPath;
        const auto byPad = nameless.netlist(afresh.forSchematic(nameless, (hierarchy.directory / "p.kicad_sch").string()), options());
        REQUIRE_OK(byPad);
        CHECK((nets(*byPad) ==
               std::set<std::string>{"unconnected-(U7_A-Pad1)", "unconnected-(U7B_A-B-Pad2)", "unconnected-(U8_A-Pad1)", "unconnected-(U8B_B-B-Pad2)"}));
        // Each unit is shown with the suffix of its own sheet.
        const auto pages = qicad::detail::schematicPages(root, environment);
        const auto shown = [&](const std::string& text) {
            return qicad::detail::schematicCrossReference(pages, environment, text).value_or("(none)");
        };
        CHECK_EQ(shown("U7A_B:REFERENCE"), std::string("U7A_B"));
        CHECK_EQ(shown("U7B_A:REFERENCE"), std::string("U7B_A"));
        CHECK_EQ(shown("U7A_B:SHORT_REFERENCE"), std::string("U7_B"));
    }
    // Each sheet with a whole package of one number: two packages.
    const qicad::Schematic root = made(unit(1, "U7_A", "U7_B") + unit(2, "U7_A", "U7_B"));
    qicad::Environment environment;
    environment.projectPath = hierarchy.environment.projectPath;
    environment = environment.forSchematic(root, (hierarchy.directory / "p.kicad_sch").string());
    const auto netlist = root.netlist(environment, options());
    REQUIRE_OK(netlist);
    CHECK((references(*netlist) == std::set<std::string>{"U7_A", "U7_B"}));
}

TEST_CASE("netlist: the project's declared variants, with descriptions") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "schematic": {"variants": [
        {"name": "Lite", "description": "first"}, {"name": "Bare"}, {"name": "Lite", "description": "Cut down"}]}})json");
    qicad::Environment environment;
    environment.project = &project;
    const std::string full = " (variant (name \"Full\") (dnp yes))";
    const auto netlist = tree(schematic(symbol("L:R", "R1", 1, 10, 10, symbolUuid(1), property("Value", "1k"), std::string("/") + rootUuid, full)), options(),
                              environment);
    CHECK((netlist.variants == std::vector<qicad::netlist::Variant>{{"Bare", ""}, {"Full", ""}, {"Lite", "Cut down"}}));
    REQUIRE(netlist.components[0].variants.size() == 1);
    CHECK(netlist.components[0].variants[0].name == "Full");
    // Written back, the project keeps them.
    const auto written = project.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("\"Cut down\"") != std::string::npos);
}

TEST_CASE("netlist: identity against a footprint's pads takes the whole expansion once any of it matches") {
    const fs::path directory = scratch("identity");
    fs::create_directories(directory / "F.pretty");
    std::ofstream(directory / "F.pretty" / "S3.kicad_mod", std::ios::binary) << footprintWithPads("S3", {"3", "A1"});
    std::ofstream(directory / "fp-lib-table", std::ios::binary)
        << "(fp_lib_table (version 7) (lib (name \"F\")(type \"KiCad\")(uri \"${KIPRJMOD}/F.pretty\")(options \"\")(descr \"\")))\n";
    auto libraries = qicad::FootprintLibraries::open(std::nullopt, directory / "fp-lib-table");
    REQUIRE(libraries.has_value());
    qicad::Environment environment;
    environment.footprintLibraries = libraries->value;
    // S1's [3,1] and [A1-A3] each have a number among the pads; R1's 1 and 2 have none.
    const auto netlist = tree(schematic(symbol("L:S", "S1", 1, 10, 10, symbolUuid(1), property("Value", "S") + property("Footprint", "F:S3")) +
                                        wire(0, 10, 7.46, 10) + label("label", "P", 0, 10) + wire(12.54, 10, 20, 10) + label("label", "Q", 20, 10) +
                                        symbol("L:R", "R1", 1, 40, 10, symbolUuid(2), property("Value", "1k") + property("Footprint", "F:S3")) +
                                        wire(42.54, 10, 50, 10) + label("label", "Z", 50, 10)),
                              options(), environment);
    fs::remove_all(directory);
    CHECK((net(netlist, "/P").nodes == std::vector<qicad::netlist::Node>{{"S1", "3", "~_3", "passive"}, {"S1", "1", "~_1", "passive"}}));
    CHECK(net(netlist, "/Q").nodes.size() == 3);
    CHECK(std::ranges::none_of(netlist.nets, [](const auto& n) { return n.name == "/Z"; }));
}

TEST_CASE("netlist: legacy formats keep board-excluded components' terminals, and OrCAD an empty value") {
    const std::string items = resistor("R1", 10, 10, 1, "") + replaced(resistor("R2", 30, 10, 2, "1k"), "(on_board yes)", "(on_board no)") +
                              wire(12.54, 10, 27.46, 10) + label("label", "MID", 20, 10);
    const auto root = schematic(items);
    const std::string cadstar = text(root, Format::Cadstar);
    CHECK(cadstar.find(".ADD_COM     R2") == std::string::npos);
    CHECK(cadstar.find(".ADD_TER   R1   2     \"/MID\"\n.TER       R2   1\n") != std::string::npos);
    CHECK(text(root, Format::Pads).find("*SIGNAL* /MID\nR1.2 R2.1 \n") != std::string::npos);
    CHECK(text(root, Format::OrcadPcb2).find(" ( /" + symbolUuid(1) + " R:R_0603  R1 \n") != std::string::npos);
    // Allegro leaves them out of its nets.
    CHECK(text(root, Format::Allegro).find("/MID; R1.2\n") != std::string::npos);
}

TEST_CASE("netlist: Allegro device names taken twice keep the first row and the last file") {
    // R1 and RN1 group apart (their prefixes differ) but name one device.
    const auto root = schematic(resistor("R1", 10, 10, 1, "1k") + resistor("RN1", 10, 30, 2, "1k", property("Height", "2")));
    const qicad::Environment environment = qicad::Environment{}.forSchematic(root, "/work/root.kicad_sch");
    const auto files = root.netlistFiles(environment, options(Format::Allegro));
    REQUIRE_OK(files);
    CHECK(files->text.find("! '1k_r_0603' ! '1k' ; R1\n$A_PROPERTIES") != std::string::npos);
    // The losing package's references stay in its room.
    CHECK(files->text.find("'ROOM' 'root' ; R1,\n\tRN1\n") != std::string::npos);
    REQUIRE(files->devices.size() == 1);
    CHECK(files->devices[0].second.find("PACKAGEPROP HEIGHT 2\n") != std::string::npos);
}

TEST_CASE("netlist: net chains are the root file's, with their own classes") {
    const std::string chain = "(net_chain \"C1\" (from \"R1\" \"1\") (to \"R2\" \"2\") (nets \"/MID\" \"__SG_1\" \"\"))";
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "net_settings": {"classes": [
        {"name": "Default", "priority": 2147483647}], "net_chain_classes": {"C1": "Bus"}, "net_chain_netclasses": {"C1": "Fast"}}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto netlist = tree(schematic(basic() + chain), options(), environment);
    REQUIRE(netlist.netChains.size() == 1);
    const auto& c1 = netlist.netChains[0];
    CHECK(c1.netClass.empty());
    CHECK(c1.chainClass == "Bus");
    CHECK((c1.members == qicad::StringList{"/MID"}));
    CHECK((c1.terminals == std::vector<qicad::netlist::NetChainTerminal>{{"R1", "1"}, {"R2", "2"}}));
    // A child sheet's chain is not committed.
    Hierarchy hierarchy("(net_chain \"C2\" (nets \"/S1/Q\"))");
    auto made = hierarchy.root.netlist(hierarchy.environment, options());
    REQUIRE_OK(made);
    CHECK(made->netChains.empty());
}

TEST_CASE("netlist: references equal by number are one component on a sheet") {
    // R01 and R1 compare equal; the lowest UUID represents them.
    const auto netlist = tree(schematic(resistor("R1", 10, 30, 2, "2k") + resistor("R01", 10, 10, 1, "1k")));
    REQUIRE(netlist.components.size() == 1);
    CHECK(netlist.components[0].reference == "R01");
    CHECK((netlist.components[0].uuids == qicad::StringList{symbolUuid(2), symbolUuid(1)}));
}

TEST_CASE("netlist: pads that are no component's match pins by number as others do") {
    const fs::path directory = scratch("non_component");
    fs::create_directories(directory / "F.pretty");
    // Of S1's [3,1] only 3 is a pad's, beside one no pin has.
    const auto contacts = [&](const std::string& type) {
        std::ofstream(directory / "F.pretty" / "S3.kicad_mod", std::ios::binary)
            << "(footprint \"S3\" (version 20261217) (layer \"F.Cu\") (pad \"3\" " + type + " rect (at 0 0) (size 1 1) (layers \"F.Cu\"))"
            << " (pad \"9\" smd rect (at 2 0) (size 1 1) (layers \"F.Cu\")))";
        std::ofstream(directory / "fp-lib-table", std::ios::binary)
            << "(fp_lib_table (version 7) (lib (name \"F\")(type \"KiCad\")(uri \"${KIPRJMOD}/F.pretty\")(options \"\")(descr \"\")))\n";
        auto libraries = qicad::FootprintLibraries::open(std::nullopt, directory / "fp-lib-table");
        REQUIRE(libraries.has_value());
        qicad::Environment environment;
        environment.footprintLibraries = libraries->value;
        const auto netlist = tree(schematic(symbol("L:S", "S1", 1, 10, 10, symbolUuid(1), property("Value", "S") + property("Footprint", "F:S3")) +
                                            wire(0, 10, 7.46, 10) + label("label", "P", 0, 10)),
                                  options(), environment);
        std::vector<std::string> pins;
        for (const auto& net : netlist.nets) {
            for (const auto& node : net.nodes) {
                pins.push_back(node.pin);
            }
        }
        return pins;
    };
    const auto matched = contacts("smd");
    const auto free = contacts("non_component");
    fs::remove_all(directory);
    CHECK((matched == std::vector<std::string>{"3", "1"}));
    CHECK(free == matched);
}
