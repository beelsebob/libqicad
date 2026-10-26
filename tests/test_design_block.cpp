// Design blocks (.kicad_block) and design-block libraries (.kicad_blocks).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;
    using kicad::design_block::Part;

    const fs::path fixture = fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_blocks";

    const std::string schematic_text = "(kicad_sch (version 20261015) (uuid \"a0000000-0000-4000-8000-0000000000aa\"))";
    const std::string board_text = "(kicad_pcb (version 20260206))";

    /// A fresh, empty `Test.kicad_blocks` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            root_ = fs::temp_directory_path() / ("kicad_rw_block_test_" + std::to_string(counter()++));
            fs::remove_all(root_);
            path_ = root_ / "Test.kicad_blocks";
            fs::create_directories(path_);
        }

        ~TempLibrary() {
            std::error_code ignored;
            fs::remove_all(root_, ignored);
        }

        TempLibrary(const TempLibrary&) = delete;
        TempLibrary& operator=(const TempLibrary&) = delete;

        [[nodiscard]] const fs::path& root() const { return root_; }

        [[nodiscard]] const fs::path& path() const { return path_; }

        /// Create `NAME.kicad_block` holding the given files (name -> text).
        fs::path block(const std::string& name, const std::vector<std::pair<std::string, std::string>>& files) const {
            const fs::path directory = path_ / (name + ".kicad_block");
            fs::create_directories(directory);
            for (const auto& [file, text] : files) {
                std::ofstream(directory / file, std::ios::binary) << text;
            }
            return directory;
        }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path root_;
        fs::path path_;
    };

    std::string read_file(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// Every entry name in a directory, sorted.
    std::vector<std::string> entries(const fs::path& directory) {
        std::vector<std::string> names;
        for (const auto& entry : fs::directory_iterator(directory)) {
            names.push_back(entry.path().filename().string());
        }
        std::ranges::sort(names);
        return names;
    }

    /// Whether the directory's filesystem treats names differing only by case as
    /// the same file.
    bool case_insensitive(const fs::path& directory) {
        const fs::path probe = directory / "CaseProbe";
        std::ofstream(probe) << "";
        const bool result = fs::exists(directory / "caseprobe");
        fs::remove(probe);
        return result;
    }

    kicad::DesignBlock sample_block() {
        kicad::DesignBlock block;
        block.metadata().description = "LED with resistor";
        block.metadata().keywords = "led indicator";
        block.metadata().fields = {{"Zeta", "first"}, {"Alpha", "second"}};
        auto schematic = kicad::parse_schematic(schematic_text);
        auto board = kicad::parse_board(board_text);
        if (schematic && board) {
            block.schematic() = *schematic;
            block.board() = *board;
        }
        return block;
    }

    void expect_metadata_error(const std::string& text, ErrorCode code, const std::string& needle) {
        const auto result = kicad::parse_design_block_metadata(text);
        CHECK(!result);
        if (!result) {
            CHECK_EQ(result.error().code, code);
            if (result.error().message.find(needle) == std::string::npos) {
                test::fail(__FILE__, __LINE__, "message \"" + result.error().message + "\" lacks \"" + needle + "\"");
            }
        }
    }

}  // namespace

// --- names -------------------------------------------------------------------------

TEST_CASE("design block names: validity and writability") {
    CHECK(kicad::is_valid_design_block_name("Divider"));
    CHECK(kicad::is_valid_design_block_name("Power Supply 3.3V / 5V"));
    CHECK(kicad::is_valid_design_block_name(".hidden"));
    CHECK(!kicad::is_valid_design_block_name(""));
    for (const char* bad : {"a<b", "a>b", "a\"b", "a\\b", "a:b", "a\tb", "a\nb", "a\rb"}) {
        CHECK(!kicad::is_valid_design_block_name(bad));
        CHECK(!kicad::is_writable_design_block_name(bad));
    }
    CHECK(kicad::is_writable_design_block_name("Divider"));
    CHECK(kicad::is_writable_design_block_name("Résistance"));
    CHECK(kicad::is_writable_design_block_name("v1.2 (rev B)"));
    CHECK(kicad::is_writable_design_block_name("COM0"));
    CHECK(kicad::is_writable_design_block_name("CONSOLE"));
    CHECK(kicad::is_writable_design_block_name("LPT10"));
    CHECK(kicad::is_writable_design_block_name("my.CON"));
    for (const char* bad : {"a/b",       "a?b", "a*b", "a|b",     "a\x01b",  "a\x1f", "a\x7f", "\xff", "\xc3",    "",    "trailing.",
                            "trailing ", "CON", "con", "Nul.txt", "aux.x.y", "PRN",   "COM1",  "com9", "LPT1.v2", "lpt9"}) {
        if (kicad::is_writable_design_block_name(bad)) {
            test::fail(__FILE__, __LINE__, std::string("\"") + bad + "\" should not be writable");
        }
    }
    CHECK(!kicad::is_writable_design_block_name(std::string("a\0b", 3)));
    // Read whatever their names (when valid).
    CHECK(kicad::is_valid_design_block_name("CON"));
    CHECK(kicad::is_valid_design_block_name("a?b"));
}

TEST_CASE("design block names: portability collisions") {
    CHECK(kicad::design_block_names_collide("Led", "Led"));
    CHECK(kicad::design_block_names_collide("Led", "LED"));
    CHECK(!kicad::design_block_names_collide("Led", "Led2"));
    // Precomposed U+00E9 versus e + U+0301, and its upper case.
    CHECK(kicad::design_block_names_collide("R\xc3\xa9sistance", "Re\xcc\x81sistance"));
    CHECK(kicad::design_block_names_collide("R\xc3\xa9sistance", "RE\xcc\x81SISTANCE"));
    // Full case folding: German sharp s.
    CHECK(
        kicad::design_block_names_collide("Stra\xc3\x9f"
                                          "e",
                                          "STRASSE"));
    // Combining marks in either canonical order.
    CHECK(kicad::design_block_names_collide("a\xcc\xa3\xcc\x81", "a\xcc\x81\xcc\xa3"));
    // Hangul syllable versus its jamo.
    CHECK(kicad::design_block_names_collide("\xea\xb0\x80", "\xe1\x84\x80\xe1\x85\xa1"));
    // Full case folding expands the ligature fi...
    CHECK(kicad::design_block_names_collide("\xef\xac\x81", "FI"));
    // ...but compatibility equivalents are otherwise distinct: circled 1.
    CHECK(!kicad::design_block_names_collide("\xe2\x91\xa0", "1"));
    CHECK(kicad::design_block_names_collide("\xff", "\xff"));
    CHECK(!kicad::design_block_names_collide("\xff", "\xfe"));
}

// --- metadata ----------------------------------------------------------------------

TEST_CASE("design block metadata: members, field order and unknown members") {
    const auto metadata = kicad::parse_design_block_metadata(
        R"({"x_note": [1, {"b": 2}], "fields": {"Zeta": "z", "Alpha": "a", "": "empty name"},
            "keywords": "k1 k2", "description": "Line\nbreak é", "a_later": {"z": 1, "a": 2}})");
    REQUIRE_OK(metadata);
    CHECK_EQ(metadata->description, std::string("Line\nbreak \xc3\xa9"));
    CHECK_EQ(metadata->keywords, std::string("k1 k2"));
    REQUIRE(metadata->fields.size() == 3);
    CHECK_EQ(metadata->fields[0].name, std::string("Zeta"));
    CHECK_EQ(metadata->fields[1].name, std::string("Alpha"));
    CHECK_EQ(metadata->fields[2].name, std::string(""));
    REQUIRE(metadata->field("Alpha") != nullptr);
    CHECK_EQ(*metadata->field("Alpha"), std::string("a"));
    CHECK(metadata->field("alpha") == nullptr);
    // Unknown members keep their order, at every level.
    CHECK_EQ(metadata->extra.dump(), std::string(R"({"x_note":[1,{"b":2}],"a_later":{"z":1,"a":2}})"));

    const auto text = kicad::serialize_design_block_metadata(*metadata);
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("{\n"
                                "  \"description\": \"Line\\nbreak \xc3\xa9\",\n"
                                "  \"keywords\": \"k1 k2\",\n"
                                "  \"fields\": {\n"
                                "    \"Zeta\": \"z\",\n"
                                "    \"Alpha\": \"a\",\n"
                                "    \"\": \"empty name\"\n"
                                "  },\n"
                                "  \"x_note\": [\n"
                                "    1,\n"
                                "    {\n"
                                "      \"b\": 2\n"
                                "    }\n"
                                "  ],\n"
                                "  \"a_later\": {\n"
                                "    \"z\": 1,\n"
                                "    \"a\": 2\n"
                                "  }\n"
                                "}\n"));
    const auto reread = kicad::parse_design_block_metadata(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *metadata);
}

TEST_CASE("design block metadata: defaults and canonical empty output") {
    const auto empty = kicad::parse_design_block_metadata("{}");
    REQUIRE_OK(empty);
    CHECK(*empty == kicad::design_block::Metadata{});
    const auto text = kicad::serialize_design_block_metadata(kicad::design_block::Metadata{}, {.indent = -1});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("{\"description\":\"\",\"keywords\":\"\",\"fields\":{}}\n"));
    // A byte-order mark and surrounding whitespace are accepted.
    CHECK(kicad::parse_design_block_metadata("\xEF\xBB\xBF \n{ }\n").has_value());
}

TEST_CASE("design block metadata: strict reading refuses malformed metadata") {
    expect_metadata_error("{\"description\": \"x\",}", ErrorCode::InvalidJson, "");
    expect_metadata_error("// note\n{}", ErrorCode::InvalidJson, "");
    expect_metadata_error("{/* note */}", ErrorCode::InvalidJson, "");
    expect_metadata_error("[]", ErrorCode::TypeMismatch, "expected an object");
    expect_metadata_error("\"text\"", ErrorCode::TypeMismatch, "expected an object");
    expect_metadata_error("{\"description\": 3}", ErrorCode::TypeMismatch, "/description");
    expect_metadata_error("{\"keywords\": null}", ErrorCode::TypeMismatch, "/keywords");
    expect_metadata_error("{\"fields\": []}", ErrorCode::TypeMismatch, "/fields");
    expect_metadata_error("{\"fields\": {\"A\": 1}}", ErrorCode::TypeMismatch, "/fields/A");
    expect_metadata_error("{\"description\": \"a\", \"description\": \"b\"}", ErrorCode::DuplicateKey, "description");
    expect_metadata_error("{\"fields\": {\"A\": \"1\", \"A\": \"2\"}}", ErrorCode::DuplicateKey, "/fields");
    expect_metadata_error("{\"description\": \"\xff\"}", ErrorCode::InvalidJson, "");
    // An unknown member of any type is not checked.
    CHECK(kicad::parse_design_block_metadata("{\"x\": null, \"version\": 3}").has_value());
}

TEST_CASE("design block metadata: lenient reading keeps wrongly typed members") {
    const auto result = kicad::parse_design_block_metadata(R"({"description": 7, "keywords": "kw", "fields": {"A": "1", "B": false, "C": "3"}})",
                                                           kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), std::size_t{2});
    CHECK(result->value.description.empty());
    CHECK_EQ(result->value.keywords, std::string("kw"));
    REQUIRE(result->value.fields.size() == 2);
    CHECK_EQ(result->value.fields[1].name, std::string("C"));
    CHECK_EQ(result->value.extra, kicad::OrderedJson::parse(R"({"description": 7})"));

    // Written back as it was, and refused strictly.
    const auto lenient = kicad::serialize_design_block_metadata(result->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient, .indent = -1});
    REQUIRE_OK(lenient);
    CHECK_EQ(*lenient, std::string("{\"description\":7,\"keywords\":\"kw\",\"fields\":{\"A\":\"1\",\"C\":\"3\"}}\n"));
    const auto strict = kicad::serialize_design_block_metadata(result->value);
    REQUIRE(!strict);
    CHECK_EQ(strict.error().code, ErrorCode::TypeMismatch);
    CHECK_EQ(kicad::validate_design_block_metadata(result->value).size(), std::size_t{1});

    // A typed value that was set takes precedence over the kept one.
    auto edited = result->value;
    edited.description = "fixed";
    const auto fixed = kicad::serialize_design_block_metadata(edited);
    REQUIRE_OK(fixed);
    CHECK(fixed->find("\"fixed\"") != std::string::npos);
}

TEST_CASE("design block metadata: writing refuses unrepresentable metadata") {
    kicad::design_block::Metadata duplicates;
    duplicates.fields = {{"A", "1"}, {"B", "2"}, {"A", "3"}};
    for (const auto validation : {kicad::Validation::Strict, kicad::Validation::Lenient}) {
        const auto text = kicad::serialize_design_block_metadata(duplicates, {.validation = validation});
        REQUIRE(!text);
        CHECK_EQ(text.error().code, ErrorCode::DuplicateEntry);
    }
    CHECK_EQ(kicad::validate_design_block_metadata(duplicates).size(), std::size_t{1});

    kicad::design_block::Metadata bad_extra;
    bad_extra.extra = kicad::OrderedJson::array();
    CHECK_EQ(kicad::serialize_design_block_metadata(bad_extra).error().code, ErrorCode::TypeMismatch);

    kicad::design_block::Metadata bad_text;
    bad_text.keywords = "\xff";
    CHECK_EQ(kicad::serialize_design_block_metadata(bad_text).error().code, ErrorCode::InvalidEncoding);

    CHECK_EQ(kicad::serialize_design_block_metadata({}, {.indent = 17}).error().code, ErrorCode::InvalidArgument);
}

// --- reading -----------------------------------------------------------------------

TEST_CASE("design block library: the fixture") {
    const auto members = kicad::list_design_block_library(fixture);
    REQUIRE_OK(members);
    // Only immediate child directories with the suffix: not the loose file,
    // the readme or the nested block.
    REQUIRE(members->size() == 2);
    CHECK_EQ((*members)[0].name, std::string("Divider"));
    CHECK((*members)[0].has_schematic && (*members)[0].has_board && (*members)[0].has_metadata);
    CHECK_EQ((*members)[1].name, std::string("Header_Pins"));
    CHECK(!(*members)[1].has_schematic && (*members)[1].has_board && !(*members)[1].has_metadata);
    CHECK_EQ((*members)[1].board_path(), fixture / "Header_Pins.kicad_block" / "Header_Pins.kicad_pcb");

    const auto library = kicad::read_design_block_library(fixture);
    REQUIRE_OK(library);
    REQUIRE(library->items().size() == 2);
    CHECK(library->failures().empty());
    const auto* divider = library->find("Divider");
    REQUIRE(divider != nullptr);
    CHECK(library->find("divider") == nullptr);
    CHECK_EQ(divider->path, fixture / "Divider.kicad_block");
    CHECK(divider->problems.empty());
    CHECK_EQ(divider->block.metadata().description, std::string("Resistive voltage divider with \"tap\" output"));
    CHECK_EQ(divider->block.metadata().keywords, std::string("divider resistor\tbias"));
    REQUIRE(divider->block.metadata().fields.size() == 3);
    CHECK_EQ(divider->block.metadata().fields[0].name, std::string("Ratio"));
    CHECK_EQ(divider->block.metadata().fields[1].name, std::string("Author"));
    CHECK_EQ(divider->block.metadata().fields[2].name, std::string("Alpha"));
    CHECK(divider->block.metadata().extra.contains("x_future"));
    REQUIRE(divider->block.schematic().has_value());
    REQUIRE(divider->block.board().has_value());
    CHECK(*divider->block.schematic() == *kicad::read_schematic(fixture / "Divider.kicad_block" / "Divider.kicad_sch"));
    CHECK(*divider->block.board() == *kicad::read_board(fixture / "Divider.kicad_block" / "Divider.kicad_pcb"));

    const auto* header = library->find("Header_Pins");
    REQUIRE(header != nullptr);
    CHECK(header->block.metadata() == kicad::design_block::Metadata{});
    CHECK(!header->block.schematic().has_value());
    CHECK(header->block.board().has_value());
    CHECK(!header->has_metadata);
}

TEST_CASE("design block: reading one block directory") {
    const auto block = kicad::read_design_block(fixture / "Divider.kicad_block");
    REQUIRE_OK(block);
    CHECK_EQ(block->name, std::string("Divider"));
    CHECK(block->block.schematic().has_value());
    // A trailing separator is accepted.
    const auto slashed = kicad::read_design_block(fixture / "Divider.kicad_block" / "");
    REQUIRE_OK(slashed);
    CHECK_EQ(slashed->name, std::string("Divider"));

    CHECK_EQ(kicad::read_design_block(fixture).error().code, ErrorCode::InvalidFileName);
    CHECK_EQ(kicad::read_design_block(fixture / "Missing.kicad_block").error().code, ErrorCode::IoError);

    const auto item = kicad::read_design_block_library_item(fixture, "Header_Pins");
    REQUIRE_OK(item);
    CHECK(item->block.board().has_value());
    CHECK_EQ(kicad::read_design_block_library_item(fixture, "header_pins").error().code, ErrorCode::IoError);
    CHECK_EQ(kicad::read_design_block_library_item(fixture, "Archive/Nested").error().code, ErrorCode::InvalidArgument);
    CHECK_EQ(kicad::read_design_block_library_item(fixture, "").error().code, ErrorCode::InvalidArgument);
}

TEST_CASE("design block: reading selected payloads") {
    const auto result =
        kicad::read_design_block(fixture / "Divider.kicad_block", kicad::ReadOptions{}, kicad::design_block::Parts{.schematic = false, .board = true});
    REQUIRE_OK(result);
    CHECK(result->value.has_schematic);
    CHECK(!result->value.block.schematic().has_value());
    CHECK(result->value.block.board().has_value());
    CHECK_EQ(result->value.block.metadata().fields.size(), std::size_t{3});

    // A broken payload that is not asked for is not read.
    TempLibrary lib;
    lib.block("Broken", {{"Broken.kicad_sch", "(kicad_sch"}, {"Broken.kicad_pcb", board_text}});
    const auto library = kicad::read_design_block_library(lib.path(), kicad::ReadOptions{}, kicad::design_block::Parts{.schematic = false});
    REQUIRE_OK(library);
    REQUIRE(library->value.items().size() == 1);
    CHECK(library->value.items()[0].has_schematic);
    CHECK(library->value.items()[0].block.board().has_value());
    CHECK(!kicad::read_design_block_library(lib.path()).has_value());
}

TEST_CASE("design block: strict and best-effort reading of bad blocks") {
    TempLibrary lib;
    lib.block("Good", {{"Good.kicad_sch", schematic_text}});
    lib.block("Empty", {{"Empty.json", "{}"}, {"Other.kicad_sch", schematic_text}});
    lib.block("BadMeta", {{"BadMeta.kicad_pcb", board_text}, {"BadMeta.json", "{\"fields\": [1]}"}});
    lib.block("BadBoard", {{"BadBoard.kicad_sch", schematic_text}, {"BadBoard.kicad_pcb", "(kicad_pcb (version"}});
    lib.block("Bad:Name", {{"Bad:Name.kicad_sch", schematic_text}});
    fs::create_directories(lib.path() / ".kicad_block");

    const kicad::ReadOptions lenient{.validation = kicad::Validation::Lenient};
    for (const auto* name : {"Empty", "BadMeta", "BadBoard", "Bad:Name"}) {
        CHECK(!kicad::read_design_block(lib.path() / (std::string(name) + ".kicad_block")).has_value());
    }
    CHECK_EQ(kicad::read_design_block(lib.path() / "Empty.kicad_block").error().code, ErrorCode::MissingRequiredField);
    CHECK_EQ(kicad::read_design_block(lib.path() / "BadMeta.kicad_block").error().code, ErrorCode::TypeMismatch);
    CHECK(kicad::read_design_block(lib.path() / "BadMeta.kicad_block").error().message.find("BadMeta.json") != std::string::npos);
    CHECK_EQ(kicad::read_design_block(lib.path() / "Bad:Name.kicad_block").error().code, ErrorCode::InvalidValue);
    CHECK(!kicad::read_design_block_library(lib.path()).has_value());

    const auto result = kicad::read_design_block_library(lib.path(), lenient);
    REQUIRE_OK(result);
    const auto& library = result->value;
    REQUIRE(library.failures().size() == 2);
    CHECK_EQ(library.failures()[0].name, std::string(""));
    CHECK_EQ(library.failures()[1].name, std::string("Bad:Name"));
    CHECK_EQ(library.failures()[1].error.code, ErrorCode::InvalidValue);
    REQUIRE(library.items().size() == 4);

    const auto* good = library.find("Good");
    REQUIRE(good != nullptr);
    CHECK(good->problems.empty());

    const auto* empty = library.find("Empty");
    REQUIRE(empty != nullptr);
    REQUIRE(empty->problems.size() == 1);
    CHECK_EQ(empty->problems[0].part, Part::Directory);
    CHECK_EQ(empty->problems[0].error.code, ErrorCode::MissingRequiredField);

    // Metadata that cannot be read leaves the defaults; the payload is kept.
    const auto* bad_meta = library.find("BadMeta");
    REQUIRE(bad_meta != nullptr);
    REQUIRE(bad_meta->problems.size() == 0);
    CHECK(bad_meta->block.board().has_value());
    CHECK(bad_meta->block.metadata().extra.contains("fields"));

    // An unreadable payload is unavailable; the other one is offered.
    const auto* bad_board = library.find("BadBoard");
    REQUIRE(bad_board != nullptr);
    REQUIRE(bad_board->problems.size() == 1);
    CHECK_EQ(bad_board->problems[0].part, Part::Board);
    CHECK_EQ(kicad::design_block::to_string(bad_board->problems[0].part), std::string_view("board"));
    CHECK(bad_board->has_board);
    CHECK(!bad_board->block.board().has_value());
    CHECK(bad_board->block.schematic().has_value());

    // Metadata whose syntax is broken is a problem even leniently.
    lib.block("Unparsable", {{"Unparsable.kicad_pcb", board_text}, {"Unparsable.json", "{"}});
    const auto unparsable = kicad::read_design_block(lib.path() / "Unparsable.kicad_block", lenient);
    REQUIRE_OK(unparsable);
    REQUIRE(unparsable->value.problems.size() == 1);
    CHECK_EQ(unparsable->value.problems[0].part, Part::Metadata);
    CHECK_EQ(unparsable->value.problems[0].error.code, ErrorCode::InvalidJson);
    CHECK(unparsable->value.block.board().has_value());
}

TEST_CASE("design block library: lenient payload diagnostics name their file") {
    TempLibrary lib;
    lib.block("Future", {{"Future.kicad_pcb", "(kicad_pcb (version 20990101))"}});
    CHECK(!kicad::read_design_block_library(lib.path()).has_value());
    const auto result = kicad::read_design_block_library(lib.path(), {.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    REQUIRE(!result->diagnostics.empty());
    CHECK(result->diagnostics[0].message.find("Future.kicad_pcb") != std::string::npos);
}

TEST_CASE("design block library: names differing only by case are warned about") {
    TempLibrary lib;
    if (case_insensitive(lib.path())) {
        return;  // The two directories cannot coexist here.
    }
    lib.block("Led", {{"Led.kicad_pcb", board_text}});
    lib.block("LED", {{"LED.kicad_pcb", board_text}});
    lib.block("Other", {{"Other.kicad_pcb", board_text}});
    // Distinct blocks, with a warning even when reading strictly.
    const auto strict = kicad::read_design_block_library(lib.path());
    REQUIRE_OK(strict);
    CHECK_EQ(strict->items().size(), std::size_t{3});
    REQUIRE(strict->portability_warnings().size() == 1);
    CHECK_EQ(strict->portability_warnings()[0].code, ErrorCode::DuplicateEntry);
    CHECK(strict->portability_warnings()[0].message.find("\"LED\", \"Led\"") != std::string::npos);
    const auto lenient = kicad::read_design_block_library(lib.path(), {.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.empty());
    CHECK_EQ(lenient->value.portability_warnings().size(), std::size_t{1});
}

TEST_CASE("design block metadata: lenient reading of duplicate members uses the last value") {
    const auto result = kicad::parse_design_block_metadata(R"({"description": "first", "fields": {"A": "1", "B": "2", "A": "3"}, "description": "last"})",
                                                           kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), std::size_t{2});
    CHECK_EQ(result->value.description, std::string("last"));
    REQUIRE(result->value.fields.size() == 2);
    CHECK_EQ(result->value.fields[0], (kicad::design_block::Field{"A", "3"}));
    CHECK_EQ(result->value.fields[1], (kicad::design_block::Field{"B", "2"}));
}

TEST_CASE("design block: only regular files are payloads") {
    TempLibrary lib;
    const kicad::ReadOptions lenient{.validation = kicad::Validation::Lenient};

    // A directory at a payload name is an error, even when that payload is
    // not asked for.
    const fs::path odd = lib.block("Odd", {{"Odd.kicad_pcb", board_text}});
    fs::create_directories(odd / "Odd.kicad_sch");
    const auto members = kicad::list_design_block_library(lib.path());
    REQUIRE_OK(members);
    REQUIRE(members->size() == 1);
    CHECK(!(*members)[0].has_schematic);
    CHECK((*members)[0].has_board);
    const auto strict = kicad::read_design_block(odd);
    REQUIRE(!strict);
    CHECK_EQ(strict.error().code, ErrorCode::IoError);
    CHECK(strict.error().message.find("Odd.kicad_sch") != std::string::npos);
    CHECK(!kicad::read_design_block(odd, {}, kicad::design_block::Parts{.schematic = false}).has_value());
    const auto best_effort = kicad::read_design_block(odd, lenient);
    REQUIRE_OK(best_effort);
    REQUIRE(best_effort->value.problems.size() == 1);
    CHECK_EQ(best_effort->value.problems[0].part, Part::Schematic);
    CHECK(!best_effort->value.has_schematic);
    CHECK(best_effort->value.block.board().has_value());

    // So is a directory at the metadata name.
    const fs::path odd_meta = lib.block("OddMeta", {{"OddMeta.kicad_pcb", board_text}});
    fs::create_directories(odd_meta / "OddMeta.json");
    CHECK_EQ(kicad::read_design_block(odd_meta).error().code, ErrorCode::IoError);

    // A dangling link is absent; a link to a file is present.
    const fs::path linked = lib.block("Linked", {{"target.pcb", board_text}});
    std::error_code ec;
    fs::create_symlink("target.pcb", linked / "Linked.kicad_pcb", ec);
    REQUIRE(!ec);
    fs::create_symlink("missing.sch", linked / "Linked.kicad_sch", ec);
    REQUIRE(!ec);
    const auto read = kicad::read_design_block(linked);
    REQUIRE_OK(read);
    CHECK(read->has_board);
    CHECK(!read->has_schematic);
    CHECK(read->block.board().has_value());

    // Neither payload, best-effort: kept, but it offers nothing to place.
    const fs::path dangling = lib.block("Dangling", {{"Dangling.json", "{}"}});
    fs::create_symlink("missing.pcb", dangling / "Dangling.kicad_pcb", ec);
    REQUIRE(!ec);
    CHECK_EQ(kicad::read_design_block(dangling).error().code, ErrorCode::MissingRequiredField);
    const auto unusable = kicad::read_design_block(dangling, lenient);
    REQUIRE_OK(unusable);
    REQUIRE(unusable->value.problems.size() == 1);
    CHECK_EQ(unusable->value.problems[0].part, Part::Directory);
    CHECK(!unusable->value.block.schematic() && !unusable->value.block.board());
}

// --- writing -----------------------------------------------------------------------

TEST_CASE("design block: writing a new block") {
    TempLibrary lib;
    const auto block = sample_block();
    REQUIRE(block.schematic().has_value());
    REQUIRE_OK(kicad::write_design_block(lib.path(), "Led", block));
    // Only the block: the staging directory is gone.
    CHECK_EQ(entries(lib.path()), std::vector<std::string>{"Led.kicad_block"});
    const fs::path directory = lib.path() / "Led.kicad_block";
    CHECK_EQ(entries(directory), (std::vector<std::string>{"Led.json", "Led.kicad_pcb", "Led.kicad_sch"}));
    CHECK_EQ(read_file(directory / "Led.json"), std::string("{\n"
                                                            "  \"description\": \"LED with resistor\",\n"
                                                            "  \"keywords\": \"led indicator\",\n"
                                                            "  \"fields\": {\n"
                                                            "    \"Zeta\": \"first\",\n"
                                                            "    \"Alpha\": \"second\"\n"
                                                            "  }\n"
                                                            "}\n"));
    CHECK_EQ(read_file(directory / "Led.kicad_sch"), *kicad::serialize_schematic(*block.schematic()));
    CHECK_EQ(read_file(directory / "Led.kicad_pcb"), *kicad::serialize_board(*block.board()));

    const auto reread = kicad::read_design_block_library_item(lib.path(), "Led");
    REQUIRE_OK(reread);
    CHECK(reread->block == block);

    // Metadata is written even when empty; a missing payload is not written.
    kicad::DesignBlock board_only;
    board_only.board() = block.board();
    REQUIRE_OK(kicad::write_design_block(lib.path(), "Pins", board_only));
    CHECK_EQ(entries(lib.path() / "Pins.kicad_block"), (std::vector<std::string>{"Pins.json", "Pins.kicad_pcb"}));
    CHECK_EQ(read_file(lib.path() / "Pins.kicad_block" / "Pins.json"),
             std::string("{\n  \"description\": \"\",\n  \"keywords\": \"\",\n  \"fields\": {}\n}\n"));
}

TEST_CASE("design block: rewriting an existing block") {
    TempLibrary lib;
    const fs::path directory = lib.block("Led", {{"Led.kicad_sch", schematic_text}, {"Led.kicad_pcb", board_text}, {"notes.txt", "mine"}});
    fs::create_directories(directory / "3d");

    kicad::DesignBlock schematic_only = sample_block();
    schematic_only.board().reset();
    REQUIRE_OK(kicad::write_design_block(lib.path(), "Led", schematic_only));
    // The board the new block lacks is removed; unrelated entries remain.
    CHECK_EQ(entries(directory), (std::vector<std::string>{"3d", "Led.json", "Led.kicad_sch", "notes.txt"}));
    CHECK_EQ(read_file(directory / "notes.txt"), std::string("mine"));
    const auto reread = kicad::read_design_block(directory);
    REQUIRE_OK(reread);
    CHECK(reread->block == schematic_only);
}

TEST_CASE("design block: newer payloads are not overwritten or removed") {
    TempLibrary lib;
    const std::string newer = "(kicad_pcb (version 20990101))";
    const fs::path directory = lib.block("Led", {{"Led.kicad_sch", schematic_text}, {"Led.kicad_pcb", newer}});
    kicad::DesignBlock block = sample_block();
    block.metadata().description = "changed";

    const auto refused = kicad::write_design_block(lib.path(), "Led", block);
    REQUIRE(!refused);
    CHECK_EQ(refused.error().code, ErrorCode::UnsupportedVersion);
    // Nothing was changed, not even the files checked first.
    CHECK_EQ(entries(directory), (std::vector<std::string>{"Led.kicad_pcb", "Led.kicad_sch"}));
    CHECK_EQ(read_file(directory / "Led.kicad_sch"), schematic_text);

    block.board().reset();
    CHECK_EQ(kicad::write_design_block(lib.path(), "Led", block).error().code, ErrorCode::UnsupportedVersion);
    CHECK_EQ(read_file(directory / "Led.kicad_pcb"), newer);

    REQUIRE_OK(kicad::write_design_block(lib.path(), "Led", block, {.allow_version_downgrade = true}));
    CHECK(!fs::exists(directory / "Led.kicad_pcb"));
}

TEST_CASE("design block: writing refuses invalid blocks before touching the disk") {
    TempLibrary lib;
    const auto block = sample_block();
    for (const auto* name : {"", "a/b", "a:b", "a\\b", "x\ny", "a?b", "end.", "COM1", "nul"}) {
        CHECK_EQ(kicad::write_design_block(lib.path(), name, block).error().code, ErrorCode::InvalidFileName);
    }
    CHECK_EQ(kicad::write_design_block(lib.root() / "Missing.kicad_blocks", "Led", block).error().code, ErrorCode::IoError);

    // Neither payload: refused strictly, written leniently.
    kicad::DesignBlock empty;
    CHECK_EQ(kicad::write_design_block(lib.path(), "Empty", empty).error().code, ErrorCode::MissingRequiredField);
    REQUIRE_OK(kicad::write_design_block(lib.path(), "Empty", empty, {.validation = kicad::Validation::Lenient}));
    CHECK_EQ(entries(lib.path() / "Empty.kicad_block"), std::vector<std::string>{"Empty.json"});

    // Invalid metadata fails the whole write.
    auto duplicates = block;
    duplicates.metadata().fields.push_back({"Zeta", "again"});
    CHECK_EQ(kicad::write_design_block(lib.path(), "Dup", duplicates).error().code, ErrorCode::DuplicateEntry);
    CHECK(!fs::exists(lib.path() / "Dup.kicad_block"));
    CHECK_EQ(entries(lib.path()), std::vector<std::string>{"Empty.kicad_block"});

    // A regular file in the way is not replaced.
    std::ofstream(lib.path() / "File.kicad_block") << "x";
    CHECK_EQ(kicad::write_design_block(lib.path(), "File", block).error().code, ErrorCode::IoError);
}

TEST_CASE("design block: writing a name differing only by case") {
    TempLibrary lib;
    if (!case_insensitive(lib.path())) {
        return;
    }
    const auto block = sample_block();
    REQUIRE_OK(kicad::write_design_block(lib.path(), "Led", block));
    CHECK_EQ(kicad::write_design_block(lib.path(), "LED", block).error().code, ErrorCode::DuplicateEntry);
}

TEST_CASE("design block: validation") {
    CHECK(kicad::validate_design_block(sample_block()).empty());
    kicad::DesignBlock bad;
    bad.metadata().fields = {{"A", "1"}, {"A", "2"}};
    const auto problems = kicad::validate_design_block(bad);
    REQUIRE(problems.size() == 2);
    CHECK_EQ(problems[0].code, ErrorCode::MissingRequiredField);
    CHECK_EQ(problems[1].code, ErrorCode::DuplicateEntry);
    CHECK(problems[1].message.starts_with("metadata: "));
}

// --- libraries and deleting --------------------------------------------------------

TEST_CASE("design block library: creating") {
    TempLibrary lib;
    REQUIRE_OK(kicad::create_design_block_library(lib.root() / "a" / "New.kicad_blocks"));
    CHECK(fs::is_directory(lib.root() / "a" / "New.kicad_blocks"));
    REQUIRE_OK(kicad::create_design_block_library(lib.path()));
    CHECK_EQ(kicad::create_design_block_library(lib.root() / "New.pretty").error().code, ErrorCode::InvalidFileName);
    // Reading accepts any directory.
    fs::create_directories(lib.root() / "plain");
    CHECK(kicad::read_design_block_library(lib.root() / "plain").has_value());
    CHECK_EQ(kicad::read_design_block_library(lib.root() / "missing").error().code, ErrorCode::IoError);
}

TEST_CASE("design block: deleting") {
    TempLibrary lib;
    lib.block("Plain", {{"Plain.kicad_sch", schematic_text}, {"Plain.json", "{}"}});
    const fs::path busy = lib.block("Busy", {{"Busy.kicad_pcb", board_text}, {"notes.txt", "mine"}});

    REQUIRE_OK(kicad::delete_design_block(lib.path(), "Plain"));
    CHECK(!fs::exists(lib.path() / "Plain.kicad_block"));
    CHECK_EQ(kicad::delete_design_block(lib.path(), "Plain").error().code, ErrorCode::IoError);

    const auto refused = kicad::delete_design_block(lib.path(), "Busy");
    REQUIRE(!refused);
    CHECK_EQ(refused.error().code, ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("notes.txt") != std::string::npos);
    CHECK(fs::exists(busy / "Busy.kicad_pcb"));
    REQUIRE_OK(kicad::delete_design_block(lib.path(), "Busy", /*remove_unrelated=*/true));
    CHECK(entries(lib.path()).empty());
}
