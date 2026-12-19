/// @file
/// Assembly files: bills of materials and placements, by the vendors' profiles.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Assembly.hpp"
#include "QiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;
using qicad::board::AssemblyProfile;

namespace {

    const std::string layers =
        " (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user) (35 \"F.Fab\" user) (36 \"B.Fab\" user))\n";

    std::string footprint(const std::string& reference, const std::string& value, const std::string& library, const std::string& at,
                          const std::string& attributes, const std::string& layer = "F.Cu", const std::string& extra = "") {
        return "  (footprint \"" + library + "\" (layer \"" + layer + "\") (at " + at + ")\n"
               "    (property \"Reference\" \"" + reference + "\" (at 0 -2) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
               "    (property \"Value\" \"" + value + "\" (at 0 2) (layer \"F.Fab\") (effects (font (size 1 1))))\n" +
               extra + "    (attr " + attributes + "))\n";
    }

    /// Footprints on both sides: surface-mount, through-hole, not fitted and
    /// kept out of placement files, with the drill origin at (10, 40) and
    /// the outline's lower left at (0, 50).
    qicad::Board assemblyBoard() {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            + layers +
            "  (setup (aux_axis_origin 10 40) (grid_origin 5 5))\n"
            "  (gr_rect (start 0 0) (end 60 50) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n" +
            footprint("R10", "10k", "L:R_0603", "25 10", "smd dnp") +
            footprint("R2", "10k", "L:R_0603", "22 10", "smd") +
            footprint("R1", "10k", "L:R_0603", "20 10 90", "smd",  "F.Cu",
                      "    (property \"MPN\" \"RC0603FR-0710KL\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n") +
            footprint("R3", "10k", "L:R_0603", "24 10", "smd") +
            footprint("C2", "100n, 50V", "L:C_0402", "30 15 30", "smd", "B.Cu",
                      "    (property \"JLCPCB Rotation Offset\" \"15\" (at 0 0) (layer \"B.Fab\") (hide yes) (effects (font (size 1 1))))\n") +
            footprint("J1", "CONN", "L:Header", "40 20", "through_hole") +
            footprint("U3", "MCU", "L:QFN", "45 30 -90", "smd exclude_from_pos_files") +
            footprint("H1", "Hole", "L:Hole", "5 5", "") + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    AssemblyProfile profile(const std::string& text) {
        auto parsed = AssemblyProfile::parse(text);
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the profile does not parse: " + parsed.error().message);
            return {};
        }
        return std::move(*parsed);
    }

    const std::string placementProfile = R"({
        "formatVersion": 1, "vendor": "Test",
        "placement": {
            "file": { "name": "${BASENAME}-pos.csv" },
            "units": { "unit": "mm", "decimals": 3 },
            "rotation": { "offsetFields": ["Missing", "JLCPCB Rotation Offset"] },
            "columns": [
                { "header": "Ref", "field": "designator" },
                { "header": "X", "field": "x" },
                { "header": "Y", "field": "y" },
                { "header": "Side", "field": "side" },
                { "header": "Rot", "field": "rotation" },
                { "header": "Value", "text": "${VALUE}" }
            ]
        }
    })";

    const std::string bomProfile = R"({
        "formatVersion": 1, "vendor": "Test",
        "bom": {
            "file": { "name": "${BASENAME}-bom.csv", "delimiter": ";" },
            "include": { "smd": true, "tht": true, "dnp": true },
            "designators": { "separator": " ", "maxPerRow": 2 },
            "columns": [
                { "header": "Line", "field": "lineNumber" },
                { "header": "Refs", "field": "designators" },
                { "header": "Qty", "field": "quantity" },
                { "header": "Value", "text": "${VALUE}" },
                { "header": "MPN", "text": ["${MPN}", "${Mpn}"], "default": "-" },
                { "header": "Type", "field": "mountType", "map": { "smd": "SMD", "tht": "THT", "dnp": "DNS" } },
                { "header": "Fixed", "literal": "x" }
            ]
        }
    })";

    std::string slurp(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

}  // namespace

TEST_CASE("assembly: placement rows, from the drill origin, y up, in natural order") {
    const qicad::Board board = assemblyBoard();
    const qicad::Environment environment;
    auto text = board.placementData(environment, profile(placementProfile));
    REQUIRE_OK(text);
    // The bottom's C2 turns by its correction clockwise (seen from the front);
    // J1 (through-hole), R10 (not fitted), U3 (kept out) and H1 (neither
    // kind) are left out.
    CHECK_EQ(*text, std::string("Ref,X,Y,Side,Rot,Value\r\n"
                                "C2,20.000,25.000,Bottom,15,\"100n, 50V\"\r\n"
                                "R1,10.000,30.000,Top,90,10k\r\n"
                                "R2,12.000,30.000,Top,0,10k\r\n"
                                "R3,14.000,30.000,Top,0,10k\r\n"));
}

TEST_CASE("assembly: placement units, origins, rotation range and negated bottoms") {
    const qicad::Board board = assemblyBoard();
    const qicad::Environment environment;
    auto text = board.placementData(environment, profile(R"({
        "formatVersion": 1, "vendor": "Test",
        "placement": {
            "file": { "name": "p.csv", "header": false },
            "units": { "unit": "mil", "decimals": 1, "suffix": true },
            "origin": "boardLowerLeft",
            "include": { "smd": true, "tht": true, "dnp": true },
            "side": { "top": "T", "bottom": "B" },
            "rotation": { "min": -180, "bottom": "negated" },
            "columns": [
                { "header": "Ref", "field": "designator" },
                { "header": "X", "field": "x" },
                { "header": "Y", "field": "y" },
                { "header": "Side", "field": "side" },
                { "header": "Rot", "field": "rotation" },
                { "header": "Type", "field": "mountType" }
            ]
        }
    })"));
    REQUIRE_OK(text);
    // C2 at 30° on the bottom, no correction read, negated: -30.  U3 at -90°
    // stays out (exclude_from_pos_files wins over include).
    CHECK_EQ(*text, std::string("C2,1181.1mil,1378.0mil,B,-30,smd\r\n"
                                "J1,1574.8mil,1181.1mil,T,0,tht\r\n"
                                "R1,787.4mil,1574.8mil,T,90,smd\r\n"
                                "R2,866.1mil,1574.8mil,T,0,smd\r\n"
                                "R3,944.9mil,1574.8mil,T,0,smd\r\n"
                                "R10,984.3mil,1574.8mil,T,0,dnp\r\n"));
}

TEST_CASE("assembly: a half turn is written at the bottom of the range") {
    const qicad::Board board = [] {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)" + layers +
                                          footprint("D1", "LED", "L:LED", "0 0 180", "smd") + ")");
        return parsed ? std::move(*parsed) : qicad::Board{};
    }();
    const auto rotation = [&](const std::string& min) {
        auto text = board.placementData({}, profile(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p", "header": false},
            "rotation": {"min": )" + min + R"(}, "columns": [{"header": "R", "field": "rotation"}]}})"));
        return text ? *text : text.error().message;
    };
    CHECK_EQ(rotation("0"), std::string("180\r\n"));
    CHECK_EQ(rotation("-180"), std::string("-180\r\n"));
}

TEST_CASE("assembly: a rotation correction that is not a number is refused") {
    const qicad::Board board = [] {
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)" + layers +
                                          footprint("D1", "LED", "L:LED", "0 0", "smd", "F.Cu",
                                                    "    (property \"Offset\" \"ninety\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n") +
                                          ")");
        return parsed ? std::move(*parsed) : qicad::Board{};
    }();
    auto text = board.placementData({}, profile(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p"},
        "rotation": {"offsetFields": ["Offset"]}, "columns": [{"header": "R", "field": "rotation"}]}})"));
    REQUIRE(!text);
    CHECK_EQ(text.error().code, qicad::ErrorCode::InvalidValue);
}

TEST_CASE("assembly: BoM rows group alike parts, split long rows and mark parts not fitted") {
    const qicad::Board board = assemblyBoard();
    auto text = board.bomData({}, profile(bomProfile));
    REQUIRE_OK(text);
    // R1 differs from R2 and R3 by its MPN; R10 by being not fitted; H1 is of
    // neither kind; U3 is only kept out of placement files.
    CHECK_EQ(*text, std::string("Line;Refs;Qty;Value;MPN;Type;Fixed\r\n"
                                "1;C2;1;100n, 50V;-;SMD;x\r\n"
                                "2;J1;1;CONN;-;THT;x\r\n"
                                "3;R1;1;10k;RC0603FR-0710KL;SMD;x\r\n"
                                "4;R2 R3;2;10k;-;SMD;x\r\n"
                                "5;R10;1;10k;-;DNS;x\r\n"
                                "6;U3;1;MCU;-;SMD;x\r\n"));
}

TEST_CASE("assembly: BoM rows split at maxPerRow, one after another") {
    std::string board = "(kicad_pcb (version 20260206)" + layers;
    for (const char* reference : {"C1", "C11", "C2", "C3", "C4"}) {
        board += footprint(reference, "1u", "L:C", "0 0", "smd");
    }
    auto parsed = qicad::Board::parse(board + ")");
    REQUIRE_OK(parsed);
    auto text = parsed->bomData({}, profile(R"({"formatVersion": 1, "vendor": "T", "bom": {"file": {"name": "b", "header": false},
        "designators": {"maxPerRow": 2}, "columns": [{"header": "D", "field": "designators"}, {"header": "Q", "field": "quantity"}]}})"));
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("\"C1,C2\",2\r\n\"C3,C4\",2\r\nC11,1\r\n"));
}

TEST_CASE("assembly: exports write the files the profile names") {
    const qicad::Board board = assemblyBoard();
    const fs::path directory = fs::temp_directory_path() / "qicad-assembly-test";
    fs::remove_all(directory);
    auto split = profile(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": {"top": "${BASENAME}-top.csv", "bottom": "${BASENAME}-bottom.csv"}},
        "columns": [{"header": "Ref", "field": "designator"}]}})");
    auto placed = board.exportPlacement(directory, {}, split, "board");
    REQUIRE_OK(placed);
    REQUIRE(placed->size() == 2);
    CHECK_EQ(slurp(directory / "board-top.csv"), std::string("Ref\r\nR1\r\nR2\r\nR3\r\n"));
    CHECK_EQ(slurp(directory / "board-bottom.csv"), std::string("Ref\r\nC2\r\n"));
    auto bom = board.exportBom(directory, {}, profile(bomProfile), "board");
    REQUIRE_OK(bom);
    CHECK_EQ(*bom, directory / "board-bom.csv");
    CHECK(slurp(*bom).starts_with("Line;Refs;"));
    CHECK(!board.exportBom(directory, {}, split, "board"));
    CHECK(!board.exportPlacement(directory, {}, split, ""));
    fs::remove_all(directory);
}

TEST_CASE("assembly: profiles that are not valid are refused") {
    const auto code = [](const std::string& text) {
        auto parsed = AssemblyProfile::parse(text);
        return parsed ? std::string("parsed") : std::string(qicad::to_string(parsed.error().code));
    };
    const std::string column = R"("columns": [{"header": "R", "field": "designator"}])";
    CHECK_EQ(code("{"), std::string("InvalidJson"));
    CHECK_EQ(code(R"({"vendor": "T"})"), std::string("MissingRequiredField"));
    CHECK_EQ(code(R"({"formatVersion": 2, "vendor": "T"})"), std::string("UnsupportedVersion"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "colour": 1})"), std::string("InvalidValue"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "_comment": "ignored"})"), std::string("parsed"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p"}, "origin": "middle", )" + column + "}}"),
             std::string("InvalidValue"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p"}, "columns": [{"header": "R", "field": "designators"}]}})"),
             std::string("InvalidValue"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p"}, "columns": [{"header": "R", "text": "x", "literal": "y"}]}})"),
             std::string("InvalidValue"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "bom": {"file": {"name": {"top": "a", "bottom": "b"}}, )" + column + "}}"),
             std::string("TypeMismatch"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "bom": {"file": {"name": "b"}, "designators": {"maxPerRow": 0}, "columns": [{"header": "D", "field": "designators"}]}})"),
             std::string("OutOfRange"));
    CHECK_EQ(code(R"({"formatVersion": 1, "vendor": "T", "placement": {"file": {"name": "p", "delimiter": ",,"}, )" + column + "}}"),
             std::string("InvalidValue"));
}

TEST_CASE("assembly: every shipped profile reads, and the board exports with it") {
    const qicad::Board board = assemblyBoard();
    std::size_t count = 0;
    for (const auto& entry : fs::directory_iterator(QICAD_ASSEMBLY_PROFILES_SOURCE_DIR)) {
        auto read = AssemblyProfile::read(entry.path());
        REQUIRE_OK(read);
        CHECK(read->placement.has_value());
        if (read->placement) {
            REQUIRE_OK(board.placementData({}, *read));
        }
        if (read->bom) {
            REQUIRE_OK(board.bomData({}, *read));
        }
        ++count;
    }
    CHECK_EQ(count, std::size_t(7));
}

TEST_CASE("assembly: JLCPCB's profile writes its sample's headers") {
    const qicad::Board board = assemblyBoard();
    auto jlc = AssemblyProfile::read(fs::path(QICAD_ASSEMBLY_PROFILES_SOURCE_DIR) / "jlcpcb.json");
    REQUIRE_OK(jlc);
    auto cpl = board.placementData({}, *jlc);
    REQUIRE_OK(cpl);
    CHECK(cpl->starts_with("Designator,Mid X,Mid Y,Layer,Rotation\r\nC2,20.0000,25.0000,Bottom,15\r\n"));
    auto bom = board.bomData({}, *jlc);
    REQUIRE_OK(bom);
    CHECK(bom->starts_with("Comment,Designator,Footprint,JLCPCB Part #\r\n\"100n, 50V\",C2,C_0402,\r\nCONN,J1,Header,\r\n"));
}
