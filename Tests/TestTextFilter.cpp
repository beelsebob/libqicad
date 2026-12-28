/// @file
/// Finding items by the text in them: Schematic::filterItems() and
/// Board::filterItems().
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/ItemQuery.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/TextFilter.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;

namespace {

    std::string uuid(int n) {
        return std::format("c0000000-0000-4000-8000-{:012}", n);
    }

    /// Passes text holding `part`.
    qicad::TextFilter holding(const std::string& part) {
        return [part](const qicad::ItemText& text) {
            return text.text.find(part) != std::string::npos;
        };
    }

    std::string schematicText(const std::string& body, int id = 1) {
        return "(kicad_sch (version 20250114) (generator test) (uuid \"" + uuid(id) + "\") (paper \"A4\")\n" + body + "\n)";
    }

    const std::string part =
        "(lib_symbols (symbol \"Chips:CPU\" (property \"Reference\" \"U\" (at 0 0 0)) (property \"Value\" \"CPU\" (at 0 0 0))\n"
        "  (symbol \"CPU_1_1\" (pin input line (at 0 0 0) (length 2) (name \"RESET\") (number \"7\")))\n"
        "  (symbol \"CPU_2_1\" (pin input line (at 0 0 0) (length 2) (name \"CLOCK\") (number \"8\")))))\n";

    /// Unit 1 of that part, with `reference` on each of `paths`.
    std::string symbol(const std::vector<std::pair<std::string, std::string>>& paths, int id) {
        std::string uses;
        for (const auto& [path, reference] : paths) {
            uses += std::format("(path \"{}\" (reference \"{}\") (unit 1))", path, reference);
        }
        return std::format(
            "(symbol (lib_id \"Chips:CPU\") (at 50 50 0) (unit 1) (uuid \"{}\") (property \"Reference\" \"U?\" (at 0 0 0)) "
            "(property \"Value\" \"6502\" (at 0 0 0)) (property \"Note\" \"runs at ${{SPEED}}\" (at 0 0 0)) (property \"SPEED\" \"2 MHz\" (at 0 0 0)) "
            "(instances (project \"p\" {})))\n",
            uuid(id), uses);
    }

    std::string sheet(const std::string& name, int id, const std::string& pin) {
        return std::format(
            "(sheet (at 10 10) (size 10 10) (uuid \"{}\") (property \"Sheetname\" \"{}\" (at 10 9 0)) "
            "(property \"Sheetfile\" \"child.kicad_sch\" (at 10 21 0)) (pin \"{}\" input (at 10 12 180) (uuid \"{}\")))\n",
            uuid(id), name, pin, uuid(id + 100));
    }

    std::vector<std::string> found(const std::vector<qicad::board::TextMatch>& matches) {
        std::vector<std::string> out;
        for (const auto& match : matches) {
            out.push_back(std::format("{}{} {}={}", match.item, match.child ? std::format(".{}", *match.child) : "", match.text.name, match.text.text));
        }
        return out;
    }

    std::vector<std::string> found(const std::vector<qicad::schematic::TextMatch>& matches) {
        std::vector<std::string> out;
        for (const auto& match : matches) {
            out.push_back(std::format("{} {}{} {}={}",
                                      match.sheet.path.find(uuid(21)) != std::string::npos   ? "21"
                                      : match.sheet.path.find(uuid(22)) != std::string::npos ? "22"
                                                                                             : "root",
                                      match.item, match.child ? std::format(".{}", *match.child) : "", match.text.name, match.text.text));
        }
        return out;
    }

    using Lines = std::vector<std::string>;

}  // namespace

TEST_CASE("Schematic::filterItems finds text on every use of every sheet") {
    const fs::path directory = fs::temp_directory_path() / "qicad-text-filter";
    fs::create_directories(directory);
    const std::string root = "/" + uuid(1);
    std::ofstream(directory / "child.kicad_sch") << schematicText(
        part + symbol({{root + "/" + uuid(21), "U1"}, {root + "/" + uuid(22), "U2"}}, 31) +
            "(table (column_count 1) (column_widths 10) (row_heights 5) (uuid \"" + uuid(32) +
            "\") (cells (table_cell \"in a cell\" (at 0 0 0) (size 10 5) (span 1 1) (fill (type none)) (effects (font (size 1 1))))))\n",
        2);
    auto document = qicad::Schematic::parse(
        schematicText(sheet("Left", 21, "DATA") + sheet("Right", 22, "DATA") + "(global_label \"/BUS\" (shape input) (at 1 1 0) (uuid \"" + uuid(41) +
                      "\") (property \"Intersheetrefs\" \"${INTERSHEET_REFS}\" (at 0 0 0)) (property \"Netclass\" \"Fast\" (at 0 0 0)))\n" +
                      "(text \"${TITLE} note\" (at 2 2 0) (uuid \"" + uuid(42) + "\"))\n"));
    REQUIRE_OK(document);
    REQUIRE_OK(qicad::Schematic::read((directory / "child.kicad_sch").string()));
    qicad::Environment environment;
    environment.projectPath = directory / "root.kicad_pro";
    environment = environment.forSchematic(*document, (directory / "root.kicad_sch").string());
    const auto find = [&](const std::string& text) {
        return found(document->filterItems(environment, holding(text)));
    };
    // Each use has its own reference, and only the first text of an item is given.
    CHECK(find("U2") == Lines{"22 0 Reference=U2"});
    CHECK(find("6502") == (Lines{"21 0 Value=6502", "22 0 Value=6502"}));
    CHECK(find("Chips") == (Lines{"21 0 =Chips:CPU", "22 0 =Chips:CPU"}));
    // As shown, not as stored.
    CHECK(find("at 2 MHz") == (Lines{"21 0 Note=runs at 2 MHz", "22 0 Note=runs at 2 MHz"}));
    // The pins of the unit placed alone.
    CHECK(find("RESET") == (Lines{"21 0 7=RESET", "22 0 7=RESET"}));
    CHECK(find("CLOCK").empty());
    CHECK(find("a cell") == (Lines{"21 1 =in a cell", "22 1 =in a cell"}));
    CHECK(find("Left") == Lines{"root 0 Sheetname=Left"});
    CHECK(find("DATA") == (Lines{"root 0.0 =DATA", "root 1.0 =DATA"}));
    CHECK(find("BUS") == Lines{"root 2 =/BUS"});
    CHECK(find("Fast") == Lines{"root 2 Netclass=Fast"});
    CHECK(find("note").size() == 1);
    CHECK(find("INTERSHEET").empty());
    CHECK(find("nowhere").empty());

    // By expressions, alone and with text.
    using qicad::ItemQuery;
    const auto passing = [](const std::string& text) {
        return ItemQuery::passing(*qicad::schematic::parseItemPredicate(text));
    };
    const auto ask = [&](const ItemQuery& query, bool fields = false) {
        return found(*document->filterItems(environment, query, fields));
    };
    CHECK(ask(passing("$(Reference) ~~ 'U.*'")) == (Lines{"21 0 Reference=U1", "22 0 Reference=U2"}));
    CHECK(ask(ItemQuery::all({passing("@type == 'SymbolInstance'"), ItemQuery::holding(holding("U2"))})) == Lines{"22 0 Reference=U2"});
    CHECK(ask(ItemQuery::any({ItemQuery::holding(holding("a cell")), passing("@type == 'Sheet' && $(Sheetname) == 'Left'")})) ==
          (Lines{"root 0 Sheetname=Left", "21 1 =in a cell", "22 1 =in a cell"}));
    CHECK(ask(ItemQuery::all({passing("@type == 'SymbolInstance'"), ItemQuery::none({ItemQuery::holding(holding("U2"))})})) == Lines{"21 0 Reference=U1"});
    CHECK(ask(ItemQuery::any({})).empty());
    // One expression that cannot be worked out for some is false for those.
    CHECK(ask(passing("number($(Value)) > 6000")).size() == 2);
    // A sheet's pins go with their sheet, by their own names.
    CHECK(ask(ItemQuery::all({passing("$(Sheetname) == 'Left'"), ItemQuery::holding(holding("DATA"))})) == Lines{"root 0.0 =DATA"});
    // Fields as items, only when asked for.
    CHECK(ask(passing("@type == 'SymbolField' && @name == 'Note'")).empty());
    CHECK(ask(passing("@type == 'SymbolField' && @name == 'Note'"), true) == (Lines{"21 0 Note=runs at 2 MHz", "22 0 Note=runs at 2 MHz"}));
    CHECK(!document->filterItems(environment, ItemQuery::passing(qicad::modification::AttributeValueExpression{"nothing"})).has_value());
    // What there is to look for.
    const auto values = document->itemValues(environment, qicad::modification::FieldValueExpression{"Value"});
    REQUIRE_OK(values);
    CHECK(*values == (std::vector<qicad::ItemValue>{{"6502", 2}}));
    const auto types = document->itemValues(environment, qicad::modification::AttributeValueExpression{"type"});
    REQUIRE_OK(types);
    CHECK(std::ranges::find(*types, qicad::ItemValue{"Sheet", 2}) != types->end());
    const auto names = document->itemFieldNames(environment);
    CHECK(std::ranges::find(names, qicad::ItemValue{"Note", 2}) != names.end());
    fs::remove_all(directory);
}

TEST_CASE("Board::filterItems finds text in footprints, pads, tables and names") {
    auto board = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (generator \"test\") (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
        "(footprint \"Packages:DIP-40\" (layer \"F.Cu\") (at 10 10) (uuid \"" +
        uuid(51) +
        "\")\n"
        "  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\")) (property \"Value\" \"6502\" (at 0 0) (layer \"F.SilkS\"))\n"
        "  (property \"Maker\" \"MOS\" (at 0 0) (layer \"F.SilkS\")) (fp_text user \"mark ${REFERENCE}\" (at 0 0) (layer \"F.SilkS\"))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (pinfunction \"RESET\")) (pad \"2\" smd rect (at 2 0) (size 1 1) (layers \"F.Cu\") "
        "(pinfunction \"CLOCK\")))\n"
        "(gr_text \"rev B\" (at 1 1) (layer \"F.SilkS\") (uuid \"" +
        uuid(52) +
        "\"))\n"
        "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" +
        uuid(53) +
        "\") (name \"pour\") (polygon (pts (xy 0 0) (xy 5 0) (xy 5 5))))\n"
        "(group \"cluster\" (uuid \"" +
        uuid(54) + "\") (members \"" + uuid(52) + "\"))\n)");
    REQUIRE_OK(board);
    const qicad::Environment environment = qicad::Environment{}.forBoard(*board, "test.kicad_pcb");
    const auto find = [&](const std::string& text) {
        return found(board->filterItems(environment, holding(text)));
    };
    CHECK(find("U7") == Lines{"0 Reference=U7"});
    CHECK(find("6502") == Lines{"0 Value=6502"});
    CHECK(find("MOS") == Lines{"0 Maker=MOS"});
    CHECK(find("DIP") == Lines{"0 =Packages:DIP-40"});
    CHECK(find("mark U7") == Lines{"0 =mark U7"});
    CHECK(find("RESET") == Lines{"0.4 1=RESET"});
    CHECK(find("rev") == Lines{"1 =rev B"});
    CHECK(find("pour") == Lines{"2 =pour"});
    CHECK(find("cluster") == Lines{"3 =cluster"});

    // By expressions, alone and with text.
    using qicad::ItemQuery;
    const auto passing = [](const std::string& text) {
        return ItemQuery::passing(*qicad::board::parseItemPredicate(text));
    };
    const auto ask = [&](const ItemQuery& query, bool fields = false) {
        return found(*board->filterItems(environment, query, fields));
    };
    CHECK(ask(passing("@net == 'GND'")) == Lines{"2 =pour"});
    CHECK(ask(passing("$(Maker) ~~ 'M.*'")) == Lines{"0 Reference=U7"});
    CHECK(ask(ItemQuery::all({passing("$(Maker) == 'MOS'"), ItemQuery::holding(holding("RESET"))})) == Lines{"0.4 1=RESET"});
    CHECK(ask(ItemQuery::all({ItemQuery::holding(holding("U7")), ItemQuery::holding(holding("RESET"))})) == Lines{"0.4 1=RESET"});
    CHECK(ask(ItemQuery::none({ItemQuery::holding(holding("U7")), passing("@type == 'Zone'")})) == (Lines{"1 =rev B", "3 =cluster"}));
    CHECK(ask(passing("@type == 'FootprintField' && @name == 'Maker'"), true) == Lines{"0 Maker=MOS"});
    const auto nets = board->itemValues(environment, qicad::modification::AttributeValueExpression{"net"});
    REQUIRE_OK(nets);
    CHECK(*nets == (std::vector<qicad::ItemValue>{{"GND", 1}}));
    CHECK(board->itemFieldNames() == (std::vector<qicad::ItemValue>{{"Maker", 1}, {"Reference", 1}, {"Value", 1}}));
}
