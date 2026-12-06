// Finding library symbols: path variables, flattening derived symbols, looking
// symbols up through library tables, and comparing a schematic's cached copy
// with its library's.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Detail/SymbolParity.hpp"
#include "KiCad/LibraryPaths.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/Project/SchematicSettings.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/Symbol.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/SymbolLibraries.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    namespace paths = kicad::libraryPaths;
    using kicad::ErrorCode;
    using kicad::symbolLibraries::Problem;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";

    std::string field(const std::string& name, const std::string& value, const std::string& at = "0 0 0", const std::string& more = "") {
        return "(property \"" + name + "\" \"" + value + "\" (at " + at + ")" + more + " " + effects + ")";
    }

    std::string libraryText(const std::string& symbols) {
        return "(kicad_symbol_lib (version 20261015) (generator \"test\")\n" + symbols + "\n)";
    }

    kicad::SymbolLibrary library(const std::string& symbols) {
        auto parsed = kicad::SymbolLibrary::parse(libraryText(symbols));
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    /// A root, a symbol derived from it and one derived from that.
    std::string family() {
        return "(symbol \"Base\" (in_bom no) (on_board yes) " + field("Reference", "U") + field("Value", "Base") + field("Footprint", "FP:Base") +
               field("MPN", "1") + field("ki_keywords", "base words") + field("ki_fp_filters", "SOIC*") +
               " (symbol \"Base_0_1\" (rectangle (start -1 -1) (end 1 1) (stroke (width 0) (type default)) (fill (type none))))"
               " (symbol \"Base_1_1\" (pin input line (at -2.54 0 0) (length 2.54) (name \"A\" " +
               effects + ") (number \"1\" " + effects +
               "))))\n"
               "(symbol \"Child\" (extends \"Base\") " +
               field("Reference", "") + field("Value", "Child") + field("Footprint", "") + field("MPN", "2") + field("Extra", "x") + field("ki_keywords", "") +
               field("ki_fp_filters", "DIP*") +
               ")\n"
               "(symbol \"Grand\" (extends \"Child\") (in_bom yes) " +
               field("Value", "Grand") + ")";
    }

    std::optional<std::string> fieldText(const kicad::Symbol& symbol, std::string_view name) {
        for (const auto& item : symbol.items()) {
            if (const auto* property = std::get_if<kicad::schematic::Property>(&item); property && property->name == name) {
                return property->text.text;
            }
        }
        return std::nullopt;
    }

    const kicad::schematic::Property* propertyOf(const kicad::Symbol& symbol, std::string_view name) {
        for (const auto& item : symbol.items()) {
            if (const auto* property = std::get_if<kicad::schematic::Property>(&item); property && property->name == name) {
                return property;
            }
        }
        return nullptr;
    }

    std::vector<std::string> names(const kicad::Symbol& symbol) {
        std::vector<std::string> out;
        for (const auto& item : symbol.items()) {
            if (const auto* property = std::get_if<kicad::schematic::Property>(&item)) {
                out.push_back(property->name);
            }
        }
        return out;
    }

    std::vector<std::string> bodyNames(const kicad::Symbol& symbol) {
        std::vector<std::string> out;
        for (const auto& item : symbol.items()) {
            if (const auto* body = std::get_if<kicad::schematic::SymbolBody>(&item)) {
                out.push_back(body->name);
            }
        }
        return out;
    }

    void writeFile(const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary);
        out << text;
    }

    /// A directory of the system's temporary one, emptied.
    fs::path scratch(const std::string& name) {
        const fs::path directory = fs::temp_directory_path() / name;
        fs::remove_all(directory);
        fs::create_directories(directory);
        return directory;
    }

    /// Why `lookup` failed; none if it did not.
    std::optional<Problem> problemOf(const kicad::symbolLibraries::Lookup& lookup) {
        return lookup ? std::nullopt : std::optional<Problem>(lookup.error().problem);
    }

    /// The code `result` failed with; none if it did not.
    std::optional<ErrorCode> codeOf(const kicad::Result<kicad::Symbol>& result) {
        return result ? std::nullopt : std::optional<ErrorCode>(result.error().code);
    }

    void setVariable(const char* name, const char* value) {
#if defined(_WIN32)
        _putenv_s(name, value ? value : "");
#else
        if (value) {
            setenv(name, value, 1);
        } else {
            unsetenv(name);
        }
#endif
    }

    // --- comparing ----------------------------------------------------------------------

    /// A one-unit symbol: a rectangle and a polyline, a text, two pins, and
    /// the fields given; `pin1` and `pin2` replace its pins' text.
    std::string part(const std::string& fields = "", const std::string& shapes = "", const std::string& pin1 = "", const std::string& pin2 = "",
                     const std::string& flags = "") {
        const std::string first = pin1.empty() ? "(pin passive line (at -5.08 0 0) (length 2.54) (name \"A\" " + std::string(effects) + ") (number \"1\" " +
                                                     effects + ") (alternate \"ALT\" input line))"
                                               : pin1;
        const std::string second =
            pin2.empty() ? "(pin passive line (at 5.08 0 180) (length 2.54) (name \"B\" " + std::string(effects) + ") (number \"2\" " + effects + "))" : pin2;
        const std::string drawn = shapes.empty() ? "(rectangle (start -2.54 -1.27) (end 2.54 1.27) (stroke (width 0.254) (type default)) (fill (type none)))"
                                                   " (polyline (pts (xy 0 0) (xy 1 1)) (stroke (width 0) (type default)) (fill (type none)))"
                                                 : shapes;
        return "(symbol \"P\"" + flags + " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " + field("Reference", "U", "0 2.54 0") +
               field("Value", "P", "0 -2.54 0") + fields + " (symbol \"P_0_1\" " + drawn + " (text \"note\" (at 0 0 0) " + effects + "))" +
               " (symbol \"P_1_1\" " + first + " " + second + "))";
    }

    kicad::Symbol symbolOf(const std::string& text) {
        auto parsed = kicad::SymbolLibrary::parse(libraryText(text));
        REQUIRE(parsed.has_value());
        const kicad::Symbol* found = parsed->find("P");
        REQUIRE(found != nullptr);
        return *found;
    }

    bool matches(const std::string& libraryPart, const std::string& cachedPart, const kicad::project::SymbolComparison& options = {}) {
        return kicad::detail::matchesLibrary(symbolOf(libraryPart), symbolOf(cachedPart), options);
    }

    std::string pinText(const std::string& at, const std::string& length, const std::string& name, const std::string& number, const std::string& more = "",
                        const std::string& numberSize = "1.27") {
        return "(pin passive line (at " + at + ") (length " + length + ")" + more + " (name \"" + name + "\" " + effects + ") (number \"" + number +
               "\" (effects (font (size " + numberSize + " " + numberSize + ")))))";
    }

}  // namespace

TEST_CASE("symbol libraries: library identifiers split at their first colon") {
    using kicad::symbolLibraries::LibraryId;
    using kicad::symbolLibraries::splitLibraryId;
    CHECK(splitLibraryId("Device:R") == (LibraryId{"Device", "R"}));
    CHECK(splitLibraryId("R") == (LibraryId{"", "R"}));
    CHECK(splitLibraryId("a:b:c") == (LibraryId{"a", "b:c"}));
    CHECK(kicad::symbolLibraries::to_string(Problem::NoSymbol) == "no_symbol");
    CHECK(kicad::symbolLibraries::to_string(Problem::LibraryDisabled) == "library_disabled");
}

TEST_CASE("symbol libraries: a derived symbol is flattened onto its root") {
    const auto lib = library(family());
    const auto find = [&](std::string_view name) {
        return lib.find(name);
    };
    auto flat = kicad::flattenedSymbol("Grand", find);
    REQUIRE(flat.has_value());
    CHECK(flat->libraryId() == "Grand");
    CHECK(!flat->extends().has_value());
    // A mandatory field without text changes nothing; one with text replaces it.
    CHECK(fieldText(*flat, "Reference") == std::optional<std::string>("U"));
    CHECK(fieldText(*flat, "Value") == std::optional<std::string>("Grand"));
    CHECK(fieldText(*flat, "Footprint") == std::optional<std::string>("FP:Base"));
    // Other fields are replaced by name, or added.
    CHECK(fieldText(*flat, "MPN") == std::optional<std::string>("2"));
    CHECK(fieldText(*flat, "Extra") == std::optional<std::string>("x"));
    // Keywords and filters only by ones with text.
    CHECK(fieldText(*flat, "ki_keywords") == std::optional<std::string>("base words"));
    CHECK(fieldText(*flat, "ki_fp_filters") == std::optional<std::string>("DIP*"));
    // The root's bodies, renamed, and its exclusion flags.
    CHECK(bodyNames(*flat) == (std::vector<std::string>{"Grand_0_1", "Grand_1_1"}));
    CHECK(flat->inBom() == std::optional<bool>(false));
    // A root is itself, with the mandatory fields it lacks.
    auto root = kicad::flattenedSymbol("Base", find);
    REQUIRE(root.has_value());
    CHECK(*root == kicad::detail::withEffectiveFields(*lib.find("Base")));
    CHECK(fieldText(*root, "Datasheet") == std::optional<std::string>(""));
}

TEST_CASE("symbol libraries: flattening fails without the symbol, its parent, or with a cycle") {
    const auto lib = library(family());
    const auto find = [&](std::string_view name) {
        return lib.find(name);
    };
    CHECK(codeOf(kicad::flattenedSymbol("Nope", find)) == ErrorCode::InvalidArgument);

    kicad::Symbol orphan = *lib.find("Child");
    orphan.extends() = "Missing";
    CHECK(codeOf(kicad::flattenedSymbol("Child", [&](std::string_view name) { return name == "Child" ? &orphan : lib.find(name); })) ==
          ErrorCode::InvalidValue);

    kicad::Symbol a = *lib.find("Child");
    kicad::Symbol b = *lib.find("Grand");
    a.extends() = "Grand";  // Grand extends Child, which extends Grand.
    const auto cyclic = [&](std::string_view name) -> const kicad::Symbol* {
        return name == "Child" ? &a : name == "Grand" ? &b : lib.find(name);
    };
    CHECK(codeOf(kicad::flattenedSymbol("Grand", cyclic)) == ErrorCode::InvalidValue);
}

TEST_CASE("symbol libraries: path variables, from the configuration, defaults and overrides") {
    const fs::path settings = scratch("kicad_rw_path_variables_test");
    writeFile(settings / "kicad_common.json",
              R"({"environment": {"vars": {"KICAD10_SYMBOL_DIR": "/configured/symbols", "MYLIBS": "/my/libs",
                  "KICAD9_FOOTPRINT_DIR": "/old/footprints", "NUMBER": 3}}})");
    paths::VariableOptions options;
    options.settingsDirectory = settings;
    options.stockLibraryRoot = fs::path("/stock");
    options.documentsDirectory = fs::path("/documents/KiCad/10.0");
    options.useProcessEnvironment = false;
    std::vector<kicad::Error> warnings;
    const auto variables = paths::pathVariables(options, &warnings);
    CHECK(warnings.empty());
    CHECK(variables.at("KICAD10_SYMBOL_DIR") == "/configured/symbols");
    CHECK(variables.at("KICAD10_FOOTPRINT_DIR") == "/stock/footprints");
    CHECK(variables.at("KICAD10_3DMODEL_DIR") == "/stock/3dmodels");
    // Third-party libraries default under the documents directory.
    CHECK(variables.at("KICAD10_3RD_PARTY") == "/documents/KiCad/10.0/3rdparty");
    CHECK(variables.at("MYLIBS") == "/my/libs");
    CHECK(!variables.contains("NUMBER"));
    // A historical name is there only as configured: the rest fall back when looked up.
    CHECK(variables.at("KICAD9_FOOTPRINT_DIR") == "/old/footprints");
    CHECK(!variables.contains("KICAD_SYMBOL_DIR"));
    CHECK(!variables.contains("KICAD8_FOOTPRINT_DIR"));

    // Overrides win.
    options.overrides = {{"KICAD10_SYMBOL_DIR", "/override"}, {"MYLIBS", "/mine"}};
    const auto overridden = paths::pathVariables(options);
    CHECK(overridden.at("KICAD10_SYMBOL_DIR") == "/override");
    CHECK(overridden.at("MYLIBS") == "/mine");

    // Without a settings directory, stock root or documents directory, nothing.
    paths::VariableOptions bare;
    bare.settingsDirectory.reset();
    bare.stockLibraryRoot.reset();
    bare.documentsDirectory.reset();
    bare.useProcessEnvironment = false;
    CHECK(paths::pathVariables(bare).empty());

    // A configuration that is not JSON adds nothing, and says so.
    writeFile(settings / "kicad_common.json", "{ not json");
    options.overrides.clear();
    warnings.clear();
    const auto broken = paths::pathVariables(options, &warnings);
    CHECK(warnings.size() == 1);
    CHECK(!broken.contains("MYLIBS"));
    CHECK(broken.at("KICAD10_FOOTPRINT_DIR") == "/stock/footprints");
    fs::remove_all(settings);
}

TEST_CASE("symbol libraries: historical path names fall back on the current ones") {
    using paths::historicalAlias;
    const auto is = [](std::string_view name, const char* current) {
        return historicalAlias(name) == std::optional<std::string>(current);
    };
    CHECK(is("KICAD_SYMBOL_DIR", "KICAD10_SYMBOL_DIR"));
    CHECK(is("KICAD6_SYMBOL_DIR", "KICAD10_SYMBOL_DIR"));
    CHECK(is("KICAD11_SYMBOL_DIR", "KICAD10_SYMBOL_DIR"));
    CHECK(is("KICAD123_FOOTPRINT_DIR", "KICAD10_FOOTPRINT_DIR"));
    CHECK(is("KICAD8_3DMODEL_DIR", "KICAD10_3DMODEL_DIR"));
    CHECK(is("KICAD9_3RD_PARTY", "KICAD10_3RD_PARTY"));
    CHECK(is("KISYS3DMOD", "KICAD10_3DMODEL_DIR"));
    // Not the current names, the unversioned ones other than those, or any others.
    CHECK(!historicalAlias("KICAD10_SYMBOL_DIR"));
    CHECK(!historicalAlias("KICAD_FOOTPRINT_DIR"));
    CHECK(!historicalAlias("KICADX_SYMBOL_DIR"));
    CHECK(!historicalAlias("KICAD9_TEMPLATE_DIR"));
    CHECK(!historicalAlias("KICAD9"));
    CHECK(!historicalAlias("MYLIBS"));

    // Expansion falls back only for a name with no value of its own.
    namespace table = kicad::libraryTable;
    const std::map<std::string, std::string> variables{{"KICAD10_SYMBOL_DIR", "/s"}, {"KICAD7_SYMBOL_DIR", "/seven"}};
    CHECK(table::expandUri("${KICAD8_SYMBOL_DIR}/a", variables, false, historicalAlias).text == "/s/a");
    CHECK(table::expandUri("${KICAD7_SYMBOL_DIR}/a", variables, false, historicalAlias).text == "/seven/a");
    const auto without = table::expandUri("${KICAD8_SYMBOL_DIR}/a", variables);
    CHECK(without.unresolved == std::vector<std::string>{"KICAD8_SYMBOL_DIR"});
    // A fallback with no value either leaves the name as written.
    const auto neither = table::expandUri("${KICAD8_FOOTPRINT_DIR}/a", variables, false, historicalAlias);
    CHECK(neither.text == "${KICAD8_FOOTPRINT_DIR}/a");
    CHECK(neither.unresolved == std::vector<std::string>{"KICAD8_FOOTPRINT_DIR"});
}

TEST_CASE("symbol libraries: the documents directory follows KICAD_DOCUMENTS_HOME") {
    const char* saved = std::getenv("KICAD_DOCUMENTS_HOME");
    const std::optional<std::string> before = saved ? std::optional<std::string>(saved) : std::nullopt;
    setVariable("KICAD_DOCUMENTS_HOME", "/papers");
    const auto directory = paths::userDocumentsDirectory();
    setVariable("KICAD_DOCUMENTS_HOME", before ? before->c_str() : nullptr);
    REQUIRE(directory.has_value());
    CHECK(*directory == fs::path("/papers") / "10.0");
}

TEST_CASE("symbol libraries: the process environment wins only for built-in names") {
    const fs::path settings = scratch("kicad_rw_path_environment_test");
    writeFile(settings / "kicad_common.json",
              R"({"environment": {"vars": {"KICAD10_RW_TEST_BUILTIN": "/configured", "KICAD_RW_TEST_USER": "/configured",
                  "KICAD10_RW_TEST_EMPTY": "/configured"}}})");
    setVariable("KICAD10_RW_TEST_BUILTIN", "/process");
    setVariable("KICAD_RW_TEST_USER", "/process");
    setVariable("KICAD10_RW_TEST_EMPTY", "");
    paths::VariableOptions options;
    options.settingsDirectory = settings;
    options.stockLibraryRoot.reset();
    const auto variables = paths::pathVariables(options);
    setVariable("KICAD10_RW_TEST_BUILTIN", nullptr);
    setVariable("KICAD_RW_TEST_USER", nullptr);
    setVariable("KICAD10_RW_TEST_EMPTY", nullptr);
    fs::remove_all(settings);
    CHECK(variables.at("KICAD10_RW_TEST_BUILTIN") == "/process");
    CHECK(variables.at("KICAD_RW_TEST_USER") == "/configured");
    // An empty value counts as not set.
    CHECK(variables.at("KICAD10_RW_TEST_EMPTY") == "/configured");
}

TEST_CASE("symbol libraries: the settings directory follows KICAD_CONFIG_HOME") {
    const char* saved = std::getenv("KICAD_CONFIG_HOME");
    const std::optional<std::string> before = saved ? std::optional<std::string>(saved) : std::nullopt;
    setVariable("KICAD_CONFIG_HOME", "/somewhere");
    const auto directory = paths::userSettingsDirectory();
    setVariable("KICAD_CONFIG_HOME", before ? before->c_str() : nullptr);
    REQUIRE(directory.has_value());
    CHECK(*directory == fs::path("/somewhere") / "10.0");
}

#if !defined(_WIN32) && !defined(__APPLE__)
TEST_CASE("symbol libraries: on Linux, the documents directory is in the XDG data directory") {
    const char* savedHome = std::getenv("KICAD_DOCUMENTS_HOME");
    const char* savedData = std::getenv("XDG_DATA_HOME");
    const std::optional<std::string> home = savedHome ? std::optional<std::string>(savedHome) : std::nullopt;
    const std::optional<std::string> data = savedData ? std::optional<std::string>(savedData) : std::nullopt;
    setVariable("KICAD_DOCUMENTS_HOME", nullptr);
    setVariable("XDG_DATA_HOME", "/data");
    const auto directory = paths::userDocumentsDirectory();
    setVariable("KICAD_DOCUMENTS_HOME", home ? home->c_str() : nullptr);
    setVariable("XDG_DATA_HOME", data ? data->c_str() : nullptr);
    REQUIRE(directory.has_value());
    CHECK(*directory == fs::path("/data") / "kicad" / "10.0");
}
#endif

TEST_CASE("symbol libraries: lookups through the tables, and why they fail") {
    const fs::path directory = scratch("kicad_rw_symbol_libraries_test");
    writeFile(directory / "lib.kicad_sym", libraryText(family()));
    const auto row = [](const std::string& name, const std::string& type, const std::string& uri, const std::string& more = "") {
        return "  (lib (name \"" + name + "\")(type \"" + type + "\")(uri \"" + uri + "\")(options \"\")(descr \"\")" + more + ")\n";
    };
    writeFile(directory / "sym-lib-table", "(sym_lib_table (version 7)\n" + row("Good", "KiCad", "${KIPRJMOD}/lib.kicad_sym") +
                                               row("Off", "KiCad", "${KIPRJMOD}/lib.kicad_sym", "(disabled)") + row("Legacy", "Legacy", "${KIPRJMOD}/lib.lib") +
                                               row("Unset", "KiCad", "${KICAD_RW_NO_SUCH_VARIABLE}/lib.kicad_sym") +
                                               row("Gone", "KiCad", "${KIPRJMOD}/gone.kicad_sym") + row("Unpacked", "KiCad", "${FIXTURES}/full.kicad_symdir") +
                                               ")\n");
    writeFile(directory / "global-table", "(sym_lib_table (version 7)\n" + row("Good", "KiCad", "${KIPRJMOD}/gone.kicad_sym") +
                                              row("GlobalOnly", "KiCad", "${KIPRJMOD}/lib.kicad_sym") + ")\n");
    kicad::libraryTable::ResolveOptions options;
    options.validation = kicad::Validation::Lenient;
    options.variables = {{"FIXTURES", KICAD_RW_TEST_DATA_DIR}};
    auto opened = kicad::SymbolLibraries::open(directory / "global-table", directory / "sym-lib-table", options);
    REQUIRE(opened.has_value());
    const kicad::SymbolLibraries& libraries = *opened->value;

    // The project's row wins over the global one of its name.
    const auto good = libraries.find("Good:Grand");
    REQUIRE(good.has_value());
    CHECK((*good)->libraryId() == "Grand");
    CHECK(fieldText(**good, "Value") == std::optional<std::string>("Grand"));
    // Each lookup is kept.
    CHECK(libraries.find("Good:Grand").value() == *good);
    CHECK(libraries.find("GlobalOnly:Base").has_value());
    // A symbol library directory, and a symbol derived in it.
    const auto unpacked = libraries.find("Unpacked:R_Small");
    REQUIRE(unpacked.has_value());
    CHECK(fieldText(**unpacked, "Value") == std::optional<std::string>("R_Small"));

    CHECK(problemOf(libraries.find("Good:Nope")) == Problem::NoSymbol);
    CHECK(problemOf(libraries.find("Nowhere:Base")) == Problem::NoLibrary);
    CHECK(problemOf(libraries.find("Off:Base")) == Problem::LibraryDisabled);
    CHECK(problemOf(libraries.find("Legacy:Base")) == Problem::LibraryUnavailable);
    CHECK(problemOf(libraries.find("Unset:Base")) == Problem::LibraryUnavailable);
    const auto gone = libraries.find("Gone:Base");
    REQUIRE(problemOf(gone) == Problem::LibraryUnavailable);
    CHECK(gone.error().message.find("gone.kicad_sym") != std::string::npos);
    CHECK(gone.error().uri == (directory / "gone.kicad_sym").generic_string());

    // A global table that does not exist counts as absent.
    auto local = kicad::SymbolLibraries::open(directory / "no-such-table", directory / "sym-lib-table", options);
    REQUIRE(local.has_value());
    CHECK(!local->value->find("GlobalOnly:Base").has_value());
    fs::remove_all(directory);
}

TEST_CASE("symbol parity: what is compared, and to what tolerance") {
    using Options = kicad::project::SymbolComparison;
    const std::string base = part();
    CHECK(matches(base, base));
    // Pin names are not compared; their positions, lengths and text sizes are.
    CHECK(matches(base, part("", "", pinText("-5.08 0 0", "2.54", "Other", "1", " (alternate \"ALT\" input line)"))));
    CHECK(!matches(base, part("", "", pinText("-5.08 0 0", "1.27", "A", "1", " (alternate \"ALT\" input line)"))));
    CHECK(!matches(base, part("", "", pinText("-5.08 0 0", "2.54", "A", "1", " (alternate \"ALT\" input line)", "1"))));
    CHECK(!matches(base, part("", "", pinText("-7.62 0 0", "2.54", "A", "1", " (alternate \"ALT\" input line)"))));
    // A pin another number: not found.
    CHECK(!matches(base, part("", "", pinText("-5.08 0 0", "2.54", "A", "3", " (alternate \"ALT\" input line)"))));
    // Alternates, by default; hidden pins only with the visibility switch.
    CHECK(!matches(base, part("", "", pinText("-5.08 0 0", "2.54", "A", "1"))));
    Options noAlternates;
    noAlternates.pinAlternateFunctionDefinitions = false;
    CHECK(matches(base, part("", "", pinText("-5.08 0 0", "2.54", "A", "1")), noAlternates));
    const std::string hidden = part("", "", pinText("-5.08 0 0", "2.54", "A", "1", " (hide yes) (alternate \"ALT\" input line)"));
    CHECK(matches(base, hidden));
    Options visibilities;
    visibilities.pinNameNumberVisibilities = true;
    CHECK(!matches(base, hidden, visibilities));

    // Shapes: their order does not matter, nor does text; coordinates to two units.
    const std::string rectangle = "(rectangle (start -2.54 -1.27) (end 2.54 1.27) (stroke (width 0.254) (type default)) (fill (type none)))";
    const std::string polyline = "(polyline (pts (xy 0 0) (xy 1 1)) (stroke (width 0) (type default)) (fill (type none)))";
    CHECK(matches(base, part("", polyline + " " + rectangle)));
    CHECK(matches(base, part("", rectangle + " (polyline (pts (xy 0 0) (xy 1.0001 1)) (stroke (width 0) (type default)) (fill (type none)))")));
    CHECK(!matches(base, part("", rectangle + " (polyline (pts (xy 0 0) (xy 1.0003 1)) (stroke (width 0) (type default)) (fill (type none)))")));
    // A shape's position is compared exactly.
    CHECK(!matches(base, part("", rectangle + " (polyline (pts (xy 0.0001 0) (xy 1 1)) (stroke (width 0) (type default)) (fill (type none)))")));
    // A repeated shape counts once.
    CHECK(matches(base, part("", rectangle + " " + polyline + " " + polyline)));
    // Stroke and fill kinds, but not colours.
    CHECK(!matches(base, part("", rectangle + " (polyline (pts (xy 0 0) (xy 1 1)) (stroke (width 0) (type dash)) (fill (type none)))")));
    CHECK(!matches(base, part("", rectangle + " (polyline (pts (xy 0 0) (xy 1 1)) (stroke (width 0) (type default)) (fill (type outline)))")));
    CHECK(matches(base, part("", rectangle + " (polyline (pts (xy 0 0) (xy 1 1)) (stroke (width 0) (type default) (color 255 0 0 1)) (fill (type none)))")));
    CHECK(!matches(base, part("", rectangle)));

    // The symbol's own attributes; the simulation flag is not compared, and
    // the BOM flag only when asked.
    CHECK(!matches(base, part("", "", "", "", " (power global)")));
    CHECK(!matches(base, part("", "", "", "", " (pin_names (offset 1))")));
    CHECK(matches(part("", "", "", "", " (pin_names (offset 0.508))"), base));
    const auto flagged = [&](const std::string& from, const std::string& to) {
        std::string text = base;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    CHECK(matches(base, flagged("(exclude_from_sim no)", "(exclude_from_sim yes)")));
    CHECK(matches(base, flagged("(in_bom yes)", "(in_bom no)")));
    Options bom;
    bom.excludeFromBomFlags = true;
    CHECK(!matches(base, flagged("(in_bom yes)", "(in_bom no)"), bom));
    CHECK(!matches(base, flagged("(on_board yes)", "(on_board no)")));
    CHECK(!matches(base, flagged("(in_pos_files yes)", "(in_pos_files no)")));
    Options noBoard;
    noBoard.excludeFromBoardFlags = false;
    CHECK(matches(base, flagged("(on_board yes)", "(on_board no)"), noBoard));
    CHECK(!matches(base, part(field("ki_keywords", "resistor"))));
    CHECK(!matches(base, part(field("ki_fp_filters", "R_*"))));
    CHECK(matches(part(field("ki_fp_filters", "R_*  C_*")), part(field("ki_fp_filters", "R_* C_*"))));
}

TEST_CASE("symbol parity: fields, by name, and the switches") {
    using Options = kicad::project::SymbolComparison;
    const std::string base = part(field("MPN", "1"));
    // A field only the library has is "extra"; one only the cached copy has, "missing".
    const std::string fewer = part();
    CHECK(matches(base, fewer));
    Options extra;
    extra.extraFields = true;
    CHECK(!matches(base, fewer, extra));
    CHECK(!matches(fewer, base));
    Options noMissing;
    noMissing.missingFields = false;
    CHECK(matches(fewer, base, noMissing));
    // Texts, but never the reference's.
    CHECK(!matches(base, part(field("MPN", "2"))));
    Options noTexts;
    noTexts.fieldTexts = false;
    CHECK(matches(base, part(field("MPN", "2")), noTexts));
    std::string renumbered = base;
    renumbered.replace(renumbered.find("\"Reference\" \"U\""), 15, "\"Reference\" \"R\"");
    CHECK(matches(base, renumbered));
    // Privacy, always.
    std::string privately = base;
    privately.replace(privately.find("(property \"MPN\""), 15, "(property private \"MPN\"");
    CHECK(!matches(base, privately));
    // Positions, visibility and style only when asked.
    const std::string moved = part(field("MPN", "1", "1 1 0"));
    CHECK(matches(base, moved));
    Options positions;
    positions.fieldPositions = true;
    CHECK(!matches(base, moved, positions));
    const std::string concealed = part(field("MPN", "1", "0 0 0", " (hide yes)"));
    CHECK(matches(base, concealed));
    Options visibilities;
    visibilities.fieldVisibilities = true;
    CHECK(!matches(base, concealed, visibilities));
    const std::string bigger = part("(property \"MPN\" \"1\" (at 0 0 0) (effects (font (size 2 2))))");
    CHECK(matches(base, bigger));
    Options styles;
    styles.fieldStyles = true;
    CHECK(!matches(base, bigger, styles));
}

TEST_CASE("symbol parity: a pin common to all units matches one in a unit") {
    const std::string common = "(symbol \"P\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " + field("Reference", "U") +
                               field("Value", "P") + " (symbol \"P_0_1\" " + pinText("0 0 0", "2.54", "A", "1") + "))";
    const std::string inUnit = "(symbol \"P\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " + field("Reference", "U") +
                               field("Value", "P") + " (symbol \"P_1_1\" " + pinText("0 0 0", "2.54", "A", "1") + "))";
    CHECK(matches(common, inUnit));
    CHECK(matches(inUnit, common));
    // A second unit is a different unit count.
    const std::string twoUnits = "(symbol \"P\" (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " + field("Reference", "U") +
                                 field("Value", "P") + " (symbol \"P_1_1\" " + pinText("0 0 0", "2.54", "A", "1") + ") (symbol \"P_2_1\" " +
                                 pinText("0 0 0", "2.54", "A", "1") + "))";
    CHECK(!matches(inUnit, twoUnits));
}

TEST_CASE("symbol libraries: flattening keeps the root's lock, and takes pin maps and footprints together") {
    const std::string maps = "(pin_maps (pin_map \"m\" (entry \"1\" \"A\")))";
    const std::string footprints = "(associated_footprints (footprint \"F:Root\" (map \"m\")))";
    const auto lib =
        library("(symbol \"Base\" " + field("Reference", "U") + field("Description", "base", "1 1 0") + field("ki_locked", "") + maps + footprints +
                " (symbol \"Base_1_1\" (pin input line (at -2.54 0 0) (length 2.54) (name \"A\" " + effects + ") (number \"1\" " + effects +
                "))))\n"
                "(symbol \"Child\" (extends \"Base\") " +
                field("ki_description", "legacy") + field("ki_locked", "") +
                " (associated_footprints (footprint \"F:Child\")))\n"
                "(symbol \"Grand\" (extends \"Child\") (pin_maps) (associated_footprints))\n"
                "(symbol \"Plain\" (extends \"Base\"))\n"
                "(symbol \"Open\" (extends \"Plain\") " +
                field("ki_locked", "yes") + ")");
    // A descendant's legacy description replaces the inherited one whole,
    // with the attributes of the descendant's default description.
    const auto find = [&](std::string_view name) {
        return lib.find(name);
    };
    auto child = kicad::flattenedSymbol("Child", find);
    REQUIRE(child.has_value());
    CHECK(fieldText(*child, "Description") == std::optional<std::string>("legacy"));
    CHECK(!fieldText(*child, "ki_description").has_value());
    const auto* description = propertyOf(*child, "Description");
    REQUIRE(description != nullptr);
    CHECK(description->position.position == kicad::Point2d(0, 0));
    CHECK(description->hide == std::optional<bool>(true));
    // The nearest definition with either collection gives both: the child's
    // footprints, and its (absent) pin maps, not the root's.
    REQUIRE(child->associatedFootprints().has_value());
    CHECK(child->associatedFootprints()->footprints.at(0).footprint == "F:Child");
    CHECK(!child->pinMaps().has_value());
    // Explicitly empty collections do not stop the search.
    auto grand = kicad::flattenedSymbol("Grand", find);
    REQUIRE(grand.has_value());
    CHECK(grand->associatedFootprints()->footprints.at(0).footprint == "F:Child");
    // With none on the way, the root's.
    auto plain = kicad::flattenedSymbol("Plain", find);
    REQUIRE(plain.has_value());
    CHECK(plain->pinMaps().has_value());
    CHECK(plain->associatedFootprints()->footprints.at(0).footprint == "F:Root");
    // The lock is the root's: a descendant's ki_locked is not taken.
    auto open = kicad::flattenedSymbol("Open", find);
    REQUIRE(open.has_value());
    CHECK(fieldText(*open, "ki_locked") == std::optional<std::string>(""));
}

TEST_CASE("symbol parity: the unit lock, the legacy description and the mandatory fields") {
    using Options = kicad::project::SymbolComparison;
    const std::string base = part();
    // Locked by ki_locked's presence, whatever its text; not a field.
    CHECK(!matches(base, part(field("ki_locked", ""))));
    CHECK(matches(part(field("ki_locked", "")), part(field("ki_locked", "yes"))));
    Options extra;
    extra.extraFields = true;
    CHECK(matches(part(field("ki_locked", "")), part(field("ki_locked", "", "5 5 0")), extra));
    // A legacy description is the description, by its text.
    CHECK(matches(part(field("ki_description", "d", "3 3 0")), part(field("Description", "d"))));
    CHECK(!matches(part(field("ki_description", "d")), part(field("Description", "e"))));
    // A mandatory field one lacks is there, empty: neither missing nor extra.
    CHECK(matches(base, part(field("Datasheet", ""))));
    CHECK(matches(part(field("Datasheet", "")), base, extra));
    CHECK(!matches(base, part(field("Datasheet", "x"))));
    // ... with its defaults: the datasheet hidden.
    Options visibilities;
    visibilities.fieldVisibilities = true;
    CHECK(!matches(base, part(field("Datasheet", "")), visibilities));
    CHECK(matches(base, part(field("Datasheet", "", "0 0 0", " (hide yes)")), visibilities));
    // Mandatory names in any case.
    std::string lower = base;
    lower.replace(lower.find("\"Value\""), 7, "\"value\"");
    CHECK(matches(base, lower));
    // Footprint filters with their escapes decoded.
    CHECK(matches(part(field("ki_fp_filters", "R{slash}X C_*")), part(field("ki_fp_filters", "R/X C_*"))));
}

TEST_CASE("symbol parity: a definition's fields as its format defines them") {
    using kicad::detail::withEffectiveFields;
    // The legacy description after the description gives it its text only;
    // a description after it replaces it whole.
    const auto first = withEffectiveFields(symbolOf(part(field("Description", "d", "1 1 0") + field("ki_description", "legacy", "5 5 0"))));
    const auto* description = propertyOf(first, "Description");
    REQUIRE(description != nullptr);
    CHECK(description->text.text == "legacy");
    CHECK(description->position.position == kicad::Point2d(1, 1));
    CHECK(!propertyOf(first, "ki_description"));
    const auto second = withEffectiveFields(symbolOf(part(field("ki_description", "legacy") + field("Description", "d", "1 1 0"))));
    CHECK(propertyOf(second, "Description")->text.text == "d");
    // Alone, it is a default description with its text.
    const auto alone = withEffectiveFields(symbolOf(part(field("ki_description", "legacy", "5 5 0"))));
    CHECK(propertyOf(alone, "Description")->text.text == "legacy");
    CHECK(propertyOf(alone, "Description")->position.position == kicad::Point2d(0, 0));
    CHECK(propertyOf(alone, "Description")->hide == std::optional<bool>(true));
    // The mandatory fields it lacks come first, with their defaults; a name
    // in another case is the field, and a later one replaces an earlier.
    const auto renamed = withEffectiveFields(symbolOf(part(field("value", "first") + field("VALUE", "second") + field("MPN", "1"))));
    CHECK(names(renamed) == (std::vector<std::string>{"Footprint", "Datasheet", "Description", "Reference", "Value", "MPN"}));
    CHECK(propertyOf(renamed, "Value")->text.text == "second");
    CHECK(propertyOf(renamed, "Footprint")->hide == std::optional<bool>(true));
    CHECK(!propertyOf(renamed, "Reference")->hide.value_or(false));
}

TEST_CASE("symbol parity: no stroke is width 0, a stroke without a width 0.1524 mm") {
    const std::string rectangle = "(rectangle (start -2.54 -1.27) (end 2.54 1.27) (stroke (width 0.254) (type default)) (fill (type none)))";
    const auto with = [&](const std::string& stroke) {
        return part("", rectangle + " (polyline (pts (xy 0 0) (xy 1 1))" + stroke + " (fill (type none)))");
    };
    CHECK(matches(with(""), with(" (stroke (width 0) (type default))")));
    CHECK(!matches(with(""), with(" (stroke (type default))")));
    CHECK(matches(with(" (stroke (type default))"), with(" (stroke (width 0.1524) (type default))")));
    CHECK(matches(with(" (stroke (width 0))"), with(" (stroke (width 0) (type default))")));
}
