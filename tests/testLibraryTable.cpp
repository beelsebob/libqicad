// Library tables (fp-lib-table, sym-lib-table).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "kicad/kicad.hpp"
#include "testFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;
    using kicad::libraryTable::Kind;

    /// A fresh, empty directory removed when the test ends.
    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("kicad_rw_lib_table_test_" + std::to_string(counter()++));
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _path;
    };

    void writeFile(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string readFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    std::string row(const std::string& name, const std::string& type, const std::string& uri, const std::string& flags = "") {
        return "(lib (name \"" + name + "\")(type \"" + type + "\")(uri \"" + uri + "\")(options \"\")(descr \"\")" + flags + ")";
    }

    std::string fpTable(const std::string& rows) {
        return "(fp_lib_table\n  (version 7)\n" + rows + ")\n";
    }

    kicad::ErrorCode parseError(std::string_view text, Kind kind = Kind::Footprint) {
        auto result = kicad::parseLibraryTable(text, kind);
        REQUIRE(!result);
        return result.error().code;
    }

}  // namespace

TEST_CASE("library table: reads a footprint table") {
    const auto table = kicad::parseLibraryTable(
        "(fp_lib_table\n"
        "  (version 7)\n"
        "  (lib (name \"Resistors\")(type \"KiCad\")(uri \"${KIPRJMOD}/R.pretty\")(options \"\")(descr \"Rs\"))\n"
        "  (lib (name Caps)(type KiCad)(uri /lib/C.pretty)(options \"a=1|b\")(descr \"\")(disabled)(hidden))\n"
        ")\n",
        Kind::Footprint);
    REQUIRE_OK(table);
    CHECK(table->kind() == Kind::Footprint);
    CHECK(table->version() == 7);
    REQUIRE(table->rows().size() == 2);
    CHECK(table->rows()[0].name == "Resistors");
    CHECK(table->rows()[0].type == "KiCad");
    CHECK(table->rows()[0].uri == "${KIPRJMOD}/R.pretty");
    CHECK(table->rows()[0].description == "Rs");
    CHECK(!table->rows()[0].hidden && !table->rows()[0].disabled);
    CHECK(table->rows()[1].name == "Caps");
    CHECK(table->rows()[1].uri == "/lib/C.pretty");
    CHECK(table->rows()[1].options == "a=1|b");
    CHECK(table->rows()[1].hidden && table->rows()[1].disabled);
    CHECK(table->find("Caps") == &table->rows()[1]);
    CHECK(table->find("caps") == nullptr);
}

TEST_CASE("library table: lexical rules") {
    // Raw line breaks in strings, the four escapes, and literal backslashes
    // before any other character.
    const auto table = kicad::parseLibraryTable(
        "(sym_lib_table (lib (name \"a\\\"b\")(type KiCad)(uri \"C:\\libs\\x\\ty.kicad_sym\")"
        "(descr \"line1\nline2\\n\\r\\\\\\q\")))",
        Kind::Symbol);
    REQUIRE_OK(table);
    CHECK(!table->version());
    REQUIRE(table->rows().size() == 1);
    CHECK(table->rows()[0].name == "a\"b");
    CHECK(table->rows()[0].uri == "C:\\libs\\x\\ty.kicad_sym");
    CHECK(table->rows()[0].description == "line1\nline2\n\r\\\\q");

    // An empty table, with a byte-order mark and all four whitespace characters.
    const auto empty = kicad::parseLibraryTable("\xEF\xBB\xBF\t(fp_lib_table\r\n)\n ", Kind::Footprint);
    REQUIRE_OK(empty);
    CHECK(empty->rows().empty());
}

TEST_CASE("library table: properties in any order, repeated ones replace") {
    const auto table = kicad::parseLibraryTable("(fp_lib_table (lib (hidden)(uri u1)(name A)(type KiCad)(uri u2)(hidden)(descr d)))", Kind::Footprint);
    REQUIRE_OK(table);
    REQUIRE(table->rows().size() == 1);
    CHECK(table->rows()[0].uri == "u2");
    CHECK(table->rows()[0].hidden);
    CHECK(table->rows()[0].options.empty());
    CHECK(table->rows()[0].description == "d");
}

TEST_CASE("library table: versions") {
    for (const auto* text :
         {"(fp_lib_table)", "(fp_lib_table (version seven))", "(fp_lib_table (version 7.0))", "(fp_lib_table (version 99999999999999999999))"}) {
        const auto table = kicad::parseLibraryTable(text, Kind::Footprint);
        REQUIRE_OK(table);
        CHECK(!table->version());
    }
    const auto quoted = kicad::parseLibraryTable("(fp_lib_table (version \"6\"))", Kind::Footprint);
    REQUIRE_OK(quoted);
    CHECK(quoted->version() == 6);
    const auto newer = kicad::parseLibraryTable("(fp_lib_table (version 8))", Kind::Footprint);
    REQUIRE_OK(newer);
    CHECK(newer->version() == 8);
}

TEST_CASE("library table: syntax errors") {
    CHECK(parseError("") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table) (fp_lib_table)") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table) x") == ErrorCode::InvalidSyntax);
    CHECK(parseError("# comment\n(fp_lib_table)") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name a)(color red)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name a) stray))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name a b)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name (a))))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name a)(hidden yes)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (\"name\" a)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (extra 1))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table stray)") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (version 7)(version 7))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name a)(type KiCad)(uri u)) (version 7))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name \"a)))") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(kicad_pcb)") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(\"fp_lib_table\")") == ErrorCode::InvalidSyntax);
    CHECK(parseError("(fp_lib_table (lib (name \"\xFF\")))") == ErrorCode::InvalidEncoding);

    // The other kind's root record.
    CHECK(parseError("(sym_lib_table)", Kind::Footprint) == ErrorCode::InvalidValue);
    CHECK(parseError("(fp_lib_table)", Kind::Symbol) == ErrorCode::InvalidValue);

    const auto located = kicad::parseLibraryTable("(fp_lib_table\n  (lib (name a)\n (bogus)))", Kind::Footprint);
    REQUIRE(!located);
    CHECK(located.error().message.starts_with("line 3, column 3:"));
}

TEST_CASE("library table: semantic checks, strict and lenient") {
    const std::string missing = fpTable("  (lib (name A)(type KiCad))\n");
    auto strict = kicad::parseLibraryTable(missing, Kind::Footprint);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    auto lenient = kicad::parseLibraryTable(missing, Kind::Footprint, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.size() == 1);
    CHECK(!lenient->value.rows()[0].uri);

    const std::string duplicate = fpTable(row("A", "KiCad", "a.pretty") + row("A", "KiCad", "b.pretty"));
    strict = kicad::parseLibraryTable(duplicate, Kind::Footprint);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    lenient = kicad::parseLibraryTable(duplicate, Kind::Footprint, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    REQUIRE(lenient->diagnostics.size() == 1);
    CHECK(lenient->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(lenient->value.rows().size() == 2);
    CHECK(lenient->value.find("A")->uri == "b.pretty");  // the later one is used

    // Names differing only by case are distinct; nicknames are not checked
    // for canonical form when read.
    CHECK(kicad::parseLibraryTable(fpTable(row("A", "KiCad", "a") + row("a", "KiCad", "b") + row("x:y", "KiCad", "c")), Kind::Footprint));
}

TEST_CASE("library table: canonical writing") {
    auto table = kicad::LibraryTable(Kind::Footprint);
    table.rows().push_back(kicad::libraryTable::Row{
        .name = "R",
        .type = "kicad",
        .uri = "${KIPRJMOD}\\libs\\R.pretty",
        .options = "",
        .description = "say \"hi\"\n\tC:\\",
        .hidden = true,
        .disabled = true});
    table.rows().push_back(kicad::libraryTable::Row{.name = "Web", .type = "HTTP", .uri = "a\\b", .options = "k=v", .description = ""});
    table.rows().push_back(kicad::libraryTable::Row{.name = "More", .type = "TABLE", .uri = "sub\\fp-lib-table"});
    const auto text = kicad::serializeLibraryTable(table);
    REQUIRE_OK(text);
    // One row member per line.
    CHECK_EQ(*text, std::string("(fp_lib_table\n"
                                "  (version 7)\n"
                                "  (lib\n"
                                "    (name \"R\")\n"
                                "    (type \"KiCad\")\n"
                                "    (uri \"${KIPRJMOD}/libs/R.pretty\")\n"
                                "    (options \"\")\n"
                                "    (descr \"say \\\"hi\\\"\\n\tC:\\\\\")\n"
                                "    (disabled)\n"
                                "    (hidden)\n"
                                "  )\n"
                                "  (lib\n"
                                "    (name \"Web\")\n"
                                "    (type \"HTTP\")\n"
                                "    (uri \"a/b\")\n"
                                "    (options \"k=v\")\n"
                                "    (descr \"\")\n"
                                "  )\n"
                                "  (lib\n"
                                "    (name \"More\")\n"
                                "    (type \"Table\")\n"
                                "    (uri \"sub/fp-lib-table\")\n"
                                "    (options \"\")\n"
                                "    (descr \"\")\n"
                                "  )\n"
                                ")\n"));
    const auto reread = kicad::parseLibraryTable(*text, Kind::Footprint);
    REQUIRE_OK(reread);
    REQUIRE(reread->rows().size() == 3);
    CHECK(reread->rows()[0].description == table.rows()[0].description);
    CHECK(reread->rows()[1].uri == "a/b");  // every URI is written with forward slashes
    CHECK(reread->rows()[2].type == "Table");

    // Symbol types are exact: "kicad" is some other backend, kept as is.
    auto symbols = kicad::LibraryTable(Kind::Symbol);
    symbols.rows().push_back(kicad::libraryTable::Row{.name = "S", .type = "kicad", .uri = "x\\y.kicad_sym"});
    const auto symbolText = kicad::serializeLibraryTable(symbols);
    REQUIRE_OK(symbolText);
    CHECK(symbolText->starts_with("(sym_lib_table\n"));
    CHECK(test::flat(*symbolText).find("(type \"kicad\") (uri \"x/y.kicad_sym\")") != std::string::npos);
}

TEST_CASE("library table: round trip keeps rows") {
    const std::string text = fpTable(row("B", "KiCad", "/b.pretty", "(hidden)") + row("A", "Legacy", "/a.mod") +
                                     "  (lib (name C)(type Database)(uri x)(options \"a\\\\|b=c\")(descr \"d\"))\n");
    const auto table = kicad::parseLibraryTable(text, Kind::Footprint);
    REQUIRE_OK(table);
    const auto written = kicad::serializeLibraryTable(*table);
    REQUIRE_OK(written);
    const auto reread = kicad::parseLibraryTable(*written, Kind::Footprint);
    REQUIRE_OK(reread);
    CHECK(*reread == *table);
    CHECK(reread->rows()[0].name == "B");  // order is kept
}

TEST_CASE("library table: strict and lenient writing") {
    auto table = kicad::LibraryTable(Kind::Footprint);
    table.rows().push_back(kicad::libraryTable::Row{.name = "a:b", .type = "KiCad", .uri = "x"});
    auto strict = kicad::serializeLibraryTable(table);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
    const kicad::WriteOptions lenient{.validation = kicad::Validation::Lenient};
    CHECK(kicad::serializeLibraryTable(table, lenient));

    table.rows()[0] = kicad::libraryTable::Row{.name = std::nullopt, .type = "KiCad", .uri = "x"};
    strict = kicad::serializeLibraryTable(table);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    const auto partial = kicad::serializeLibraryTable(table, lenient);
    REQUIRE_OK(partial);
    CHECK(test::flat(*partial).find("(lib (type \"KiCad\")") != std::string::npos);

    table.rows()[0] = kicad::libraryTable::Row{.name = "A", .type = "KiCad", .uri = "x"};
    table.rows().push_back(table.rows()[0]);
    strict = kicad::serializeLibraryTable(table);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    CHECK(kicad::validateLibraryTable(table).size() == 1);

    table.rows().pop_back();
    table.rows()[0].description = "\xC0";
    const auto bad = kicad::serializeLibraryTable(table, lenient);
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::InvalidEncoding);
}

TEST_CASE("library table: newer versions are not downgraded silently") {
    auto table = kicad::LibraryTable(Kind::Symbol);
    table.version() = 8;
    auto text = kicad::serializeLibraryTable(table);
    REQUIRE(!text);
    CHECK(text.error().code == ErrorCode::UnsupportedVersion);
    text = kicad::serializeLibraryTable(table, kicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(text);
    CHECK(text->find("(version 7)") != std::string::npos);

    const TempDirectory dir;
    const auto path = dir.path() / "sym-lib-table";
    writeFile(path, "(sym_lib_table (version 9))");
    table.version() = 7;
    auto written = kicad::writeLibraryTable(path, table);
    REQUIRE(!written);
    CHECK(written.error().code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(readFile(path), std::string("(sym_lib_table (version 9))"));
    // The downgrade is an edit of the existing file, which keeps its layout...
    REQUIRE_OK(kicad::writeLibraryTable(path, table, kicad::WriteOptions{.allowVersionDowngrade = true}));
    CHECK_EQ(readFile(path), std::string("(sym_lib_table (version 7))"));
    // ...unless a reformat is asked for.
    REQUIRE_OK(kicad::writeLibraryTable(path, table, kicad::WriteOptions{.normalize = true}));
    CHECK_EQ(readFile(path), std::string("(sym_lib_table\n  (version 7)\n)\n"));
}

TEST_CASE("library table: files") {
    const TempDirectory dir;
    const auto path = dir.path() / "fp-lib-table";
    CHECK(kicad::libraryTable::kindOf(path) == Kind::Footprint);
    CHECK(kicad::libraryTable::kindOf(dir.path() / "sym-lib-table") == Kind::Symbol);
    CHECK(!kicad::libraryTable::kindOf(dir.path() / "other"));

    auto missing = kicad::readLibraryTable(path, Kind::Footprint);
    REQUIRE(!missing);
    CHECK(missing.error().code == ErrorCode::IoError);

    auto table = kicad::LibraryTable(Kind::Footprint);
    table.rows().push_back(kicad::libraryTable::Row{.name = "R", .type = "KiCad", .uri = "${KIPRJMOD}/R.pretty"});
    REQUIRE_OK(kicad::writeLibraryTable(path, table));
    const auto reread = kicad::readLibraryTable(path, Kind::Footprint);
    REQUIRE_OK(reread);
    CHECK(*reread == table);

    const auto wrong = kicad::readLibraryTable(path, Kind::Symbol);
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidValue);
    CHECK(wrong.error().message.find("fp-lib-table") != std::string::npos);
}

TEST_CASE("library table: options strings") {
    using Map = std::map<std::string, std::string>;
    CHECK(kicad::libraryTable::parseOptions("").empty());
    CHECK(kicad::libraryTable::parseOptions("b=2|a=1") == (Map{{"a", "1"}, {"b", "2"}}));
    CHECK(kicad::libraryTable::parseOptions("  flag||x=1=2| y=") == (Map{{"flag", ""}, {"x", "1=2"}, {"y", ""}}));
    CHECK(kicad::libraryTable::parseOptions("a=1|a=2") == (Map{{"a", "2"}}));
    CHECK(kicad::libraryTable::parseOptions("p=a\\|b|q=c\\d|r= ") == (Map{{"p", "a|b"}, {"q", "c\\d"}, {"r", " "}}));
    CHECK(kicad::libraryTable::parseOptions("   |\t") == Map{});

    const auto text = kicad::libraryTable::formatOptions(Map{{"z", ""}, {"a", "x|y"}, {"B", "1"}});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("B=1|a=x\\|y|z"));

    // Formatting then parsing is the identity whenever formatting succeeds.
    const Map samples{{"a", "x\\|y"}, {"b|c", "="}, {"d", "\\"}};
    const auto sampleText = kicad::libraryTable::formatOptions(samples);
    REQUIRE_OK(sampleText);
    CHECK(kicad::libraryTable::parseOptions(*sampleText) == samples);

    CHECK(!kicad::libraryTable::formatOptions(Map{{"", "x"}}));
    CHECK(!kicad::libraryTable::formatOptions(Map{{" a", "x"}}));
    CHECK(!kicad::libraryTable::formatOptions(Map{{"a=b", "x"}}));
    CHECK(!kicad::libraryTable::formatOptions(Map{{"a", "x\\"}, {"b", ""}}));
    CHECK(!kicad::libraryTable::formatOptions(Map{{"a\\", ""}, {"b", ""}}));
    CHECK(!kicad::libraryTable::formatOptions(Map{{"a\\", "v"}, {"b", ""}}));
    CHECK(kicad::libraryTable::formatOptions(Map{{"a", ""}, {"b\\", "x\\"}}));  // the last entry may
    CHECK(kicad::libraryTable::formatOptions(Map{{"a", "x\\y"}, {"b", ""}}));
}

TEST_CASE("library table: variables") {
    const std::map<std::string, std::string> vars{{"KIPRJMOD", "/proj"}, {"LIB", "/l"}, {"SELF", "${LIB}"}};
    auto expanded = kicad::libraryTable::expandUri("${KIPRJMOD}/a/$(LIB)/${SELF}", vars);
    CHECK_EQ(expanded.text, std::string("/proj/a//l/${LIB}"));
    CHECK(expanded.unresolved.empty());

    expanded = kicad::libraryTable::expandUri("${MISSING}/$(MISSING)/${kiprjmod}/$x/${}/${open", vars);
    CHECK_EQ(expanded.text, std::string("${MISSING}/$(MISSING)/${kiprjmod}/$x/${}/${open"));
    CHECK(expanded.unresolved == (std::vector<std::string>{"MISSING", "kiprjmod"}));
}

TEST_CASE("library table: resolving global and project tables") {
    const TempDirectory dir;
    const auto global = dir.path() / "config" / "fp-lib-table";
    const auto project = dir.path() / "project" / "fp-lib-table";
    writeFile(global, fpTable(row("Shared", "KiCad", "${LIBS}/Shared.pretty") + row("Masked", "KiCad", "/g.pretty") + row("Old", "Legacy", "/old.mod") +
                              row("Nested", "Table", "extra/fp-lib-table") + row("Off", "Table", "missing-table", "(disabled)") +
                              row("Quiet", "table", "${KIPRJMOD}/quiet-table", "(hidden)")));
    writeFile(dir.path() / "config" / "extra" / "fp-lib-table",
              fpTable(row("FromNested", "KiCad", "/n.pretty") + row("NestedOff", "KiCad", "/no.pretty", "(disabled)")));
    writeFile(dir.path() / "project" / "quiet-table", fpTable(row("QuietLib", "KiCad", "/q.pretty") + row("QuietOff", "KiCad", "/qo.pretty", "(disabled)")));
    writeFile(project, fpTable(row("Local", "KiCad", "${KIPRJMOD}/Local.pretty") + row("Masked", "KiCad", "${NOPE}/p.pretty", "(disabled)") +
                               row("Unknown", "KiCad", "${NOPE}/u.pretty")));

    const auto result = kicad::resolveLibraryTables(Kind::Footprint, global, project, kicad::libraryTable::ResolveOptions{.variables = {{"LIBS", "/libs"}}});
    REQUIRE_OK(result);
    CHECK(result->diagnostics.empty());
    std::vector<std::string> names;
    for (const auto& library : result->value.libraries) {
        names.push_back(library.nickname());
    }
    CHECK(names == (std::vector<std::string>{"Shared", "Masked", "Old", "FromNested", "NestedOff", "QuietLib", "QuietOff", "Local", "Unknown"}));
    const auto& libs = result->value;
    CHECK_EQ(libs.find("Shared")->uri.text, std::string("/libs/Shared.pretty"));
    CHECK(libs.find("Shared")->availability == kicad::libraryTable::Availability::Available);
    CHECK(libs.find("Shared")->scope == kicad::libraryTable::Scope::Global);
    CHECK(libs.find("Shared")->table == global);
    // The project row masks the global one although it is disabled.
    CHECK(libs.find("Masked")->scope == kicad::libraryTable::Scope::Project);
    CHECK(libs.find("Masked")->availability == kicad::libraryTable::Availability::Disabled);
    CHECK(libs.find("Old")->availability == kicad::libraryTable::Availability::UnsupportedType);
    CHECK(libs.find("FromNested")->table == dir.path() / "config" / "extra" / "fp-lib-table");
    CHECK(!libs.find("FromNested")->hidden);
    CHECK(libs.find("NestedOff")->availability == kicad::libraryTable::Availability::Disabled);
    // A hidden nested table contributes all its rows, hidden.
    CHECK(libs.find("QuietLib")->hidden);
    CHECK(libs.find("QuietOff")->hidden);
    CHECK(libs.find("QuietOff")->availability == kicad::libraryTable::Availability::Disabled);
    CHECK(libs.find("Nested") == nullptr && libs.find("Quiet") == nullptr);
    const auto kiprjmod = fs::absolute(dir.path() / "project").generic_string();
    CHECK_EQ(libs.find("Local")->uri.text, kiprjmod + "/Local.pretty");
    CHECK(libs.find("Unknown")->availability == kicad::libraryTable::Availability::UnresolvedVariable);
    CHECK(libs.find("Unknown")->uri.unresolved == std::vector<std::string>{"NOPE"});

    // Either table may be absent.
    const auto onlyProject = kicad::resolveLibraryTables(Kind::Footprint, std::nullopt, project);
    REQUIRE_OK(onlyProject);
    CHECK(onlyProject->value.libraries.size() == 3);
    const auto none = kicad::resolveLibraryTables(Kind::Footprint, std::nullopt, std::nullopt);
    REQUIRE_OK(none);
    CHECK(none->value.libraries.empty());
}

TEST_CASE("library table: resolution problems") {
    const TempDirectory dir;
    const kicad::libraryTable::ResolveOptions lenient{.validation = kicad::Validation::Lenient};

    // A cycle through nested tables.
    const auto a = dir.path() / "a" / "sym-lib-table";
    const auto b = dir.path() / "b" / "sym-lib-table";
    const auto symTable = [](const std::string& rows) {
        return "(sym_lib_table (version 7)\n" + rows + ")\n";
    };
    writeFile(a, symTable(row("ToB", "Table", "../b/sym-lib-table") + row("LibA", "KiCad", "/a.kicad_sym")));
    writeFile(b, symTable(row("ToA", "Table", "../a/sym-lib-table") + row("LibB", "KiCad", "/b.kicad_symdir")));
    auto strict = kicad::resolveLibraryTables(Kind::Symbol, a, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
    CHECK(strict.error().message.find("cycle") != std::string::npos);
    auto relaxed = kicad::resolveLibraryTables(Kind::Symbol, a, std::nullopt, lenient);
    REQUIRE_OK(relaxed);
    CHECK(relaxed->diagnostics.size() == 1);
    CHECK(relaxed->value.libraries.size() == 2);

    // A nickname defined twice in one scope, across tables.
    const auto c = dir.path() / "c" / "sym-lib-table";
    writeFile(c, symTable(row("Dup", "KiCad", "/1.kicad_sym") + row("Sub", "Table", "sub") + row("Other", "KiCad", "/o.kicad_sym")));
    writeFile(dir.path() / "c" / "sub", symTable(row("Dup", "KiCad", "/2.kicad_sym")));
    strict = kicad::resolveLibraryTables(Kind::Symbol, c, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    relaxed = kicad::resolveLibraryTables(Kind::Symbol, c, std::nullopt, lenient);
    REQUIRE_OK(relaxed);
    REQUIRE(relaxed->value.libraries.size() == 2);
    CHECK(relaxed->value.libraries[0].nickname() == "Dup");  // first position, later definition
    CHECK_EQ(relaxed->value.libraries[0].uri.text, std::string("/2.kicad_sym"));

    // A missing nested table, and one named through an undefined variable.
    const auto d = dir.path() / "d" / "sym-lib-table";
    writeFile(d, symTable(row("Gone", "Table", "nowhere") + row("Var", "Table", "${UNDEFINED}/t") + row("Kept", "KiCad", "/k.kicad_sym")));
    strict = kicad::resolveLibraryTables(Kind::Symbol, std::nullopt, d);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::IoError);
    relaxed = kicad::resolveLibraryTables(Kind::Symbol, std::nullopt, d, lenient);
    REQUIRE_OK(relaxed);
    CHECK(relaxed->diagnostics.size() == 2);
    CHECK(relaxed->value.libraries.size() == 1);

    // A disabled row passed through a visible nested project table masks a
    // usable global library.
    const auto g = dir.path() / "g" / "sym-lib-table";
    const auto p = dir.path() / "p" / "sym-lib-table";
    writeFile(g, symTable(row("Before", "KiCad", "/b.kicad_sym") + row("G", "KiCad", "/g.kicad_sym")));
    writeFile(p, symTable(row("Child", "Table", "child")));
    writeFile(dir.path() / "p" / "child", symTable(row("G", "KiCad", "/p.kicad_sym", "(disabled)")));
    const auto masked = kicad::resolveLibraryTables(Kind::Symbol, g, p);
    REQUIRE_OK(masked);
    REQUIRE(masked->value.libraries.size() == 2);
    CHECK(masked->value.libraries[1].nickname() == "G");  // in the global row's position
    CHECK(masked->value.libraries[1].scope == kicad::libraryTable::Scope::Project);
    CHECK(masked->value.libraries[1].availability == kicad::libraryTable::Availability::Disabled);

    // A nested table of the wrong kind.
    const auto e = dir.path() / "e" / "sym-lib-table";
    writeFile(e, symTable(row("Fp", "Table", "fp-lib-table")));
    writeFile(dir.path() / "e" / "fp-lib-table", fpTable(""));
    strict = kicad::resolveLibraryTables(Kind::Symbol, e, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
}
