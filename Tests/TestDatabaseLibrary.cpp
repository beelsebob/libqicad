/// @file
/// Reading, writing and validating .kicad_dbl documents.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include "QiCad/Common.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DatabaseLibrary/Connection.hpp"
#include "QiCad/DatabaseLibrary/TableMapping.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::Json;
    using qicad::Validation;

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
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

    qicad::Result<qicad::DatabaseLibrary> strict(const Json& document) {
        return qicad::DatabaseLibrary::parse(document.dump());
    }

    qicad::ReadResult<qicad::DatabaseLibrary> lenient(const Json& document) {
        auto result = qicad::DatabaseLibrary::parse(document.dump(), qicad::ReadOptions{.validation = Validation::Lenient});
        REQUIRE_OK(result);
        return std::move(*result);
    }

    void checkRefused(const Json& document, ErrorCode code, std::string_view location) {
        const auto result = strict(document);
        REQUIRE(!result);
        CHECK(result.error().code == code);
        if (!result.error().message.starts_with(location)) {
            test::fail(__FILE__, __LINE__, "unexpected location in: " + result.error().message);
        }
    }

    void checkWriteRefused(const qicad::DatabaseLibrary& library, ErrorCode code, std::string_view location) {
        const auto result = library.toJson();
        REQUIRE(!result);
        CHECK(result.error().code == code);
        if (!result.error().message.starts_with(location)) {
            test::fail(__FILE__, __LINE__, "unexpected location in: " + result.error().message);
        }
    }

    qicad::Json written(const qicad::DatabaseLibrary& library, const qicad::WriteOptions& options = {}) {
        auto document = library.toJson(options);
        REQUIRE_OK(document);
        return std::move(*document);
    }

    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("qicad_dbl_test_" + std::to_string(counter()++));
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

}  // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("database library: full fixture is read") {
    const auto library = qicad::DatabaseLibrary::parse(fixture("full.kicad_dbl"));
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), 1);
    CHECK_EQ(library->filename(), std::string("parts.kicad_dbl"));
    CHECK(library->metadataExtra().at("generator_note") == "kept");
    CHECK_EQ(library->name(), std::string("Company parts"));
    CHECK_EQ(library->description(), std::string("Parts from the company database"));

    const auto& source = library->source();
    CHECK_EQ(source.typeOrDefault(), std::string("odbc"));
    CHECK_EQ(source.dsn, std::string("parts-dsn"));
    CHECK_EQ(source.username, std::string("reader"));
    CHECK(!source.password);
    CHECK_EQ(source.timeoutOrDefault(), 5);
    CHECK(source.usesConnectionString());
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
    CHECK_EQ(resistors.properties.footprintFilters, std::string("Footprint Filters"));
    CHECK_EQ(resistors.properties.keywords, std::string("Keywords"));
    CHECK_EQ(resistors.properties.excludeFromSimulation, std::string("No Sim"));
    CHECK_EQ(resistors.properties.excludeFromBom, std::string("No BOM"));
    CHECK_EQ(resistors.properties.excludeFromBoard, std::string("No Board"));
    CHECK(resistors.extra.at("colour") == "red");
    REQUIRE(resistors.fields.size() == 4U);
    CHECK_EQ(resistors.fields[0].column, std::string("MPN"));
    CHECK_EQ(resistors.fields[0].name, std::string("Manufacturer Part"));
    CHECK_EQ(resistors.fields[0].visibleInChooser, true);
    CHECK_EQ(resistors.fields[1].visibleOnAdd, true);
    CHECK(!resistors.fields[1].inheritProperties);
    CHECK_EQ(resistors.fields[3].inheritProperties, true);
    CHECK(resistors.fields[3].extra.at("display_hint") == 3);
    // The Footprint mapping of the footprints column is not applied as a field.
    CHECK(resistors.applies(resistors.fields[0]));
    CHECK(!resistors.applies(resistors.fields[2]));

    // A table without optional members.
    const auto& capacitors = library->libraries()[1];
    CHECK(!capacitors.pins);
    CHECK(capacitors.properties == qicad::databaseLibrary::Properties{});
    CHECK(capacitors.fields.empty());
    CHECK(library->findTable("Capacitors") == &capacitors);
    CHECK(library->findTable("capacitors") == nullptr);

    // Zero is an ordinary value, not an omitted one.
    CHECK_EQ(library->cache().maxSize, std::int64_t{0});
    CHECK_EQ(library->cache().maxSizeOrDefault(), 0);
    CHECK_EQ(library->cache().maxAgeOrDefault(), 120);
    CHECK_EQ(library->globallyUniqueKeys(), false);
    CHECK(library->extra().at("vendor_extension").at("anything") == Json::array({1, 2, 3}));
    CHECK(qicad::databaseMappingProblems(*library).empty());
}

TEST_CASE("database library: missing members take their defaults") {
    const auto library = strict(Json::parse(R"({"meta": {"version": 1}, "libraries": [{"fields": [{}]}]})"));
    REQUIRE_OK(library);
    CHECK_EQ(library->version(), qicad::databaseLibrary::versions::current);
    CHECK(!library->name());
    CHECK_EQ(library->source().typeOrDefault(), std::string("odbc"));
    CHECK_EQ(library->source().timeoutOrDefault(), 2);
    CHECK(!library->source().usesConnectionString());
    CHECK_EQ(library->cache().maxSizeOrDefault(), 256);
    CHECK_EQ(library->cache().maxAgeOrDefault(), 60);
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
    const auto problems = qicad::databaseMappingProblems(*library);
    REQUIRE(problems.size() == 3U);
    CHECK(problems[0].message.starts_with("/libraries/0/table:"));
    CHECK(problems[1].message.starts_with("/libraries/0/footprints:"));
    CHECK(problems[2].message.starts_with("/libraries/1/fields/0/name:"));
    CHECK(problems[0].code == ErrorCode::MissingRequiredField);
    // Mapping problems do not stop the descriptor being written.
    CHECK(library->toJson().has_value());
}

TEST_CASE("database library: strict reading refuses structural and type errors") {
    CHECK(!qicad::DatabaseLibrary::parse("[]"));
    CHECK(!qicad::DatabaseLibrary::parse("{"));
    CHECK(qicad::DatabaseLibrary::parse(R"({"name": "a", "name": "b"})").error().code == ErrorCode::DuplicateKey);

    auto doc = minimal();
    doc["libraries"] = Json::object();
    checkRefused(doc, ErrorCode::TypeMismatch, "/libraries");

    doc = minimal();
    doc["libraries"].push_back("Capacitors");
    checkRefused(doc, ErrorCode::TypeMismatch, "/libraries/1");

    doc = minimal();
    doc["libraries"][0]["fields"].push_back(7);
    checkRefused(doc, ErrorCode::TypeMismatch, "/libraries/0/fields/1");

    const auto wrongType = [](const std::string& pointer, Json value) {
        auto document = minimal();
        document[Json::json_pointer(pointer)] = std::move(value);
        checkRefused(document, ErrorCode::TypeMismatch, pointer);
    };
    wrongType("/meta", 1);
    wrongType("/meta/version", "1");
    wrongType("/meta/version", 1.5);
    wrongType("/meta/filename", 3);
    wrongType("/name", Json::array());
    wrongType("/description", false);
    wrongType("/source", "odbc");
    wrongType("/source/type", 1);
    wrongType("/source/password", nullptr);
    wrongType("/source/timeout_seconds", "2");
    wrongType("/cache", Json::array());
    wrongType("/cache/max_age", true);
    wrongType("/globally_unique_keys", 1);
    wrongType("/libraries/0/name", 1);
    wrongType("/libraries/0/key", nullptr);
    wrongType("/libraries/0/pins", Json::object());
    wrongType("/libraries/0/properties", "Description");
    wrongType("/libraries/0/properties/keywords", Json::array({"a"}));
    wrongType("/libraries/0/properties/exclude_from_bom", true);
    wrongType("/libraries/0/fields", Json::object());
    wrongType("/libraries/0/fields/0/column", 2);
    wrongType("/libraries/0/fields/0/show_name", "false");

    doc = minimal();
    doc["meta"]["version"] = -1;
    checkRefused(doc, ErrorCode::OutOfRange, "/meta/version");

    // The version is required: there is no implicit version 0 or 1.
    doc = minimal();
    doc.erase("meta");
    checkRefused(doc, ErrorCode::MissingRequiredField, "(document root)");
    doc["meta"] = Json::object({{"filename", "parts.kicad_dbl"}});
    checkRefused(doc, ErrorCode::MissingRequiredField, "/meta");
    const auto relaxed = lenient(doc);
    REQUIRE(relaxed.diagnostics.size() == 1U);
    CHECK_EQ(relaxed.value.version(), qicad::databaseLibrary::versions::current);
}

TEST_CASE("database library: comments are accepted but never written") {
    const auto library = qicad::DatabaseLibrary::parse(R"(// leading comment
        {
            "meta": {"version": 1 /* block */},
            // line comment
            "name": "Parts"
        })");
    REQUIRE_OK(library);
    CHECK_EQ(library->name(), std::string("Parts"));
    const auto text = library->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("//") == std::string::npos);
    CHECK(text->find("/*") == std::string::npos);
}

TEST_CASE("database library: duplicate sub-library names") {
    auto doc = minimal();
    doc["libraries"].push_back(doc["libraries"][0]);
    doc["libraries"].push_back(Json::parse(R"({"name": "", "table": "a"})"));
    doc["libraries"].push_back(Json::parse(R"({"name": "", "table": "b"})"));
    checkRefused(doc, ErrorCode::DuplicateEntry, "/libraries/1/name");
    // Leniently they are kept, and reported; empty names are not duplicates.
    const auto result = lenient(doc);
    REQUIRE(result.diagnostics.size() == 1U);
    CHECK(result.diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK_EQ(result.value.libraries().size(), 4U);
    const auto problems = qicad::databaseMappingProblems(result.value);
    CHECK(std::ranges::count_if(problems, [](const qicad::Error& e) { return e.code == ErrorCode::DuplicateEntry; }) == 1);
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
    CHECK_EQ(library->source().typeOrDefault(), std::string("future-mechanism"));
    CHECK_EQ(library->cache().maxAge, std::int64_t{-5});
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
    CHECK(!library.source().timeoutSeconds);
    CHECK(library.source().extra.at("timeout_seconds") == "soon");
    CHECK(library.libraries()[0].table.empty());
    CHECK(library.libraries()[0].extra.at("table") == 42);
    REQUIRE(library.libraries()[0].fields.size() == 1U);  // the non-object entry is dropped
    CHECK(library.libraries()[0].fields[0].extra.at("visible_on_add") == "yes");
    CHECK(library.extra().at("cache") == "big");

    // Lenient writing gives the rejected values back verbatim...
    const auto document = written(library, qicad::WriteOptions{.validation = Validation::Lenient});
    CHECK(document.at("source").at("timeout_seconds") == "soon");
    CHECK(document.at("libraries")[0].at("table") == 42);
    CHECK(document.at("libraries")[0].at("fields")[0].at("visible_on_add") == "yes");
    CHECK(document.at("cache") == "big");
    // ...and strict writing refuses them.
    checkWriteRefused(library, ErrorCode::TypeMismatch, "/source/timeout_seconds");
    CHECK(library.validate().size() == 4U);

    // A typed value set later replaces the kept one.
    qicad::DatabaseLibrary repaired{library};
    {
        auto changed = repaired.libraries()[0];
        changed.table = "resistors";
        REQUIRE_OK(repaired.transaction("Edit", [&](auto& m) { return m.replaceLibrary(repaired.libraryIds()[0], changed); }));
    }
    CHECK(written(repaired, qicad::WriteOptions{.validation = Validation::Lenient}).at("libraries")[0].at("table") == "resistors");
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
    CHECK_EQ(r.properties.footprintFilters, std::string("Filters"));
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
    CHECK(library->isNewerVersion());
    CHECK(library->libraries()[0].extra.at("future_member") == true);
    const auto relaxed = lenient(doc);
    REQUIRE(relaxed.diagnostics.size() == 1U);
    CHECK(relaxed.diagnostics[0].code == ErrorCode::UnsupportedVersion);

    checkWriteRefused(*library, ErrorCode::UnsupportedVersion, "/meta/version");
    CHECK(!library->validate().empty());
    // A downgrade needs the caller's permission and a provably lossless result:
    // material this library does not interpret makes that unprovable.
    checkWriteRefused(*library, ErrorCode::UnsupportedVersion, "/meta/version");
    const auto unprovable = library->toJson(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE(!unprovable);
    CHECK(unprovable.error().code == ErrorCode::ConversionRefused);
    qicad::DatabaseLibrary plain{*library};
    {
        auto changed = plain.libraries()[0];
        changed.extra = Json::object();
        REQUIRE_OK(plain.transaction("Edit", [&](auto& m) { return m.replaceLibrary(plain.libraryIds()[0], changed); }));
    }
    const auto downgraded = written(plain, qicad::WriteOptions{.allowVersionDowngrade = true});
    CHECK(downgraded.at("meta").at("version") == 1);
    CHECK(downgraded.at("libraries")[0].at("name") == "Resistors");
    qicad::DatabaseLibrary metadataExtension{plain};
    {
        auto changed = metadataExtension.metadataExtra();
        changed["schema_hint"] = 2;
        REQUIRE_OK(metadataExtension.transaction("Edit", [&](auto& m) { m.setMetadataExtra(changed); }));
    }
    CHECK(!metadataExtension.toJson(qicad::WriteOptions{.allowVersionDowngrade = true}));
    // A known member without a version-1 value type (kept by lenient reading)
    // also defeats the proof.
    auto retyped = minimal();
    retyped["meta"]["version"] = 2;
    retyped["cache"]["max_age"] = "1 minute";
    const auto kept = lenient(retyped);
    const auto retypedWrite = kept.value.toJson(qicad::WriteOptions{.validation = Validation::Lenient, .allowVersionDowngrade = true});
    REQUIRE(!retypedWrite);
    CHECK(retypedWrite.error().code == ErrorCode::ConversionRefused);

    // An existing newer file is not overwritten.
    TempDirectory directory;
    const auto path = directory.path() / "future.kicad_dbl";
    std::ofstream(path) << doc.dump();
    const auto refused = qicad::DatabaseLibrary().write(path);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(qicad::DatabaseLibrary().write(path, qicad::WriteOptions{.allowVersionDowngrade = true}));
}

// --- writing ---------------------------------------------------------------------

TEST_CASE("database library: the fixture round-trips") {
    const auto library = qicad::DatabaseLibrary::parse(fixture("full.kicad_dbl"));
    REQUIRE_OK(library);
    const auto text = library->serialize();
    REQUIRE_OK(text);
    const auto reread = qicad::DatabaseLibrary::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *library);
    // What was present is written, unknown members included; a table's
    // properties object and fields array are always written.
    auto expected = Json::parse(fixture("full.kicad_dbl"));
    expected["libraries"][1]["properties"] = Json::object();
    expected["libraries"][1]["fields"] = Json::array();
    CHECK(Json::parse(*text) == expected);
    CHECK(library->validate().empty());
}

TEST_CASE("database library: canonical output") {
    const auto document = written(qicad::DatabaseLibrary());
    CHECK(document == Json::parse(R"({"meta": {"version": 1}, "source": {}, "libraries": [], "cache": {}})"));

    // Required table and field members are written even when empty.
    qicad::DatabaseLibrary library;
    qicad::databaseLibrary::TableMapping empty;
    empty.fields.emplace_back();
    REQUIRE_OK(library.transaction("Edit", [&](auto& m) { m.addLibrary(empty); }));
    const auto table = written(library).at("libraries")[0];
    CHECK(table == Json::parse(R"({"name": "", "table": "", "key": "", "symbols": "", "footprints": "",
                                   "properties": {}, "fields": [{"column": "", "name": ""}]})"));

    // Order is kept.
    {
        auto changed = library.libraries()[0];
        changed.name = "B";
        REQUIRE_OK(library.transaction("Edit", [&](auto& m) { return m.replaceLibrary(library.libraryIds()[0], changed); }));
    }
    qicad::databaseLibrary::TableMapping a;
    a.name = "A";
    REQUIRE_OK(library.transaction("Edit", [&](auto& m) { m.addLibrary(a); }));
    {
        auto changed = library.libraries()[0];
        changed.fields.emplace_back().name = "Second";
        REQUIRE_OK(library.transaction("Edit", [&](auto& m) { return m.replaceLibrary(library.libraryIds()[0], changed); }));
    }
    const auto ordered = written(library);
    CHECK(ordered.at("libraries")[0].at("name") == "B");
    CHECK(ordered.at("libraries")[1].at("name") == "A");
    CHECK(ordered.at("libraries")[0].at("fields")[1].at("name") == "Second");
}

TEST_CASE("database library: strict writing refuses non-canonical values") {
    auto library = strict(minimal());
    REQUIRE_OK(library);
    qicad::DatabaseLibrary slash{*library};
    {
        auto changed = slash.libraries()[0];
        changed.name = "Passives/Resistors";
        REQUIRE_OK(slash.transaction("Edit", [&](auto& m) { return m.replaceLibrary(slash.libraryIds()[0], changed); }));
    }
    checkWriteRefused(slash, ErrorCode::InvalidValue, "/libraries/0/name");
    CHECK(written(slash, qicad::WriteOptions{.validation = Validation::Lenient}).at("libraries")[0].at("name") == "Passives/Resistors");

    qicad::DatabaseLibrary negative{*library};
    {
        auto changed = negative.cache();
        changed.maxSize = -1;
        REQUIRE_OK(negative.transaction("Edit", [&](auto& m) { m.setCache(changed); }));
    }
    checkWriteRefused(negative, ErrorCode::OutOfRange, "/cache/max_size");
    {
        auto changed = negative.cache();
        changed.maxSize = 0;
        REQUIRE_OK(negative.transaction("Edit", [&](auto& m) { m.setCache(changed); }));
    }
    CHECK(negative.toJson().has_value());

    qicad::DatabaseLibrary badExtra{*library};
    {
        auto changed = badExtra.source();
        changed.extra = Json::array();
        REQUIRE_OK(badExtra.transaction("Edit", [&](auto& m) { m.setSource(changed); }));
    }
    CHECK(!badExtra.toJson());
    CHECK(!library->toJson(qicad::WriteOptions{.indent = 40}));
}

TEST_CASE("database library: the password is written unless omitted") {
    auto doc = minimal();
    doc["source"]["username"] = "user";
    doc["source"]["password"] = "secret";
    const auto library = strict(doc);
    REQUIRE_OK(library);
    CHECK_EQ(library->source().password, std::string("secret"));
    CHECK(written(*library).at("source").at("password") == "secret");
    const auto omitted = written(*library, qicad::WriteOptions{.omitDatabasePassword = true});
    CHECK(!omitted.at("source").contains("password"));
    CHECK(omitted.at("source").at("username") == "user");
}

// --- helpers ---------------------------------------------------------------------

TEST_CASE("database library: list values are split on their separators") {
    using List = std::vector<std::string>;
    CHECK(qicad::databaseLibrary::splitList("") == List{});
    CHECK(qicad::databaseLibrary::splitList("Device:R") == List{"Device:R"});
    CHECK(qicad::databaseLibrary::splitList("A:x;B:y\tC:z\r\nD:w") == (List{"A:x", "B:y", "C:z", "D:w"}));
    CHECK(qicad::databaseLibrary::splitList(";;A:x;") == List{"A:x"});
    CHECK(qicad::databaseLibrary::splitList("A:x; B:y") == (List{"A:x", " B:y"}));
}

TEST_CASE("database library: ${CWD} is the descriptor's directory") {
    const std::filesystem::path libraries = test::rooted("/libs");
    qicad::databaseLibrary::Source source;
    const auto empty = source.resolvedConnectionString(libraries / "parts.kicad_dbl");
    REQUIRE_OK(empty);
    CHECK(empty->empty());
    source.connectionString = "Database=${CWD}/a.db;Backup=${CWD}/b.db;Other=${cwd}";
    const auto resolved = source.resolvedConnectionString(libraries / "./old/../parts.kicad_dbl");
    REQUIRE_OK(resolved);
    CHECK_EQ(*resolved, "Database=" + libraries.string() + "/a.db;Backup=" + libraries.string() + "/b.db;Other=${cwd}");
    // The caller resolves a relative path first.
    const auto relative = source.resolvedConnectionString("parts.kicad_dbl");
    REQUIRE(!relative);
    CHECK(relative.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("database library: symbol names") {
    CHECK_EQ(qicad::databaseLibrary::sanitizeKey("R-10k 0603/1%"), std::string("R-10k 0603/1%"));
    CHECK_EQ(qicad::databaseLibrary::sanitizeKey("a<b>c\"d\\e:f\tg\nh\ri"), std::string("a_b_c_d_e_f_g_h_i"));
    CHECK_EQ(qicad::databaseLibrary::sanitizeKey("Ω::µ"), std::string("Ω__µ"));
    auto library = strict(minimal());
    REQUIRE_OK(library);
    const auto& table = library->libraries()[0];
    CHECK_EQ(qicad::databaseSymbolName(*library, table, "R:1"), std::string("Resistors/R_1"));
    REQUIRE_OK(library->transaction("Edit", [&](auto& m) { m.setGloballyUniqueKeys(true); }));
    CHECK_EQ(qicad::databaseSymbolName(*library, table, "R:1"), std::string("R_1"));
}

TEST_CASE("database library: files") {
    TempDirectory directory;
    const auto path = directory.path() / "parts.kicad_dbl";
    auto library = qicad::DatabaseLibrary();
    REQUIRE_OK(library.transaction("Edit", [&](auto& m) { m.setName("Parts"); }));
    REQUIRE_OK(library.write(path));
    const auto reread = qicad::DatabaseLibrary::read(path);
    REQUIRE_OK(reread);
    CHECK(*reread == library);

    const auto wrong = library.write(directory.path() / "parts.json");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(qicad::DatabaseLibrary::read(directory.path() / "parts.json").error().code == ErrorCode::InvalidFileName);
    CHECK(qicad::DatabaseLibrary::read(directory.path() / "missing.kicad_dbl").error().code == ErrorCode::IoError);
}

TEST_CASE("database library: sources that are files") {
    using qicad::databaseLibrary::SourceType;
    const std::filesystem::path libraries = test::rooted("/libs");
    qicad::databaseLibrary::Source source;
    CHECK(source.knownType() == SourceType::Odbc);
    CHECK(!source.isFile());
    CHECK(!source.resolvedPath(libraries / "parts.kicad_dbl"));
    source.type = "sqlite";
    CHECK(source.knownType() == SourceType::Sqlite);
    CHECK(source.isFile());
    CHECK(!source.resolvedPath(libraries / "parts.kicad_dbl"));  // it gives no path
    source.path = "${CWD}/db/parts.sqlite";
    const auto resolved = source.resolvedPath(libraries / "parts.kicad_dbl");
    REQUIRE_OK(resolved);
    CHECK(*resolved == libraries / "db/parts.sqlite");
    CHECK(!source.resolvedPath("parts.kicad_dbl"));
    // Left from when it was an ODBC one, and not used.
    source.connectionString = "Database=x";
    CHECK(!source.usesConnectionString());
    source.type = "access";
    CHECK(source.knownType() == SourceType::Access);
    source.type = "future";
    CHECK(!source.knownType());

    const auto read = [](const std::string& type) {
        return qicad::DatabaseLibrary::parse(R"({"meta": {"version": 1}, "source": {"type": ")" + type + R"(", "path": "${CWD}/a.db"}, "libraries": []})");
    };
    const auto sqlite = read("sqlite");
    REQUIRE_OK(sqlite);
    CHECK_EQ(*sqlite->source().path, std::string("${CWD}/a.db"));
    CHECK(sqlite->serialize()->find("${CWD}/a.db") != std::string::npos);
    CHECK_EQ(sqlite->compatibility(qicad::KiCadRelease::V10).refused.size(), 1U);
    CHECK(read("odbc")->compatibility(qicad::KiCadRelease::V10).exact());
    CHECK_EQ(read("future")->compatibility(qicad::KiCadRelease::V10).unverified.size(), 1U);
}
