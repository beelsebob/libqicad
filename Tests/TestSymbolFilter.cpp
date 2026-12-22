/// @file
/// Choosing library symbols with the expression language (SymbolLibrary::filter,
/// SymbolLibrary::filterAll) and the SQLite symbol index
/// (SymbolLibrary::generateSymbolIndex), which translates what it can to SQL.
#include <sqlite3.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SymbolIndex.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::LibraryManager;
    using qicad::SymbolLibrary;
    using qicad::modification::Predicate;
    using qicad::symbolLibrary::FoundSymbol;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";

    std::string field(const std::string& name, const std::string& value) {
        return "(property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
    }

    std::string pin(const std::string& number, const std::string& name) {
        return "(pin passive line (at 0 0 0) (length 2.54) (name \"" + name + "\" " + effects + ") (number \"" + number + "\" " + effects + "))";
    }

    /// A symbol named `name` with `fields` and one body per entry of `bodies`
    /// (`UNIT_STYLE`, and its pins).
    std::string symbolText(const std::string& name, const std::string& fields, const std::vector<std::pair<std::string, std::string>>& bodies) {
        std::string out = "(symbol \"" + name + "\" (in_bom yes) (on_board yes) " + fields;
        for (const auto& [unitStyle, pins] : bodies) {
            out += " (symbol \"" + name + "_" + unitStyle + "\" " + pins + ")";
        }
        return out + ")";
    }

    std::string derivedText(const std::string& name, const std::string& parent, const std::string& fields) {
        return "(symbol \"" + name + "\" (extends \"" + parent + "\") " + fields + ")";
    }

    std::string libraryText(const std::string& symbols) {
        return "(kicad_symbol_lib (version 20261130) (generator \"test\")\n" + symbols + "\n)\n";
    }

    /// R: two pins, and a resistance; Opamp: two units of three pins, the second with a De Morgan
    /// style repeating its pins, and an unnamed pin; Child: derived from Opamp,
    /// with its own Value and a field of its own; GND: one pin named GND.
    std::string deviceText() {
        return libraryText(symbolText("R", field("Reference", "R") + field("Value", "R") + field("Footprint", "Resistor_SMD:R_0603") + field("Resistance", "4k7"),
                                      {{"1_1", pin("1", "~") + pin("2", "~")}}) +
                           symbolText("Opamp", field("Reference", "U") + field("Value", "Opamp") + field("ki_keywords", "amplifier"),
                                      {{"1_1", pin("1", "OUT") + pin("2", "-") + pin("3", "+")},
                                       {"2_1", pin("7", "OUT") + pin("6", "-") + pin("5", "+")},
                                       {"2_2", pin("7", "OUT") + pin("6", "-") + pin("5", "+")},
                                       {"0_1", pin("4", "V-") + pin("8", "V+")}}) +
                           derivedText("Child", "Opamp", field("Value", "Child") + field("MPN", "X 1")) +
                           symbolText("GND", field("Reference", "#PWR") + field("Value", "GND"), {{"0_1", pin("1", "GND")}}));
    }

    void write(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::vector<std::string> namesOf(const std::vector<const qicad::Symbol*>& symbols) {
        std::vector<std::string> out;
        for (const auto* symbol : symbols) {
            out.push_back(symbol->libraryId());
        }
        return out;
    }

    std::vector<std::string> idsOf(const std::vector<FoundSymbol>& found) {
        std::vector<std::string> out;
        for (const auto& symbol : found) {
            out.push_back(symbol.libraryId());
        }
        return out;
    }

    Predicate parsed(const std::string& text) {
        auto predicate = qicad::symbolLibrary::parseFilter(text);
        REQUIRE_OK(predicate);
        return *predicate;
    }

    /// Two search roots: A (Device, and a Power directory library) and B
    /// (Connector), and the index's path.
    struct Fixture {
        fs::path root;
        fs::path index;

        explicit Fixture(const std::string& test) : root(fs::temp_directory_path() / ("qicad_symbol_filter_" + test)), index(root / "index" / "symbolIndex.sqlite") {
            fs::remove_all(root);
            write(root / "A" / "Device.kicad_sym", deviceText());
            write(root / "A" / "Power.kicad_symdir" / "VCC.kicad_sym",
                  libraryText(symbolText("VCC", field("Reference", "#PWR") + field("Value", "VCC"), {{"0_1", pin("1", "VCC")}})));
            write(root / "B" / "Connector.kicad_sym",
                  libraryText(symbolText("Conn_01x02", field("Reference", "J") + field("Value", "Conn_01x02"), {{"1_1", pin("1", "Pin_1") + pin("2", "Pin_2")}})));
        }

        ~Fixture() {
            std::error_code ignored;
            fs::remove_all(root, ignored);
        }

        [[nodiscard]] LibraryManager manager() const {
            LibraryManager out(std::vector<fs::path>{root / "A", root / "B"});
            out.setSymbolIndexPath(index);
            return out;
        }
    };

    /// Runs `sql` on the database at `path`.
    void runSql(const fs::path& path, const char* sql) {
        sqlite3* db = nullptr;
        REQUIRE(sqlite3_open_v2(path.string().c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close_v2(db);
    }

    /// The `valid` row of the index at `path`.
    std::string validity(const fs::path& path) {
        sqlite3* db = nullptr;
        REQUIRE(sqlite3_open_v2(path.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
        sqlite3_stmt* statement = nullptr;
        REQUIRE(sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key = 'valid'", -1, &statement, nullptr) == SQLITE_OK);
        std::string out;
        if (sqlite3_step(statement) == SQLITE_ROW) {
            out = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
        }
        sqlite3_finalize(statement);
        sqlite3_close_v2(db);
        return out;
    }

    /// The symbols `libraries` gives for `text`.
    std::vector<std::string> filtered(const std::string& text, const LibraryManager& libraries) {
        auto found = SymbolLibrary::filterAll(parsed(text), libraries);
        REQUIRE_OK(found);
        return idsOf(*found);
    }

    /// Predicates whose results the index must give as reading the libraries
    /// does: some all SQL, some partly, some not at all.
    const std::vector<std::string> samplePredicates{
        "true",
        "false",
        "@library == 'Device'",
        "@name == 'R' || @name == 'VCC'",
        "@symbol == 'Power:VCC'",
        "@symbol != 'Power:VCC' && !(@library == 'Connector')",
        "@extends == 'Opamp'",
        "@extends == null",
        "@extends != null",
        "@power",
        "!@power",
        "@power == false",
        "@pinCount == 2",
        "2 == @pinCount",
        "@pinCount == 8 && @library == 'Device'",
        "@pinCount >= 2 && @pinCount < 8",
        "3 > @pinCount",
        "@pinCount == 2.0",
        "@pinCount == 8.5",
        "contains(@pinNames, 'GND') || contains(@pinNames, 'VCC')",
        "contains(@pinNumbers, '8')",
        "pinName('7') == 'OUT'",
        "pinName(7) == 'OUT'",
        "pinName('1') == ''",
        "pinName('9') == ''",
        "$(Value) == 'Child'",
        "$$(Value) === 'Child'",
        "'Child' == $(Value)",
        "$(ki_keywords) == 'amplifier'",
        "$(MPN) == 'X 1'",
        "$(MPN) == ''",
        "$(MPN) != ''",
        "$(Footprint) == 'Resistor_SMD:R_0603'",
        "@library == 'Connector' && (pinName('2') == 'Pin_2' || $(Value) == 'nothing')",
        "$(Reference) == '#PWR' && (@library == 'Power' || @library == 'Device')",
        // Partly SQL, partly the evaluator's.
        "@library == 'Device' && $(Value) ~~ 'O.*'",
        "@library == 'Device' && $(Value) ~~ 'O.*' && @pinCount == 8",
        "$(Value) ~~ '.*C.*' || @pinCount == 1",
        "!($(Reference) ~~ '#.*')",
        "isNumeric($(Resistance)) && number($(Resistance)) == 4700",
        "$(Resistance) == 4700",
        "$(Resistance) == '4k7' && $(Resistance) == 4.7e3",
        "containsMatching(@pinNames, {name -> name ~~ 'V.*'})",
        "length(filter(@pinNumbers, {number -> number == '1'})) == 1",
        "@symbol ++ '/' ++ $(Value) == 'Device:Opamp/Opamp'",
        "number(string(@pinCount)) * 2 == 16",
        "!@power && @pinCount > 2 || $(Value) == 'VCC'",
    };

}  // namespace

TEST_CASE("symbol filter: the language of library symbols") {
    const auto& language = qicad::symbolLibrary::filterLanguage();
    for (const char* attribute : {"library", "name", "symbol", "extends", "power", "pinCount", "pinNames", "pinNumbers"}) {
        const auto found = language.attribute(attribute);
        REQUIRE(found.has_value());
        CHECK(!found->settable);
    }
    CHECK(language.function("pinName") != nullptr);
    CHECK(language.fields);
    for (const auto& text : samplePredicates) {
        CHECK(qicad::symbolLibrary::parseFilter(text).has_value());
    }
    // What is not of the language.
    const auto unknown = qicad::symbolLibrary::parseFilter("@layer == 'F.Cu'");
    REQUIRE(!unknown.has_value());
    CHECK(unknown.error().code == ErrorCode::InvalidArgument);
    CHECK(qicad::symbolLibrary::parseFilter("connectedNets() == []").error().code == ErrorCode::InvalidArgument);
    CHECK(qicad::symbolLibrary::parseFilter("@library ==").error().code == ErrorCode::InvalidSyntax);
    // A number is no predicate.
    auto library = SymbolLibrary::parse(deviceText());
    REQUIRE_OK(library);
    CHECK(!library->filter(qicad::modification::ConstantExpression(1.0)).has_value());
}

TEST_CASE("symbol filter: what becomes SQL") {
    const auto translated = [](const std::string& text) { return qicad::detail::translatePredicate(parsed(text)); };
    // Simple comparisons, and their conjunctions, disjunctions and negations, are SQL alone.
    for (const std::string text : {"@library == 'Device'", "@name == 'R' || !(@symbol == 'Device:R')", "@pinCount >= 2 && @pinCount != 3",
                                   "contains(@pinNames, 'GND')", "pinName('7') == 'OUT'", "$(Value) == 'R' && $(MPN) == ''", "@extends == null",
                                   "@power", "true", "'x' == $(Value)"}) {
        const auto sql = translated(text);
        CHECK(sql.evaluated.empty());
        if (!sql.evaluated.empty()) {
            test::fail(__FILE__, __LINE__, "left to the evaluator: " + text);
        }
    }
    CHECK_EQ(translated("@library == 'Device' && @pinCount == 2").sql, std::string("((l.name = ?) AND (s.pinCount = ?))"));
    CHECK_EQ(translated("@library == 'Device' && @pinCount == 2").bindings.size(), std::size_t{2});
    // The rest is the evaluator's: a conjunction whole, beside its operands before the first that is not SQL.
    for (const std::string text : {"$(Value) ~~ 'R.*'", "$(Value) == 4700", "@pinCount == 2.5", "containsMatching(@pinNames, {n -> n == 'x'})",
                                   "$(Value)", "@library == 'Device' || $(Value) ~~ 'x'"}) {
        const auto sql = translated(text);
        CHECK_EQ(sql.evaluated.size(), std::size_t{1});
        CHECK(sql.evaluated.front() == parsed(text));
        CHECK(sql.bindings.empty());
    }
    const auto mixed = translated("@library == 'Device' && $(Value) ~~ 'O.*' && @pinCount == 8");
    CHECK_EQ(mixed.sql, std::string("((l.name = ?) AND qicad_matches(0, s.id, l.name, s.name, s.extends, s.power, s.pinCount))"));
    CHECK_EQ(mixed.bindings.size(), std::size_t{1});
    REQUIRE(mixed.evaluated.size() == 1);
    CHECK(mixed.evaluated.front() == parsed("@library == 'Device' && $(Value) ~~ 'O.*' && @pinCount == 8"));
    // Nothing before the first operand the evaluator takes goes beside it.
    const auto first = translated("$(Value) ~~ 'O.*' && @library == 'Device'");
    CHECK(first.bindings.empty());
    CHECK_EQ(first.evaluated.size(), std::size_t{1});
}

TEST_CASE("symbol filter: the symbols of one library") {
    auto library = SymbolLibrary::parse(deviceText());
    REQUIRE_OK(library);
    const auto names = [&](const std::string& text, std::string_view libraryName = "Device") {
        auto found = library->filter(parsed(text), libraryName);
        REQUIRE_OK(found);
        return namesOf(*found);
    };
    using Names = std::vector<std::string>;

    CHECK((names("true") == Names{"R", "Opamp", "Child", "GND"}));
    CHECK((names("@library == 'Device'") == Names{"R", "Opamp", "Child", "GND"}));
    CHECK((names("@library == 'Device'", "") == Names{}));
    CHECK((names("@name == 'Opamp'") == Names{"Opamp"}));
    CHECK((names("@symbol == 'Device:Opamp'") == Names{"Opamp"}));
    CHECK((names("@name ~~ 'opamp|r'") == Names{}));
    CHECK((names("@name ~~ 'O.*|R'") == Names{"R", "Opamp"}));
    CHECK((names("@extends == 'Opamp'") == Names{"Child"}));
    CHECK((names("@extends == null") == Names{"R", "Opamp", "GND"}));
    // Pins are counted by number, across units and styles; a derived symbol has its root's.
    CHECK((names("@pinCount == 2") == Names{"R"}));
    CHECK((names("@pinCount == 8") == Names{"Opamp", "Child"}));
    CHECK((names("@pinCount < 3") == Names{"R", "GND"}));
    CHECK((names("pinName('7') == 'OUT'") == Names{"Opamp", "Child"}));
    CHECK((names("pinName(4) == 'V-'") == Names{"Opamp", "Child"}));
    // An unnamed pin's name is empty, as is that of a pin there is not.
    CHECK((names("pinName('1') == ''") == Names{"R"}));
    CHECK((names("pinName('9') == '' && @pinCount > 0") == Names{"R", "Opamp", "Child", "GND"}));
    CHECK((names("contains(@pinNames, 'GND')") == Names{"GND"}));
    CHECK((names("length(@pinNames) == 11") == Names{"Opamp", "Child"}));
    CHECK((names("containsMatching(@pinNames, {name -> name ~~ 'V.'})") == Names{"Opamp", "Child"}));
    // Fields: the derived symbol overrides Value, inherits the rest, and adds its own.
    CHECK((names("$(Value) == 'Opamp'") == Names{"Opamp"}));
    CHECK((names("$(Value) == 'Child'") == Names{"Child"}));
    CHECK((names("$(ki_keywords) == 'amplifier'") == Names{"Opamp", "Child"}));
    CHECK((names("$(MPN) == 'X 1'") == Names{"Child"}));
    CHECK((names("$(Reference) == 'U' && $(Value) == 'Opamp'") == Names{"Opamp"}));
    CHECK((names("$(Reference) == 'R' || $(Reference) == '#PWR'") == Names{"R", "GND"}));
    // Values read as numbers, in SI and RKM notation.
    CHECK((names("$(Resistance) == 4700") == Names{"R"}));
    CHECK((names("isNumeric($(Resistance)) && number($(Resistance)) > 1000") == Names{"R"}));
    // Symbols are given as stored.
    auto child = library->filter(parsed("@name == 'Child'"));
    REQUIRE_OK(child);
    REQUIRE(child->size() == 1);
    CHECK(child->front() == library->find("Child"));

    // A predicate that cannot be worked out on a symbol fails, naming it.
    const auto failed = library->filter(parsed("number($(Reference)) > 1"), "Device");
    REQUIRE(!failed.has_value());
    CHECK(failed.error().message.starts_with("Device:R: "));

    // A derived symbol whose parent is missing is read as stored (which only lenient reading lets through).
    qicad::ReadOptions lenient;
    lenient.validation = qicad::Validation::Lenient;
    auto orphaned = SymbolLibrary::parse(libraryText(derivedText("Orphan", "Missing", field("Value", "O"))), lenient);
    REQUIRE_OK(orphaned);
    auto orphans = orphaned->value.filter(parsed("$(Value) == 'O' && @pinCount == 0 && @extends == 'Missing'"));
    REQUIRE_OK(orphans);
    CHECK((namesOf(*orphans) == Names{"Orphan"}));
}

TEST_CASE("symbol filter: every library, from the index or read") {
    const Fixture fixture("all");
    const LibraryManager manager = fixture.manager();
    using Ids = std::vector<std::string>;

    // A manager with no index path reads the libraries: in library order and then name order.
    LibraryManager unindexed(std::vector<fs::path>{fixture.root / "A", fixture.root / "B"});
    CHECK(!unindexed.symbolIndexPath());
    CHECK((filtered("true", unindexed) == Ids{"Device:Child", "Device:GND", "Device:Opamp", "Device:R", "Power:VCC", "Connector:Conn_01x02"}));
    CHECK((filtered("@pinCount == 2", unindexed) == Ids{"Device:R", "Connector:Conn_01x02"}));
    const auto vcc = SymbolLibrary::filterAll(parsed("contains(@pinNames, 'VCC')"), unindexed);
    REQUIRE_OK(vcc);
    REQUIRE(vcc->size() == 1);
    CHECK(vcc->front() == (FoundSymbol{"Power", fixture.root / "A" / "Power.kicad_symdir", "VCC"}));
    std::vector<Ids> read;
    for (const auto& text : samplePredicates) {
        read.push_back(filtered(text, unindexed));
    }
    CHECK(!fs::exists(fixture.index));
    const auto refused = SymbolLibrary::generateSymbolIndex(unindexed);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == ErrorCode::InvalidArgument);

    // With no index yet, the first search makes one.
    CHECK((filtered("@pinCount == 2", manager) == Ids{"Device:R", "Connector:Conn_01x02"}));
    REQUIRE(fs::is_regular_file(fixture.index));
    CHECK_EQ(validity(fixture.index), std::string("1"));
    const auto written = SymbolLibrary::generateSymbolIndex(manager);
    REQUIRE_OK(written);
    CHECK(*written == fixture.index);
    // Nothing is left beside it.
    CHECK(std::ranges::distance(fs::directory_iterator(fixture.index.parent_path())) == 1);

    // The index gives what reading the libraries gave, to a manager that has read nothing.
    const LibraryManager fresh = fixture.manager();
    for (std::size_t i = 0; i < samplePredicates.size(); ++i) {
        const auto indexed = qicad::detail::searchSymbolIndex(fixture.index, parsed(samplePredicates[i]), fresh);
        REQUIRE(indexed.has_value());
        REQUIRE_OK(*indexed);
        CHECK(idsOf(**indexed) == read[i]);
        if (idsOf(**indexed) != read[i]) {
            test::fail(__FILE__, __LINE__, "differs from reading the libraries: " + samplePredicates[i]);
        }
    }

    // A predicate that cannot be worked out on a symbol fails on the first, either way.
    const auto failing = parsed("number($(Reference)) > 1");
    const auto fromIndex = SymbolLibrary::filterAll(failing, fresh);
    const auto fromReading = SymbolLibrary::filterAll(failing, unindexed);
    REQUIRE(!fromIndex.has_value());
    REQUIRE(!fromReading.has_value());
    CHECK(fromIndex.error() == fromReading.error());
    CHECK(fromIndex.error().message.starts_with("Device:Child: "));
    // But not on those it need not be worked out on, SQL or not.
    CHECK((filtered("@pinCount == 99 && number($(Reference)) > 1", fresh) == Ids{}));
    CHECK((filtered("isNumeric($(Reference)) && number($(Reference)) > 1", fresh) == Ids{}));
    CHECK(!SymbolLibrary::filterAll(parsed("number($(Reference)) > 1 && @pinCount == 99"), fresh).has_value());
    // What is not of the language fails before anything is read.
    CHECK(!SymbolLibrary::filterAll(qicad::modification::ConstantExpression(1.0), fresh).has_value());

    // It is the index that is searched, by SQL and by the evaluator: what is changed in it is what is found.
    runSql(fixture.index, "UPDATE symbols SET name = 'Resistor' WHERE name = 'R'");
    runSql(fixture.index, "UPDATE fields SET value = 'Changed' WHERE value = 'Opamp'");
    runSql(fixture.index, "UPDATE pins SET name = 'Changed' WHERE name = 'GND'");
    CHECK((filtered("@name == 'Resistor'", fresh) == Ids{"Device:Resistor"}));
    CHECK((filtered("$(Value) == 'Changed'", fresh) == Ids{"Device:Opamp"}));
    CHECK((filtered("$(Value) ~~ 'Chan.*'", fresh) == Ids{"Device:Opamp"}));
    CHECK((filtered("containsMatching(@pinNames, {name -> name ~~ 'Chan.*'})", fresh) == Ids{"Device:GND"}));
    CHECK((filtered("@library == 'Device' && @name ~~ 'Res.*'", fresh) == Ids{"Device:Resistor"}));

    // A manager of other search paths makes the index again for its own.
    LibraryManager other(std::vector<fs::path>{fixture.root / "A"});
    other.setSymbolIndexPath(fixture.index);
    CHECK((filtered("@library == 'Connector' || @name == 'R'", other) == Ids{"Device:R"}));
    runSql(fixture.index, "UPDATE symbols SET name = 'OtherR' WHERE name = 'R'");
    CHECK((filtered("@name == 'OtherR'", other) == Ids{"Device:OtherR"}));
    // And back again.
    CHECK((filtered("@name == 'OtherR' || @name == 'Resistor'", fresh) == Ids{}));
    CHECK((filtered("@library == 'Connector'", fresh) == Ids{"Connector:Conn_01x02"}));

    // Generating it replaces it.
    runSql(fixture.index, "UPDATE symbols SET name = 'Resistor' WHERE name = 'R'");
    REQUIRE_OK(SymbolLibrary::generateSymbolIndex(manager));
    CHECK((filtered("@name == 'Resistor'", fresh) == Ids{}));
}

TEST_CASE("symbol filter: an index that no longer applies is made again") {
    const Fixture fixture("stale");
    using Ids = std::vector<std::string>;
    REQUIRE_OK(SymbolLibrary::generateSymbolIndex(fixture.manager()));
    const auto tampered = [&] {
        REQUIRE_OK(SymbolLibrary::generateSymbolIndex(fixture.manager()));
        runSql(fixture.index, "UPDATE symbols SET name = 'Indexed' WHERE name = 'R'");
        return filtered("@name == 'Indexed'", fixture.manager()) == Ids{"Device:Indexed"};
    };
    // Whether the index applies, so that a search uses it as it is.
    const auto current = [&] { return qicad::detail::searchSymbolIndex(fixture.index, parsed("true"), fixture.manager()).has_value(); };
    const auto later = [](const fs::path& path) { fs::last_write_time(path, fs::last_write_time(path) + std::chrono::seconds(2)); };

    // A library changed since.
    REQUIRE(tampered());
    write(fixture.root / "A" / "Device.kicad_sym", deviceText() + "\n");
    CHECK((filtered("@name == 'Indexed'", fixture.manager()) == Ids{}));
    CHECK((filtered("@name == 'R'", fixture.manager()) == Ids{"Device:R"}));
    CHECK(current());

    // A member of a directory library changed, added or removed.
    REQUIRE(tampered());
    later(fixture.root / "A" / "Power.kicad_symdir" / "VCC.kicad_sym");
    CHECK((filtered("@name == 'Indexed'", fixture.manager()) == Ids{}));
    CHECK(current());
    REQUIRE(tampered());
    write(fixture.root / "A" / "Power.kicad_symdir" / "VDD.kicad_sym",
          libraryText(symbolText("VDD", field("Reference", "#PWR") + field("Value", "VDD"), {{"0_1", pin("1", "VDD")}})));
    CHECK((filtered("contains(@pinNames, 'VDD')", fixture.manager()) == Ids{"Power:VDD"}));
    CHECK(current());

    // A library added, or removed.
    REQUIRE(tampered());
    write(fixture.root / "B" / "Extra.kicad_sym", libraryText(symbolText("E", field("Value", "E"), {})));
    CHECK((filtered("@name == 'E'", fixture.manager()) == Ids{"Extra:E"}));
    CHECK(current());
    REQUIRE(tampered());
    fs::remove(fixture.root / "B" / "Extra.kicad_sym");
    CHECK((filtered("@name == 'Indexed'", fixture.manager()) == Ids{}));
    CHECK(current());

    // Marked invalid: made again, and valid once more.
    REQUIRE(tampered());
    qicad::detail::invalidateSymbolIndex(fixture.index);
    CHECK_EQ(validity(fixture.index), std::string("0"));
    CHECK((filtered("@name == 'Indexed'", fixture.manager()) == Ids{}));
    CHECK_EQ(validity(fixture.index), std::string("1"));
    CHECK(current());

    // Of an older format: made again.
    REQUIRE(tampered());
    runSql(fixture.index, "UPDATE meta SET value = '1' WHERE key = 'format'");
    CHECK((filtered("@name == 'Indexed'", fixture.manager()) == Ids{}));
    CHECK(current());

    // Not an index at all: marking it invalid removes it, and a search replaces it.
    write(fixture.index, "not a database");
    qicad::detail::invalidateSymbolIndex(fixture.index);
    CHECK(!fs::exists(fixture.index));
    // Nor is there anything to mark when there is none.
    qicad::detail::invalidateSymbolIndex(fixture.index);
    CHECK(!fs::exists(fixture.index));
    write(fixture.index, "not a database");
    CHECK((filtered("@name == 'R'", fixture.manager()) == Ids{"Device:R"}));
    CHECK_EQ(validity(fixture.index), std::string("1"));

    // Where it cannot be written: generating fails, and a search reads the libraries.
    write(fixture.root / "blocked", "a file, not a directory");
    LibraryManager blocked = fixture.manager();
    blocked.setSymbolIndexPath(fixture.root / "blocked" / "symbolIndex.sqlite");
    const auto failed = SymbolLibrary::generateSymbolIndex(blocked);
    REQUIRE(!failed.has_value());
    CHECK(failed.error().code == ErrorCode::IoError);
    CHECK((filtered("@name == 'R' || @name ~~ 'VC.'", blocked) == Ids{"Device:R", "Power:VCC"}));
}

TEST_CASE("symbol filter: where the index is kept by default") {
    const auto index = SymbolLibrary::defaultSymbolIndexPath();
    REQUIRE(index.has_value());
    CHECK_EQ(index->filename(), fs::path("symbolIndex.sqlite"));
    CHECK_EQ(index->parent_path().filename(), fs::path(LibraryManager::processIdentifier()));
#if defined(__APPLE__)
    // Under HOME, which a sandbox points at its container.
    const char* home = std::getenv("HOME");
    REQUIRE(home != nullptr);
    const fs::path expected = fs::path(home) / "Library" / "Application Support" / LibraryManager::processIdentifier();
#else
    const fs::path expected = *LibraryManager::storageDirectory(qicad::libraryManager::Owner::Application, qicad::libraryManager::Scope::User);
#endif
    CHECK_EQ(index->parent_path(), expected);
    // A manager of the default search paths uses it; one of its own has none.
    CHECK(LibraryManager().symbolIndexPath() == index);
    CHECK(!LibraryManager(std::vector<fs::path>{}).symbolIndexPath());
}
