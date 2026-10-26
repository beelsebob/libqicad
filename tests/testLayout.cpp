// Version-control-friendly writing: an ordinary save over an existing file
// keeps its layout and changes only what changed.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "kicad/kicad.hpp"
#include "testFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    const fs::path data = fs::path(KICAD_RW_TEST_DATA_DIR);

    /// A fresh, empty directory removed when the test ends.
    class TempDir {
    public:
        TempDir() {
            _path = fs::temp_directory_path() / ("kicad_rw_layout_test_" + std::to_string(counter()++));
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDir() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDir(const TempDir&) = delete;
        TempDir& operator=(const TempDir&) = delete;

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
    fs::path savedBoard(const TempDir& dir, const std::string& text) {
        const fs::path path = dir.file("board.kicad_pcb");
        writeFile(path, text);
        auto board = kicad::readBoard(path);
        if (board) {
            (void)kicad::writeBoard(path, *board);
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
    TempDir dir;
    for (const char* name : {"full.kicad_sch", "full.kicad_sym", "full.kicad_pro"}) {
        const std::string original = readFile(data / name);
        const fs::path path = dir.file(name);
        writeFile(path, original);
        if (std::string(name).ends_with(".kicad_sch")) {
            REQUIRE_OK(kicad::writeSchematic(path, *kicad::readSchematic(path)));
        } else if (std::string(name).ends_with(".kicad_sym")) {
            REQUIRE_OK(kicad::writeSymbolLibrary(path, *kicad::readSymbolLibrary(path)));
        } else {
            REQUIRE_OK(kicad::writeProject(path, *kicad::readProject(path)));
        }
        // The project's empty lists are not written; their lines go, and
        // nothing else changes.
        const std::string expected = std::string(name).ends_with(".kicad_pro") ? withoutEmptyProjectLists(original) : original;
        CHECK_EQ(changedLines(expected, readFile(path)), std::size_t{0});
        CHECK(readFile(path) == expected);
    }
}

TEST_CASE("layout: an edit changes only its own line") {
    TempDir dir;
    const fs::path path = savedBoard(dir, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    // Tabs, as in the fixture, not the canonical two spaces.
    CHECK(before.find("\n\t(version 20260206)\n") != std::string::npos);

    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    board->titleBlock()->title = "Renamed";
    REQUIRE_OK(kicad::writeBoard(path, *board));
    const std::string after = readFile(path);
    CHECK_EQ(changedLines(before, after), std::size_t{2});  // one line out, one in
    CHECK(after.find("\n\t\t(title \"Renamed\")\n") != std::string::npos);
    CHECK(*kicad::readBoard(path) == *board);
}

TEST_CASE("layout: new and removed children") {
    TempDir dir;
    const fs::path path = savedBoard(dir, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);

    // A new net goes beside the other nets, indented like them.
    board->nets().push_back(kicad::board::NetDefinition{3, "/SIG"});
    REQUIRE_OK(kicad::writeBoard(path, *board));
    std::string after = readFile(path);
    CHECK_EQ(changedLines(before, after), std::size_t{1});
    CHECK(after.find("\t(net 2 \"/VCC\")\n\t(net 3 \"/SIG\")\n") != std::string::npos);
    CHECK(*kicad::readBoard(path) == *board);

    // Removing it restores the file exactly.
    board->nets().pop_back();
    REQUIRE_OK(kicad::writeBoard(path, *board));
    CHECK(readFile(path) == before);

    // Removing a whole footprint removes only its lines.
    const auto footprint =
        std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return std::holds_alternative<kicad::board::FootprintInstance>(item); });
    REQUIRE(footprint != board->items().end());
    board->items().erase(footprint);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    after = readFile(path);
    const auto removed = lines(before).size() - lines(after).size();
    CHECK(removed > 10);
    CHECK_EQ(changedLines(before, after), removed);
    CHECK(*kicad::readBoard(path) == *board);
}

TEST_CASE("layout: changed numbers, unchanged spellings") {
    TempDir dir;
    std::string text = readFile(data / "full.kicad_pcb");
    // An equivalent spelling the canonical writer would not use.
    const std::string from = "(thickness 1.6)";
    REQUIRE(text.find(from) != std::string::npos);
    text.replace(text.find(from), from.size(), "(thickness 1.60)");
    const fs::path path = savedBoard(dir, text);
    CHECK(readFile(path).find("(thickness 1.60)") != std::string::npos);

    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    board->general()->thickness = 0.8;
    REQUIRE_OK(kicad::writeBoard(path, *board));
    CHECK(readFile(path).find("(thickness 0.8)") != std::string::npos);
}

TEST_CASE("layout: newline convention and final newline are kept") {
    TempDir dir;
    const fs::path path = savedBoard(dir, toCrlf(readFile(data / "full.kicad_pcb")));
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    board->nets().push_back(kicad::board::NetDefinition{3, "/SIG"});
    board->titleBlock()->title = "CRLF";
    REQUIRE_OK(kicad::writeBoard(path, *board));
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
    const fs::path project = dir.file("full.kicad_pro");
    std::string json = readFile(data / "full.kicad_pro");
    json.pop_back();
    writeFile(project, json);
    auto read = kicad::readProject(project);
    REQUIRE_OK(read);
    REQUIRE_OK(kicad::writeProject(project, *read));
    CHECK(readFile(project) == withoutEmptyProjectLists(json));
}

TEST_CASE("layout: comments and unknown children stay where they are") {
    TempDir dir;
    const fs::path path = dir.file("b.kicad_pcb");
    const std::string text =
        "(kicad_pcb\n"
        "\t(version 20260206)\n"
        "\t(generator \"pcbnew\")\n"
        "# about the nets\n"
        "\t(future_thing 1 2)\n"
        "\t(net 0 \"\")\n"
        "\t(net 1 \"GND\")\n"
        ")\n";
    writeFile(path, text);
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    CHECK(readFile(path) == text);

    board->nets()[1].name = "AGND";
    REQUIRE_OK(kicad::writeBoard(path, *board));
    std::string expected = text;
    expected.replace(expected.find("\"GND\""), 5, "\"AGND\"");
    CHECK(readFile(path) == expected);
}

TEST_CASE("layout: JSON member order, indentation and comments are kept") {
    TempDir dir;
    const fs::path path = dir.file("p.kicad_pro");
    const std::string text =
        "{\n"
        "    // hand-maintained\n"
        "    \"text_variables\": {\"zeta\": \"1\", \"alpha\": \"2\"},\n"
        "    \"meta\": {\"version\": 4, \"filename\": \"p.kicad_pro\"},\n"
        "    \"x_custom\": {\"b\": 1, \"a\": 2}\n"
        "}\n";
    writeFile(path, text);
    auto project = kicad::readProject(path);
    REQUIRE_OK(project);
    REQUIRE_OK(kicad::writeProject(path, *project));
    CHECK(readFile(path) == text);

    (*project->textVariables())["alpha"] = "3";
    (*project->textVariables())["mid"] = "new";
    REQUIRE_OK(kicad::writeProject(path, *project));
    const std::string after = readFile(path);
    CHECK(after.find("// hand-maintained") != std::string::npos);
    CHECK(after.find("\"zeta\": \"1\"") < after.find("\"alpha\": \"3\""));
    CHECK(after.find("\"mid\": \"new\"") != std::string::npos);
    CHECK(after.find("\"meta\"") > after.find("\"text_variables\""));
    CHECK(after.find("\"x_custom\": {\"b\": 1, \"a\": 2}") != std::string::npos);
    CHECK_EQ(changedLines(text, after), std::size_t{2});
    const auto reread = kicad::readProject(path);
    REQUIRE_OK(reread);
    CHECK(*reread->textVariables() == *project->textVariables());
}

TEST_CASE("layout: new JSON members follow the file's indentation") {
    TempDir dir;
    const fs::path path = dir.file("j.kicad_jobset");
    std::string text = readFile(data / "full.kicad_jobset");
    writeFile(path, text);
    auto jobset = kicad::readJobset(path);
    REQUIRE_OK(jobset);
    REQUIRE_OK(kicad::writeJobset(path, *jobset));
    const std::string before = readFile(path);
    std::get<kicad::jobset::Job>(jobset->jobs()[0]).description = "Changed";
    REQUIRE_OK(kicad::writeJobset(path, *jobset));
    CHECK_EQ(changedLines(before, readFile(path)), std::size_t{2});
    CHECK(readFile(path).find("      \"description\": \"Changed\",\n") != std::string::npos);
}

TEST_CASE("layout: a reordering in the model is honoured") {
    TempDir dir;
    const fs::path path = savedBoard(dir, readFile(data / "full.kicad_pcb"));
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    // Move the first via before the first segment: the order of different
    // kinds of item is the board's own, not the file's.
    const auto segment =
        std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return std::holds_alternative<kicad::board::Segment>(item); });
    const auto via = std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return std::holds_alternative<kicad::board::Via>(item); });
    REQUIRE(segment != board->items().end());
    REQUIRE(via != board->items().end());
    REQUIRE(segment < via);
    std::rotate(segment, via, via + 1);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    CHECK(*kicad::readBoard(path) == *board);

    // The same holds for an ordered mapping.
    kicad::DesignBlock block;
    block.board() = kicad::Board{};
    block.metadata().fields = {{"A", "1"}, {"B", "2"}};
    const fs::path library = dir.file("L.kicad_blocks");
    fs::create_directories(library);
    REQUIRE_OK(kicad::writeDesignBlock(library, "X", block));
    std::ranges::reverse(block.metadata().fields);
    REQUIRE_OK(kicad::writeDesignBlock(library, "X", block));
    const auto reread = kicad::readDesignBlock(library / "X.kicad_block");
    REQUIRE_OK(reread);
    CHECK(reread->block.metadata().fields == block.metadata().fields);
}

TEST_CASE("layout: normalize asks for the canonical text") {
    TempDir dir;
    const fs::path path = savedBoard(dir, readFile(data / "full.kicad_pcb"));
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    REQUIRE_OK(kicad::writeBoard(path, *board, kicad::WriteOptions{.normalize = true}));
    CHECK(readFile(path) == *kicad::serializeBoard(*board));
    // A new file is canonical too.
    const fs::path fresh = dir.file("fresh.kicad_pcb");
    REQUIRE_OK(kicad::writeBoard(fresh, *board));
    CHECK(readFile(fresh) == *kicad::serializeBoard(*board));
}

TEST_CASE("layout: a file that cannot be parsed is replaced canonically") {
    TempDir dir;
    const fs::path path = dir.file("broken.kicad_pcb");
    writeFile(path, "(kicad_pcb (version 20260206)");
    const kicad::Board board{};
    REQUIRE_OK(kicad::writeBoard(path, board));
    CHECK(readFile(path) == *kicad::serializeBoard(board));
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
    std::string writtenFresh(const TempDir& dir, const std::string& name, Read read, Write write) {
        const fs::path path = dir.file("fresh_" + name);
        auto model = read(data / name);
        REQUIRE_OK(model);
        REQUIRE_OK(write(path, *model));
        return readFile(path);
    }

}  // namespace

TEST_CASE("layout: new files put each semantically distinct item on its own line") {
    TempDir dir;
    using kicad::libraryTable::Kind;
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_pcb", [](const fs::path& p) { return kicad::readBoard(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeBoard(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_mod", [](const fs::path& p) { return kicad::readFootprint(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeFootprint(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_sch", [](const fs::path& p) { return kicad::readSchematic(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeSchematic(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_sym", [](const fs::path& p) { return kicad::readSymbolLibrary(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeSymbolLibrary(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_dru", [](const fs::path& p) { return kicad::readCustomRules(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeCustomRules(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "full.kicad_wks", [](const fs::path& p) { return kicad::readWorksheet(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeWorksheet(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "fp-lib-table", [](const fs::path& p) { return kicad::readLibraryTable(p, Kind::Footprint); },
        [](const fs::path& p, const auto& m) { return kicad::writeLibraryTable(p, m); })));
    CHECK(oneListPerLine(writtenFresh(
        dir, "sym-lib-table", [](const fs::path& p) { return kicad::readLibraryTable(p, Kind::Symbol); },
        [](const fs::path& p, const auto& m) { return kicad::writeLibraryTable(p, m); })));

    CHECK(oneMemberPerLine(writtenFresh(
        dir, "full.kicad_pro", [](const fs::path& p) { return kicad::readProject(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeProject(p, m); })));
    CHECK(oneMemberPerLine(writtenFresh(
        dir, "full.kicad_prl", [](const fs::path& p) { return kicad::readLocalState(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeLocalState(p, m); })));
    CHECK(oneMemberPerLine(writtenFresh(
        dir, "full.kicad_jobset", [](const fs::path& p) { return kicad::readJobset(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeJobset(p, m); })));
    CHECK(oneMemberPerLine(writtenFresh(
        dir, "full.kicad_dbl", [](const fs::path& p) { return kicad::readDatabaseLibrary(p); },
        [](const fs::path& p, const auto& m) { return kicad::writeDatabaseLibrary(p, m); })));
}

TEST_CASE("layout: a new item is laid out like its siblings") {
    TempDir dir;
    const fs::path path = savedBoard(dir, readFile(data / "full.kicad_pcb"));
    const std::string before = readFile(path);
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    // A moved copy of an existing via takes the layout of the vias beside
    // it (here one line, with the uuid on a second), not the canonical one.
    const auto via = std::ranges::find_if(board->items(), [](const kicad::board::Item& item) { return std::holds_alternative<kicad::board::Via>(item); });
    REQUIRE(via != board->items().end());
    auto copy = std::get<kicad::board::Via>(*via);
    copy.at = {42, 43};
    copy.uuid = kicad::Uuid("0b6b1f9a-9999-4c1e-8b7a-000000000001");
    board->items().insert(via + 1, copy);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    const std::string after = readFile(path);
    CHECK(*kicad::readBoard(path) == *board);
    CHECK(after.find("\t(via (at 42 43) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\")\n"
                     "\t\t(uuid \"0b6b1f9a-9999-4c1e-8b7a-000000000001\"))\n") != std::string::npos);
    CHECK_EQ(changedLines(before, after), std::size_t{2});
}

TEST_CASE("layout: a new item of a new kind is readable and takes the file's indentation") {
    TempDir dir;
    const fs::path path = dir.file("t.kicad_pcb");
    const std::string text =
        "(kicad_pcb\n"
        "\t(version 20260206)\n"
        "\t(generator \"pcbnew\")\n"
        "\t(net 0 \"\")\n"
        ")\n";
    writeFile(path, text);
    auto board = kicad::readBoard(path);
    REQUIRE_OK(board);
    kicad::board::Via via;
    via.at = {10, 0};
    via.size = 0.3;
    via.drill = 0.1;
    via.layers = kicad::board::ViaLayers{"F.Cu", "B.Cu"};
    via.uuid = kicad::Uuid("0b6b1f9a-9999-4c1e-8b7a-000000000002");
    board->items().emplace_back(via);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    const std::string after = readFile(path);
    CHECK(*kicad::readBoard(path) == *board);
    // No via to follow: the canonical layout, one member per line, indented
    // with the file's tabs.
    CHECK(after.find("\n\t(via\n\t\t(at 10 0)\n\t\t(size 0.3)\n") != std::string::npos);
    CHECK(after.find("\n  ") == std::string::npos);
    CHECK(after.starts_with(text.substr(0, text.size() - 2)));
}

TEST_CASE("layout: a changed comment stays where it was") {
    TempDir dir;
    const fs::path path = dir.file("c.kicad_pcb");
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
    const auto board = kicad::parseBoard(edited);
    REQUIRE_OK(board);
    REQUIRE_OK(kicad::writeBoard(path, *board));
    CHECK(readFile(path) == edited);
}
