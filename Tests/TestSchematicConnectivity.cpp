/// @file
/// The nets of schematics.
#include <algorithm>
#include <cmath>
#include <optional>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicJobs.hpp"
#include "NumberedSheets.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::schematic::Connectivity;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    constexpr const char* rootUuid = "a0000000-0000-4000-8000-000000000001";

    int nextId = 100;

    std::string uuid() { return "(uuid \"d0000000-0000-4000-8000-000000" + std::to_string(100000 + nextId++) + "\")"; }

    std::string num(double v) { return std::to_string(v); }

    std::string wire(double x0, double y0, double x1, double y1, bool bus = false) {
        return std::string("(") + (bus ? "bus" : "wire") + " (pts (xy " + num(x0) + " " + num(y0) + ") (xy " + num(x1) + " " + num(y1) +
               ")) (stroke (width 0) (type default)) " + uuid() + ")";
    }

    std::string label(const std::string& kind, const std::string& text, double x, double y, const std::string& fields = "") {
        const std::string shape = kind == "global_label" || kind == "hierarchical_label" ? " (shape input)" : "";
        return "(" + kind + " \"" + text + "\"" + shape + " (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + fields + ")";
    }

    std::string field(const std::string& name, const std::string& value) {
        return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
    }

    std::string junction(double x, double y) { return "(junction (at " + num(x) + " " + num(y) + ") (diameter 0) (color 0 0 0 0) " + uuid() + ")"; }

    /// A two-pin resistor `L:R` placed at (x, y): pin 1 at (x - 2.54, y),
    /// pin 2 at (x + 2.54, y), referenced `reference` on the root.
    std::string resistor(const std::string& reference, double x, double y, const std::string& path = std::string("/") + rootUuid,
                         const std::string& part = "L:R") {
        return "(symbol (lib_id \"" + part + "\") (at " + num(x) + " " + num(y) + " 0) (unit 1) (body_style 1)"
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " + uuid() +
               " (property \"Reference\" \"" + reference + "\" (at 0 0 0) " + effects + ")"
               " (property \"Value\" \"1k\" (at 0 0 0) " + effects + ")"
               " (instances (project \"p\" (path \"" + path + "\" (reference \"" + reference + "\") (unit 1)))))";
    }

    /// The global power symbol `P:GND` placed at (x, y), its pin there.
    std::string ground(double x, double y, const std::string& value = "GND") {
        return "(symbol (lib_id \"P:GND\") (at " + num(x) + " " + num(y) + " 0) (unit 1) (body_style 1)"
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " + uuid() +
               " (property \"Reference\" \"#PWR01\" (at 0 0 0) " + effects + ")"
               " (property \"Value\" \"" + value + "\" (at 0 0 0) " + effects + ")"
               " (instances (project \"p\" (path \"/" + rootUuid + "\" (reference \"#PWR01\") (unit 1)))))";
    }

    std::string library() {
        const std::string pin = std::string("(effects (font (size 1.27 1.27)))");
        return "(lib_symbols"
               " (symbol \"L:R\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
               "  (symbol \"R_1_1\""
               "   (pin passive line (at -2.54 0 0) (length 1) (name \"\" " + pin + ") (number \"1\" " + pin + "))"
               "   (pin passive line (at 2.54 0 180) (length 1) (name \"\" " + pin + ") (number \"2\" " + pin + "))))"
               " (symbol \"L:S\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
               "  (symbol \"S_1_1\""
               "   (pin passive line (at -2.54 0 0) (length 1) (name \"~\" " + pin + ") (number \"[3,1]\" " + pin + "))"
               "   (pin passive line (at 2.54 0 180) (length 1) (name \"\" " + pin + ") (number \"[A1-A3]\" " + pin + "))))"
               " (symbol \"L:U\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
               "  (symbol \"U_1_1\""
               "   (pin passive line (at -2.54 0 0) (length 1) (name \"\" " + pin + ") (number \"1\" " + pin + ")))"
               "  (symbol \"U_2_1\""
               "   (pin passive line (at -2.54 0 0) (length 1) (name \"\" " + pin + ") (number \"2\" " + pin + "))))"
               " (symbol \"P:GND\" (power global) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)"
               "  (symbol \"GND_1_1\""
               "   (pin power_in line (at 0 0 0) (length 0) (hide yes) (name \"GND\" " + pin + ") (number \"1\" " + pin + ")))))";
    }

    /// Unit `unit` of the two-unit `L:U` placed at (x, y) as `reference`,
    /// its one pin at (x - 2.54, y), its value `value`.
    std::string unitOf(const std::string& reference, int unit, double x, double y, const std::string& value) {
        std::string placed = resistor(reference, x, y, std::string("/") + rootUuid, "L:U");
        for (std::size_t at = placed.find("(unit 1)"); at != std::string::npos; at = placed.find("(unit 1)", at + 1)) {
            placed.replace(at, 8, "(unit " + std::to_string(unit) + ")");
        }
        placed.replace(placed.find("\"1k\""), 4, "\"" + value + "\"");
        return placed;
    }

    /// The values the root's symbols show, in document order, drawn with
    /// their connectivity.
    std::vector<std::string> shownValues(const qicad::Schematic& root) {
        qicad::Environment environment;
        environment = environment.forSchematic(root, "root.kicad_sch");
        const auto pages = qicad::detail::schematicPages(root, environment);
        auto c = qicad::detail::schematicConnectivity(pages, environment);
        REQUIRE(c.has_value());
        qicad::detail::ImageSet images;
        qicad::detail::PageMarks marks;
        REQUIRE(qicad::detail::drawSchematicItems(pages, 0, environment, images, &marks, &*c).has_value());
        std::vector<std::string> out;
        for (const auto& mark : marks.symbols) {
            out.push_back(mark.value);
        }
        return out;
    }

    qicad::Schematic schematic(const std::string& items) {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" +
                                              library() + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    Connectivity connect(const qicad::Schematic& root, qicad::Environment environment = {}) {
        environment = environment.forSchematic(root, "root.kicad_sch");
        const auto pages = qicad::detail::schematicPages(root, environment);
        auto made = qicad::detail::schematicConnectivity(pages, environment);
        REQUIRE(made.has_value());
        return std::move(*made);
    }

    /// The name of the net of the root's item `item`.
    std::string netName(const Connectivity& c, std::size_t item) {
        REQUIRE(!c.sheets.empty());
        const auto found = c.sheets[0].items.find(item);
        REQUIRE(found != c.sheets[0].items.end());
        return c.nets[found->second].name;
    }

    std::size_t netIndex(const Connectivity& c, std::size_t item, std::size_t sheet = 0) {
        const auto found = c.sheets[sheet].items.find(item);
        REQUIRE(found != c.sheets[sheet].items.end());
        return found->second;
    }

    qicad::Project projectWith(const std::string& json) {
        auto parsed = qicad::Project::parse(json);
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

}  // namespace

TEST_CASE("schematic connectivity: wires join at ends and T joints, not at bare crossings") {
    // 0: a horizontal wire; 1: a wire ending on its interior (a T); 2: a
    // wire crossing both without a junction; 3: a wire through a junction.
    const auto c = connect(schematic(wire(0, 10, 20, 10) + wire(10, 10, 10, 20) + wire(5, 0, 5, 30) + wire(15, 0, 15, 30) + junction(15, 10) +
                                     label("label", "A", 0, 10)));
    CHECK(netIndex(c, 0) == netIndex(c, 1));
    CHECK(netIndex(c, 0) != netIndex(c, 2));
    CHECK(netIndex(c, 0) == netIndex(c, 3));
    CHECK(netName(c, 0) == "/A");
    CHECK(netName(c, 2).empty());
}

TEST_CASE("schematic connectivity: a label on a wire's interior names it, and local labels join by name") {
    const auto c = connect(schematic(wire(0, 0, 20, 0) + label("label", "SDA", 10, 0) + wire(0, 30, 20, 30) + label("label", "SDA", 20, 30)));
    CHECK(netName(c, 0) == "/SDA");
    CHECK(netIndex(c, 0) == netIndex(c, 2));
}

TEST_CASE("schematic connectivity: drivers rank global labels, power, then local labels") {
    const auto c = connect(schematic(wire(0, 0, 20, 0) + label("label", "LOCAL", 0, 0) + label("global_label", "BUS_CLK", 20, 0) +
                                     wire(0, 40, 20, 40) + label("label", "ZZZ", 0, 40) + ground(20, 40)));
    CHECK(netName(c, 0) == "BUS_CLK");
    CHECK(netName(c, 3) == "GND");
    // Within one kind, the alphabetically smallest wins.
    const auto d = connect(schematic(wire(0, 0, 20, 0) + label("label", "B", 0, 0) + label("label", "A", 20, 0)));
    CHECK(netName(d, 0) == "/A");
}

TEST_CASE("schematic connectivity: automatic names from pins") {
    // R1 pin 2 wired to R2 pin 1; R1 pin 1 alone.
    const auto c = connect(schematic(resistor("R1", 10, 10) + resistor("R2", 30, 10) + wire(12.54, 10, 27.46, 10)));
    const auto& pins = c.sheets[0].symbolPins;
    REQUIRE(pins.size() == 4);
    CHECK(c.nets[pins.at({0, 1})].name == "Net-(R1-Pad2)");
    CHECK(c.nets[pins.at({1, 0})].name == "Net-(R1-Pad2)");
    CHECK(c.nets[pins.at({0, 0})].name == "unconnected-(R1-Pad1)");
    CHECK(c.nets[pins.at({1, 1})].name == "unconnected-(R2-Pad2)");
}

TEST_CASE("schematic connectivity: a bus's members take its classes") {
    // A bus D[0..1] given class Fast; a wire labelled D0 beside it.
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + label("label", "D[0..1]", 0, 0, field("Netclass", "Fast")) + wire(0, 20, 20, 20) +
                                     label("label", "D0", 0, 20)));
    const auto& bus = c.nets[netIndex(c, 0)];
    CHECK(bus.bus);
    CHECK(bus.name == "/D[0..1]");
    CHECK((bus.members == std::vector<std::string>{"/D0", "/D1"}));
    const auto& member = c.nets[netIndex(c, 2)];
    CHECK(member.name == "/D0");
    CHECK(std::ranges::find(member.assignedClasses, "Fast") != member.assignedClasses.end());
}

TEST_CASE("schematic connectivity: Netclass fields and rule areas give classes") {
    const std::string area = "(rule_area (polyline (pts (xy 40 0) (xy 60 0) (xy 60 20) (xy 40 20)) (stroke (width 0) (type dash)) (fill (type none)) " + uuid() + "))";
    const std::string directive = "(directive_label \"\" (at 40 10 0) (shape round) (length 2.54) " + std::string(effects) + " " + uuid() + field("Netclass", "Power") + ")";
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "net_settings": {"classes": [
        {"name": "Default", "priority": 2147483647, "wire_width": 6, "bus_width": 12, "schematic_color": "rgba(0, 0, 0, 0.000)"},
        {"name": "Power", "priority": 1, "wire_width": 20, "schematic_color": "rgb(255, 0, 0)", "line_style": 1},
        {"name": "Signal", "priority": 2, "wire_width": 10}]}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto root = schematic(wire(0, 0, 20, 0) + label("label", "X", 0, 0, field("Netclass", "Signal")) + area + directive + wire(45, 5, 55, 5) +
                                label("label", "P", 45, 5));
    const auto c = connect(root, environment);
    const auto& signal = c.nets[netIndex(c, 0)];
    // Default fills in the settings the class lacks, and so joins its name.
    CHECK(signal.netClass == "Signal,Default");
    CHECK(signal.settings.wireWidth == 10.0);
    const auto& power = c.nets[netIndex(c, 4)];
    CHECK(power.name == "/P");
    CHECK(power.netClass == "Power,Default");

    // The painter strokes them as their classes say.
    environment = environment.forSchematic(root, "root.kicad_sch");
    const auto pages = qicad::detail::schematicPages(root, environment);
    qicad::detail::ImageSet images;
    auto operations = qicad::detail::drawSchematicItems(pages, 0, environment, images, nullptr, &c);
    REQUIRE(operations.has_value());
    bool sawPower = false;
    bool sawSignal = false;
    for (const auto& operation : *operations) {
        if (const auto* stroke = std::get_if<qicad::detail::DrawnPage::Stroke>(&operation)) {
            if (std::abs(stroke->width - 20.0 * 0.0254) < 1e-9) {
                sawPower = !stroke->style.dashes.empty();
            }
            if (std::abs(stroke->width - 10.0 * 0.0254) < 1e-9) {
                sawSignal = stroke->style.dashes.empty();
            }
        }
    }
    CHECK(sawPower);
    CHECK(sawSignal);
}

namespace {

    /// A root placing `child.kicad_sch` twice (S1, S2), each with a pin IN on
    /// a wire labelled TOP; the child's hierarchical label IN on a wire, and a
    /// local label Q on another.
    struct Hierarchy {
        fs::path directory = fs::temp_directory_path() / "qicad_connectivity_test";
        qicad::Schematic root;
        qicad::Environment environment;

        explicit Hierarchy(const std::string& rootMore = "", const std::string& childMore = "") {
            fs::remove_all(directory);
            fs::create_directories(directory);
            const auto child = schematic(wire(0, 0, 20, 0) + label("hierarchical_label", "IN", 0, 0) + wire(0, 20, 20, 20) + label("label", "Q", 0, 20) + childMore);
            REQUIRE_OK(child.write(directory / "child.kicad_sch"));
            const auto sheet = [&](const std::string& id, const std::string& name, double y, const std::string& page) {
                return "(sheet (at 50 " + num(y) + ") (size 20 10) (uuid \"" + id + "\")"
                       " (pin \"IN\" input (at 50 " + num(y + 5) + " 180) " + effects + " " + uuid() + ")"
                       " (property \"Sheetname\" \"" + name + "\" (at 50 0 0) " + effects + ")"
                       " (property \"Sheetfile\" \"child.kicad_sch\" (at 50 0 0) " + effects + ")"
                       " (instances (project \"p\" (path \"/" + rootUuid + "\" (page \"" + page + "\")))))";
            };
            root = schematic(sheet("b0000000-0000-4000-8000-000000000001", "S1", 0, "2") + sheet("b0000000-0000-4000-8000-000000000002", "S2", 40, "3") +
                             wire(30, 5, 50, 5) + label("label", "TOP", 30, 5) + wire(30, 45, 50, 45) + rootMore);
            environment.projectPath = directory / "p.kicad_pro";
            environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
        }
        ~Hierarchy() { fs::remove_all(directory); }
    };

}  // namespace

TEST_CASE("schematic connectivity: sheet pins join their sheet's hierarchical labels, each use apart") {
    Hierarchy hierarchy;
    const auto pages = qicad::detail::schematicPages(hierarchy.root, hierarchy.environment);
    REQUIRE(pages.size() == 3);
    auto made = qicad::detail::schematicConnectivity(pages, hierarchy.environment);
    REQUIRE(made.has_value());
    const auto& c = *made;
    REQUIRE(c.sheets.size() == 3);
    // The root's wire to S1 is TOP, joined to S1's IN; S2's is its own net.
    const std::size_t top = c.sheets[0].items.at(2);
    CHECK(c.nets[top].name == "/TOP");
    CHECK(c.sheets[1].items.at(0) == top);
    CHECK(c.sheets[2].items.at(0) != top);
    CHECK(c.nets[c.sheets[2].items.at(0)].name == "/S2/IN");
    // Local labels in each use are their own nets.
    CHECK(c.nets[c.sheets[1].items.at(2)].name == "/S1/Q");
    CHECK(c.nets[c.sheets[2].items.at(2)].name == "/S2/Q");
    // A child's items keep their own local name under the parent's.
    CHECK(c.sheets[1].itemLocalNames.at(0) == "IN");
    CHECK(c.sheets[0].itemLocalNames.at(2) == "TOP");
}

TEST_CASE("schematic connectivity: the nets are the same whatever order the pages are in") {
    const test::NumberedSheets sheets("connectivity");
    const auto plotted = qicad::detail::schematicPages(sheets.root, sheets.environment);
    const auto numbered = qicad::detail::byPageNumber(plotted);
    REQUIRE(numbered.size() == 4);
    CHECK(plotted.front().sheetPath == "/");
    CHECK(numbered.front().sheetPath == "/B/N/");
    REQUIRE(numbered.front().parent.has_value());
    CHECK(numbered[*numbered.front().parent].sheetPath == "/B/");
    const auto first = qicad::detail::schematicConnectivity(plotted, sheets.environment);
    const auto second = qicad::detail::schematicConnectivity(numbered, sheets.environment);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->nets.size() == second->nets.size());
    for (const auto& here : first->sheets) {
        const auto* there = second->sheet(here.path);
        REQUIRE(there != nullptr);
        REQUIRE(here.items.size() == there->items.size());
        for (const auto& [item, net] : here.items) {
            CHECK(first->nets[net] == second->nets[there->items.at(item)]);
        }
        REQUIRE(here.symbolPins.size() == there->symbolPins.size());
        for (const auto& [pin, net] : here.symbolPins) {
            CHECK(first->nets[net] == second->nets[there->symbolPins.at(pin)]);
        }
    }
    CHECK(second->netOf(sheets.pathN, 1)->name == "/B/N/X");
    // Of the two definitions of PAIR, A's is the last loaded.
    const auto* bus = second->netOf(sheets.rootPath, 0);
    REQUIRE(bus != nullptr);
    CHECK((bus->members == std::vector<std::string>{"/V.P", "/V.Q"}));
}

TEST_CASE("schematic connectivity: the job derives it in the background") {
    auto root = schematic(wire(0, 0, 20, 0) + label("label", "A", 0, 0));
    root.setStandardInputs(qicad::Environment{});
    CHECK(root.connectivity() == nullptr);
    root.startJob<qicad::schematic::JobKind::Connectivity>();
    root.waitForJobs();
    REQUIRE(root.jobCurrent(qicad::schematic::JobKind::Connectivity));
    const auto c = root.connectivity();
    REQUIRE(c != nullptr);
    CHECK(c->netOf(c->sheets[0].path, 0)->name == "/A");

    // An edit makes it stale until the job runs again.
    const qicad::ItemId labelId = root.itemIds()[1];
    REQUIRE_OK(root.transaction("Edit", [&](auto& m) { REQUIRE_OK(m.removeItem(labelId)); }));
    CHECK(!root.jobCurrent(qicad::schematic::JobKind::Connectivity));
    CHECK(root.connectivity() == nullptr);
    root.startJob<qicad::schematic::JobKind::Connectivity>();
    root.waitForJobs();
    REQUIRE(root.connectivity() != nullptr);
    CHECK(root.connectivity()->netOf(root.connectivity()->sheets[0].path, 0)->name.empty());
}

TEST_CASE("schematic connectivity: pad numbers, tilde names and unannotated references") {
    const auto c = connect(schematic(resistor("S1", 10, 10, std::string("/") + rootUuid, "L:S") + resistor("R?", 10, 30)));
    const auto& pins = c.sheets[0].symbolPins;
    // A stacked number's first contact, unsorted; a current `~` is a name.
    CHECK(c.nets[pins.at({0, 0})].name == "unconnected-(S1-~-Pad3)");
    CHECK(c.nets[pins.at({0, 1})].name == "unconnected-(S1-PadA1)");
    // An unannotated reference: its base, a hash, and the pad alone.
    const std::string& unannotated = c.nets[pins.at({1, 0})].name;
    CHECK(unannotated.starts_with("unconnected-(R?-"));
    CHECK(unannotated.ends_with("-Pad1)"));
    CHECK(unannotated.size() == std::string("unconnected-(R?-12345678-Pad1)").size());
}

TEST_CASE("schematic connectivity: colliding automatic names keep one plain") {
    // Made in order, as the one with the lesser UUID keeps the name.
    const std::string lesser = resistor("R1", 10, 10);
    const std::string greater = resistor("R1", 10, 30);
    const auto c = connect(schematic(lesser + greater));
    const auto& pins = c.sheets[0].symbolPins;
    CHECK(c.nets[pins.at({0, 0})].name == "unconnected-(R1-Pad1)");
    CHECK(c.nets[pins.at({1, 0})].name == "unconnected-(R1-Pad1)_1");
}

TEST_CASE("schematic connectivity: aliases expand only in groups, and vector markup") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3},
        "schematic": {"bus_aliases": {"ADDR": ["A0", "A1"]}}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + label("label", "ADDR", 0, 0) + wire(0, 10, 20, 10, true) + label("label", "{ADDR}", 0, 10) +
                                     wire(0, 20, 20, 20, true) + label("label", "~{D[0..1]}", 0, 20) + wire(0, 30, 20, 30, true) +
                                     label("label", "E~{[0..1]}", 0, 30)),
                           environment);
    CHECK(!c.nets[netIndex(c, 0)].bus);
    CHECK((c.nets[netIndex(c, 2)].members == std::vector<std::string>{"/A0", "/A1"}));
    CHECK((c.nets[netIndex(c, 4)].members == std::vector<std::string>{"/~{D0}", "/~{D1}"}));
    CHECK((c.nets[netIndex(c, 6)].members == std::vector<std::string>{"/E0", "/E1"}));
}

TEST_CASE("schematic connectivity: joined buses share aligned members") {
    // A[0..2] wins over B[4..7]: B5 is A1's net, B7 its own.
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + label("label", "A[0..2]", 0, 0) + wire(20, 0, 40, 0, true) + label("label", "B[4..7]", 40, 0) +
                                     wire(0, 20, 10, 20) + label("label", "B5", 0, 20) + wire(0, 30, 10, 30) + label("label", "A1", 0, 30) +
                                     wire(0, 40, 10, 40) + label("label", "B7", 0, 40)));
    CHECK(c.nets[netIndex(c, 0)].name == "/A[0..2]");
    CHECK(netIndex(c, 4) == netIndex(c, 6));
    CHECK(c.nets[netIndex(c, 4)].name == "/A1");
    CHECK(c.nets[netIndex(c, 8)].name == "/B7");
}

TEST_CASE("schematic connectivity: a scalar name makes a mixed island scalar") {
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + wire(20, 0, 40, 0) + label("label", "X", 20, 0)));
    CHECK(!c.nets[netIndex(c, 0)].bus);
    CHECK(c.nets[netIndex(c, 0)].name == "/X");
}

TEST_CASE("schematic connectivity: rule areas reach wires by their stored width") {
    const std::string area = "(rule_area (polyline (pts (xy 40 0) (xy 60 0) (xy 60 20) (xy 40 20)) (stroke (width 0) (type dash)) (fill (type none)) " + uuid() + "))";
    const std::string directive = "(directive_label \"\" (at 40 10 0) (shape round) (length 2.54) " + std::string(effects) + " " + uuid() + field("Netclass", "Power") + ")";
    const auto wide = [](double y, double width) {
        return "(wire (pts (xy 45 " + num(y) + ") (xy 55 " + num(y) + ")) (stroke (width " + num(width) + ") (type default)) " + uuid() + ")";
    };
    const auto c = connect(schematic(area + directive + wide(-0.5, 2.0) + label("label", "W", 45, -0.5) + wide(-0.5 - 10, 0.0) + label("label", "N", 45, -10.5)));
    const auto has = [&](std::size_t item) {
        const auto& classes = c.nets[netIndex(c, item)].assignedClasses;
        return std::ranges::find(classes, "Power") != classes.end();
    };
    CHECK(has(2));
    CHECK(!has(4));
}

TEST_CASE("schematic connectivity: junctions take their class's minimum size and the bus junction colour") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "net_settings": {"classes": [
        {"name": "Default", "priority": 2147483647, "wire_width": 6, "bus_width": 12},
        {"name": "Power", "priority": 1, "wire_width": 30}],
        "netclass_assignments": {"/P": ["Power"]}}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto root = schematic(wire(0, 0, 20, 0) + wire(10, 0, 10, 10) + junction(10, 0) + label("label", "P", 0, 0) + wire(0, 40, 20, 40, true) +
                                wire(10, 40, 10, 50, true) + junction(10, 40));
    environment = environment.forSchematic(root, "root.kicad_sch");
    const auto pages = qicad::detail::schematicPages(root, environment);
    auto c = qicad::detail::schematicConnectivity(pages, environment);
    REQUIRE(c.has_value());
    qicad::detail::ImageSet images;
    auto operations = qicad::detail::drawSchematicItems(pages, 0, environment, images, nullptr, &*c);
    REQUIRE(operations.has_value());
    const auto& styles = environment.stylesheet->schematic;
    std::optional<qicad::Color4f> current;
    double powerWidth = 0.0;
    bool busColoured = false;
    for (const auto& operation : *operations) {
        if (const auto* set = std::get_if<qicad::detail::DrawnPage::SetColour>(&operation)) {
            current = set->color;
        } else if (const auto* fill = std::get_if<qicad::detail::DrawnPage::Fill>(&operation)) {
            const auto box = fill->shape.boundingBox();
            if (std::abs(box.min().y() + box.max().y()) < 1e-6) {
                powerWidth = box.max().x() - box.min().x();
            } else if (std::abs((box.min().y() + box.max().y()) / 2.0 - 40.0) < 1e-6) {
                busColoured = current == styles.busJunction.color;
            }
        }
    }
    // 1.7 x 30 mil, truncated to 100 nm units, then to a whole radius.
    CHECK(std::abs(powerWidth - 2.0 * std::floor(std::floor(1.7 * 30.0 * 0.0254 / 1e-4) / 2.0) * 1e-4) < 1e-9);
    CHECK(busColoured);
}

TEST_CASE("schematic connectivity: a bus entry between two buses does not join them") {
    const std::string entry = "(bus_entry (at 20 0) (size 2.54 2.54) (stroke (width 0) (type default)) " + uuid() + ")";
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + wire(22.54, 2.54, 40, 2.54, true) + entry));
    CHECK(netIndex(c, 0) != netIndex(c, 1));
}

TEST_CASE("schematic connectivity: bus member names match only on their bus label's sheet") {
    // A global bus on the root; a wire labelled G0 there and in each child.
    Hierarchy hierarchy(wire(0, 60, 20, 60, true) + label("global_label", "G[0..1]", 0, 60) + wire(0, 70, 10, 70) + label("label", "G0", 0, 70),
                        wire(0, 40, 10, 40) + label("label", "G0", 0, 40));
    const auto pages = qicad::detail::schematicPages(hierarchy.root, hierarchy.environment);
    auto made = qicad::detail::schematicConnectivity(pages, hierarchy.environment);
    REQUIRE(made.has_value());
    const auto& c = *made;
    // Root items: 2 sheets, 3 wires/labels, then the bus (5), its label, the wire (7).
    CHECK(c.nets[c.sheets[0].items.at(7)].name == "G0");
    CHECK(c.nets[c.sheets[1].items.at(4)].name == "/S1/G0");
}

TEST_CASE("schematic connectivity: a cyclic alias leaves a scalar label") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3},
        "schematic": {"bus_aliases": {"LOOP": ["X", "{LOOP}"], "OK": ["A", "MISSING_ALIAS"]}}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto c = connect(schematic(wire(0, 0, 20, 0, true) + label("label", "{LOOP}", 0, 0) + wire(0, 10, 20, 10, true) + label("label", "{OK}", 0, 10)),
                           environment);
    CHECK(!c.nets[netIndex(c, 0)].bus);
    CHECK(c.nets[netIndex(c, 0)].name == "/{LOOP}");
    CHECK((c.nets[netIndex(c, 2)].members == std::vector<std::string>{"/A", "/MISSING_ALIAS"}));
}

TEST_CASE("schematic connectivity: labels and symbols show their nets' names") {
    // R1 pin 2 on a wire named by `A{slash}B`; a second label and a global
    // label on it show its names; R1's value shows its pins' nets.
    std::string r1 = resistor("R1", 10, 10);
    r1.replace(r1.find("\"1k\""), 4, "\"${NET_NAME(2)}|${SHORT_NET_NAME(1)}|${NET_CLASS(2)}\"");
    qicad::Environment environment;
    std::string r2 = resistor("R2", 60, 60);
    r2.replace(r2.find("\"1k\""), 4, "\"${R1:NET_NAME(2)}|${R1:NET_NAME(9)}\"");
    const auto root = schematic(r1 + wire(12.54, 10, 30, 10) + label("label", "A{slash}B", 20, 10) + label("label", "X${SHORT_NET_NAME}", 30, 10) +
                                label("global_label", "G${CONNECTION_TYPE}", 25, 10) + label("label", "Y${NET_NAME}", 15, 10, field("NET_NAME", "zz")) + r2);
    environment = environment.forSchematic(root, "root.kicad_sch");
    const auto pages = qicad::detail::schematicPages(root, environment);
    auto c = qicad::detail::schematicConnectivity(pages, environment);
    REQUIRE(c.has_value());
    // Worked out with the net values empty; the connection type is known.
    CHECK(netName(*c, 1) == "GInput");
    qicad::detail::ImageSet images;
    qicad::detail::PageMarks marks;
    REQUIRE(qicad::detail::drawSchematicItems(pages, 0, environment, images, &marks, &*c).has_value());
    REQUIRE(marks.symbols.size() == 2);
    CHECK(marks.symbols[0].value == "GInput|NC|Default");
    // Across symbols; a pin no unit has.
    CHECK(marks.symbols[1].value == "GInput|<Unresolved: pin 9>");
    std::vector<std::string> shown;
    for (const auto& mark : marks.labels) {
        shown.push_back(mark.text);
    }
    std::ranges::sort(shown);
    // A label's connection values come before its own fields.
    CHECK((shown == std::vector<std::string>{"A/B", "GInput", "XGInput", "YGInput"}));
}

TEST_CASE("schematic connectivity: a pin on another unit resolves where that unit is placed") {
    // U1A's pin 1 is on A; its pin 2 is on unit B.
    const std::string unitA = unitOf("U1", 1, 10, 10, "${NET_NAME(2)}") + wire(0, 10, 7.46, 10) + label("label", "A", 0, 10);
    std::string asker = resistor("R1", 60, 60);
    asker.replace(asker.find("\"1k\""), 4, "\"${U1:NET_NAME(1)}|${U1:NET_NAME(2)}|${U1:NET_NAME(3)}\"");
    // Unit B not placed.
    CHECK((shownValues(schematic(unitA + asker)) == std::vector<std::string>{"<Unit B not placed>", "/A|<Unit B not placed>|<Unresolved: pin 3>"}));
    // Placed, it gives the net of its pin, to the other unit's own text too.
    const std::string unitB = unitOf("U1", 2, 40, 40, "") + wire(30, 40, 37.46, 40) + label("label", "B", 30, 40);
    CHECK((shownValues(schematic(unitA + unitB + asker)) == std::vector<std::string>{"/B", "", "/A|/B|<Unresolved: pin 3>"}));
}

TEST_CASE("schematic connectivity: islands joined only through the hierarchy keep their own local names") {
    // The child's IN is global G, so both uses' sheet pins are one net: the
    // root's TOP wire and its S2 wire, with no name shared on the root.
    Hierarchy hierarchy("", label("global_label", "G", 20, 0));
    const auto pages = qicad::detail::schematicPages(hierarchy.root, hierarchy.environment);
    auto made = qicad::detail::schematicConnectivity(pages, hierarchy.environment);
    REQUIRE(made.has_value());
    const auto& c = *made;
    CHECK(c.sheets[0].items.at(2) == c.sheets[0].items.at(4));
    CHECK(c.nets[c.sheets[0].items.at(2)].name == "G");
    CHECK(c.sheets[0].itemLocalNames.at(2) == "TOP");
    CHECK(c.sheets[0].itemLocalNames.at(4) == "IN");
}
