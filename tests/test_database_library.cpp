// Reading, writing and validating .kicad_dbl documents.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;
    using kicad::Json;
    using kicad::Validation;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// A valid descriptor with one table and one field, as JSON to modify.
    Json minimal() {
        return Json::parse(R"({
        "meta": {"version": 1},
        "name": "Parts",
        "source": {"type": "odbc", "dsn": "parts"},
        "libraries": [
            {"name": "Resistors", "table": "resistors", "key": "id", "symbols": "sym", "footprints": "fp",
             "fields": [{"column": "MPN", "name": "MPN", "visible_on_add": true}]}
        ],
        "cache": {"max_size": 256, "max_age": 60}
    })");
    }

    kicad::Result<kicad::DatabaseLibrary> strict(const Json& document) {
        return kicad::parse_database_library(document.dump());
    }

    kicad::ReadResult<kicad::DatabaseLibrary> lenient(const Json& document) {
        auto result = kicad::parse_database_library(document.dump(), kicad::ReadOptions{.validation = Validation::Lenient});
        REQUIRE_OK(result);
        return std::move(*result);
    }

    void check_refused(const Json& document, ErrorCode code, std::string_view location) {
        const auto result = strict(document);
        REQUIRE(!result);
        CHECK(result.error().code == code);
        if (!result.error().message.starts_with(location)) {
            test::fail(__FILE__, __LINE__, "unexpected location in: " + result.error().message);
        }
    }

    void check_write_refused(const kicad::DatabaseLibrary& library, ErrorCode code, std::string_view location) {
        const auto result = kicad::database_library_to_json(library);
        REQUIRE(!result);
        CHECK(result.error().code == code);
        if (!result.error().message.starts_with(location)) {
            test::fail(__FILE__, __LINE__, "unexpected location in: " + result.error().message);
        }
    }

    kicad::Json written(const kicad::DatabaseLibrary& library, const kicad::WriteOptions& options = {}) {
        auto document = kicad::database_library_to_json(library, options);
        REQUIRE_OK(document);
        return std::move(*document);
    }

    class TempDirectory {
    public:
        TempDirectory() {
            path_ = fs::temp_directory_path() / ("kicad_rw_dbl_test_" + std::to_string(counter()++));
            fs::remove_all(path_);
            fs::create_directories(path_);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(path_, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return path_; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path path_;
    };

}  // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("database library: full fixture is read") {
    const auto library = kicad::parse_database_library(fixture("full.kicad_dbl"));
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), 1);
    CHECK_EQ(library->filename(), std::string("parts.kicad_dbl"));
    CHECK(library->meta_extra().at("generator_note") == "kept");
    CHECK_EQ(library->name(), std::string("Company parts"));
    CHECK_EQ(library->description(), std::string("Parts from the company database"));

    const auto& source = library->source();
    CHECK_EQ(source.type_or_default(), std::string("odbc"));
    CHECK_EQ(source.dsn, std::string("parts-dsn"));
    CHECK_EQ(source.username, std::string("reader"));
    CHECK(!source.password);
    CHECK_EQ(source.timeout_or_default(), 5);
    CHECK(source.uses_connection_string());
    CHECK(source.extra.at("driver_hint") == "sqlite");

    REQUIRE(library->libraries().size() == 2U);
    const auto& resistors = library->libraries()[0];
    CHECK_EQ(resistors.name, std::string("Resistors"));
    CHECK_EQ(resistors.table, std::string("resistors"));
    CHECK_EQ(resistors.key, std::string("Part ID"));
    CHECK_EQ(resistors.symbols, std::string("Symbols"));
    CHECK_EQ(resistors.footprints, std::string("Footprints"));
    CHECK_EQ(resistors.pins, std::string("Pin Map"));
    CHECK_EQ(resistors.properties.description, std::string("Description"));
    CHECK_EQ(resistors.properties.footprint_filters, std::string("Footprint Filters"));
    CHECK_EQ(resistors.properties.keywords, std::string("Keywords"));
    CHECK_EQ(resistors.properties.exclude_from_sim, std::string("No Sim"));
    CHECK_EQ(resistors.properties.exclude_from_bom, std::string("No BOM"));
    CHECK_EQ(resistors.properties.exclude_from_board, std::string("No Board"));
    CHECK(resistors.extra.at("colour") == "red");
    REQUIRE(resistors.fields.size() == 4U);
    CHECK_EQ(resistors.fields[0].column, std::string("MPN"));
    CHECK_EQ(resistors.fields[0].name, std::string("Manufacturer Part"));
    CHECK_EQ(resistors.fields[0].visible_in_chooser, true);
    CHECK_EQ(resistors.fields[1].visible_on_add, true);
    CHECK(!resistors.fields[1].inherit_properties);
    CHECK_EQ(resistors.fields[3].inherit_properties, true);
    CHECK(resistors.fields[3].extra.at("display_hint") == 3);
    // The Footprint mapping of the footprints column is not applied as a field.
    CHECK(resistors.applies(resistors.fields[0]));
    CHECK(!resistors.applies(resistors.fields[2]));

    // A table without optional members.
    const auto& capacitors = library->libraries()[1];
    CHECK(!capacitors.pins);
    CHECK(capacitors.properties == kicad::database_library::Properties{});
    CHECK(capacitors.fields.empty());
    CHECK(library->find_table("Capacitors") == &capacitors);
    CHECK(library->find_table("capacitors") == nullptr);

    // Zero is an ordinary value, not an omitted one.
    CHECK_EQ(library->cache().max_size, std::int64_t{0});
    CHECK_EQ(library->cache().max_size_or_default(), 0);
    CHECK_EQ(library->cache().max_age_or_default(), 120);
    CHECK_EQ(library->globally_unique_keys(), false);
    CHECK(library->extra().at("vendor_extension").at("anything") == Json::array({1, 2, 3}));
    CHECK(kicad::database_mapping_problems(*library).empty());
}

TEST_CASE("database library: missing members take their defaults") {
    const auto library = strict(Json::parse(R"({"meta": {"version": 1}, "libraries": [{"fields": [{}]}]})"));
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), kicad::database_library::versions::current);
    CHECK(!library->name());
    CHECK_EQ(library->source().type_or_default(), std::string("odbc"));
    CHECK_EQ(library->source().timeout_or_default(), 2);
    CHECK(!library->source().uses_connection_string());
    CHECK_EQ(library->cache().max_size_or_default(), 256);
    CHECK_EQ(library->cache().max_age_or_default(), 60);
    REQUIRE(library->libraries().size() == 1U);
    CHECK(library->libraries()[0].name.empty());
    CHECK(library->libraries()[0].footprints.empty());
    REQUIRE(library->libraries()[0].fields.size() == 1U);
    CHECK(library->libraries()[0].fields[0].column.empty());

    // A document with only its version is a valid (empty) descriptor.
    const auto empty = strict(Json::parse(R"({"meta": {"version": 1}})"));
    REQUIRE_OK(empty);
    CHECK(empty->libraries().empty());
}

TEST_CASE("database library: mapping problems are reported separately from parsing") {
    const auto library = strict(Json::parse(R"({"meta": {"version": 1}, "libraries": [
        {"name": "A", "table": "", "key": "id", "symbols": "s"},
        {"name": "B", "table": "b", "key": "id", "symbols": "s", "footprints": "f",
         "fields": [{"column": "x"}]}
    ]})"));
    REQUIRE_OK(library);
    const auto problems = kicad::database_mapping_problems(*library);
    REQUIRE(problems.size() == 3U);
    CHECK(problems[0].message.starts_with("/libraries/0/table:"));
    CHECK(problems[1].message.starts_with("/libraries/0/footprints:"));
    CHECK(problems[2].message.starts_with("/libraries/1/fields/0/name:"));
    CHECK(problems[0].code == ErrorCode::MissingRequiredField);
    // Mapping problems do not stop the descriptor being written.
    CHECK(kicad::database_library_to_json(*library).has_value());
}

TEST_CASE("database library: strict reading refuses structural and type errors") {
    CHECK(!kicad::parse_database_library("[]"));
    CHECK(!kicad::parse_database_library("{"));
    CHECK(kicad::parse_database_library(R"({"name": "a", "name": "b"})").error().code == ErrorCode::DuplicateKey);

    auto doc = minimal();
    doc["libraries"] = Json::object();
    check_refused(doc, ErrorCode::TypeMismatch, "/libraries");

    doc = minimal();
    doc["libraries"].push_back("Capacitors");
    check_refused(doc, ErrorCode::TypeMismatch, "/libraries/1");

    doc = minimal();
    doc["libraries"][0]["fields"].push_back(7);
    check_refused(doc, ErrorCode::TypeMismatch, "/libraries/0/fields/1");

    const auto wrong_type = [](const std::string& pointer, Json value) {
        auto document = minimal();
        document[Json::json_pointer(pointer)] = std::move(value);
        check_refused(document, ErrorCode::TypeMismatch, pointer);
    };
    wrong_type("/meta", 1);
    wrong_type("/meta/version", "1");
    wrong_type("/meta/version", 1.5);
    wrong_type("/meta/filename", 3);
    wrong_type("/name", Json::array());
    wrong_type("/description", false);
    wrong_type("/source", "odbc");
    wrong_type("/source/type", 1);
    wrong_type("/source/password", nullptr);
    wrong_type("/source/timeout_seconds", "2");
    wrong_type("/cache", Json::array());
    wrong_type("/cache/max_age", true);
    wrong_type("/globally_unique_keys", 1);
    wrong_type("/libraries/0/name", 1);
    wrong_type("/libraries/0/key", nullptr);
    wrong_type("/libraries/0/pins", Json::object());
    wrong_type("/libraries/0/properties", "Description");
    wrong_type("/libraries/0/properties/keywords", Json::array({"a"}));
    wrong_type("/libraries/0/properties/exclude_from_bom", true);
    wrong_type("/libraries/0/fields", Json::object());
    wrong_type("/libraries/0/fields/0/column", 2);
    wrong_type("/libraries/0/fields/0/show_name", "false");

    doc = minimal();
    doc["meta"]["version"] = -1;
    check_refused(doc, ErrorCode::OutOfRange, "/meta/version");

    // The version is required: there is no implicit version 0 or 1.
    doc = minimal();
    doc.erase("meta");
    check_refused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc["meta"] = Json::object({{"filename", "parts.kicad_dbl"}});
    check_refused(doc, ErrorCode::MissingRequiredField, "/meta");
    const auto relaxed = lenient(doc);
    REQUIRE(relaxed.diagnostics.size() == 1U);
    CHECK_EQ(relaxed.value.version(), kicad::database_library::versions::current);
}

TEST_CASE("database library: comments are accepted but never written") {
    const auto library = kicad::parse_database_library(R"(// leading comment
        {
            "meta": {"version": 1 /* block */},
            // line comment
            "name": "Parts"
        })");
    REQUIRE_OK(library);
    CHECK_EQ(library->name(), std::string("Parts"));
    const auto text = kicad::serialize_database_library(*library);
    REQUIRE_OK(text);
    CHECK(text->find("//") == std::string::npos);
    CHECK(text->find("/*") == std::string::npos);
}

TEST_CASE("database library: duplicate sub-library names") {
    auto doc = minimal();
    doc["libraries"].push_back(doc["libraries"][0]);
    doc["libraries"].push_back(Json::parse(R"({"name": "", "table": "a"})"));
    doc["libraries"].push_back(Json::parse(R"({"name": "", "table": "b"})"));
    check_refused(doc, ErrorCode::DuplicateEntry, "/libraries/1/name");
    // Leniently they are kept, and reported; empty names are not duplicates.
    const auto result = lenient(doc);
    REQUIRE(result.diagnostics.size() == 1U);
    CHECK(result.diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK_EQ(result.value.libraries().size(), 4U);
    const auto problems = kicad::database_mapping_problems(result.value);
    CHECK(std::ranges::count_if(problems, [](const kicad::Error& e) { return e.code == ErrorCode::DuplicateEntry; }) == 1);
    // Names compare exactly.
    doc["libraries"][1]["name"] = "resistors";
    CHECK(strict(doc).has_value());
}

TEST_CASE("database library: strict reading accepts values only writers refuse") {
    auto doc = minimal();
    doc["libraries"][0]["name"] = "Passives/Resistors";
    doc["cache"]["max_age"] = -5;
    doc["source"]["type"] = "future-mechanism";
    const auto library = strict(doc);
    REQUIRE_OK(library);
    CHECK_EQ(library->source().type_or_default(), std::string("future-mechanism"));
    CHECK_EQ(library->cache().max_age, std::int64_t{-5});
}

TEST_CASE("database library: lenient reading keeps wrongly typed members") {
    auto doc = minimal();
    doc["source"]["timeout_seconds"] = "soon";
    doc["libraries"][0]["table"] = 42;
    doc["libraries"][0]["fields"][0]["visible_on_add"] = "yes";
    doc["libraries"][0]["fields"].push_back("not a field");
    doc["cache"] = "big";
    const auto result = lenient(doc);
    CHECK_EQ(result.diagnostics.size(), 5U);
    const auto& library = result.value;
    CHECK(!library.source().timeout_seconds);
    CHECK(library.source().extra.at("timeout_seconds") == "soon");
    CHECK(library.libraries()[0].table.empty());
    CHECK(library.libraries()[0].extra.at("table") == 42);
    REQUIRE(library.libraries()[0].fields.size() == 1U);  // the non-object entry is dropped
    CHECK(library.libraries()[0].fields[0].extra.at("visible_on_add") == "yes");
    CHECK(library.extra().at("cache") == "big");

    // Lenient writing gives the rejected values back verbatim...
    const auto document = written(library, kicad::WriteOptions{.validation = Validation::Lenient});
    CHECK(document.at("source").at("timeout_seconds") == "soon");
    CHECK(document.at("libraries")[0].at("table") == 42);
    CHECK(document.at("libraries")[0].at("fields")[0].at("visible_on_add") == "yes");
    CHECK(document.at("cache") == "big");
    // ...and strict writing refuses them.
    check_write_refused(library, ErrorCode::TypeMismatch, "/source/timeout_seconds");
    CHECK(kicad::validate_database_library(library).size() == 4U);

    // A typed value set later replaces the kept one.
    auto repaired = library;
    repaired.libraries()[0].table = "resistors";
    CHECK(written(repaired, kicad::WriteOptions{.validation = Validation::Lenient}).at("libraries")[0].at("table") == "resistors");
}

// --- versions --------------------------------------------------------------------

TEST_CASE("database library: version 0 field roles become properties") {
    const auto doc = Json::parse(R"({
        "meta": {"version": 0},
        "libraries": [{
            "name": "R", "table": "r", "key": "id", "symbols": "s", "footprints": "f",
            "fields": [
                {"column": "MPN", "name": "MPN"},
                {"column": "Desc", "name": "ki_description"},
                {"column": "Filters", "name": "ki_fp_filters", "visible_on_add": false},
                {"column": "Desc2", "name": "ki_description"}
            ]
        }, {
            "name": "C", "table": "c", "key": "id", "symbols": "s", "footprints": "f",
            "properties": {"description": "Explicit", "keywords": "Keys"},
            "fields": [{"column": "Desc", "name": "ki_description"}]
        }]
    })");
    const auto library = strict(doc);
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), 0);
    const auto& r = library->libraries()[0];
    // The last matching record wins.
    CHECK_EQ(r.properties.description, std::string("Desc2"));
    CHECK_EQ(r.properties.footprint_filters, std::string("Filters"));
    // The old records stay in place as ordinary fields.
    REQUIRE(r.fields.size() == 4U);
    CHECK(r.applies(r.fields[1]));
    CHECK_EQ(r.fields[3].column, std::string("Desc2"));
    // Even over a property already present.
    CHECK_EQ(library->libraries()[1].properties.description, std::string("Desc"));
    CHECK_EQ(library->libraries()[1].properties.keywords, std::string("Keys"));

    // The writer produces version 1 with the records and the migrated properties.
    const auto document = written(*library);
    CHECK(document.at("meta").at("version") == 1);
    const auto& fields = document.at("libraries")[0].at("fields");
    REQUIRE(fields.size() == 4U);
    CHECK(fields[1].at("name") == "ki_description");
    CHECK(document.at("libraries")[0].at("properties").at("description") == "Desc2");
    CHECK(document.at("libraries")[0].at("properties").at("footprint_filters") == "Filters");
    CHECK(document.at("libraries")[1].at("properties").at("description") == "Desc");

    // In version 1 the names are ordinary fields only.
    auto current = doc;
    current["meta"]["version"] = 1;
    const auto v1 = strict(current);
    REQUIRE_OK(v1);
    CHECK(!v1->libraries()[0].properties.description);
    CHECK_EQ(v1->libraries()[1].properties.description, std::string("Explicit"));
}

TEST_CASE("database library: a newer version is read but not rewritten") {
    auto doc = minimal();
    doc["meta"]["version"] = 2;
    doc["libraries"][0]["future_member"] = true;
    const auto library = strict(doc);
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), 2);
    CHECK(library->is_newer_version());
    CHECK(library->libraries()[0].extra.at("future_member") == true);
    const auto relaxed = lenient(doc);
    REQUIRE(relaxed.diagnostics.size() == 1U);
    CHECK(relaxed.diagnostics[0].code == ErrorCode::UnsupportedVersion);

    check_write_refused(*library, ErrorCode::UnsupportedVersion, "/meta/version");
    CHECK(!kicad::validate_database_library(*library).empty());
    // A downgrade needs the caller's permission and a provably lossless result:
    // material this library does not interpret makes that unprovable.
    check_write_refused(*library, ErrorCode::UnsupportedVersion, "/meta/version");
    const auto unprovable = kicad::database_library_to_json(*library, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE(!unprovable);
    CHECK(unprovable.error().code == ErrorCode::ConversionRefused);
    auto plain = *library;
    plain.libraries()[0].extra = Json::object();
    const auto downgraded = written(plain, kicad::WriteOptions{.allow_version_downgrade = true});
    CHECK(downgraded.at("meta").at("version") == 1);
    CHECK(downgraded.at("libraries")[0].at("name") == "Resistors");
    auto meta_extension = plain;
    meta_extension.meta_extra()["schema_hint"] = 2;
    CHECK(!kicad::database_library_to_json(meta_extension, kicad::WriteOptions{.allow_version_downgrade = true}));
    // A known member without a version-1 value type (kept by lenient reading)
    // also defeats the proof.
    auto retyped = minimal();
    retyped["meta"]["version"] = 2;
    retyped["cache"]["max_age"] = "1 minute";
    const auto kept = lenient(retyped);
    const auto retyped_write =
        kicad::database_library_to_json(kept.value, kicad::WriteOptions{.validation = Validation::Lenient, .allow_version_downgrade = true});
    REQUIRE(!retyped_write);
    CHECK(retyped_write.error().code == ErrorCode::ConversionRefused);

    // An existing newer file is not overwritten.
    TempDirectory dir;
    const auto path = dir.path() / "future.kicad_dbl";
    std::ofstream(path) << doc.dump();
    const auto refused = kicad::write_database_library(path, kicad::DatabaseLibrary());
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(kicad::write_database_library(path, kicad::DatabaseLibrary(), kicad::WriteOptions{.allow_version_downgrade = true}));
}

// --- writing ---------------------------------------------------------------------

TEST_CASE("database library: the fixture round-trips") {
    const auto library = kicad::parse_database_library(fixture("full.kicad_dbl"));
    REQUIRE_OK(library);
    const auto text = kicad::serialize_database_library(*library);
    REQUIRE_OK(text);
    const auto reread = kicad::parse_database_library(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *library);
    // What was present is written, unknown members included; a table's
    // properties object and fields array are always written.
    auto expected = Json::parse(fixture("full.kicad_dbl"));
    expected["libraries"][1]["properties"] = Json::object();
    expected["libraries"][1]["fields"] = Json::array();
    CHECK(Json::parse(*text) == expected);
    CHECK(kicad::validate_database_library(*library).empty());
}

TEST_CASE("database library: canonical output") {
    const auto document = written(kicad::DatabaseLibrary());
    CHECK(document == Json::parse(R"({"meta": {"version": 1}, "source": {}, "libraries": [], "cache": {}})"));

    // Required table and field members are written even when empty.
    kicad::DatabaseLibrary library;
    library.libraries().emplace_back().fields.emplace_back();
    const auto table = written(library).at("libraries")[0];
    CHECK(table == Json::parse(R"({"name": "", "table": "", "key": "", "symbols": "", "footprints": "",
                                   "properties": {}, "fields": [{"column": "", "name": ""}]})"));

    // Order is kept.
    library.libraries()[0].name = "B";
    library.libraries().emplace_back().name = "A";
    library.libraries()[0].fields.emplace_back().name = "Second";
    const auto ordered = written(library);
    CHECK(ordered.at("libraries")[0].at("name") == "B");
    CHECK(ordered.at("libraries")[1].at("name") == "A");
    CHECK(ordered.at("libraries")[0].at("fields")[1].at("name") == "Second");
}

TEST_CASE("database library: strict writing refuses non-canonical values") {
    auto library = strict(minimal());
    REQUIRE_OK(library);
    auto slash = *library;
    slash.libraries()[0].name = "Passives/Resistors";
    check_write_refused(slash, ErrorCode::InvalidValue, "/libraries/0/name");
    CHECK(written(slash, kicad::WriteOptions{.validation = Validation::Lenient}).at("libraries")[0].at("name") == "Passives/Resistors");

    auto negative = *library;
    negative.cache().max_size = -1;
    check_write_refused(negative, ErrorCode::OutOfRange, "/cache/max_size");
    negative.cache().max_size = 0;
    CHECK(kicad::database_library_to_json(negative).has_value());

    auto bad_extra = *library;
    bad_extra.source().extra = Json::array();
    CHECK(!kicad::database_library_to_json(bad_extra));
    CHECK(!kicad::database_library_to_json(*library, kicad::WriteOptions{.indent = 40}));
}

TEST_CASE("database library: the password is written unless omitted") {
    auto doc = minimal();
    doc["source"]["username"] = "user";
    doc["source"]["password"] = "secret";
    const auto library = strict(doc);
    REQUIRE_OK(library);
    CHECK_EQ(library->source().password, std::string("secret"));
    CHECK(written(*library).at("source").at("password") == "secret");
    const auto omitted = written(*library, kicad::WriteOptions{.omit_database_password = true});
    CHECK(!omitted.at("source").contains("password"));
    CHECK(omitted.at("source").at("username") == "user");
}

// --- helpers ---------------------------------------------------------------------

TEST_CASE("database library: list values are split on their separators") {
    using List = std::vector<std::string>;
    CHECK(kicad::database_library::split_list("") == List{});
    CHECK(kicad::database_library::split_list("Device:R") == List{"Device:R"});
    CHECK(kicad::database_library::split_list("A:x;B:y\tC:z\r\nD:w") == (List{"A:x", "B:y", "C:z", "D:w"}));
    CHECK(kicad::database_library::split_list(";;A:x;") == List{"A:x"});
    CHECK(kicad::database_library::split_list("A:x; B:y") == (List{"A:x", " B:y"}));
}

TEST_CASE("database library: ${CWD} is the descriptor's directory") {
    kicad::database_library::Source source;
    const auto empty = source.resolved_connection_string("/libs/parts.kicad_dbl");
    REQUIRE_OK(empty);
    CHECK(empty->empty());
    source.connection_string = "Database=${CWD}/a.db;Backup=${CWD}/b.db;Other=${cwd}";
    const auto resolved = source.resolved_connection_string("/libs/./old/../parts.kicad_dbl");
    REQUIRE_OK(resolved);
    CHECK_EQ(*resolved, std::string("Database=/libs/a.db;Backup=/libs/b.db;Other=${cwd}"));
    // The caller resolves a relative path first.
    const auto relative = source.resolved_connection_string("parts.kicad_dbl");
    REQUIRE(!relative);
    CHECK(relative.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("database library: symbol names") {
    CHECK_EQ(kicad::database_library::sanitize_key("R-10k 0603/1%"), std::string("R-10k 0603/1%"));
    CHECK_EQ(kicad::database_library::sanitize_key("a<b>c\"d\\e:f\tg\nh\ri"), std::string("a_b_c_d_e_f_g_h_i"));
    CHECK_EQ(kicad::database_library::sanitize_key("Ω::µ"), std::string("Ω__µ"));
    auto library = strict(minimal());
    REQUIRE_OK(library);
    const auto& table = library->libraries()[0];
    CHECK_EQ(kicad::database_symbol_name(*library, table, "R:1"), std::string("Resistors/R_1"));
    library->globally_unique_keys() = true;
    CHECK_EQ(kicad::database_symbol_name(*library, table, "R:1"), std::string("R_1"));
}

TEST_CASE("database library: files") {
    TempDirectory dir;
    const auto path = dir.path() / "parts.kicad_dbl";
    auto library = kicad::DatabaseLibrary();
    library.name() = "Parts";
    REQUIRE_OK(kicad::write_database_library(path, library));
    const auto reread = kicad::read_database_library(path);
    REQUIRE_OK(reread);
    CHECK(*reread == library);

    const auto wrong = kicad::write_database_library(dir.path() / "parts.json", library);
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(kicad::read_database_library(dir.path() / "parts.json").error().code == ErrorCode::InvalidFileName);
    CHECK(kicad::read_database_library(dir.path() / "missing.kicad_dbl").error().code == ErrorCode::IoError);
}
