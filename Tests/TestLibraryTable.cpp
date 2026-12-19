/// @file
/// Library tables (fp-lib-table, sym-lib-table).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LibraryTable/Options.hpp"
#include "QiCad/LibraryTable/Resolution.hpp"
#include "QiCad/LibraryTable/Row.hpp"
#include "QiCad/LibraryTable/Variables.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::libraryTable::Kind;

    /// A fresh, empty directory removed when the test ends.
    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("qicad_lib_table_test_" + std::to_string(counter()++));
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

    std::string footprintTable(const std::string& rows) {
        return "(fp_lib_table\n  (version 7)\n" + rows + ")\n";
    }

    qicad::ErrorCode parseError(std::string_view text, Kind kind = Kind::Footprint) {
        auto result = qicad::LibraryTable::parse(text, kind);
        REQUIRE(!result);
        return result.error().code;
    }

}  // namespace

TEST_CASE("library table: reads a footprint table") {
    const auto table = qicad::LibraryTable::parse(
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
    const auto table = qicad::LibraryTable::parse(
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
    const auto empty = qicad::LibraryTable::parse("\xEF\xBB\xBF\t(fp_lib_table\r\n)\n ", Kind::Footprint);
    REQUIRE_OK(empty);
    CHECK(empty->rows().empty());
}

TEST_CASE("library table: properties in any order, repeated ones replace") {
    const auto table = qicad::LibraryTable::parse("(fp_lib_table (lib (hidden)(uri u1)(name A)(type KiCad)(uri u2)(hidden)(descr d)))", Kind::Footprint);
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
        const auto table = qicad::LibraryTable::parse(text, Kind::Footprint);
        REQUIRE_OK(table);
        CHECK(!table->version());
    }
    const auto quoted = qicad::LibraryTable::parse("(fp_lib_table (version \"6\"))", Kind::Footprint);
    REQUIRE_OK(quoted);
    CHECK(quoted->version() == 6);
    const auto newer = qicad::LibraryTable::parse("(fp_lib_table (version 8))", Kind::Footprint);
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

    const auto located = qicad::LibraryTable::parse("(fp_lib_table\n  (lib (name a)\n (bogus)))", Kind::Footprint);
    REQUIRE(!located);
    CHECK(located.error().message.starts_with("line 3, column 3:"));
}

TEST_CASE("library table: semantic checks, strict and lenient") {
    const std::string missing = footprintTable("  (lib (name A)(type KiCad))\n");
    auto strict = qicad::LibraryTable::parse(missing, Kind::Footprint);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    auto lenient = qicad::LibraryTable::parse(missing, Kind::Footprint, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.size() == 1);
    CHECK(!lenient->value.rows()[0].uri);

    const std::string duplicate = footprintTable(row("A", "KiCad", "a.pretty") + row("A", "KiCad", "b.pretty"));
    strict = qicad::LibraryTable::parse(duplicate, Kind::Footprint);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    lenient = qicad::LibraryTable::parse(duplicate, Kind::Footprint, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    REQUIRE(lenient->diagnostics.size() == 1);
    CHECK(lenient->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(lenient->value.rows().size() == 2);
    CHECK(lenient->value.find("A")->uri == "b.pretty");  // the later one is used

    // Names differing only by case are distinct; nicknames are not checked
    // for canonical form when read.
    CHECK(qicad::LibraryTable::parse(footprintTable(row("A", "KiCad", "a") + row("a", "KiCad", "b") + row("x:y", "KiCad", "c")), Kind::Footprint));
}

TEST_CASE("library table: canonical writing") {
    auto table = qicad::LibraryTable(Kind::Footprint);
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) {
        m.addRow(qicad::libraryTable::Row{
            .name = "R",
            .type = "kicad",
            .uri = "${KIPRJMOD}\\libs\\R.pretty",
            .options = "",
            .description = "say \"hi\"\n\tC:\\",
            .hidden = true,
            .disabled = true});
    }));
    REQUIRE_OK(table.transaction(
        "Edit", [&](auto& m) { m.addRow(qicad::libraryTable::Row{.name = "Web", .type = "HTTP", .uri = "a\\b", .options = "k=v", .description = ""}); }));
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) {
        m.addRow(qicad::libraryTable::Row{.name = "More", .type = "TABLE", .uri = "sub\\fp-lib-table", .options = "", .description = ""});
    }));
    const auto text = table.serialize();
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
    const auto reread = qicad::LibraryTable::parse(*text, Kind::Footprint);
    REQUIRE_OK(reread);
    REQUIRE(reread->rows().size() == 3);
    CHECK(reread->rows()[0].description == table.rows()[0].description);
    CHECK(reread->rows()[1].uri == "a/b");  // every URI is written with forward slashes
    CHECK(reread->rows()[2].type == "Table");

    // Symbol types are exact: "kicad" is some other backend, kept as is.
    auto symbols = qicad::LibraryTable(Kind::Symbol);
    REQUIRE_OK(symbols.transaction(
        "Edit", [&](auto& m) { m.addRow(qicad::libraryTable::Row{.name = "S", .type = "kicad", .uri = "x\\y.kicad_sym", .options = "", .description = ""}); }));
    const auto symbolText = symbols.serialize();
    REQUIRE_OK(symbolText);
    CHECK(symbolText->starts_with("(sym_lib_table\n"));
    CHECK(test::flat(*symbolText).find("(type \"kicad\") (uri \"x/y.kicad_sym\")") != std::string::npos);
}

TEST_CASE("library table: round trip keeps rows") {
    const std::string text = footprintTable(row("B", "KiCad", "/b.pretty", "(hidden)") + row("A", "Legacy", "/a.mod") +
                                            "  (lib (name C)(type Database)(uri x)(options \"a\\\\|b=c\")(descr \"d\"))\n");
    const auto table = qicad::LibraryTable::parse(text, Kind::Footprint);
    REQUIRE_OK(table);
    const auto written = table->serialize();
    REQUIRE_OK(written);
    const auto reread = qicad::LibraryTable::parse(*written, Kind::Footprint);
    REQUIRE_OK(reread);
    CHECK(*reread == *table);
    CHECK(reread->rows()[0].name == "B");  // order is kept
}

TEST_CASE("library table: strict and lenient writing") {
    auto table = qicad::LibraryTable(Kind::Footprint);
    REQUIRE_OK(table.transaction(
        "Edit", [&](auto& m) { m.addRow(qicad::libraryTable::Row{.name = "a:b", .type = "KiCad", .uri = "x", .options = "", .description = ""}); }));
    auto strict = table.serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
    const qicad::WriteOptions lenient{.validation = qicad::Validation::Lenient};
    CHECK(table.serialize(lenient));

    {
        auto changed = table.rows()[0];
        changed = qicad::libraryTable::Row{.name = std::nullopt, .type = "KiCad", .uri = "x", .options = "", .description = ""};
        REQUIRE_OK(table.transaction("Edit", [&](auto& m) { return m.replaceRow(table.rowIds()[0], changed); }));
    }
    strict = table.serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    const auto partial = table.serialize(lenient);
    REQUIRE_OK(partial);
    CHECK(test::flat(*partial).find("(lib (type \"KiCad\")") != std::string::npos);

    {
        auto changed = table.rows()[0];
        changed = qicad::libraryTable::Row{.name = "A", .type = "KiCad", .uri = "x", .options = "", .description = ""};
        REQUIRE_OK(table.transaction("Edit", [&](auto& m) { return m.replaceRow(table.rowIds()[0], changed); }));
    }
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) { m.addRow(table.rows()[0]); }));
    strict = table.serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    CHECK(table.validate().size() == 1);

    REQUIRE_OK(table.transaction("Edit", [&](auto& m) { return m.removeRow(table.rowIds().back()); }));
    {
        auto changed = table.rows()[0];
        changed.description = "\xC0";
        REQUIRE_OK(table.transaction("Edit", [&](auto& m) { return m.replaceRow(table.rowIds()[0], changed); }));
    }
    const auto bad = table.serialize(lenient);
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::InvalidEncoding);
}

TEST_CASE("library table: newer versions are not downgraded silently") {
    auto table = qicad::LibraryTable(Kind::Symbol);
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) { m.setVersion(8); }));
    auto text = table.serialize();
    REQUIRE(!text);
    CHECK(text.error().code == ErrorCode::UnsupportedVersion);
    text = table.serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(text);
    CHECK(text->find("(version 7)") != std::string::npos);

    const TempDirectory directory;
    const auto path = directory.path() / "sym-lib-table";
    writeFile(path, "(sym_lib_table (version 9))");
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) { m.setVersion(7); }));
    auto written = table.write(path);
    REQUIRE(!written);
    CHECK(written.error().code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(readFile(path), std::string("(sym_lib_table (version 9))"));
    // The downgrade is an edit of the existing file, which keeps its layout...
    REQUIRE_OK(table.write(path, qicad::WriteOptions{.allowVersionDowngrade = true}));
    CHECK_EQ(readFile(path), std::string("(sym_lib_table (version 7))"));
    // ...unless a reformat is asked for.
    REQUIRE_OK(table.write(path, qicad::WriteOptions{.normalize = true}));
    CHECK_EQ(readFile(path), std::string("(sym_lib_table\n  (version 7)\n)\n"));
}

TEST_CASE("library table: files") {
    const TempDirectory directory;
    const auto path = directory.path() / "fp-lib-table";
    CHECK(qicad::libraryTable::kindOf(path) == Kind::Footprint);
    CHECK(qicad::libraryTable::kindOf(directory.path() / "sym-lib-table") == Kind::Symbol);
    CHECK(!qicad::libraryTable::kindOf(directory.path() / "other"));

    auto missing = qicad::LibraryTable::read(path, Kind::Footprint);
    REQUIRE(!missing);
    CHECK(missing.error().code == ErrorCode::IoError);

    auto table = qicad::LibraryTable(Kind::Footprint);
    REQUIRE_OK(table.transaction("Edit", [&](auto& m) {
        m.addRow(qicad::libraryTable::Row{.name = "R", .type = "KiCad", .uri = "${KIPRJMOD}/R.pretty", .options = "", .description = ""});
    }));
    REQUIRE_OK(table.write(path));
    const auto reread = qicad::LibraryTable::read(path, Kind::Footprint);
    REQUIRE_OK(reread);
    CHECK(*reread == table);

    const auto wrong = qicad::LibraryTable::read(path, Kind::Symbol);
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidValue);
    CHECK(wrong.error().message.find("fp-lib-table") != std::string::npos);
}

TEST_CASE("library table: options strings") {
    using Map = std::map<std::string, std::string>;
    CHECK(qicad::libraryTable::parseOptions("").empty());
    CHECK(qicad::libraryTable::parseOptions("b=2|a=1") == (Map{{"a", "1"}, {"b", "2"}}));
    CHECK(qicad::libraryTable::parseOptions("  flag||x=1=2| y=") == (Map{{"flag", ""}, {"x", "1=2"}, {"y", ""}}));
    CHECK(qicad::libraryTable::parseOptions("a=1|a=2") == (Map{{"a", "2"}}));
    CHECK(qicad::libraryTable::parseOptions("p=a\\|b|q=c\\d|r= ") == (Map{{"p", "a|b"}, {"q", "c\\d"}, {"r", " "}}));
    CHECK(qicad::libraryTable::parseOptions("   |\t") == Map{});

    const auto text = qicad::libraryTable::formatOptions(Map{{"z", ""}, {"a", "x|y"}, {"B", "1"}});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("B=1|a=x\\|y|z"));

    // Formatting then parsing is the identity whenever formatting succeeds.
    const Map samples{{"a", "x\\|y"}, {"b|c", "="}, {"d", "\\"}};
    const auto sampleText = qicad::libraryTable::formatOptions(samples);
    REQUIRE_OK(sampleText);
    CHECK(qicad::libraryTable::parseOptions(*sampleText) == samples);

    CHECK(!qicad::libraryTable::formatOptions(Map{{"", "x"}}));
    CHECK(!qicad::libraryTable::formatOptions(Map{{" a", "x"}}));
    CHECK(!qicad::libraryTable::formatOptions(Map{{"a=b", "x"}}));
    CHECK(!qicad::libraryTable::formatOptions(Map{{"a", "x\\"}, {"b", ""}}));
    CHECK(!qicad::libraryTable::formatOptions(Map{{"a\\", ""}, {"b", ""}}));
    CHECK(!qicad::libraryTable::formatOptions(Map{{"a\\", "v"}, {"b", ""}}));
    CHECK(qicad::libraryTable::formatOptions(Map{{"a", ""}, {"b\\", "x\\"}}));  // the last entry may
    CHECK(qicad::libraryTable::formatOptions(Map{{"a", "x\\y"}, {"b", ""}}));
}

TEST_CASE("library table: variables") {
    const std::map<std::string, std::string> vars{{"KIPRJMOD", "/proj"}, {"LIB", "/l"}, {"SELF", "${LIB}"}};
    auto expanded = qicad::libraryTable::expandUri("${KIPRJMOD}/a/$(LIB)/${SELF}", vars);
    CHECK_EQ(expanded.text, std::string("/proj/a//l/${LIB}"));
    CHECK(expanded.unresolved.empty());

    expanded = qicad::libraryTable::expandUri("${MISSING}/$(MISSING)/${kiprjmod}/$x/${}/${open", vars);
    CHECK_EQ(expanded.text, std::string("${MISSING}/$(MISSING)/${kiprjmod}/$x/${}/${open"));
    CHECK(expanded.unresolved == (std::vector<std::string>{"MISSING", "kiprjmod"}));
}

TEST_CASE("library table: resolving global and project tables") {
    const TempDirectory directory;
    const auto global = directory.path() / "config" / "fp-lib-table";
    const auto project = directory.path() / "project" / "fp-lib-table";
    writeFile(global, footprintTable(row("Shared", "KiCad", "${LIBS}/Shared.pretty") + row("Masked", "KiCad", "/g.pretty") + row("Old", "Legacy", "/old.mod") +
                                     row("Nested", "Table", "extra/fp-lib-table") + row("Off", "Table", "missing-table", "(disabled)") +
                                     row("Quiet", "table", "${KIPRJMOD}/quiet-table", "(hidden)")));
    writeFile(directory.path() / "config" / "extra" / "fp-lib-table",
              footprintTable(row("FromNested", "KiCad", "/n.pretty") + row("NestedOff", "KiCad", "/no.pretty", "(disabled)")));
    writeFile(directory.path() / "project" / "quiet-table",
              footprintTable(row("QuietLib", "KiCad", "/q.pretty") + row("QuietOff", "KiCad", "/qo.pretty", "(disabled)")));
    writeFile(project, footprintTable(row("Local", "KiCad", "${KIPRJMOD}/Local.pretty") + row("Masked", "KiCad", "${NOPE}/p.pretty", "(disabled)") +
                                      row("Unknown", "KiCad", "${NOPE}/u.pretty")));

    const auto result = qicad::LibraryTable::resolve(Kind::Footprint, global, project, qicad::libraryTable::ResolveOptions{.variables = {{"LIBS", "/libs"}}});
    REQUIRE_OK(result);
    CHECK(result->diagnostics.empty());
    std::vector<std::string> names;
    for (const auto& library : result->value.libraries) {
        names.push_back(library.nickname());
    }
    CHECK(names == (std::vector<std::string>{"Shared", "Masked", "Old", "FromNested", "NestedOff", "QuietLib", "QuietOff", "Local", "Unknown"}));
    const auto& libs = result->value;
    CHECK_EQ(libs.find("Shared")->uri.text, std::string("/libs/Shared.pretty"));
    CHECK(libs.find("Shared")->availability == qicad::libraryTable::Availability::Available);
    CHECK(libs.find("Shared")->scope == qicad::libraryTable::Scope::Global);
    CHECK(libs.find("Shared")->table == global);
    // The project row masks the global one although it is disabled.
    CHECK(libs.find("Masked")->scope == qicad::libraryTable::Scope::Project);
    CHECK(libs.find("Masked")->availability == qicad::libraryTable::Availability::Disabled);
    CHECK(libs.find("Old")->availability == qicad::libraryTable::Availability::UnsupportedType);
    CHECK(libs.find("FromNested")->table == directory.path() / "config" / "extra" / "fp-lib-table");
    CHECK(!libs.find("FromNested")->hidden);
    CHECK(libs.find("NestedOff")->availability == qicad::libraryTable::Availability::Disabled);
    // A hidden nested table contributes all its rows, hidden.
    CHECK(libs.find("QuietLib")->hidden);
    CHECK(libs.find("QuietOff")->hidden);
    CHECK(libs.find("QuietOff")->availability == qicad::libraryTable::Availability::Disabled);
    CHECK(libs.find("Nested") == nullptr && libs.find("Quiet") == nullptr);
    const auto kiprjmod = fs::absolute(directory.path() / "project").generic_string();
    CHECK_EQ(libs.find("Local")->uri.text, kiprjmod + "/Local.pretty");
    CHECK(libs.find("Unknown")->availability == qicad::libraryTable::Availability::UnresolvedVariable);
    CHECK(libs.find("Unknown")->uri.unresolved == std::vector<std::string>{"NOPE"});

    // Either table may be absent.
    const auto onlyProject = qicad::LibraryTable::resolve(Kind::Footprint, std::nullopt, project);
    REQUIRE_OK(onlyProject);
    CHECK(onlyProject->value.libraries.size() == 3);
    const auto none = qicad::LibraryTable::resolve(Kind::Footprint, std::nullopt, std::nullopt);
    REQUIRE_OK(none);
    CHECK(none->value.libraries.empty());
}

TEST_CASE("library table: resolution problems") {
    const TempDirectory directory;
    const qicad::libraryTable::ResolveOptions lenient{.validation = qicad::Validation::Lenient};

    // A cycle through nested tables.
    const auto a = directory.path() / "a" / "sym-lib-table";
    const auto b = directory.path() / "b" / "sym-lib-table";
    const auto symTable = [](const std::string& rows) {
        return "(sym_lib_table (version 7)\n" + rows + ")\n";
    };
    writeFile(a, symTable(row("ToB", "Table", "../b/sym-lib-table") + row("LibA", "KiCad", "/a.kicad_sym")));
    writeFile(b, symTable(row("ToA", "Table", "../a/sym-lib-table") + row("LibB", "KiCad", "/b.kicad_symdir")));
    auto strict = qicad::LibraryTable::resolve(Kind::Symbol, a, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
    CHECK(strict.error().message.find("cycle") != std::string::npos);
    auto relaxed = qicad::LibraryTable::resolve(Kind::Symbol, a, std::nullopt, lenient);
    REQUIRE_OK(relaxed);
    CHECK(relaxed->diagnostics.size() == 1);
    CHECK(relaxed->value.libraries.size() == 2);

    // A nickname defined twice in one scope, across tables.
    const auto c = directory.path() / "c" / "sym-lib-table";
    writeFile(c, symTable(row("Dup", "KiCad", "/1.kicad_sym") + row("Sub", "Table", "sub") + row("Other", "KiCad", "/o.kicad_sym")));
    writeFile(directory.path() / "c" / "sub", symTable(row("Dup", "KiCad", "/2.kicad_sym")));
    strict = qicad::LibraryTable::resolve(Kind::Symbol, c, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    relaxed = qicad::LibraryTable::resolve(Kind::Symbol, c, std::nullopt, lenient);
    REQUIRE_OK(relaxed);
    REQUIRE(relaxed->value.libraries.size() == 2);
    CHECK(relaxed->value.libraries[0].nickname() == "Dup");  // first position, later definition
    CHECK_EQ(relaxed->value.libraries[0].uri.text, std::string("/2.kicad_sym"));

    // A missing nested table, and one named through an undefined variable.
    const auto d = directory.path() / "d" / "sym-lib-table";
    writeFile(d, symTable(row("Gone", "Table", "nowhere") + row("Var", "Table", "${UNDEFINED}/t") + row("Kept", "KiCad", "/k.kicad_sym")));
    strict = qicad::LibraryTable::resolve(Kind::Symbol, std::nullopt, d);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::IoError);
    relaxed = qicad::LibraryTable::resolve(Kind::Symbol, std::nullopt, d, lenient);
    REQUIRE_OK(relaxed);
    CHECK(relaxed->diagnostics.size() == 2);
    CHECK(relaxed->value.libraries.size() == 1);

    // A disabled row passed through a visible nested project table masks a
    // usable global library.
    const auto g = directory.path() / "g" / "sym-lib-table";
    const auto p = directory.path() / "p" / "sym-lib-table";
    writeFile(g, symTable(row("Before", "KiCad", "/b.kicad_sym") + row("G", "KiCad", "/g.kicad_sym")));
    writeFile(p, symTable(row("Child", "Table", "child")));
    writeFile(directory.path() / "p" / "child", symTable(row("G", "KiCad", "/p.kicad_sym", "(disabled)")));
    const auto masked = qicad::LibraryTable::resolve(Kind::Symbol, g, p);
    REQUIRE_OK(masked);
    REQUIRE(masked->value.libraries.size() == 2);
    CHECK(masked->value.libraries[1].nickname() == "G");  // in the global row's position
    CHECK(masked->value.libraries[1].scope == qicad::libraryTable::Scope::Project);
    CHECK(masked->value.libraries[1].availability == qicad::libraryTable::Availability::Disabled);

    // A nested table of the wrong kind.
    const auto e = directory.path() / "e" / "sym-lib-table";
    writeFile(e, symTable(row("Fp", "Table", "fp-lib-table")));
    writeFile(directory.path() / "e" / "fp-lib-table", footprintTable(""));
    strict = qicad::LibraryTable::resolve(Kind::Symbol, e, std::nullopt);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::InvalidValue);
}
