/// @file
/// Board::updateFromSchematic() / updateFromNetlist() (forward annotation) and
/// Schematic::updateFromBoard() (back annotation).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    using qicad::board::FootprintInstanceItem;
    using qicad::board::FootprintProperty;
    using qicad::Point2d;
    using qicad::board::PadItem;
    using qicad::board::SchematicUpdateAction;
    using qicad::schematic::BoardUpdateAction;
    using qicad::schematic::SymbolInstanceItem;

    // --- the board side ----------------------------------------------------------------

    std::string uuidOf(int n) {
        char buffer[40];
        std::snprintf(buffer, sizeof buffer, "00000000-0000-0000-0000-%012d", n);
        return buffer;
    }

    std::string fpField(const std::string& name, const std::string& value, int id) {
        return " (property \"" + name + "\" \"" + value + "\" (at 0 0) (layer \"F.Fab\") (uuid \"" + uuidOf(id) + "\") (effects (font (size 1 1) (thickness 0.15))))";
    }

    std::string fpPad(const std::string& number, double x, int id, const std::string& net = "") {
        return " (pad \"" + number + "\" smd rect (at " + std::to_string(x) + " 0) (size 0.6 0.6) (layers \"F.Cu\" \"F.Mask\")" +
               (net.empty() ? std::string() : " (net \"" + net + "\")") + " (uuid \"" + uuidOf(id) + "\"))";
    }

    /// A placed footprint: library ID, reference, value, its UUID number
    /// (its children's follow it), path (none when empty), where, pads
    /// 1 and 2 on `net1` and `net2`, and more members.
    std::string footprint(const std::string& id, const std::string& reference, const std::string& value, int n, const std::string& path, double x,
                          double y, const std::string& net1, const std::string& net2, const std::string& more = "") {
        return " (footprint \"" + id + "\" (layer \"F.Cu\") (uuid \"" + uuidOf(n) + "\") (at " + std::to_string(x) + " " + std::to_string(y) + ")" +
               (path.empty() ? std::string() : " (path \"" + path + "\")") + more + fpField("Reference", reference, n + 1) + fpField("Value", value, n + 2) +
               fpPad("1", -0.5, n + 3, net1) + fpPad("2", 0.5, n + 4, net2) + ")";
    }

    qicad::Board boardOf(const std::string& items) {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\")"
                                          " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (35 \"F.Fab\" user) (25 \"Edge.Cuts\" user))" +
                                          items + ")");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    std::vector<const FootprintInstanceItem*> footprintsOf(const qicad::Board& board) {
        std::vector<const FootprintInstanceItem*> out;
        for (const auto& item : board.items()) {
            if (const auto* each = qicad::getIf<FootprintInstanceItem>(&item)) {
                out.push_back(each);
            }
        }
        return out;
    }

    const FootprintInstanceItem* footprintNamed(const qicad::Board& board, const std::string& reference, const std::string& id = "") {
        for (const auto* each : footprintsOf(board)) {
            for (const auto& child : each->footprint.items) {
                if (const auto* field = qicad::getIf<FootprintProperty>(&child);
                    field != nullptr && field->name == "Reference" && field->attributes.text.text == reference && (id.empty() || each->footprint.libraryId == id)) {
                    return each;
                }
            }
        }
        return nullptr;
    }

    const FootprintProperty* fieldOf(const FootprintInstanceItem& footprint, const std::string& name) {
        for (const auto& child : footprint.footprint.items) {
            if (const auto* field = qicad::getIf<FootprintProperty>(&child); field != nullptr && field->name == name) {
                return field;
            }
        }
        return nullptr;
    }

    /// What `footprint` draws, bounded as the layout of added footprints
    /// bounds it: its boundingBox() on `board`.
    qicad::geo::Box2d drawnBox(const qicad::Board& board, const FootprintInstanceItem& footprint) {
        qicad::Environment environment;
        environment.board = &board;
        return footprint.boundingBox(environment).value_or(qicad::geo::Box2d{});
    }

    std::string padNet(const FootprintInstanceItem& footprint, const std::string& number) {
        for (const auto& child : footprint.footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                return pad->net ? pad->net->name : std::string();
            }
        }
        return "(no pad)";
    }

    bool hasAtom(const FootprintInstanceItem& footprint, const std::string& atom) {
        return std::ranges::find(footprint.footprint.attributes, atom) != footprint.footprint.attributes.end();
    }

    /// Library Lib: R_0402 (pads 1 and 2, 1 mm apart) and R_0603 (1.6 mm
    /// apart), each with Reference, Value and a Height field; C_Tall, pads
    /// 3 mm apart in a 5 by 4 mm courtyard; and Header_2x6.
    std::shared_ptr<const qicad::FootprintLibraries> libraries(const std::string& name) {
        const fs::path directory = fs::temp_directory_path() / ("qicad_synchronization_" + name);
        fs::remove_all(directory);
        fs::create_directories(directory / "Lib.pretty");
        const auto write = [&](const std::string& item, double half) {
            std::ofstream(directory / "Lib.pretty" / (item + ".kicad_mod"), std::ios::binary)
                << "(footprint \"" + item + "\" (version 20260206) (generator \"test\") (layer \"F.Cu\")" + fpField("Reference", "REF**", 700) +
                       fpField("Value", item, 701) + fpField("Height", "0.5", 702) + " (attr smd)" + fpPad("1", -half, 703) + fpPad("2", half, 704) + ")";
        };
        write("R_0402", 0.5);
        write("R_0603", 0.8);
        std::ofstream(directory / "Lib.pretty" / "C_Tall.kicad_mod", std::ios::binary)
            << "(footprint \"C_Tall\" (version 20260206) (generator \"test\") (layer \"F.Cu\")" + fpField("Reference", "REF**", 705) +
                   fpField("Value", "C_Tall", 706) + " (attr smd)" + fpPad("1", -1.5, 707) + fpPad("2", 1.5, 708) +
                   " (fp_rect (start -2.5 -2) (end 2.5 2) (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\") (uuid \"" + uuidOf(709) +
                   "\")))";
        // A two-row header, as library footprints are drawn: through-hole
        // pads, silkscreen and courtyard outlines, and its reference again
        // on the fabrication layer.
        {
            std::string header = "(footprint \"Header_2x6\" (version 20260206) (generator \"test\") (layer \"F.Cu\")" +
                                 fpField("Reference", "REF**", 720) + fpField("Value", "Header_2x6", 721) + " (attr through_hole)" +
                                 " (fp_text user \"${REFERENCE}\" (at 1.27 6.35 90) (layer \"F.Fab\") (uuid \"" + uuidOf(722) +
                                 "\") (effects (font (size 1 1) (thickness 0.15))))" +
                                 " (fp_rect (start -1.33 -1.33) (end 3.87 14.03) (stroke (width 0.12) (type solid)) (fill no) (layer \"F.SilkS\") (uuid \"" +
                                 uuidOf(723) + "\"))" +
                                 " (fp_rect (start -1.8 -1.8) (end 4.35 14.5) (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\") (uuid \"" +
                                 uuidOf(724) + "\"))";
            for (int n = 0; n < 12; ++n) {
                header += " (pad \"" + std::to_string(n + 1) + "\" thru_hole circle (at " + std::to_string((n % 2) * 2.54) + " " +
                          std::to_string((n / 2) * 2.54) + ") (size 1.7 1.7) (drill 1) (layers \"*.Cu\" \"*.Mask\") (uuid \"" + uuidOf(730 + n) + "\"))";
            }
            std::ofstream(directory / "Lib.pretty" / "Header_2x6.kicad_mod", std::ios::binary) << header + ")";
        }
        std::ofstream(directory / "fp-lib-table", std::ios::binary)
            << "(fp_lib_table (version 7) (lib (name \"Lib\")(type \"KiCad\")(uri \"" + (directory / "Lib.pretty").string() + "\")(options \"\")(descr \"\")))\n";
        auto opened = qicad::FootprintLibraries::open(std::nullopt, directory / "fp-lib-table");
        REQUIRE(opened.has_value());
        return opened->value;
    }

    qicad::Environment environmentWith(const std::string& name) {
        qicad::Environment out;
        out.footprintLibraries = libraries(name);
        return out;
    }

    // --- netlists ------------------------------------------------------------------------

    qicad::netlist::Component component(const std::string& reference, const std::string& value, const std::string& uuid,
                                        const std::string& footprintId = "Lib:R_0402") {
        qicad::netlist::Component out;
        out.reference = reference;
        out.value = value;
        out.footprint = footprintId;
        out.fields = {{"Footprint", footprintId}, {"Datasheet", ""}, {"Description", ""}};
        out.sheetNames = "/";
        out.sheetPath = "/";
        out.uuids = {uuid};
        return out;
    }

    void connect(qicad::netlist::Netlist& netlist, const std::string& net, const std::string& reference, const std::string& pin) {
        auto found = std::ranges::find(netlist.nets, net, &qicad::netlist::Net::name);
        if (found == netlist.nets.end()) {
            netlist.nets.push_back({static_cast<std::int64_t>(netlist.nets.size() + 1), net, "Default", {}});
            found = netlist.nets.end() - 1;
        }
        found->nodes.push_back({reference, pin, "F" + pin, "passive"});
    }

    /// R1 (1k, `/u1`) with pad 1 on A and 2 on B, and R2 (10k, `/u2`) with
    /// pad 1 on B and 2 on C, both Lib:R_0402.
    qicad::netlist::Netlist twoResistors() {
        qicad::netlist::Netlist out;
        qicad::netlist::Sheet sheet;
        sheet.tstamps = "/";
        sheet.source = "top.kicad_sch";
        out.design.sheets.push_back(sheet);
        out.components.push_back(component("R1", "1k", "u1"));
        out.components.push_back(component("R2", "10k", "u2"));
        connect(out, "A", "R1", "1");
        connect(out, "B", "R1", "2");
        connect(out, "B", "R2", "1");
        connect(out, "C", "R2", "2");
        return out;
    }

    bool hasChange(const qicad::board::SchematicUpdateReport& report, SchematicUpdateAction action, const std::string& field = "") {
        return std::ranges::any_of(report.changes, [&](const auto& change) { return change.action == action && (field.empty() || change.field == field); });
    }

}  // namespace

TEST_CASE("board update: a matched footprint takes its component's data, and copper follows its pads") {
    qicad::netlist::Netlist netlist = twoResistors();
    auto& r1 = netlist.components[0];
    r1.fields.insert(r1.fields.begin(), {"MPN", "RC0402"});
    r1.properties = {{"dnp", std::nullopt}, {"exclude_from_bom", std::nullopt}};
    r1.componentClasses = {"Power"};
    r1.libraryProperties = {{"ki_fp_filters", "R_*"}};
    r1.variants.push_back({"Lite", {{"dnp", "0"}}, {{"MPN", "RC0201"}}});
    r1.units.push_back({"A", {"1", "2"}});
    r1.uuids = {"u0", "u1"};  // another unit first: the footprint takes its path
    r1.value = "~";
    netlist.variants.push_back({"Lite", "Cheaper"});

    // R1 at (10, 10): pad 1 on OLD with a track leaving it, and a zone on OLD.
    qicad::Board board = boardOf(footprint("Lib:R_0402", "R1", "old", 10, "/u1", 10, 10, "OLD", "B", " (sheetname \"/\") (sheetfile \"top.kicad_sch\")") +
                                 footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C") +
                                 " (segment (start 9.5 10) (end 5 10) (width 0.2) (layer \"F.Cu\") (net \"OLD\") (uuid \"" + uuidOf(50) + "\"))"
                                 " (zone (net \"OLD\") (layer \"F.Cu\") (uuid \"" + uuidOf(51) + "\") (name \"\") (hatch edge 0.5)"
                                 " (connect_pads (clearance 0.5)) (min_thickness 0.25) (fill (thermal_gap 0.5) (thermal_bridge_width 0.5))"
                                 " (polygon (pts (xy 0 0) (xy 30 0) (xy 30 30) (xy 0 30))))");
    const qicad::Environment environment = environmentWith("matched");
    auto report = board.updateFromNetlist(netlist, environment);
    REQUIRE_OK(report);
    CHECK(report->applied);
    CHECK(report->added.empty());

    const auto* updated = footprintNamed(board, "R1");
    REQUIRE(updated != nullptr);
    CHECK_EQ(fieldOf(*updated, "Value")->attributes.text.text, std::string("~"));  // copied as it is
    REQUIRE(fieldOf(*updated, "MPN") != nullptr);
    CHECK_EQ(fieldOf(*updated, "MPN")->attributes.text.text, std::string("RC0402"));
    CHECK(fieldOf(*updated, "MPN")->attributes.text.hidden);
    CHECK_EQ(fieldOf(*updated, "ki_fp_filters")->attributes.text.text, std::string("R_*"));
    CHECK(fieldOf(*updated, "Footprint") == nullptr);
    CHECK(hasAtom(*updated, "dnp"));
    CHECK(hasAtom(*updated, "exclude_from_bom"));
    CHECK(!hasAtom(*updated, "exclude_from_pos_files"));
    CHECK(updated->footprint.componentClasses == qicad::StringList{"Power"});
    REQUIRE(updated->footprint.units.size() == 1);
    CHECK_EQ(updated->footprint.units[0].name, std::string("A"));
    CHECK_EQ(padNet(*updated, "1"), std::string("A"));
    CHECK_EQ(padNet(*updated, "2"), std::string("B"));
    CHECK_EQ(*updated->path, std::string("/u0"));
    CHECK_EQ(*updated->sheetname, std::string("/"));
    CHECK_EQ(*updated->sheetfile, std::string());  // a root sheet without a Sheetfile property
    // Empty fields given are made, as given.
    REQUIRE(fieldOf(*updated, "Datasheet") != nullptr);
    CHECK_EQ(fieldOf(*updated, "Datasheet")->attributes.text.text, std::string());
    // The filters are written as bare metadata.
    const auto written = board.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(property \"ki_fp_filters\" \"R_*\")") != std::string::npos);
    std::optional<qicad::board::FootprintVariant> lite;
    for (const auto& child : updated->footprint.items) {
        if (const auto* variant = qicad::getIf<qicad::board::FootprintVariant>(&child)) {
            lite = *variant;
        }
    }
    REQUIRE(lite.has_value());
    CHECK_EQ(lite->name, std::string("Lite"));
    CHECK(lite->dnp == std::optional<bool>(false));
    REQUIRE(lite->fields.size() == 1);
    CHECK_EQ(lite->fields[0].value, std::string("RC0201"));

    // The track on the pad, and the zone on a net no pad has, follow to A.
    bool sawTrack = false;
    bool sawZone = false;
    bool sawVariants = false;
    for (const auto& item : board.items()) {
        if (const auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
            CHECK_EQ(segment->net->name, std::string("A"));

            sawTrack = true;
        } else if (const auto* zone = qicad::getIf<qicad::board::ZoneItem>(&item)) {
            CHECK_EQ(zone->net->name, std::string("A"));
            sawZone = true;
        } else if (const auto* kept = qicad::getIf<qicad::Unrecognized>(&item); kept != nullptr && kept->name() == "variants") {
            sawVariants = true;
        }
    }
    CHECK(sawTrack);
    CHECK(sawZone);
    CHECK(sawVariants);
    CHECK(hasChange(*report, SchematicUpdateAction::Change, "Value"));
    CHECK(hasChange(*report, SchematicUpdateAction::Change, "pad 1 @net"));
    CHECK(hasChange(*report, SchematicUpdateAction::Change, "@net"));

    // A second update finds nothing to do.
    auto again = board.updateFromNetlist(netlist, environment);
    REQUIRE_OK(again);
    CHECK(again->changes.empty());
    CHECK(!again->applied);
}

TEST_CASE("board update: pads with no net or a free pin have no say in their copper's net, and copper with no pad keeps its first") {
    // A run from R1's pad 2 (B) round to R2's pad 2, on OLD; and two tracks
    // touching no pad, the first on Y, the second on none.
    const std::string items = footprint("Lib:R_0402", "R1", "1k", 10, "/u1", 10, 10, "A", "B") +
                              footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C") +
                              " (segment (start 10.5 10) (end 10.5 12) (width 0.2) (layer \"F.Cu\") (net \"OLD\") (uuid \"" + uuidOf(50) + "\"))"
                              " (segment (start 10.5 12) (end 20.5 12) (width 0.2) (layer \"F.Cu\") (net \"OLD\") (uuid \"" + uuidOf(51) + "\"))"
                              " (segment (start 20.5 12) (end 20.5 10) (width 0.2) (layer \"F.Cu\") (net \"OLD\") (uuid \"" + uuidOf(52) + "\"))"
                              " (segment (start 40 20) (end 45 20) (width 0.2) (layer \"F.Cu\") (net \"Y\") (uuid \"" + uuidOf(53) + "\"))"
                              " (segment (start 45 20) (end 50 20) (width 0.2) (layer \"F.Cu\") (uuid \"" + uuidOf(54) + "\"))"
                              " (via (at 50 20) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (free yes) (net \"Z\") (uuid \"" + uuidOf(55) + "\"))";
    const qicad::Environment environment = environmentWith("free");
    const auto netsOf = [](const qicad::Board& board) {
        std::map<std::string, std::string> out;
        for (const auto& item : board.items()) {
            if (const auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
                out[segment->uuid()->str()] = segment->net ? segment->net->name : std::string();
            }
        }
        return out;
    };
    const auto noConflict = [](const qicad::board::SchematicUpdateReport& report) {
        return std::ranges::none_of(report.warnings, [](const qicad::UpdateWarning& error) { return error.message.find("joins pads") != std::string::npos; });
    };
    for (const bool free : {true, false}) {
        qicad::netlist::Netlist netlist = twoResistors();
        auto& c = *std::ranges::find(netlist.nets, "C", &qicad::netlist::Net::name);
        if (free) {
            // R2's pad 2 is free (its pin type, and its net's name), so has no say.
            c.name = "unconnected-(R2-Pad2)";
            c.nodes[0].pinType = "free";
        } else {
            c.nodes.clear();  // R2's pad 2 has no net
        }
        qicad::Board board = boardOf(items);
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        CHECK_EQ(padNet(*footprintNamed(board, "R2"), "2"), std::string(free ? "unconnected-(R2-Pad2)" : ""));
        const auto nets = netsOf(board);
        CHECK_EQ(nets.at(uuidOf(50)), std::string("B"));
        CHECK_EQ(nets.at(uuidOf(51)), std::string("B"));
        CHECK_EQ(nets.at(uuidOf(52)), std::string("B"));
        CHECK(noConflict(*report));
        CHECK_EQ(nets.at(uuidOf(53)), std::string("Y"));
        CHECK_EQ(nets.at(uuidOf(54)), std::string("Y"));
        // The free via on the run keeps its net.
        for (const auto& item : board.items()) {
            if (const auto* via = qicad::getIf<qicad::board::ViaItem>(&item)) {
                CHECK_EQ(via->net->name, std::string("Z"));
            }
        }
    }
    {
        // A pad of pin type free on an ordinary net has its say: the run joins B and C, so is left.
        qicad::netlist::Netlist netlist = twoResistors();
        std::ranges::find(netlist.nets, "C", &qicad::netlist::Net::name)->nodes[0].pinType = "free";
        qicad::Board board = boardOf(items);
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        CHECK_EQ(netsOf(board).at(uuidOf(51)), std::string("OLD"));
    }
}

TEST_CASE("board update: a zone on a net that is gone takes the net of a pad its fill touched, else the net's rename") {
    // OLD becomes A at R1's pad 1, and later B at R2's pad 1; the zone's fill
    // touches only R1's pad 1.
    qicad::netlist::Netlist netlist = twoResistors();
    const std::string zone = " (zone (net \"OLD\") (layer \"F.Cu\") (uuid \"" + uuidOf(51) + "\") (name \"\") (hatch edge 0.5)"
                             " (connect_pads (clearance 0.5)) (min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5))"
                             " (polygon (pts (xy 0 0) (xy 30 0) (xy 30 30) (xy 0 30)))";
    const std::string fill = " (filled_polygon (layer \"F.Cu\") (pts (xy 8 9) (xy 9.3 9) (xy 9.3 11) (xy 8 11)))";
    const std::string items = footprint("Lib:R_0402", "R1", "1k", 10, "/u1", 10, 10, "OLD", "B") +
                              footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "OLD", "C");
    const qicad::Environment environment = environmentWith("zone");
    const auto zoneNet = [](const qicad::Board& board) {
        for (const auto& item : board.items()) {
            if (const auto* each = qicad::getIf<qicad::board::ZoneItem>(&item)) {
                return each->net ? each->net->name : std::string();
            }
        }
        return std::string("(no zone)");
    };
    {
        qicad::Board board = boardOf(items + zone + fill + ")");
        REQUIRE_OK(board.updateFromNetlist(netlist, environment));
        CHECK_EQ(zoneNet(board), std::string("A"));
    }
    {
        // The pad its fill touched now has no net: the rename, not a later pad.
        qicad::netlist::Netlist netless = netlist;
        std::ranges::find(netless.nets, "A", &qicad::netlist::Net::name)->nodes.clear();
        qicad::Board board = boardOf(items + zone + fill + ")");
        REQUIRE_OK(board.updateFromNetlist(netless, environment));
        CHECK_EQ(zoneNet(board), std::string("B"));
    }
    {
        // With no fill stored, the rename: the last recorded, to B.
        qicad::Board board = boardOf(items + zone + ")");
        REQUIRE_OK(board.updateFromNetlist(netlist, environment));
        CHECK_EQ(zoneNet(board), std::string("B"));
    }
    {
        // A zone whose name begins with a net there is left.
        std::string named = zone;
        named.replace(named.find("OLD"), 3, "A_2");
        qicad::Board board = boardOf(items + named + ")");
        REQUIRE_OK(board.updateFromNetlist(netlist, environment));
        CHECK_EQ(zoneNet(board), std::string("A_2"));
    }
}

TEST_CASE("board update: missing footprints are added, unused ones unlinked or deleted, board-only ones left") {
    const qicad::netlist::Netlist netlist = twoResistors();
    const std::string items = footprint("Lib:R_0402", "R1", "1k", 10, "/u1", 10, 10, "A", "B") +
                              footprint("Lib:R_0402", "R9", "1k", 30, "/u9", 40, 10, "Z", "") +
                              footprint("Lib:R_0402", "LOGO", "", 40, "", 50, 10, "", "", " (attr board_only)");
    const qicad::Environment environment = environmentWith("added");
    {
        qicad::Board board = boardOf(items);
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        REQUIRE(report->added.size() == 1);
        const auto* r2 = footprintNamed(board, "R2");
        REQUIRE(r2 != nullptr);
        CHECK(*r2->uuid() == report->added[0]);
        CHECK_EQ(r2->footprint.libraryId, std::string("Lib:R_0402"));
        CHECK_EQ(*r2->path, std::string("/u2"));
        CHECK_EQ(*r2->sheetfile, std::string());
        // No board edges: what it draws hung below the origin, centred across it.
        const auto box = drawnBox(board, *r2);
        CHECK(std::abs((box.min().x() + box.max().x()) / 2.0) < 1e-5);
        CHECK(std::abs(box.min().y()) < 1e-5);
        CHECK_EQ(padNet(*r2, "1"), std::string("B"));
        CHECK_EQ(padNet(*r2, "2"), std::string("C"));
        CHECK(fieldOf(*r2, "Height") != nullptr);
        // Every child is new.
        for (const auto& child : r2->footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child)) {
                CHECK(*pad->uuid() != qicad::Uuid(uuidOf(703)));
            }
        }
        const auto* r9 = footprintNamed(board, "R9");
        REQUIRE(r9 != nullptr);
        CHECK(!r9->path.has_value());
        CHECK(hasChange(*report, SchematicUpdateAction::Unlink));
        CHECK(footprintNamed(board, "LOGO") != nullptr);
        CHECK(hasChange(*report, SchematicUpdateAction::Add));
    }
    {
        qicad::Board board = boardOf(items);
        qicad::board::SchematicUpdateOptions options;
        options.deleteUnusedFootprints = true;
        auto report = board.updateFromNetlist(netlist, environment, options);
        REQUIRE_OK(report);
        CHECK(footprintNamed(board, "R9") == nullptr);
        CHECK(footprintNamed(board, "LOGO") != nullptr);
        CHECK(hasChange(*report, SchematicUpdateAction::Delete));
    }
    {
        // Below the board's edges, in the middle, 10 mm down.
        qicad::Board board = boardOf(items + " (gr_rect (start 0 0) (end 40 20) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"" +
                                     uuidOf(90) + "\"))");
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        const auto* r2 = footprintNamed(board, "R2");
        REQUIRE(r2 != nullptr);
        const auto box = drawnBox(board, *r2);
        CHECK(std::abs((box.min().x() + box.max().x()) / 2.0 - 20.0) < 1e-5);
        CHECK(std::abs(box.min().y() - 30.0) < 1e-5);
    }
}

TEST_CASE("board update: a changed assignment replaces the footprint, unless not wanted or locked") {
    const qicad::netlist::Netlist netlist = twoResistors();
    const std::string r1 = footprint("Lib:R_0603", "R1", "1k", 10, "/u1", 10, 10, "A", "B");
    const std::string r2 = footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C");
    const qicad::Environment environment = environmentWith("replaced");
    {
        qicad::Board board = boardOf(r1 + r2);
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        const auto* replaced = footprintNamed(board, "R1");
        REQUIRE(replaced != nullptr);
        CHECK_EQ(replaced->footprint.libraryId, std::string("Lib:R_0402"));
        CHECK(*replaced->uuid() == qicad::Uuid(uuidOf(10)));
        CHECK(std::abs(replaced->position().position.x() - 10.0) < 1e-9);
        CHECK_EQ(padNet(*replaced, "1"), std::string("A"));
        CHECK(hasChange(*report, SchematicUpdateAction::Replace));
    }
    {
        qicad::Board board = boardOf(r1 + r2);
        qicad::board::SchematicUpdateOptions options;
        options.replaceFootprints = false;
        auto report = board.updateFromNetlist(netlist, environment, options);
        REQUIRE_OK(report);
        CHECK_EQ(footprintNamed(board, "R1")->footprint.libraryId, std::string("Lib:R_0603"));
        CHECK_EQ(footprintsOf(board).size(), std::size_t(2));
    }
    {
        qicad::Board board = boardOf(footprint("Lib:R_0603", "R1", "1k", 10, "/u1", 10, 10, "A", "B", " (locked yes)") + r2);
        auto report = board.updateFromNetlist(netlist, environment);
        REQUIRE_OK(report);
        CHECK_EQ(footprintNamed(board, "R1")->footprint.libraryId, std::string("Lib:R_0603"));
        CHECK(!report->warnings.empty());
        // The warning names R1, and is at its footprint.
        const auto lockedWarning = std::ranges::find_if(report->warnings, [](const qicad::UpdateWarning& each) { return each.message.find("locked") != std::string::npos; });
        REQUIRE(lockedWarning != report->warnings.end());
        CHECK_EQ(lockedWarning->reference, std::string("R1"));
        REQUIRE(lockedWarning->position.has_value());
        CHECK_EQ(lockedWarning->position->x(), 10.0);
        CHECK_EQ(lockedWarning->position->y(), 10.0);
        qicad::board::SchematicUpdateOptions options;
        options.overrideLocks = true;
        REQUIRE_OK(board.updateFromNetlist(netlist, environment, options));
        CHECK_EQ(footprintNamed(board, "R1")->footprint.libraryId, std::string("Lib:R_0402"));
    }
}

TEST_CASE("name-based UUIDs are RFC 9562's version 5") {
    // RFC 9562's example: www.example.com in the DNS namespace.
    CHECK(qicad::nameBasedUuid(qicad::Uuid("6ba7b810-9dad-11d1-80b4-00c04fd430c8"), "www.example.com") ==
          std::optional(qicad::Uuid("2ed6657d-e927-568b-95e1-2665a8aea6a2")));
    CHECK(!qicad::nameBasedUuid(qicad::Uuid("not a uuid"), "x").has_value());
}

TEST_CASE("board update: relinking by reference, dry runs, variant alternatives and groups") {
    qicad::netlist::Netlist netlist = twoResistors();
    const qicad::Environment environment = environmentWith("relink");
    const std::string items = footprint("Lib:R_0402", "R1", "1k", 10, "/stale", 10, 10, "A", "B") +
                              footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C");
    {
        qicad::Board board = boardOf(items);
        qicad::board::SchematicUpdateOptions options;
        options.relinkByReference = true;
        auto report = board.updateFromNetlist(netlist, environment, options);
        REQUIRE_OK(report);
        CHECK_EQ(*footprintNamed(board, "R1")->path, std::string("/u1"));
        CHECK(report->added.empty());
    }
    {
        qicad::Board board = boardOf(items);
        const qicad::Board before{board};
        qicad::board::SchematicUpdateOptions options;
        options.dryRun = true;
        auto report = board.updateFromNetlist(netlist, environment, options);
        REQUIRE_OK(report);
        CHECK(!report->applied);
        CHECK(board.content() == before.content());
        CHECK_EQ(report->added.size(), std::size_t(1));  // R1 unlinked, so added afresh
        CHECK(hasChange(*report, SchematicUpdateAction::Unlink));
    }
    {
        // R1's variant Alt assigns R_0603: both are on the board.
        netlist.components[0].variants.push_back({"Alt", {}, {{"Footprint", "Lib:R_0603"}}});
        // G on a sheet, and nested in Outer there.
        const std::string sheet = "/" + uuidOf(90);
        netlist.groups.push_back({"G", sheet + "/" + uuidOf(80), "Blocks:Pair", {"/u1", "/u2"}});
        netlist.groups.push_back({"Outer", sheet + "/" + uuidOf(91), "", {sheet + "/" + uuidOf(80)}});
        qicad::Board board = boardOf(footprint("Lib:R_0402", "R1", "1k", 10, "/u1", 10, 10, "A", "B") +
                                     footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C"));
        qicad::board::SchematicUpdateOptions options;
        options.groupFootprints = true;
        auto report = board.updateFromNetlist(netlist, environment, options);
        REQUIRE_OK(report);
        const auto* base = footprintNamed(board, "R1", "Lib:R_0402");
        REQUIRE(base != nullptr);
        const auto* alternative = footprintNamed(board, "R1", "Lib:R_0603");
        REQUIRE(alternative != nullptr);
        CHECK_EQ(*alternative->path, std::string("/u1"));
        // The alternative is DNP but where its variant selects it; the base
        // is DNP where the variant selects the alternative.
        const auto variantNamed = [](const FootprintInstanceItem& footprint, const std::string& name) -> std::optional<qicad::board::FootprintVariant> {
            for (const auto& child : footprint.footprint.items) {
                if (const auto* variant = qicad::getIf<qicad::board::FootprintVariant>(&child); variant != nullptr && variant->name == name) {
                    return *variant;
                }
            }
            return std::nullopt;
        };
        CHECK(!hasAtom(*base, "dnp"));
        CHECK(variantNamed(*base, "Alt")->dnp == std::optional<bool>(true));
        CHECK(hasAtom(*alternative, "dnp"));
        CHECK(variantNamed(*alternative, "Alt")->dnp == std::optional<bool>(false));
        CHECK(variantNamed(*alternative, "Alt")->fields.empty());  // the Footprint field selects, and is not kept
        // The group's UUID is made from its path, and it holds every
        // footprint of its components; Outer holds it.
        const qicad::Uuid space("8b8b58e2-3d21-4a24-9dcf-42e0f14001a2");
        const auto groupUuid = qicad::nameBasedUuid(space, sheet + "/" + uuidOf(80));
        std::size_t members = 0;
        std::optional<qicad::UuidList> outer;
        for (const auto& item : board.items()) {
            if (const auto* group = qicad::getIf<qicad::GroupItem>(&item); group != nullptr && group->name == "G") {
                members = group->members.size();
                CHECK(group->libraryId == std::optional<std::string>("Blocks:Pair"));
                CHECK(group->uuid == groupUuid);
            } else if (group != nullptr && group->name == "Outer") {
                outer = group->members;
                CHECK(group->uuid == qicad::nameBasedUuid(space, sheet + "/" + uuidOf(91)));
            }
        }
        CHECK_EQ(members, std::size_t(3));
        CHECK(outer == std::optional(qicad::UuidList{*groupUuid}));
        // Without replacement, a footprint of another ID serves as the base, and the alternative is added.
        qicad::Board kept = boardOf(footprint("Lib:R_OLD", "R1", "1k", 10, "/u1", 10, 10, "A", "B") +
                                    footprint("Lib:R_0402", "R2", "10k", 20, "/u2", 20, 10, "B", "C"));
        qicad::board::SchematicUpdateOptions noReplacing;
        noReplacing.replaceFootprints = false;
        REQUIRE_OK(kept.updateFromNetlist(netlist, environment, noReplacing));
        std::size_t r1s = 0;
        for (const auto* each : footprintsOf(kept)) {
            r1s += fieldOf(*each, "Reference")->attributes.text.text == "R1" ? 1U : 0U;
        }
        CHECK_EQ(r1s, std::size_t(2));
        CHECK(footprintNamed(kept, "R1", "Lib:R_OLD") != nullptr);
        CHECK(footprintNamed(kept, "R1", "Lib:R_0603") != nullptr);
    }
}

// --- the schematic side ------------------------------------------------------------------

namespace {

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    constexpr const char* rootUuid = "a0000000-0000-4000-8000-000000000001";

    int nextId = 100;

    std::string uuid() { return "(uuid \"e0000000-0000-4000-8000-000000" + std::to_string(100000 + nextId++) + "\")"; }

    std::string symbolUuid(int n) { return "c0000000-0000-4000-8000-0000000000" + std::string(n < 10 ? "0" : "") + std::to_string(n); }

    std::string num(double v) { return std::to_string(v); }

    std::string property(const std::string& name, const std::string& value) {
        return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
    }

    std::string wire(double x0, double y0, double x1, double y1) {
        return "(wire (pts (xy " + num(x0) + " " + num(y0) + ") (xy " + num(x1) + " " + num(y1) + ")) (stroke (width 0) (type default)) " + uuid() + ")";
    }

    std::string label(const std::string& text, double x, double y) { return "(label \"" + text + "\" (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + ")"; }

    std::string noConnect(double x, double y) { return "(no_connect (at " + num(x) + " " + num(y) + ") " + uuid() + ")"; }

    std::string pin(const std::string& type, double x, double angle, const std::string& name, const std::string& number) {
        return " (pin " + type + " line (at " + num(x) + " 0 " + num(angle) + ") (length 1) (name \"" + name + "\" " + effects + ") (number \"" + number +
               "\" " + effects + "))";
    }

    /// `L:R` (pins 1 and 2), `L:D` (two like units: `IN` and `OUT`, pins 1
    /// and 2, then 3 and 4), `L:Q` (unit 1 `A` and `B`, pins 1 and 2; unit 2
    /// power pins `VCC` and `GND`, 3 and 4) and `P:GND`.
    std::string library() {
        const std::string flags = " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)";
        return "(lib_symbols"
               " (symbol \"L:R\"" + flags + property("Reference", "R") + property("Value", "R") + property("Footprint", "") + property("Datasheet", "") +
               property("Description", "") + "  (symbol \"R_1_1\"" + pin("passive", -2.54, 0, "", "1") + pin("passive", 2.54, 180, "", "2") + "))"
               " (symbol \"L:D\"" + flags + property("Reference", "U") + property("Value", "D") +
               "  (symbol \"D_1_1\"" + pin("input", -2.54, 0, "IN", "1") + pin("output", 2.54, 180, "OUT", "2") + ")"
               "  (symbol \"D_2_1\"" + pin("input", -2.54, 0, "IN", "3") + pin("output", 2.54, 180, "OUT", "4") + "))"
               " (symbol \"L:Q\"" + flags + property("Reference", "U") + property("Value", "Q") +
               "  (symbol \"Q_1_1\"" + pin("input", -2.54, 0, "A", "1") + pin("output", 2.54, 180, "B", "2") + ")"
               "  (symbol \"Q_2_1\"" + pin("power_in", -2.54, 0, "VCC", "3") + pin("power_in", 2.54, 180, "GND", "4") + "))"
               " (symbol \"P:GND\" (power global)" + flags + property("Reference", "#PWR") + property("Value", "GND") +
               "  (symbol \"GND_1_1\" (pin power_in line (at 0 0 0) (length 0) (hide yes) (name \"GND\" " + effects + ") (number \"1\" " + effects + ")))))";
    }

    std::string placed(const std::string& libraryId, const std::string& reference, int unit, double x, double y, int n, const std::string& fields) {
        return "(symbol (lib_id \"" + libraryId + "\") (at " + num(x) + " " + num(y) + " 0) (unit " + std::to_string(unit) +
               ") (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"" + symbolUuid(n) + "\")" +
               property("Reference", reference) + fields + " (instances (project \"root\" (path \"/" + rootUuid + "\" (reference \"" + reference +
               "\") (unit " + std::to_string(unit) + ")))))";
    }

    std::string resistor(const std::string& reference, double x, double y, int n, const std::string& value, const std::string& more = "") {
        return placed("L:R", reference, 1, x, y, n, property("Value", value) + property("Footprint", "R:R_0603") + more);
    }

    /// R1 (1k) pin 2 and R2 (10 k) pin 1 wired and labelled MID; R1 pin 1
    /// on GND; R2 pin 2 flagged as not connected.
    std::string basic(const std::string& r1More = "", const std::string& r2Value = "10 k") {
        return resistor("R1", 10, 10, 1, "1k", r1More) + resistor("R2", 30, 10, 2, r2Value) + wire(12.54, 10, 27.46, 10) + label("MID", 20, 10) +
               placed("P:GND", "#PWR01", 1, 7.46, 10, 3, property("Value", "GND")) + noConnect(32.54, 10);
    }

    qicad::Schematic schematicOf(const std::string& items) {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" +
                                              library() + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    const SymbolInstanceItem& symbolOf(const qicad::Schematic& schematic, int n) {
        for (const auto& item : schematic.items()) {
            if (const auto* symbol = qicad::getIf<SymbolInstanceItem>(&item); symbol != nullptr && symbol->uuid()->str() == symbolUuid(n)) {
                return *symbol;
            }
        }
        throw std::runtime_error("no such symbol");
    }

    std::optional<std::string> symbolField(const SymbolInstanceItem& symbol, const std::string& name) {
        const auto found = std::ranges::find(symbol.properties, name, &qicad::schematic::Property::name);
        return found == symbol.properties.end() ? std::nullopt : std::optional(found->text.text);
    }

    std::string instanceReference(const SymbolInstanceItem& symbol) {
        for (const auto& project : symbol.instances) {
            for (const auto& path : project.paths) {
                if (path.reference) {
                    return *path.reference;
                }
            }
        }
        return {};
    }

    std::vector<std::string> labels(const qicad::Schematic& schematic) {
        std::vector<std::string> out;
        for (const auto& item : schematic.items()) {
            if (const auto* text = qicad::getIf<qicad::schematic::TextItem>(&item); text != nullptr && text->kind == qicad::schematic::TextKind::Label) {
                out.push_back(text->text.text);
            }
        }
        return out;
    }

    bool contains(const std::vector<std::string>& list, const std::string& value) { return std::ranges::find(list, value) != list.end(); }

    /// Where pin `number` of the definition `symbol` uses is, along x.
    double pinX(const qicad::Schematic& schematic, const SymbolInstanceItem& symbol, const std::string& number) {
        const qicad::Symbol* definition = schematic.librarySymbol(symbol);
        REQUIRE(definition != nullptr);
        for (const auto& child : definition->items()) {
            if (const auto* body = qicad::getIf<qicad::schematic::SymbolBody>(&child)) {
                for (const auto& item : body->items) {
                    if (const auto* pin = std::get_if<qicad::schematic::LibraryPin>(&item); pin != nullptr && pin->number && pin->number->text.text == number) {
                        return pin->at->position.x();
                    }
                }
            }
        }
        return -999.0;
    }

    std::string path(int n) { return "/" + symbolUuid(n); }

    /// The project `root`, of `schematic` alone, as if read from /work.
    qicad::Environment schematicEnvironment(const qicad::Schematic& schematic) {
        qicad::Environment out = qicad::Environment{}.forSchematic(schematic, "/work/root.kicad_sch");
        out.projectPath = "/work/root.kicad_pro";
        return out;
    }

    std::string replaced(std::string text, const std::string& from, const std::string& to) {
        for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
            text.replace(at, from.size(), to);
        }
        return text;
    }

    bool hasChange(const qicad::schematic::BoardUpdateReport& report, BoardUpdateAction action, const std::string& field = "") {
        return std::ranges::any_of(report.changes, [&](const auto& change) { return change.action == action && (field.empty() || change.field == field); });
    }

}  // namespace

TEST_CASE("schematic update: values, footprints, attributes, references and fields come from the footprints") {
    qicad::Schematic schematic = schematicOf(basic(property("Note", "keep?"), "${X}"));
    const qicad::Board board = boardOf(
        footprint("Lib:R_0402", "R5", "2k2", 10, path(1), 10, 10, "GND", "/MID", " (attr smd dnp exclude_from_bom)" + fpField("MPN", "ABC", 15)) +
        footprint("Lib:R_0402", "R2", "10 k", 20, path(2), 20, 10, "/MID", "unconnected-(R2-Pad2)"));
    const qicad::Environment environment = schematicEnvironment(schematic);
    {
        qicad::Schematic copy{schematic};
        qicad::schematic::BoardUpdateOptions options;
        options.references = false;
        options.otherFields = false;
        options.netNames = false;
        auto report = copy.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        CHECK(report->applied);
        const auto& r1 = symbolOf(copy, 1);
        CHECK_EQ(*symbolField(r1, "Value"), std::string("2k2"));
        CHECK_EQ(*symbolField(r1, "Footprint"), std::string("Lib:R_0402"));
        CHECK(r1.doNotPopulate);
        CHECK(!r1.inBom);
        CHECK(r1.inPositionFiles);
        CHECK_EQ(instanceReference(r1), std::string("R1"));
        CHECK(symbolField(r1, "MPN") == std::nullopt);
        // R2's value holds a text variable: kept.
        CHECK_EQ(*symbolField(symbolOf(copy, 2), "Value"), std::string("${X}"));
    }
    {
        // By default, references and other fields too.
        qicad::Schematic copy{schematic};
        qicad::schematic::BoardUpdateOptions options;
        auto report = copy.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        const auto& r1 = symbolOf(copy, 1);
        CHECK_EQ(instanceReference(r1), std::string("R5"));
        CHECK_EQ(*symbolField(r1, "Reference"), std::string("R5"));
        REQUIRE(symbolField(r1, "MPN").has_value());
        CHECK_EQ(*symbolField(r1, "MPN"), std::string("ABC"));
        CHECK(!symbolField(r1, "Note").has_value());
        CHECK(hasChange(*report, BoardUpdateAction::AddField, "MPN"));
        CHECK(hasChange(*report, BoardUpdateAction::RemoveField, "Note"));
    }
    {
        // A dry run reports, and changes nothing.
        qicad::Schematic copy{schematic};
        qicad::schematic::BoardUpdateOptions options;
        options.dryRun = true;
        auto report = copy.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        CHECK(!report->applied);
        CHECK(hasChange(*report, BoardUpdateAction::Change, "Value"));
        CHECK(copy.content() == schematic.content());
    }
}

TEST_CASE("schematic update: net names rename labels, add labels at pins, and leave power nets") {
    const qicad::Schematic schematic = schematicOf(basic());
    // MID is now MAIN; R2's unconnected pin is on X; R1's ground pin on VSS.
    const qicad::Board board = boardOf(footprint("Lib:R_0402", "R1", "1k", 10, path(1), 10, 10, "VSS", "/MAIN") +
                                       footprint("Lib:R_0402", "R2", "10 k", 20, path(2), 20, 10, "/MAIN", "/X"));
    const qicad::Environment environment = schematicEnvironment(schematic);
    qicad::Schematic copy{schematic};
    qicad::schematic::BoardUpdateOptions options;
    options.netNames = true;
    auto report = copy.updateFromBoard(board, environment, options);
    REQUIRE_OK(report);
    const auto now = labels(copy);
    CHECK(contains(now, "MAIN"));
    CHECK(!contains(now, "MID"));
    CHECK(contains(now, "X"));
    CHECK(hasChange(*report, BoardUpdateAction::RenameNet));
    CHECK(hasChange(*report, BoardUpdateAction::AddLabel));
    CHECK(std::ranges::any_of(report->warnings, [](const qicad::UpdateWarning& error) { return error.message.find("power pin") != std::string::npos; }));
    // Without the option the nets are left.
    qicad::Schematic untouched{schematic};
    qicad::schematic::BoardUpdateOptions without;
    without.netNames = false;
    auto plain = untouched.updateFromBoard(board, environment, without);
    REQUIRE_OK(plain);
    CHECK(contains(labels(untouched), "MID"));
}

TEST_CASE("schematic update: unit and pin swaps explain swapped nets") {
    // U1 unit 1 at (20, 40) on a_in/a_out, unit 2 at (60, 40) on b_in/b_out;
    // R1 with pin 1 on P and pin 2 on Q.
    const std::string items = placed("L:D", "U1", 1, 20, 40, 10, property("Value", "D")) + wire(17.46, 40, 15, 40) + label("a_in", 15, 40) +
                              wire(22.54, 40, 25, 40) + label("a_out", 25, 40) + placed("L:D", "U1", 2, 60, 40, 11, property("Value", "D")) +
                              wire(57.46, 40, 55, 40) + label("b_in", 55, 40) + wire(62.54, 40, 65, 40) + label("b_out", 65, 40) +
                              resistor("R1", 20, 80, 12, "1k") + wire(17.46, 80, 15, 80) + label("P", 15, 80) + wire(22.54, 80, 25, 80) + label("Q", 25, 80) +
                              resistor("R3", 80, 80, 13, "1k");
    const qicad::Schematic schematic = schematicOf(items);
    std::string dual = " (footprint \"Lib:SO4\" (layer \"F.Cu\") (uuid \"" + uuidOf(60) + "\") (at 0 0) (path \"" + path(10) + "\")" +
                       fpField("Reference", "U1", 61) + fpField("Value", "D", 62) + fpPad("1", 0, 63, "/b_in") + fpPad("2", 1, 64, "/b_out") +
                       fpPad("3", 2, 65, "/a_in") + fpPad("4", 3, 66, "/a_out") + ")";
    const qicad::Board board = boardOf(dual + footprint("Lib:R_0402", "R1", "1k", 70, path(12), 20, 80, "/Q", "/P"));
    const qicad::Environment environment = schematicEnvironment(schematic);
    {
        qicad::Schematic copy{schematic};
        qicad::schematic::BoardUpdateOptions options;
        options.netNames = true;
        options.preferUnitSwaps = true;
        options.preferPinSwaps = true;
        options.allowUnconstrainedPinSwaps = true;
        auto report = copy.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        CHECK_EQ(*symbolOf(copy, 10).unit, std::int64_t(2));
        CHECK_EQ(*symbolOf(copy, 11).unit, std::int64_t(1));
        CHECK(symbolOf(copy, 10).pins == symbolOf(schematic, 10).pins);  // pin records are kept
        // R1's pins changed places in its own copy of L:R, R3 keeping the original.
        const auto& r1 = symbolOf(copy, 12);
        CHECK(r1.libraryName == std::optional<std::string>("R_1"));
        CHECK(!r1.pinMapOverride.has_value());
        CHECK_EQ(pinX(copy, r1, "1"), 2.54);
        CHECK_EQ(pinX(copy, r1, "2"), -2.54);
        CHECK_EQ(pinX(copy, symbolOf(copy, 13), "1"), -2.54);
        CHECK(hasChange(*report, BoardUpdateAction::SwapUnit));
        CHECK(hasChange(*report, BoardUpdateAction::SwapPins));
        CHECK(!hasChange(*report, BoardUpdateAction::RenameNet));
        CHECK(contains(labels(copy), "a_in"));
        CHECK(contains(labels(copy), "P"));
    }
    {
        // Pin swaps not allowed: R1's labels are renamed instead.
        qicad::Schematic copy{schematic};
        auto report = copy.updateFromBoard(board, environment);
        REQUIRE_OK(report);
        CHECK_EQ(*symbolOf(copy, 10).unit, std::int64_t(2));
        CHECK(!symbolOf(copy, 12).libraryName.has_value());
        CHECK(labels(copy) == (std::vector<std::string>{"a_in", "a_out", "b_in", "b_out", "Q", "P"}));
    }
    {
        // Without swaps, the labels are renamed.
        qicad::Schematic copy{schematic};
        qicad::schematic::BoardUpdateOptions options;
        options.preferUnitSwaps = false;
        options.preferPinSwaps = false;
        auto report = copy.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        CHECK_EQ(*symbolOf(copy, 10).unit, std::int64_t(1));
        CHECK(hasChange(*report, BoardUpdateAction::RenameNet));
        const auto now = labels(copy);
        // Each label takes the name of the one it was swapped with.
        CHECK(now == (std::vector<std::string>{"b_in", "b_out", "a_in", "a_out", "Q", "P"}));
    }
}

TEST_CASE("schematic update: relinking matches by reference and relinks the board") {
    const qicad::Schematic schematic = schematicOf(basic());
    qicad::Board board = boardOf(footprint("Lib:R_0402", "R1", "4k7", 10, "/stale", 10, 10, "GND", "/MID") +
                                 footprint("Lib:R_0402", "R2", "10 k", 20, path(2), 20, 10, "/MID", "unconnected-(R2-Pad2)"));
    const qicad::Environment environment = schematicEnvironment(schematic);
    qicad::Schematic copy{schematic};
    qicad::schematic::BoardUpdateOptions options;
    options.relinkByReference = true;
    CHECK(!copy.updateFromBoard(std::as_const(board), environment, options).has_value());
    auto report = copy.updateFromBoard(board, environment, options);
    REQUIRE_OK(report);
    CHECK_EQ(*symbolField(symbolOf(copy, 1), "Value"), std::string("4k7"));
    REQUIRE(report->board.has_value());
    CHECK_EQ(*footprintNamed(board, "R1")->path, path(1));
}

TEST_CASE("schematic update: of two footprints of one symbol, the first is used") {
    const qicad::Schematic schematic = schematicOf(basic());
    const qicad::Board board = boardOf(footprint("Lib:R_0402", "R1", "4k7", 10, path(1), 10, 10, "GND", "/MID") +
                                       footprint("Lib:R_0402", "R1", "2k2", 20, path(1), 20, 10, "GND", "/MID"));
    const qicad::Environment environment = schematicEnvironment(schematic);
    qicad::Schematic copy{schematic};
    auto report = copy.updateFromBoard(board, environment);
    REQUIRE_OK(report);
    CHECK_EQ(*symbolField(symbolOf(copy, 1), "Value"), std::string("4k7"));
    CHECK(std::ranges::any_of(report->warnings, [](const qicad::UpdateWarning& error) { return error.message.find("already matches") != std::string::npos; }));
}

TEST_CASE("board update: added footprints are grouped round their ICs, next to the pins they join") {
    // U1 and U2 (twelve-pad headers standing in for ICs): C1 decouples U1's
    // VCC_A, C2 U2's VCC_B, both also on GND, which both ICs share; R1 is on
    // U1's USB_DP, R3 on U2's LED, and R2 hangs off R1 by N1.
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    netlist.components.push_back(component("U2", "MCU", "a2", "Lib:Header_2x6"));
    for (const char* each : {"C1", "C2", "R1", "R2", "R3"}) {
        netlist.components.push_back(component(each, "1k", std::string("b") + each));
    }
    // A resistor network, twelve pads but passive, on U2's D0: no group of
    // its own, but in U2's.
    netlist.components.push_back(component("RN1", "10k", "c1", "Lib:Header_2x6"));
    connect(netlist, "VCC_A", "U1", "1");
    connect(netlist, "VCC_A", "C1", "1");
    connect(netlist, "GND", "U1", "2");
    connect(netlist, "GND", "U2", "2");
    connect(netlist, "GND", "C1", "2");
    connect(netlist, "GND", "C2", "2");
    connect(netlist, "VCC_B", "U2", "1");
    connect(netlist, "VCC_B", "C2", "1");
    connect(netlist, "USB_DP", "U1", "3");
    connect(netlist, "USB_DP", "R1", "1");
    connect(netlist, "N1", "R1", "2");
    connect(netlist, "N1", "R2", "1");
    connect(netlist, "LED", "U2", "6");
    connect(netlist, "LED", "R3", "1");
    connect(netlist, "D0", "U2", "7");
    connect(netlist, "D0", "RN1", "1");
    qicad::Board board = boardOf("");
    auto report = board.updateFromNetlist(netlist, environmentWith("grouped"));
    REQUIRE_OK(report);
    REQUIRE(report->added.size() == 8);
    // Where a footprint's pad is on the board, turned with it.
    const auto padAt = [&](const std::string& reference, const std::string& number) {
        const auto* footprint = footprintNamed(board, reference);
        REQUIRE(footprint != nullptr);
        for (const auto& child : footprint->footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                return qicad::geo::transformPoint(footprint->transform().matrix(), pad->position().position);
            }
        }
        REQUIRE(false);
        return Point2d(0.0, 0.0);
    };
    const auto apart = [](const Point2d& a, const Point2d& b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); };
    // The ICs' courtyards stand 1.825 mm out from their left column's pads
    // (1.8 mm, and half the outline's 0.05 mm width) and 1.835 mm from their
    // right's; the resistors have none, so keep 0.125 mm round their 0.6 mm
    // pads.  Each capacitor's supply pad as near its own IC's as that allows,
    // 1.825 + 0.125 + 0.3 = 2.25 mm, courtyard to pads with nothing more;
    // R1, placed after C1 (capacitors on supplies go first), a little
    // further out.
    CHECK(std::abs(apart(padAt("C1", "1"), padAt("U1", "1")) - 2.25) < 1e-6);
    CHECK(std::abs(apart(padAt("C2", "1"), padAt("U2", "1")) - 2.25) < 1e-6);
    CHECK(apart(padAt("R1", "1"), padAt("U1", "3")) < 4.0);
    CHECK(std::abs(apart(padAt("R3", "1"), padAt("U2", "6")) - 2.26) < 1e-6);
    // RN1's pad 1 by U2's pin 7, courtyard to courtyard; heading a group of
    // its own it would sit first in the rows, beside U1's group, not U2's.
    CHECK(apart(padAt("RN1", "1"), padAt("U2", "7")) < 6.5);
    // R2 by R1's pin, in U1's group by way of R1.
    CHECK(apart(padAt("R2", "1"), padAt("R1", "2")) < 1.5);
    CHECK(apart(padAt("R2", "1"), padAt("U1", "1")) < apart(padAt("R2", "1"), padAt("U2", "1")));
    // Each part is turned to point away from its IC: the pad that joins the
    // chip the end nearest it, the other straight out along the side of the
    // chip the pin it joins is on (as a share of the half width and half
    // height of the chip's pads).  The headers' odd pins are their left
    // column, even their right; a corner pin counts as across.  C1 lands
    // nearest by U1's pin 1 or pin 2, both corners: either way it lies
    // across.  R1 joins U1's pin 3 by pad 1 and points left; R3 joins U2's
    // pin 6 by pad 1 and points right.
    const auto direction = [&](const std::string& part, const std::string& from, const std::string& to) {
        const Point2d a = padAt(part, from);
        const Point2d b = padAt(part, to);
        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
        return Point2d((b.x() - a.x()) / length, (b.y() - a.y()) / length);
    };
    const auto is = [](const Point2d& a, double x, double y) { return std::abs(a.x() - x) < 1e-6 && std::abs(a.y() - y) < 1e-6; };
    CHECK(std::abs(direction("C1", "1", "2").y()) < 1e-6);
    CHECK(std::abs(direction("C2", "1", "2").y()) < 1e-6);
    CHECK(is(direction("R1", "1", "2"), -1.0, 0.0));
    CHECK(is(direction("R3", "1", "2"), 1.0, 0.0));
    // And the end that joins is the nearer: R1's pad 1 nearer U1's pin 3
    // than its pad 2 is.
    CHECK(apart(padAt("R1", "1"), padAt("U1", "3")) < apart(padAt("R1", "2"), padAt("U1", "3")));
    // No two footprints' pads closer than the gap kept between parts.
    std::vector<std::pair<std::string, qicad::geo::Box2d>> pads;
    for (const auto& item : board.items()) {
        if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
            for (const auto& child : footprint->footprint.items) {
                if (const auto* pad = qicad::getIf<PadItem>(&child)) {
                    // The pad's box, turned with its footprint (by a quarter turn
                    // at a time, so still a box).
                    const auto box = pad->boundingBox(qicad::Environment{}).value_or(qicad::geo::Box2d{});
                    const auto matrix = footprint->transform().matrix();
                    const Point2d a = qicad::geo::transformPoint(matrix, box.min());
                    const Point2d b = qicad::geo::transformPoint(matrix, box.max());
                    pads.emplace_back(fieldOf(*footprint, "Reference")->attributes.text.text,
                                      qicad::geo::Box2d{Point2d(std::min(a.x(), b.x()), std::min(a.y(), b.y())), Point2d(std::max(a.x(), b.x()), std::max(a.y(), b.y()))});
                }
            }
        }
    }
    for (std::size_t a = 0; a < pads.size(); ++a) {
        for (std::size_t b = a + 1; b < pads.size(); ++b) {
            if (pads[a].first == pads[b].first) {
                continue;
            }
            const auto& first = pads[a].second;
            const auto& second = pads[b].second;
            const double x = std::max(first.min().x() - second.max().x(), second.min().x() - first.max().x());
            const double y = std::max(first.min().y() - second.max().y(), second.min().y() - first.max().y());
            CHECK(std::max(x, y) >= 0.25 - 1e-5);
        }
    }
}

TEST_CASE("board update: CN is a capacitor network, never a connector, whatever its pads") {
    // CN1, a twelve-pad network on U1's D0: no group of its own, which would
    // put it in a row of its own, 1 mm from U1's group, but courtyard to
    // courtyard with U1 by the pin it joins.
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    netlist.components.push_back(component("CN1", "100n", "c1", "Lib:Header_2x6"));
    connect(netlist, "D0", "U1", "3");
    connect(netlist, "D0", "CN1", "1");
    qicad::Board board = boardOf("");
    auto report = board.updateFromNetlist(netlist, environmentWith("capacitor_network"));
    REQUIRE_OK(report);
    REQUIRE(report->added.size() == 2);
    const auto padAt = [&](const std::string& reference, const std::string& number) {
        const auto* footprint = footprintNamed(board, reference);
        REQUIRE(footprint != nullptr);
        for (const auto& child : footprint->footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                return qicad::geo::transformPoint(footprint->transform().matrix(), pad->position().position);
            }
        }
        REQUIRE(false);
        return Point2d(0.0, 0.0);
    };
    const Point2d a = padAt("CN1", "1");
    const Point2d b = padAt("U1", "3");
    // The two courtyards stand 1.8 mm out from the pads beside them, and
    // 1.835 mm on the other side: touching, the pads are under 3.7 mm apart.
    CHECK(std::hypot(a.x() - b.x(), a.y() - b.y()) < 3.7);
}

namespace {
    /// Where `reference`'s pad `number` is on `board`, turned with it.
    Point2d padOn(const qicad::Board& board, const std::string& reference, const std::string& number) {
        for (const auto& item : board.items()) {
            if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item);
                footprint != nullptr && fieldOf(*footprint, "Reference") != nullptr && fieldOf(*footprint, "Reference")->attributes.text.text == reference) {
                for (const auto& child : footprint->footprint.items) {
                    if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                        return qicad::geo::transformPoint(footprint->transform().matrix(), pad->position().position);
                    }
                }
            }
        }
        return Point2d(1e9, 1e9);
    }

    double gap(const Point2d& a, const Point2d& b) {
        return std::hypot(a.x() - b.x(), a.y() - b.y());
    }
}

TEST_CASE("board update: a part joined at both ends is placed by the end that is not ground") {
    // C1 joins VCC on U1's pin 1 (top left) and GND on its pin 12 (bottom
    // right): it goes by pin 1 alone.
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    netlist.components.push_back(component("C1", "100n", "c1", "Lib:R_0603"));
    connect(netlist, "VCC", "U1", "1");
    connect(netlist, "VCC", "C1", "1");
    connect(netlist, "GND", "U1", "12");
    connect(netlist, "GND", "C1", "2");
    qicad::Board board = boardOf("");
    REQUIRE_OK(board.updateFromNetlist(netlist, environmentWith("ground_end")));
    CHECK(gap(padOn(board, "C1", "1"), padOn(board, "U1", "1")) < 2.5);
    CHECK(gap(padOn(board, "C1", "2"), padOn(board, "U1", "12")) > 10.0);
}

TEST_CASE("board update: a part joined at both ends lies near both") {
    // R1 joins U1's pin 3 and pin 7, both in its left column, 5.08 mm apart:
    // it stands upright beside the column between them, each pad within
    // 3 mm of its pin, rather than pointing out from one.
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    netlist.components.push_back(component("R1", "10k", "r1", "Lib:R_0603"));
    connect(netlist, "A", "U1", "3");
    connect(netlist, "A", "R1", "1");
    connect(netlist, "B", "U1", "7");
    connect(netlist, "B", "R1", "2");
    qicad::Board board = boardOf("");
    REQUIRE_OK(board.updateFromNetlist(netlist, environmentWith("both_ends")));
    const Point2d one = padOn(board, "R1", "1");
    const Point2d two = padOn(board, "R1", "2");
    CHECK(std::abs(one.x() - two.x()) < 1e-6);
    CHECK(one.x() < padOn(board, "U1", "3").x());
    CHECK(gap(one, padOn(board, "U1", "3")) < 3.0);
    CHECK(gap(two, padOn(board, "U1", "7")) < 3.0);
}

TEST_CASE("board update: a part in the way steps aside, on the side the pin is on, until both are as near their pins") {
    // C1 is placed first, by U1's pin 5, pointing left; its 4 mm courtyard
    // covers pin 3's row too.  C2, on pin 3 above, goes above C1, the side
    // its pin is on; and C1 slides down, into free room, until each pad is
    // as far along the column from its pin as the other.
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    netlist.components.push_back(component("C1", "1n", "c1", "Lib:C_Tall"));
    netlist.components.push_back(component("C2", "1n", "c2", "Lib:C_Tall"));
    connect(netlist, "A", "U1", "5");
    connect(netlist, "A", "C1", "1");
    connect(netlist, "B", "U1", "3");
    connect(netlist, "B", "C2", "1");
    qicad::Board board = boardOf("");
    REQUIRE_OK(board.updateFromNetlist(netlist, environmentWith("step_aside")));
    const Point2d c1 = padOn(board, "C1", "1");
    const Point2d c2 = padOn(board, "C2", "1");
    const Point2d pin5 = padOn(board, "U1", "5");
    const Point2d pin3 = padOn(board, "U1", "3");
    // Both out to the left, C2 above C1.
    CHECK(c1.x() < pin5.x());
    CHECK(std::abs(c1.x() - c2.x()) < 1e-6);
    CHECK(c2.y() < c1.y());
    // Touching, 4.05 mm apart (the courtyard with its line), and each
    // (4.05 - 2.54) / 2 = 0.755 mm from its pin's row.
    CHECK(std::abs(c1.y() - c2.y() - 4.05) < 1e-6);
    CHECK(std::abs(c1.y() - pin5.y() - 0.755) < 1e-6);
    CHECK(std::abs(pin3.y() - c2.y() - 0.755) < 1e-6);
}

TEST_CASE("board update: a side's parts are placed from the middle out, anticlockwise first") {
    // C1, C2 and C3 on U1's pins 3, 5 and 7, down its left column; clockwise
    // round the chip, the left side runs upward: C3, C2, C1.  C2, the middle,
    // goes first, right by pin 5; then C3, anticlockwise of it, below it,
    // C2 sliding up until the two are each 0.755 mm from their pins; then
    // C1 above C2, which cannot slide down past C3: 2.265 mm above pin 3.
    // (Taken by reference, C1 would have stood by its pin and C3 2.265 mm
    // below pin 7.)
    qicad::netlist::Netlist netlist;
    netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
    for (const auto& [reference, pin] : {std::pair{"C1", "3"}, std::pair{"C2", "5"}, std::pair{"C3", "7"}}) {
        netlist.components.push_back(component(reference, "1n", std::string("c") + reference, "Lib:C_Tall"));
        connect(netlist, std::string("N") + pin, "U1", pin);
        connect(netlist, std::string("N") + pin, reference, "1");
    }
    qicad::Board board = boardOf("");
    REQUIRE_OK(board.updateFromNetlist(netlist, environmentWith("middle_out")));
    CHECK(std::abs(padOn(board, "U1", "5").y() - padOn(board, "C2", "1").y() - 0.755) < 1e-6);
    CHECK(std::abs(padOn(board, "C3", "1").y() - padOn(board, "U1", "7").y() - 0.755) < 1e-6);
    CHECK(std::abs(padOn(board, "U1", "3").y() - padOn(board, "C1", "1").y() - 2.265) < 1e-6);
}

TEST_CASE("board update: decoupling capacitors are shared among the chip's sides by its supply pins") {
    // VCC is on U1's pins 3, 5 and 7, on its left, and 4, on its right; GND on
    // pin 12.  Four capacitors, one a pin: three on the left, one on the
    // right, each by a pin of its own.  Two: one per two pins, a share of 1.5
    // on the left and 0.5 on the right; the half left over goes to the side
    // with more pins, so both on the left, spread over its pins from the
    // most anticlockwise (the left runs upward): C1 by pin 7, C2 by pin 3.
    const auto laid = [&](int count, const std::string& name) {
        qicad::netlist::Netlist netlist;
        netlist.components.push_back(component("U1", "MCU", "a1", "Lib:Header_2x6"));
        for (const char* pin : {"3", "5", "7", "4"}) {
            connect(netlist, "VCC", "U1", pin);
        }
        connect(netlist, "GND", "U1", "12");
        for (int n = 1; n <= count; ++n) {
            const std::string reference = "C" + std::to_string(n);
            netlist.components.push_back(component(reference, "100n", "c" + std::to_string(n), "Lib:R_0603"));
            connect(netlist, "VCC", reference, "1");
            connect(netlist, "GND", reference, "2");
        }
        qicad::Board board = boardOf("");
        REQUIRE_OK(board.updateFromNetlist(netlist, environmentWith(name)));
        return board;
    };
    // The capacitor whose VCC pad is nearest `pin`.
    const auto nearestTo = [](const qicad::Board& board, int count, const std::string& pin) {
        std::string out;
        double best = 1e9;
        for (int n = 1; n <= count; ++n) {
            const std::string reference = "C" + std::to_string(n);
            if (const double away = gap(padOn(board, reference, "1"), padOn(board, "U1", pin)); away < best) {
                best = away;
                out = reference;
            }
        }
        return std::pair{out, best};
    };
    {
        const qicad::Board board = laid(4, "decoupling_four");
        std::set<std::string> by;
        for (const char* pin : {"3", "5", "7", "4"}) {
            const auto [reference, away] = nearestTo(board, 4, pin);
            CHECK(away < 2.5);
            by.insert(reference);
        }
        CHECK(by.size() == 4);
    }
    {
        const qicad::Board board = laid(2, "decoupling_two");
        const double left = padOn(board, "U1", "3").x();
        CHECK(padOn(board, "C1", "1").x() < left);
        CHECK(padOn(board, "C2", "1").x() < left);
        CHECK(nearestTo(board, 2, "7").first == "C1");
        CHECK(nearestTo(board, 2, "7").second < 2.5);
        CHECK(nearestTo(board, 2, "3").first == "C2");
        CHECK(nearestTo(board, 2, "3").second < 2.5);
    }
}

TEST_CASE("board update: through the schematic, labels and distance choose a part's IC") {
    // U1 at x 20 and U2 at x 120 (twelve-pad headers standing in for ICs).
    // R1 is wired to U1's pin 1, R3 to U2's pin 2.  R2, drawn near U2, joins
    // U1's pin 2 by local labels SIG (2 wires and a local label: 4, and 0.8
    // for 80 mm) and U2's pin 1 by global labels LINK (2 wires and a global
    // label: 12, and 0.2 for 20 mm), so is U1's.
    const std::string ic = property("Value", "D") + property("Footprint", "Lib:Header_2x6");
    const std::string effectsOnly = effects;
    const auto globalLabel = [&](const std::string& text, double x, double y) {
        return "(global_label \"" + text + "\" (shape input) (at " + num(x) + " " + num(y) + " 0) " + effectsOnly + " " + uuid() + ")";
    };
    const std::string items = placed("L:D", "U1", 1, 20, 20, 10, ic) + placed("L:D", "U2", 1, 120, 20, 11, ic) +
                              replaced(resistor("R1", 10, 20, 1, "1k"), "R:R_0603", "Lib:R_0402") + wire(12.54, 20, 17.46, 20) +
                              replaced(resistor("R3", 130, 20, 3, "1k"), "R:R_0603", "Lib:R_0402") + wire(122.54, 20, 127.46, 20) +
                              replaced(resistor("R2", 100, 40, 2, "1k"), "R:R_0603", "Lib:R_0402") + wire(22.54, 20, 30, 20) + label("SIG", 30, 20) +
                              wire(97.46, 40, 92, 40) + label("SIG", 92, 40) + wire(102.54, 40, 108, 40) + globalLabel("LINK", 108, 40) +
                              wire(117.46, 20, 112, 20) + globalLabel("LINK", 112, 20);
    const qicad::Schematic schematic = schematicOf(items);
    qicad::Environment environment = schematicEnvironment(schematic);
    environment.footprintLibraries = libraries("through_schematic");
    qicad::Board board = boardOf("");
    auto report = board.updateFromSchematic(schematic, environment);
    REQUIRE_OK(report);
    REQUIRE(report->added.size() == 5);
    const auto padAt = [&](const std::string& reference, const std::string& number) {
        const auto* footprint = footprintNamed(board, reference);
        REQUIRE(footprint != nullptr);
        for (const auto& child : footprint->footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                return qicad::geo::transformPoint(footprint->transform().matrix(), pad->position().position);
            }
        }
        REQUIRE(false);
        return Point2d(0.0, 0.0);
    };
    const auto apart = [](const Point2d& a, const Point2d& b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); };
    CHECK_EQ(padNet(*footprintNamed(board, "R2"), "1"), std::string("/SIG"));
    CHECK(apart(padAt("R1", "2"), padAt("U1", "1")) < 2.3);
    CHECK(apart(padAt("R3", "1"), padAt("U2", "2")) < 2.3);
    CHECK(apart(padAt("R2", "1"), padAt("U1", "2")) < 2.3);
    // The groups as the ICs are on the schematic: U1's left of U2's.
    CHECK(padAt("U1", "1").x() < padAt("U2", "1").x());
}

TEST_CASE("board update: an IC's place on the schematic leaves out its power unit") {
    // U1's signal unit at x 20, its power unit far off at x 400; U2 at x 120.
    // Averaging every unit would put U1 at 210, right of U2; without its
    // power unit it is at 20, so its group goes left of U2's.
    const std::string ic = property("Value", "Q") + property("Footprint", "Lib:Header_2x6");
    const std::string items = placed("L:Q", "U1", 1, 20, 20, 10, ic) + placed("L:Q", "U1", 2, 400, 20, 12, ic) + placed("L:Q", "U2", 1, 120, 20, 11, ic);
    const qicad::Schematic schematic = schematicOf(items);
    qicad::Environment environment = schematicEnvironment(schematic);
    environment.footprintLibraries = libraries("power_unit");
    qicad::Board board = boardOf("");
    auto report = board.updateFromSchematic(schematic, environment);
    REQUIRE_OK(report);
    REQUIRE(report->added.size() == 2);
    CHECK(footprintNamed(board, "U1")->position().position.x() < footprintNamed(board, "U2")->position().position.x());
}

TEST_CASE("board update: each page's groups are spread by a factor of its own, the pages stacked") {
    // The root page: U1 and U2, 200 mm apart.  A sheet below: U3 and U4,
    // 20 mm apart.  One spread for both would set U1 and U2 some 66 mm
    // apart, as far as U3 and U4 need; the root's own lets them nearly touch.
    const fs::path directory = fs::temp_directory_path() / "qicad_synchronization_per_page_sheets";
    fs::remove_all(directory);
    fs::create_directories(directory);
    constexpr const char* sheetUuid = "b0000000-0000-4000-8000-000000000001";
    const std::string ic = property("Value", "D") + property("Footprint", "Lib:Header_2x6");
    const std::string below = std::string("(path \"/") + rootUuid + "/" + sheetUuid + "\"";
    const std::string atRoot = std::string("(path \"/") + rootUuid + "\"";
    const std::string child = replaced(placed("L:D", "U3", 1, 20, 20, 12, ic), atRoot, below) + replaced(placed("L:D", "U4", 1, 40, 20, 13, ic), atRoot, below);
    {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"b1000000-0000-4000-8000-000000000001\") (paper \"A4\")" +
                                              library() + child + ")");
        REQUIRE(parsed.has_value());
        REQUIRE_OK(parsed->write(directory / "child.kicad_sch"));
    }
    const std::string sheet = std::string("(sheet (at 100 100) (size 20 10) (uuid \"") + sheetUuid + "\")" +
                              " (property \"Sheetname\" \"Child\" (at 100 100 0) " + effects + ")" +
                              " (property \"Sheetfile\" \"child.kicad_sch\" (at 100 110 0) " + effects + ")" +
                              " (instances (project \"root\" (path \"/" + rootUuid + "\" (page \"2\")))))";
    const qicad::Schematic root = schematicOf(placed("L:D", "U1", 1, 20, 20, 10, ic) + placed("L:D", "U2", 1, 220, 20, 11, ic) + sheet);
    qicad::Environment environment = qicad::Environment{}.forSchematic(root, (directory / "root.kicad_sch").string());
    environment.projectPath = directory / "root.kicad_pro";
    environment.footprintLibraries = libraries("per_page");
    qicad::Board board = boardOf("");
    auto report = board.updateFromSchematic(root, environment);
    REQUIRE_OK(report);
    REQUIRE(report->added.size() == 4);
    const auto at = [&](const std::string& reference) { return footprintNamed(board, reference)->position().position; };
    // Each header's courtyard is 6.2 mm wide and 16.35 mm high (its
    // outline's width taken in); each group padded by 0.5 mm, U2 is 7.2 mm
    // right of U1, the two groups touching.
    CHECK(std::abs(at("U2").x() - at("U1").x() - 7.2) < 1e-6);
    CHECK(std::abs(at("U2").y() - at("U1").y()) < 1e-6);
    // U3 and U4 likewise side by side, the page's layout just below the
    // root's, left edges level.
    CHECK(std::abs(at("U4").x() - at("U3").x() - 7.2) < 1e-6);
    CHECK(std::abs(at("U3").y() - at("U1").y() - 17.35) < 1e-6);
    CHECK(std::abs(at("U3").x() - at("U1").x()) < 1e-6);
    fs::remove_all(directory);
}

TEST_CASE("schematic update: each unit of a package renumbered has the suffix of its own sheet") {
    const fs::path directory = fs::temp_directory_path() / "qicad_synchronization_suffixes";
    const auto renumbered = [&](const std::string& rootSuffixed, const std::string& to) {
        fs::remove_all(directory);
        fs::create_directories(directory);
        constexpr const char* first = "b0000000-0000-4000-8000-000000000001";
        constexpr const char* second = "b0000000-0000-4000-8000-000000000002";
        const std::string atRoot = std::string("(path \"/") + rootUuid + "\"";
        const auto sheet = [&](const char* id, const std::string& file, const std::string& suffix, double x, const std::string& page) {
            return std::string("(sheet (at ") + num(x) + " 100) (size 20 10) (uuid \"" + id + "\")" + " (property \"Sheetname\" \"" + file +
                   "\" (at 100 100 0) " + effects + ") (property \"Sheetfile\" \"" + file + ".kicad_sch\" (at 100 110 0) " + effects +
                   ") (property \"Reference Suffix\" \"" + suffix + "\" (at 100 110 0) " + effects + ") (instances (project \"root\" (path \"/" + rootUuid +
                   "\" (page \"" + page + "\")))))";
        };
        const auto child = [&](const char* id, const std::string& file, const std::string& reference, int unit) {
            const std::string fields = property("Value", "D") + property("Footprint", "Lib:R_0402");
            const std::string at = std::string("(path \"/") + rootUuid + "/" + id + "\"";
            auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"b1000000-0000-4000-8000-00000000000" +
                                                  std::to_string(unit) + "\") (paper \"A4\")" + library() +
                                                  replaced(placed("L:D", reference, unit, 20, 20, 10 + unit, fields), atRoot, at) + ")");
            REQUIRE_OK(parsed);
            REQUIRE_OK(parsed->write(directory / (file + ".kicad_sch")));
        };
        child(first, "one", "U7_B", 1);
        child(second, "two", "U7" + rootSuffixed, 2);
        qicad::Schematic root = schematicOf(sheet(first, "one", "_B", 100, "2") + sheet(second, "two", rootSuffixed, 150, "3"));
        qicad::Environment environment = qicad::Environment{}.forSchematic(root, (directory / "root.kicad_sch").string());
        environment.projectPath = directory / "root.kicad_pro";
        const qicad::Board board = boardOf(footprint("Lib:R_0402", to, "D", 10, std::string("/") + first + "/" + symbolUuid(11), 10, 10, "", ""));
        qicad::schematic::BoardUpdateOptions options;
        options.netNames = false;
        const auto report = root.updateFromBoard(board, environment, options);
        REQUIRE_OK(report);
        std::vector<std::string> out(2);
        for (const auto& changed : report->sheets) {
            const bool isFirst = changed.path.filename() == "one.kicad_sch";
            out[isFirst ? 0 : 1] = instanceReference(symbolOf(*changed.schematic, isFirst ? 11 : 12));
        }
        fs::remove_all(directory);
        return out;
    };
    // The package is U7_A, or where one sheet has no suffix U7.
    CHECK((renumbered("_A", "U9_A") == std::vector<std::string>{"U9_B", "U9_A"}));
    CHECK((renumbered("", "U9") == std::vector<std::string>{"U9_B", "U9"}));
}

TEST_CASE("board update: added footprints are apart by all they draw") {
    qicad::netlist::Netlist netlist;
    for (int n = 1; n <= 9; ++n) {
        auto made = component("J" + std::to_string(n), "Conn", "j" + std::to_string(n), n % 3 == 0 ? "Lib:R_0402" : "Lib:Header_2x6");
        // Footprint filters, as most library symbols have: metadata, not drawn.
        made.libraryProperties = {{"ki_fp_filters", "Header* R_*"}};
        netlist.components.push_back(std::move(made));
    }
    qicad::Board board = boardOf("");
    auto report = board.updateFromNetlist(netlist, environmentWith("apart"));
    REQUIRE_OK(report);
    CHECK(report->warnings.empty());
    std::vector<qicad::geo::Box2d> boxes;
    for (const auto& item : board.items()) {
        if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
            boxes.push_back(drawnBox(board, *footprint));
            // The headers' boxes take in their courtyards, 16.3 mm high.
            if (footprint->footprint.libraryId == "Lib:Header_2x6") {
                CHECK(boxes.back().size().y() > 16.0);
            }
        }
    }
    REQUIRE(boxes.size() == 9);
    for (std::size_t a = 0; a < boxes.size(); ++a) {
        for (std::size_t b = a + 1; b < boxes.size(); ++b) {
            const double x = std::max(boxes[a].min().x() - boxes[b].max().x(), boxes[b].min().x() - boxes[a].max().x());
            const double y = std::max(boxes[a].min().y() - boxes[b].max().y(), boxes[b].min().y() - boxes[a].max().y());
            CHECK(std::max(x, y) >= 1.0 - 1e-5);
        }
    }
}

TEST_CASE("board update: from a schematic, end to end") {
    const qicad::Schematic schematic = schematicOf(replaced(basic(), "R:R_0603", "Lib:R_0402"));
    qicad::Environment environment = schematicEnvironment(schematic);
    environment.footprintLibraries = libraries("end_to_end");
    qicad::Board board = boardOf("");
    auto report = board.updateFromSchematic(schematic, environment);
    REQUIRE_OK(report);
    CHECK_EQ(report->added.size(), std::size_t(2));
    const auto* r1 = footprintNamed(board, "R1");
    REQUIRE(r1 != nullptr);
    CHECK_EQ(*r1->path, path(1));
    CHECK_EQ(padNet(*r1, "1"), std::string("GND"));
    CHECK_EQ(padNet(*r1, "2"), std::string("/MID"));
    CHECK_EQ(fieldOf(*r1, "Value")->attributes.text.text, std::string("1k"));
    // An empty board: with no IC, R1 (first by reference) is laid out first,
    // and R2 with its /MID pad as near R1's as the pads leave room for; the
    // whole, by all they draw, in the middle of its (A4) page.
    const auto* r2 = footprintNamed(board, "R2");
    REQUIRE(r2 != nullptr);
    const auto padOf = [](const FootprintInstanceItem& footprint, const std::string& net) {
        for (const auto& child : footprint.footprint.items) {
            if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->net && pad->net->name == net) {
                return qicad::geo::transformPoint(footprint.transform().matrix(), pad->position().position);
            }
        }
        return Point2d(1e9, 1e9);
    };
    const Point2d mid1 = padOf(*r1, "/MID");
    const Point2d mid2 = padOf(*r2, "/MID");
    CHECK(std::hypot(mid1.x() - mid2.x(), mid1.y() - mid2.y()) < 1.5);
    const auto first = drawnBox(board, *r1);
    const auto second = drawnBox(board, *r2);
    CHECK(std::abs((std::min(first.min().x(), second.min().x()) + std::max(first.max().x(), second.max().x())) / 2.0 - 148.5) < 1e-5);
    CHECK(std::abs((std::min(first.min().y(), second.min().y()) + std::max(first.max().y(), second.max().y())) / 2.0 - 105.0) < 1e-5);
}

TEST_CASE("board update: a pad that is no component's takes the net of its number, like any other") {
    std::string text = footprint("Lib:R_0402", "R1", "10k", 10, "/u1", 10, 10, "OLD", "KEPT");
    const auto second = text.find("(pad \"2\" smd");
    REQUIRE(second != std::string::npos);
    text.replace(second, std::string("(pad \"2\" smd").size(), "(pad \"2\" non_component");
    auto board = qicad::Board::parse(
        "(kicad_pcb (version 20261217) (generator \"test\")"
        " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (35 \"F.Fab\" user) (25 \"Edge.Cuts\" user))" +
        text + ")");
    REQUIRE_OK(board);
    const qicad::Environment environment = environmentWith("noncomponent");
    REQUIRE_OK(board->updateFromNetlist(twoResistors(), environment));
    const auto* updated = footprintNamed(*board, "R1");
    REQUIRE(updated != nullptr);
    CHECK(padNet(*updated, "1") != "OLD");
    CHECK(padNet(*updated, "2") != "KEPT");

    // One whose number no pin has loses its net.
    text.replace(text.find("(pad \"2\" non_component"), std::string("(pad \"2\"").size(), "(pad \"9\"");
    auto free = qicad::Board::parse(
        "(kicad_pcb (version 20261217) (generator \"test\")"
        " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (35 \"F.Fab\" user) (25 \"Edge.Cuts\" user))" +
        text + ")");
    REQUIRE_OK(free);
    REQUIRE_OK(free->updateFromNetlist(twoResistors(), environment));
    CHECK_EQ(padNet(*footprintNamed(*free, "R1"), "9"), std::string());
}
