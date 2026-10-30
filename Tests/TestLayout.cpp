// Version-control-friendly writing: an ordinary save over an existing file
// keeps its layout and changes only what changed.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/DatabaseLibrary.hpp"
#include "KiCad/DesignBlock.hpp"
#include "KiCad/DesignBlockLibrary/Members.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Jobset.hpp"
#include "KiCad/Jobset/Job.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Nets.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/Worksheet.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    const fs::path data = fs::path(KICAD_RW_TEST_DATA_DIR);

    /// A fresh, empty directory removed when the test ends.
    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("kicad_rw_layout_test_" + std::to_string(counter()++));
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] fs::path file(const std::string& name) const { return _path / name; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _path;
    };

    std::string readFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    void writeFile(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::vector<std::string> lines(const std::string& text) {
        std::vector<std::string> out;
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t end = text.find('\n', start);
            out.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
        return out;
    }

    /// Lines removed plus lines added, as a line diff reports them.
    std::size_t changedLines(const std::string& before, const std::string& after) {
        const auto a = lines(before);
        const auto b = lines(after);
        std::vector<std::vector<std::size_t>> lcs(a.size() + 1, std::vector<std::size_t>(b.size() + 1, 0));
        for (std::size_t i = a.size(); i-- > 0;) {
            for (std::size_t j = b.size(); j-- > 0;) {
                lcs[i][j] = a[i] == b[j] ? lcs[i + 1][j + 1] + 1 : std::max(lcs[i + 1][j], lcs[i][j + 1]);
            }
        }
        return a.size() + b.size() - 2 * lcs[0][0];
    }

    std::string toCrlf(const std::string& text) {
        std::string out;
        for (const char c : text) {
            if (c == '\n') {
                out += '\r';
            }
            out += c;
        }
        return out;
    }

    /// A copy of a fixture, saved once so that only the writer's own canonical
    /// choices (if any) have been applied to it.
    fs::path savedBoard(const TempDirectory& directory, const std::string& text) {
        const fs::path path = directory.file("board.kicad_pcb");
        writeFile(path, text);
        auto board = kicad::Board::read(path);
        if (board) {
            (void)board->write(path);
        }
        return path;
    }

    /// The project fixture as the writer leaves it: its empty lists (`boards`,
    /// `libraries.pinned_footprint_libs`) are not written.
    std::string withoutEmptyProjectLists(std::string text) {
        for (const std::string_view line : {std::string_view("  \"boards\": [],\n"), std::string_view("    \"pinned_footprint_libs\": [],\n")}) {
            const auto at = text.find(line);
            if (at != std::string::npos) {
                text.erase(at, line.size());
            }
        }
        return text;
    }

}  // namespace

TEST_CASE("layout: an unchanged document is written back byte for byte") {
    TempDirectory directory;
    for (const char* name : {"full.kicad_sch", "full.kicad_sym", "full.kicad_pro"}) {
        const std::string original = readFile(data / name);
        const fs::path path = directory.file(name);
        writeFile(path, original);
        if (std::string(name).ends_with(".kicad_sch")) {
            REQUIRE_OK(kicad::Schematic::read(path)->write(path));
        } else if (std::string(name).ends_with(".kicad_sym")) {
            REQUIRE_OK(kicad::SymbolLibrary::read(path)->write(path));
        } else {
            REQUIRE_OK(kicad::Project::read(path)->write(path));
        }
        // The project's empty lists are not written; their lines go, and
        // nothing else changes.
        const std::string expected = std::string(name).ends_with(".kicad_pro") ? withoutEmptyProjectLists(original) : original;
        CHECK_EQ(changedLines(expected, readFile(path)), std::size_t{0});
        CHECK(readFile(path) == expected);
    }
}

TEST_CASE("layout: an edit changes only its own line") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    // Tabs, as in the fixture, not the canonical two spaces.
    CHECK(before.find("\n\t(version 20260206)\n") != std::string::npos);

    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    auto renamed = *board->titleBlock();
    renamed.title = "Renamed";
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { m.setTitleBlock(renamed); }));
    REQUIRE_OK(board->write(path));
    const std::string after = readFile(path);
    CHECK_EQ(changedLines(before, after), std::size_t{2});  // one line out, one in
    CHECK(after.find("\n\t\t(title \"Renamed\")\n") != std::string::npos);
    CHECK(*kicad::Board::read(path) == *board);
}

/// Moves the board's free via from /VCC onto a new net, /SIG.
static void moveViaToNewNet(kicad::Board& board, auto& m) {
    for (std::size_t i = 0; i < board.items().size(); ++i) {
        const auto* via = kicad::getIf<kicad::board::ViaItem>(&board.items()[i]);
        if (via && via->net && via->net->name == "/VCC") {
            auto moved = *via;
            moved.net = kicad::NetName{"/SIG"};
            REQUIRE_OK(m.replaceItem(board.itemIds()[i], moved));
            return;
        }
    }
    test::fail(__FILE__, __LINE__, "no via on /VCC");
}

TEST_CASE("layout: new and removed children") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);

    // A new net goes beside the other nets, indented like them.
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { moveViaToNewNet(*board, m); }));
    REQUIRE_OK(board->write(path));
    std::string after = readFile(path);
    CHECK_EQ(changedLines(before, after), std::size_t{3});  // the new net, and the via's line replaced
    CHECK(after.find("\t(net 2 \"/VCC\")\n\t(net 3 \"/SIG\")\n") != std::string::npos);
    CHECK(*kicad::Board::read(path) == *board);

    // Removing it restores the file exactly.
    REQUIRE(board->undo());
    REQUIRE_OK(board->write(path));
    CHECK(readFile(path) == before);

    // Removing a whole footprint removes only its lines.
    const auto footprint =
        std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return kicad::holdsAlternative<kicad::board::FootprintInstanceItem>(item); });
    REQUIRE(footprint != board->items().end());
    const auto footprintId = board->itemIds().at(static_cast<std::size_t>(footprint - board->items().begin()));
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { return m.removeItem(footprintId); }));
    REQUIRE_OK(board->write(path));
    after = readFile(path);
    const auto removed = lines(before).size() - lines(after).size();
    CHECK(removed > 10);
    CHECK_EQ(changedLines(before, after), removed);
    CHECK(*kicad::Board::read(path) == *board);
}

TEST_CASE("layout: changed numbers, unchanged spellings") {
    TempDirectory directory;
    std::string text = readFile(data / "full.kicad_pcb");
    // An equivalent spelling the canonical writer would not use.
    const std::string from = "(thickness 1.6)";
    REQUIRE(text.find(from) != std::string::npos);
    text.replace(text.find(from), from.size(), "(thickness 1.60)");
    const fs::path path = savedBoard(directory, text);
    CHECK(readFile(path).find("(thickness 1.60)") != std::string::npos);

    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    auto general = *board->generalSettings();
    general.thickness = 0.8;
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { m.setGeneralSettings(general); }));
    REQUIRE_OK(board->write(path));
    CHECK(readFile(path).find("(thickness 0.8)") != std::string::npos);
}

TEST_CASE("layout: newline convention and final newline are kept") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, toCrlf(readFile(data / "full.kicad_pcb")));
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    auto titleBlock = *board->titleBlock();
    titleBlock.title = "CRLF";
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) {
        moveViaToNewNet(*board, m);
        m.setTitleBlock(titleBlock);
    }));
    REQUIRE_OK(board->write(path));
    const std::string after = readFile(path);
    CHECK(after.find("(net 3 \"/SIG\")\r\n") != std::string::npos);
    for (std::size_t at = after.find('\n'); at != std::string::npos; at = after.find('\n', at + 1)) {
        if (at == 0 || after[at - 1] != '\r') {
            test::fail(__FILE__, __LINE__, "a bare LF was written into a CRLF file");
            break;
        }
    }

    // A file without a final newline keeps that.  (The name matches the
    // fixture's meta.filename, which the writer keeps up to date.)
    const fs::path project = directory.file("full.kicad_pro");
    std::string json = readFile(data / "full.kicad_pro");
    json.pop_back();
    writeFile(project, json);
    auto read = kicad::Project::read(project);
    REQUIRE_OK(read);
    REQUIRE_OK(read->write(project));
    CHECK(readFile(project) == withoutEmptyProjectLists(json));
}

TEST_CASE("layout: comments and unknown children stay where they are") {
    TempDirectory directory;
    const fs::path path = directory.file("b.kicad_pcb");
    const std::string text =
        "(kicad_pcb\n"
        "\t(version 20260206)\n"
        "\t(generator \"pcbnew\")\n"
        "# about the nets\n"
        "\t(future_thing 1 2)\n"
        "\t(net 0 \"\")\n"
        "\t(net 1 \"GND\")\n"
        "\t(segment (start 0 0) (end 1 0) (width 0.25) (layer \"F.Cu\") (net \"GND\"))\n"
        ")\n";
    writeFile(path, text);
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    REQUIRE_OK(board->write(path));
    CHECK(readFile(path) == text);

    auto segment = kicad::get<kicad::board::SegmentItem>(board->items().back());
    segment.net = kicad::NetName{"AGND"};
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { return m.replaceItem(board->itemIds().back(), segment); }));
    REQUIRE_OK(board->write(path));
    std::string expected = text;
    expected.replace(expected.find("\"GND\""), 5, "\"AGND\"");
    expected.replace(expected.find("\"GND\""), 5, "\"AGND\"");
    CHECK(readFile(path) == expected);
}

TEST_CASE("layout: JSON member order, indentation and comments are kept") {
    TempDirectory directory;
    const fs::path path = directory.file("p.kicad_pro");
    const std::string text =
        "{\n"
        "    // hand-maintained\n"
        "    \"text_variables\": {\"zeta\": \"1\", \"alpha\": \"2\"},\n"
        "    \"meta\": {\"version\": 4, \"filename\": \"p.kicad_pro\"},\n"
        "    \"x_custom\": {\"b\": 1, \"a\": 2}\n"
        "}\n";
    writeFile(path, text);
    auto project = kicad::Project::read(path);
    REQUIRE_OK(project);
    REQUIRE_OK(project->write(path));
    CHECK(readFile(path) == text);

    auto variables = *project->textVariables();
    variables["alpha"] = "3";
    variables["mid"] = "new";
    REQUIRE_OK(project->transaction("Edit", [&](auto& m) { m.setTextVariables(variables); }));
    REQUIRE_OK(project->write(path));
    const std::string after = readFile(path);
    CHECK(after.find("// hand-maintained") != std::string::npos);
    CHECK(after.find("\"zeta\": \"1\"") < after.find("\"alpha\": \"3\""));
    CHECK(after.find("\"mid\": \"new\"") != std::string::npos);
    CHECK(after.find("\"meta\"") > after.find("\"text_variables\""));
    CHECK(after.find("\"x_custom\": {\"b\": 1, \"a\": 2}") != std::string::npos);
    CHECK_EQ(changedLines(text, after), std::size_t{2});
    const auto reread = kicad::Project::read(path);
    REQUIRE_OK(reread);
    CHECK(*reread->textVariables() == *project->textVariables());
}

TEST_CASE("layout: new JSON members follow the file's indentation") {
    TempDirectory directory;
    const fs::path path = directory.file("j.kicad_jobset");
    std::string text = readFile(data / "full.kicad_jobset");
    writeFile(path, text);
    auto jobset = kicad::Jobset::read(path);
    REQUIRE_OK(jobset);
    REQUIRE_OK(jobset->write(path));
    const std::string before = readFile(path);
    {
        auto changed = jobset->jobs()[0];
        kicad::get<kicad::jobset::Job>(changed).description = "Changed";
        REQUIRE_OK(jobset->transaction("Edit", [&](auto& m) { return m.replaceJob(jobset->jobIds()[0], changed); }));
    }
    REQUIRE_OK(jobset->write(path));
    CHECK_EQ(changedLines(before, readFile(path)), std::size_t{2});
    CHECK(readFile(path).find("      \"description\": \"Changed\",\n") != std::string::npos);
}

TEST_CASE("layout: a reordering in the model is honoured") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, readFile(data / "full.kicad_pcb"));
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    // Move the first via before the first segment: the order of different
    // kinds of item is the board's own, not the file's.
    const auto segment =
        std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return kicad::holdsAlternative<kicad::board::SegmentItem>(item); });
    const auto via = std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return kicad::holdsAlternative<kicad::board::ViaItem>(item); });
    REQUIRE(segment != board->items().end());
    REQUIRE(via != board->items().end());
    REQUIRE(segment < via);
    const auto segmentIndex = static_cast<std::size_t>(segment - board->items().begin());
    const auto viaIndex = static_cast<std::size_t>(via - board->items().begin());
    const auto viaId = board->itemIds().at(viaIndex);
    const kicad::board::Item moved = *via;
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) -> kicad::Result<void> {
        if (auto r = m.removeItem(viaId); !r) {
            return r;
        }
        return m.insertItem(segmentIndex, moved).transform([](auto) {});
    }));
    REQUIRE_OK(board->write(path));
    CHECK(*kicad::Board::read(path) == *board);

    // The same holds for an ordered mapping.
    kicad::DesignBlock block;
    REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setBoard(kicad::Board{}.content()); }));
    {
        auto changed = block.metadata();
        changed.fields = {{"A", "1"}, {"B", "2"}};
        REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }
    const fs::path library = directory.file("L.kicad_blocks");
    fs::create_directories(library);
    REQUIRE_OK(block.writeToLibrary(library, "X"));
    {
        auto changed = block.metadata();
        std::ranges::reverse(changed.fields);
        REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }
    REQUIRE_OK(block.writeToLibrary(library, "X"));
    const auto reread = kicad::DesignBlock::read(library / "X.kicad_block");
    REQUIRE_OK(reread);
    CHECK(reread->block.metadata.fields == block.metadata().fields);
}

TEST_CASE("layout: normalize asks for the canonical text") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, readFile(data / "full.kicad_pcb"));
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    REQUIRE_OK(board->write(path, kicad::WriteOptions{.normalize = true}));
    CHECK(readFile(path) == *board->serialize());
    // A new file is canonical too.
    const fs::path fresh = directory.file("fresh.kicad_pcb");
    REQUIRE_OK(board->write(fresh));
    CHECK(readFile(fresh) == *board->serialize());
}

TEST_CASE("layout: a file that cannot be parsed is replaced canonically") {
    TempDirectory directory;
    const fs::path path = directory.file("broken.kicad_pcb");
    writeFile(path, "(kicad_pcb (version 20260206)");
    const kicad::Board board{};
    REQUIRE_OK(board.write(path));
    CHECK(readFile(path) == *board.serialize());
}

namespace {

    /// Whether S-expression text puts each list on its own line: no line holds
    /// more than one opening parenthesis outside quoted strings.
    bool oneListPerLine(const std::string& text) {
        for (const auto& line : lines(text)) {
            if (line.find_first_not_of(" \t") != std::string::npos && line[line.find_first_not_of(" \t")] == '#') {
                continue;  // a comment
            }
            int opening = 0;
            bool quoted = false;
            for (std::size_t i = 0; i < line.size(); ++i) {
                if (quoted && line[i] == '\\') {
                    ++i;
                } else if (line[i] == '"') {
                    quoted = !quoted;
                } else if (!quoted && line[i] == '(') {
                    ++opening;
                }
            }
            if (opening > 1) {
                test::fail(__FILE__, __LINE__, "more than one list on the line: " + line);
                return false;
            }
        }
        return true;
    }

    /// Whether JSON text puts each member and element on its own line: outside
    /// strings, `{`, `[` and `,` end their line (or the brackets are empty).
    bool oneMemberPerLine(const std::string& text) {
        bool quoted = false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (quoted) {
                if (c == '\\') {
                    ++i;
                } else if (c == '"') {
                    quoted = false;
                }
                continue;
            }
            if (c == '"') {
                quoted = true;
            } else if (c == '{' || c == '[' || c == ',') {
                const std::size_t next = text.find_first_not_of(" \t\r", i + 1);
                if (next != std::string::npos && text[next] != '\n' && text[next] != '}' && text[next] != ']') {
                    test::fail(__FILE__, __LINE__, "more than one member on a line at offset " + std::to_string(i));
                    return false;
                }
            }
        }
        return true;
    }

    /// A fixture read and written to a new file, as written.
    template <class Read, class Write>
    std::string writtenFresh(const TempDirectory& directory, const std::string& name, Read read, Write write) {
        const fs::path path = directory.file("fresh_" + name);
        auto model = read(data / name);
        REQUIRE_OK(model);
        REQUIRE_OK(write(path, *model));
        return readFile(path);
    }

}  // namespace

TEST_CASE("layout: new files put each semantically distinct item on its own line") {
    TempDirectory directory;
    using kicad::libraryTable::Kind;
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_pcb", [](const fs::path& p) { return kicad::Board::read(p); }, [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_mod", [](const fs::path& p) { return kicad::Footprint::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_sch", [](const fs::path& p) { return kicad::Schematic::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_sym", [](const fs::path& p) { return kicad::SymbolLibrary::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_dru", [](const fs::path& p) { return kicad::CustomRules::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "full.kicad_wks", [](const fs::path& p) { return kicad::Worksheet::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "fp-lib-table", [](const fs::path& p) { return kicad::LibraryTable::read(p, Kind::Footprint); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneListPerLine(writtenFresh(
        directory, "sym-lib-table", [](const fs::path& p) { return kicad::LibraryTable::read(p, Kind::Symbol); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));

    CHECK(oneMemberPerLine(writtenFresh(
        directory, "full.kicad_pro", [](const fs::path& p) { return kicad::Project::read(p); }, [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneMemberPerLine(writtenFresh(
        directory, "full.kicad_prl", [](const fs::path& p) { return kicad::LocalState::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneMemberPerLine(writtenFresh(
        directory, "full.kicad_jobset", [](const fs::path& p) { return kicad::Jobset::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
    CHECK(oneMemberPerLine(writtenFresh(
        directory, "full.kicad_dbl", [](const fs::path& p) { return kicad::DatabaseLibrary::read(p); },
        [](const fs::path& p, const auto& m) { return m.write(p); })));
}

TEST_CASE("layout: a new item is laid out like its siblings") {
    TempDirectory directory;
    const fs::path path = savedBoard(directory, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    // A moved copy of an existing via takes the layout of the vias beside
    // it (here one line, with the uuid on a second), not the canonical one.
    const auto via = std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return kicad::holdsAlternative<kicad::board::ViaItem>(item); });
    REQUIRE(via != board->items().end());
    auto copy = kicad::get<kicad::board::ViaItem>(*via);
    copy.setPosition(kicad::geometry::RigidTransform({42.0, 43.0}));
    copy.uuid() = kicad::Uuid("0b6b1f9a-9999-4c1e-8b7a-000000000001");
    const auto position = static_cast<std::size_t>(via - board->items().begin()) + 1;
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { return m.insertItem(position, copy).transform([](auto) {}); }));
    REQUIRE_OK(board->write(path));
    const std::string after = readFile(path);
    CHECK(*kicad::Board::read(path) == *board);
    CHECK(after.find("\t(via (at 42 43) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\")\n"
                     "\t\t(uuid \"0b6b1f9a-9999-4c1e-8b7a-000000000001\"))\n") != std::string::npos);
    CHECK_EQ(changedLines(before, after), std::size_t{2});
}

TEST_CASE("layout: a new item of a new kind is readable and takes the file's indentation") {
    TempDirectory directory;
    const fs::path path = directory.file("t.kicad_pcb");
    const std::string text =
        "(kicad_pcb\n"
        "\t(version 20260206)\n"
        "\t(generator \"pcbnew\")\n"
        "\t(net 0 \"\")\n"
        ")\n";
    writeFile(path, text);
    auto board = kicad::Board::read(path);
    REQUIRE_OK(board);
    kicad::board::ViaItem via(kicad::geometry::RigidTransform({10.0, 0.0}));
    via.size = 0.3;
    via.drill = 0.1;
    via.layers = kicad::board::ViaLayers{"F.Cu", "B.Cu"};
    via.uuid() = kicad::Uuid("0b6b1f9a-9999-4c1e-8b7a-000000000002");
    REQUIRE_OK(board->transaction("Edit", [&](auto& m) { m.addItem(via); }));
    REQUIRE_OK(board->write(path));
    const std::string after = readFile(path);
    CHECK(*kicad::Board::read(path) == *board);
    // No via to follow: the canonical layout, one member per line, indented
    // with the file's tabs.
    CHECK(after.find("\n\t(via\n\t\t(at 10 0)\n\t\t(size 0.3)\n") != std::string::npos);
    CHECK(after.find("\n  ") == std::string::npos);
    CHECK(after.starts_with(text.substr(0, text.size() - 2)));
}

TEST_CASE("layout: a changed comment stays where it was") {
    TempDirectory directory;
    const fs::path path = directory.file("c.kicad_pcb");
    const std::string text =
        "# leading\n"
        "(kicad_pcb\n"
        "\t(version 20260206)\n"
        "\t(generator \"pcbnew\")\n"
        "\t(net 0 \"\")\n"
        "\t(gr_circle (center 1 1) (end 2 1) (layer \"F.SilkS\"))\n"
        ")\n"
        "# trailing\n";
    writeFile(path, text);
    // The model of the same file with its leading comment edited.
    std::string edited = text;
    edited.replace(edited.find("leading"), 7, "edited");
    const auto board = kicad::Board::parse(edited);
    REQUIRE_OK(board);
    REQUIRE_OK(board->write(path));
    CHECK(readFile(path) == edited);
}
