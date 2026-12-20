/// @file
/// Design blocks (.kicad_block) and design-block libraries (.kicad_blocks).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlock/Metadata.hpp"
#include "QiCad/DesignBlock/Reading.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/Schematic.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::designBlock::Part;

    const fs::path fixture = fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_blocks";

    const std::string schematicText = "(kicad_sch (version 20261130) (uuid \"a0000000-0000-4000-8000-0000000000aa\"))";
    const std::string boardText = "(kicad_pcb (version 20260206))";

    /// A fresh, empty `Test.kicad_blocks` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            _root = fs::temp_directory_path() / ("qicad_block_test_" + std::to_string(counter()++));
            fs::remove_all(_root);
            _path = _root / "Test.kicad_blocks";
            fs::create_directories(_path);
        }

        ~TempLibrary() {
            std::error_code ignored;
            fs::remove_all(_root, ignored);
        }

        TempLibrary(const TempLibrary&) = delete;
        TempLibrary& operator=(const TempLibrary&) = delete;

        [[nodiscard]] const fs::path& root() const { return _root; }

        [[nodiscard]] const fs::path& path() const { return _path; }

        /// Create `NAME.kicad_block` holding the given files (name -> text).
        fs::path block(const std::string& name, const std::vector<std::pair<std::string, std::string>>& files) const {
            const fs::path directory = _path / (name + ".kicad_block");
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

        fs::path _root;
        fs::path _path;
    };

    std::string readFile(const fs::path& path) {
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
    bool caseInsensitive(const fs::path& directory) {
        const fs::path probe = directory / "CaseProbe";
        std::ofstream(probe) << "";
        const bool result = fs::exists(directory / "caseprobe");
        fs::remove(probe);
        return result;
    }

    qicad::DesignBlock sampleBlock() {
        qicad::DesignBlock block;
        {
            auto changed = block.metadata();
            changed.description = "LED with resistor";
            REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
        }
        {
            auto changed = block.metadata();
            changed.keywords = "led indicator";
            REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
        }
        {
            auto changed = block.metadata();
            changed.fields = {{"Zeta", "first"}, {"Alpha", "second"}};
            REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
        }
        auto schematic = qicad::Schematic::parse(schematicText);
        auto board = qicad::Board::parse(boardText);
        if (schematic && board) {
            REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setSchematic(schematic->content()); }));
            REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setBoard(board->content()); }));
        }
        return block;
    }

    void expectMetadataError(const std::string& text, ErrorCode code, const std::string& needle) {
        const auto result = qicad::designBlock::Metadata::parse(text);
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
    CHECK(qicad::isValidDesignBlockName("Divider"));
    CHECK(qicad::isValidDesignBlockName("Power Supply 3.3V / 5V"));
    CHECK(qicad::isValidDesignBlockName(".hidden"));
    CHECK(!qicad::isValidDesignBlockName(""));
    for (const char* bad : {"a<b", "a>b", "a\"b", "a\\b", "a:b", "a\tb", "a\nb", "a\rb"}) {
        CHECK(!qicad::isValidDesignBlockName(bad));
        CHECK(!qicad::isWritableDesignBlockName(bad));
    }
    CHECK(qicad::isWritableDesignBlockName("Divider"));
    CHECK(qicad::isWritableDesignBlockName("Résistance"));
    CHECK(qicad::isWritableDesignBlockName("v1.2 (rev B)"));
    CHECK(qicad::isWritableDesignBlockName("COM0"));
    CHECK(qicad::isWritableDesignBlockName("CONSOLE"));
    CHECK(qicad::isWritableDesignBlockName("LPT10"));
    CHECK(qicad::isWritableDesignBlockName("my.CON"));
    for (const char* bad : {"a/b",       "a?b", "a*b", "a|b",     "a\x01b",  "a\x1f", "a\x7f", "\xff", "\xc3",    "",    "trailing.",
                            "trailing ", "CON", "con", "Nul.txt", "aux.x.y", "PRN",   "COM1",  "com9", "LPT1.v2", "lpt9"}) {
        if (qicad::isWritableDesignBlockName(bad)) {
            test::fail(__FILE__, __LINE__, std::string("\"") + bad + "\" should not be writable");
        }
    }
    CHECK(!qicad::isWritableDesignBlockName(std::string("a\0b", 3)));
    // Read whatever their names (when valid).
    CHECK(qicad::isValidDesignBlockName("CON"));
    CHECK(qicad::isValidDesignBlockName("a?b"));
}

TEST_CASE("design block names: portability collisions") {
    CHECK(qicad::designBlockNamesCollide("Led", "Led"));
    CHECK(qicad::designBlockNamesCollide("Led", "LED"));
    CHECK(!qicad::designBlockNamesCollide("Led", "Led2"));
    // Precomposed U+00E9 versus e + U+0301, and its upper case.
    CHECK(qicad::designBlockNamesCollide("R\xc3\xa9sistance", "Re\xcc\x81sistance"));
    CHECK(qicad::designBlockNamesCollide("R\xc3\xa9sistance", "RE\xcc\x81SISTANCE"));
    // Full case folding: German sharp s.
    CHECK(
        qicad::designBlockNamesCollide("Stra\xc3\x9f"
                                       "e",
                                       "STRASSE"));
    // Combining marks in either canonical order.
    CHECK(qicad::designBlockNamesCollide("a\xcc\xa3\xcc\x81", "a\xcc\x81\xcc\xa3"));
    // Hangul syllable versus its jamo.
    CHECK(qicad::designBlockNamesCollide("\xea\xb0\x80", "\xe1\x84\x80\xe1\x85\xa1"));
    // Full case folding expands the ligature fi...
    CHECK(qicad::designBlockNamesCollide("\xef\xac\x81", "FI"));
    // ...but compatibility equivalents are otherwise distinct: circled 1.
    CHECK(!qicad::designBlockNamesCollide("\xe2\x91\xa0", "1"));
    CHECK(qicad::designBlockNamesCollide("\xff", "\xff"));
    CHECK(!qicad::designBlockNamesCollide("\xff", "\xfe"));
}

// --- metadata ----------------------------------------------------------------------

TEST_CASE("design block metadata: members, field order and unknown members") {
    const auto metadata = qicad::designBlock::Metadata::parse(R"({"x_note": [1, {"b": 2}], "fields": {"Zeta": "z", "Alpha": "a", "": "empty name"},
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

    const auto text = metadata->serialize();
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
    const auto reread = qicad::designBlock::Metadata::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *metadata);
}

TEST_CASE("design block metadata: defaults and canonical empty output") {
    const auto empty = qicad::designBlock::Metadata::parse("{}");
    REQUIRE_OK(empty);
    CHECK(*empty == qicad::designBlock::Metadata{});
    const auto text = qicad::designBlock::Metadata{}.serialize({.indent = -1});
    REQUIRE_OK(text);
    CHECK_EQ(*text, std::string("{\"description\":\"\",\"keywords\":\"\",\"fields\":{}}\n"));
    // A byte-order mark and surrounding whitespace are accepted.
    CHECK(qicad::designBlock::Metadata::parse("\xEF\xBB\xBF \n{ }\n").has_value());
}

TEST_CASE("design block metadata: strict reading refuses malformed metadata") {
    expectMetadataError("{\"description\": \"x\",}", ErrorCode::InvalidJson, "");
    expectMetadataError("// note\n{}", ErrorCode::InvalidJson, "");
    expectMetadataError("{/* note */}", ErrorCode::InvalidJson, "");
    expectMetadataError("[]", ErrorCode::TypeMismatch, "expected an object");
    expectMetadataError("\"text\"", ErrorCode::TypeMismatch, "expected an object");
    expectMetadataError("{\"description\": 3}", ErrorCode::TypeMismatch, "/description");
    expectMetadataError("{\"keywords\": null}", ErrorCode::TypeMismatch, "/keywords");
    expectMetadataError("{\"fields\": []}", ErrorCode::TypeMismatch, "/fields");
    expectMetadataError("{\"fields\": {\"A\": 1}}", ErrorCode::TypeMismatch, "/fields/A");
    expectMetadataError("{\"description\": \"a\", \"description\": \"b\"}", ErrorCode::DuplicateKey, "description");
    expectMetadataError("{\"fields\": {\"A\": \"1\", \"A\": \"2\"}}", ErrorCode::DuplicateKey, "/fields");
    expectMetadataError("{\"description\": \"\xff\"}", ErrorCode::InvalidJson, "");
    // An unknown member of any type is not checked.
    CHECK(qicad::designBlock::Metadata::parse("{\"x\": null, \"version\": 3}").has_value());
}

TEST_CASE("design block metadata: lenient reading keeps wrongly typed members") {
    const auto result = qicad::designBlock::Metadata::parse(R"({"description": 7, "keywords": "kw", "fields": {"A": "1", "B": false, "C": "3"}})",
                                                            qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), std::size_t{2});
    CHECK(result->value.description.empty());
    CHECK_EQ(result->value.keywords, std::string("kw"));
    REQUIRE(result->value.fields.size() == 2);
    CHECK_EQ(result->value.fields[1].name, std::string("C"));
    CHECK_EQ(result->value.extra, qicad::OrderedJson::parse(R"({"description": 7})"));

    // Written back as it was, and refused strictly.
    const auto lenient = result->value.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .indent = -1});
    REQUIRE_OK(lenient);
    CHECK_EQ(*lenient, std::string("{\"description\":7,\"keywords\":\"kw\",\"fields\":{\"A\":\"1\",\"C\":\"3\"}}\n"));
    const auto strict = result->value.serialize();
    REQUIRE(!strict);
    CHECK_EQ(strict.error().code, ErrorCode::TypeMismatch);
    CHECK_EQ(result->value.validate().size(), std::size_t{1});

    // A typed value that was set takes precedence over the kept one.
    auto edited = result->value;
    edited.description = "fixed";
    const auto fixed = edited.serialize();
    REQUIRE_OK(fixed);
    CHECK(fixed->find("\"fixed\"") != std::string::npos);
}

TEST_CASE("design block metadata: writing refuses unrepresentable metadata") {
    qicad::designBlock::Metadata duplicates;
    duplicates.fields = {{"A", "1"}, {"B", "2"}, {"A", "3"}};
    for (const auto validation : {qicad::Validation::Strict, qicad::Validation::Lenient}) {
        const auto text = duplicates.serialize({.validation = validation});
        REQUIRE(!text);
        CHECK_EQ(text.error().code, ErrorCode::DuplicateEntry);
    }
    CHECK_EQ(duplicates.validate().size(), std::size_t{1});

    qicad::designBlock::Metadata badExtra;
    badExtra.extra = qicad::OrderedJson::array();
    CHECK_EQ(badExtra.serialize().error().code, ErrorCode::TypeMismatch);

    qicad::designBlock::Metadata badText;
    badText.keywords = "\xff";
    CHECK_EQ(badText.serialize().error().code, ErrorCode::InvalidEncoding);

    CHECK_EQ(qicad::designBlock::Metadata{}.serialize({.indent = 17}).error().code, ErrorCode::InvalidArgument);
}

// --- reading -----------------------------------------------------------------------

TEST_CASE("design block library: the fixture") {
    const auto members = qicad::DesignBlockLibrary::list(fixture);
    REQUIRE_OK(members);
    // Only immediate child directories with the suffix: not the loose file,
    // the readme or the nested block.
    REQUIRE(members->size() == 2);
    CHECK_EQ((*members)[0].name, std::string("Divider"));
    CHECK((*members)[0].hasSchematic && (*members)[0].hasBoard && (*members)[0].hasMetadata);
    CHECK_EQ((*members)[1].name, std::string("Header_Pins"));
    CHECK(!(*members)[1].hasSchematic && (*members)[1].hasBoard && !(*members)[1].hasMetadata);
    CHECK_EQ((*members)[1].boardPath(), fixture / "Header_Pins.kicad_block" / "Header_Pins.kicad_pcb");

    const auto library = qicad::DesignBlockLibrary::read(fixture);
    REQUIRE_OK(library);
    REQUIRE(library->items().size() == 2);
    CHECK(library->failures().empty());
    const auto* divider = library->find("Divider");
    REQUIRE(divider != nullptr);
    CHECK(library->find("divider") == nullptr);
    CHECK_EQ(divider->path, fixture / "Divider.kicad_block");
    CHECK(divider->problems.empty());
    CHECK_EQ(divider->block.metadata.description, std::string("Resistive voltage divider with \"tap\" output"));
    CHECK_EQ(divider->block.metadata.keywords, std::string("divider resistor\tbias"));
    REQUIRE(divider->block.metadata.fields.size() == 3);
    CHECK_EQ(divider->block.metadata.fields[0].name, std::string("Ratio"));
    CHECK_EQ(divider->block.metadata.fields[1].name, std::string("Author"));
    CHECK_EQ(divider->block.metadata.fields[2].name, std::string("Alpha"));
    CHECK(divider->block.metadata.extra.contains("x_future"));
    REQUIRE(divider->block.schematic.has_value());
    REQUIRE(divider->block.board.has_value());
    CHECK(*divider->block.schematic == qicad::Schematic::read(fixture / "Divider.kicad_block" / "Divider.kicad_sch")->content());
    CHECK(*divider->block.board == qicad::Board::read(fixture / "Divider.kicad_block" / "Divider.kicad_pcb")->contentWithFills());

    const auto* header = library->find("Header_Pins");
    REQUIRE(header != nullptr);
    CHECK(header->block.metadata == qicad::designBlock::Metadata{});
    CHECK(!header->block.schematic.has_value());
    CHECK(header->block.board.has_value());
    CHECK(!header->hasMetadata);
}

TEST_CASE("design block: reading one block directory") {
    const auto block = qicad::DesignBlock::read(fixture / "Divider.kicad_block");
    REQUIRE_OK(block);
    CHECK_EQ(block->name, std::string("Divider"));
    CHECK(block->block.schematic.has_value());
    // A trailing separator is accepted.
    const auto slashed = qicad::DesignBlock::read(fixture / "Divider.kicad_block" / "");
    REQUIRE_OK(slashed);
    CHECK_EQ(slashed->name, std::string("Divider"));

    CHECK_EQ(qicad::DesignBlock::read(fixture).error().code, ErrorCode::InvalidFileName);
    CHECK_EQ(qicad::DesignBlock::read(fixture / "Missing.kicad_block").error().code, ErrorCode::IoError);

    const auto item = qicad::DesignBlockLibrary::readItem(fixture, "Header_Pins");
    REQUIRE_OK(item);
    CHECK(item->block.board.has_value());
    CHECK_EQ(qicad::DesignBlockLibrary::readItem(fixture, "header_pins").error().code, ErrorCode::IoError);
    CHECK_EQ(qicad::DesignBlockLibrary::readItem(fixture, "Archive/Nested").error().code, ErrorCode::InvalidArgument);
    CHECK_EQ(qicad::DesignBlockLibrary::readItem(fixture, "").error().code, ErrorCode::InvalidArgument);
}

TEST_CASE("design block: reading selected payloads") {
    const auto result =
        qicad::DesignBlock::read(fixture / "Divider.kicad_block", qicad::ReadOptions{}, qicad::designBlock::Parts{.schematic = false, .board = true});
    REQUIRE_OK(result);
    CHECK(result->value.hasSchematic);
    CHECK(!result->value.block.schematic.has_value());
    CHECK(result->value.block.board.has_value());
    CHECK_EQ(result->value.block.metadata.fields.size(), std::size_t{3});

    // A broken payload that is not asked for is not read.
    TempLibrary temporaryLibrary;
    temporaryLibrary.block("Broken", {{"Broken.kicad_sch", "(kicad_sch"}, {"Broken.kicad_pcb", boardText}});
    const auto library = qicad::DesignBlockLibrary::read(temporaryLibrary.path(), qicad::ReadOptions{}, qicad::designBlock::Parts{.schematic = false});
    REQUIRE_OK(library);
    REQUIRE(library->value.items().size() == 1);
    CHECK(library->value.items()[0].hasSchematic);
    CHECK(library->value.items()[0].block.board.has_value());
    CHECK(!qicad::DesignBlockLibrary::read(temporaryLibrary.path()).has_value());
}

TEST_CASE("design block: strict and best-effort reading of bad blocks") {
    TempLibrary temporaryLibrary;
    temporaryLibrary.block("Good", {{"Good.kicad_sch", schematicText}});
    temporaryLibrary.block("Empty", {{"Empty.json", "{}"}, {"Other.kicad_sch", schematicText}});
    temporaryLibrary.block("BadMeta", {{"BadMeta.kicad_pcb", boardText}, {"BadMeta.json", "{\"fields\": [1]}"}});
    temporaryLibrary.block("BadBoard", {{"BadBoard.kicad_sch", schematicText}, {"BadBoard.kicad_pcb", "(kicad_pcb (version"}});
#if !defined(_WIN32)  // which has no file names with what a block's may not have
    temporaryLibrary.block("Bad:Name", {{"Bad:Name.kicad_sch", schematicText}});
    const auto misnamed = qicad::DesignBlock::read(temporaryLibrary.path() / "Bad:Name.kicad_block");
    REQUIRE(!misnamed.has_value());
    CHECK_EQ(misnamed.error().code, ErrorCode::InvalidValue);
#endif
    fs::create_directories(temporaryLibrary.path() / ".kicad_block");

    const qicad::ReadOptions lenient{.validation = qicad::Validation::Lenient};
    for (const auto* name : {"Empty", "BadMeta", "BadBoard"}) {
        CHECK(!qicad::DesignBlock::read(temporaryLibrary.path() / (std::string(name) + ".kicad_block")).has_value());
    }
    CHECK_EQ(qicad::DesignBlock::read(temporaryLibrary.path() / "Empty.kicad_block").error().code, ErrorCode::MissingRequiredField);
    CHECK_EQ(qicad::DesignBlock::read(temporaryLibrary.path() / "BadMeta.kicad_block").error().code, ErrorCode::TypeMismatch);
    CHECK(qicad::DesignBlock::read(temporaryLibrary.path() / "BadMeta.kicad_block").error().message.find("BadMeta.json") != std::string::npos);
    CHECK(!qicad::DesignBlockLibrary::read(temporaryLibrary.path()).has_value());

    const auto result = qicad::DesignBlockLibrary::read(temporaryLibrary.path(), lenient);
    REQUIRE_OK(result);
    const auto& library = result->value;
#if defined(_WIN32)
    REQUIRE(library.failures().size() == 1);
#else
    REQUIRE(library.failures().size() == 2);
    CHECK_EQ(library.failures()[1].name, std::string("Bad:Name"));
    CHECK_EQ(library.failures()[1].error.code, ErrorCode::InvalidValue);
#endif
    CHECK_EQ(library.failures()[0].name, std::string(""));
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
    const auto* badMetadata = library.find("BadMeta");
    REQUIRE(badMetadata != nullptr);
    REQUIRE(badMetadata->problems.size() == 0);
    CHECK(badMetadata->block.board.has_value());
    CHECK(badMetadata->block.metadata.extra.contains("fields"));

    // An unreadable payload is unavailable; the other one is offered.
    const auto* badBoard = library.find("BadBoard");
    REQUIRE(badBoard != nullptr);
    REQUIRE(badBoard->problems.size() == 1);
    CHECK_EQ(badBoard->problems[0].part, Part::Board);
    CHECK_EQ(qicad::designBlock::to_string(badBoard->problems[0].part), std::string_view("board"));
    CHECK(badBoard->hasBoard);
    CHECK(!badBoard->block.board.has_value());
    CHECK(badBoard->block.schematic.has_value());

    // Metadata whose syntax is broken is a problem even leniently.
    temporaryLibrary.block("Unparsable", {{"Unparsable.kicad_pcb", boardText}, {"Unparsable.json", "{"}});
    const auto unparsable = qicad::DesignBlock::read(temporaryLibrary.path() / "Unparsable.kicad_block", lenient);
    REQUIRE_OK(unparsable);
    REQUIRE(unparsable->value.problems.size() == 1);
    CHECK_EQ(unparsable->value.problems[0].part, Part::Metadata);
    CHECK_EQ(unparsable->value.problems[0].error.code, ErrorCode::InvalidJson);
    CHECK(unparsable->value.block.board.has_value());
}

TEST_CASE("design block library: lenient payload diagnostics name their file") {
    TempLibrary temporaryLibrary;
    temporaryLibrary.block("Future", {{"Future.kicad_pcb", "(kicad_pcb (version 20990101))"}});
    CHECK(!qicad::DesignBlockLibrary::read(temporaryLibrary.path()).has_value());
    const auto result = qicad::DesignBlockLibrary::read(temporaryLibrary.path(), {.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    REQUIRE(!result->diagnostics.empty());
    CHECK(result->diagnostics[0].message.find("Future.kicad_pcb") != std::string::npos);
}

TEST_CASE("design block library: names differing only by case are warned about") {
    TempLibrary temporaryLibrary;
    if (caseInsensitive(temporaryLibrary.path())) {
        return;  // The two directories cannot coexist here.
    }
    temporaryLibrary.block("Led", {{"Led.kicad_pcb", boardText}});
    temporaryLibrary.block("LED", {{"LED.kicad_pcb", boardText}});
    temporaryLibrary.block("Other", {{"Other.kicad_pcb", boardText}});
    // Distinct blocks, with a warning even when reading strictly.
    const auto strict = qicad::DesignBlockLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(strict);
    CHECK_EQ(strict->items().size(), std::size_t{3});
    REQUIRE(strict->portabilityWarnings().size() == 1);
    CHECK_EQ(strict->portabilityWarnings()[0].code, ErrorCode::DuplicateEntry);
    CHECK(strict->portabilityWarnings()[0].message.find("\"LED\", \"Led\"") != std::string::npos);
    const auto lenient = qicad::DesignBlockLibrary::read(temporaryLibrary.path(), {.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.empty());
    CHECK_EQ(lenient->value.portabilityWarnings().size(), std::size_t{1});
}

TEST_CASE("design block metadata: lenient reading of duplicate members uses the last value") {
    const auto result = qicad::designBlock::Metadata::parse(R"({"description": "first", "fields": {"A": "1", "B": "2", "A": "3"}, "description": "last"})",
                                                            qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), std::size_t{2});
    CHECK_EQ(result->value.description, std::string("last"));
    REQUIRE(result->value.fields.size() == 2);
    CHECK_EQ(result->value.fields[0], (qicad::designBlock::Field{"A", "3"}));
    CHECK_EQ(result->value.fields[1], (qicad::designBlock::Field{"B", "2"}));
}

TEST_CASE("design block: only regular files are payloads") {
    TempLibrary temporaryLibrary;
    const qicad::ReadOptions lenient{.validation = qicad::Validation::Lenient};

    // A directory at a payload name is an error, even when that payload is
    // not asked for.
    const fs::path odd = temporaryLibrary.block("Odd", {{"Odd.kicad_pcb", boardText}});
    fs::create_directories(odd / "Odd.kicad_sch");
    const auto members = qicad::DesignBlockLibrary::list(temporaryLibrary.path());
    REQUIRE_OK(members);
    REQUIRE(members->size() == 1);
    CHECK(!(*members)[0].hasSchematic);
    CHECK((*members)[0].hasBoard);
    const auto strict = qicad::DesignBlock::read(odd);
    REQUIRE(!strict);
    CHECK_EQ(strict.error().code, ErrorCode::IoError);
    CHECK(strict.error().message.find("Odd.kicad_sch") != std::string::npos);
    CHECK(!qicad::DesignBlock::read(odd, {}, qicad::designBlock::Parts{.schematic = false}).has_value());
    const auto bestEffort = qicad::DesignBlock::read(odd, lenient);
    REQUIRE_OK(bestEffort);
    REQUIRE(bestEffort->value.problems.size() == 1);
    CHECK_EQ(bestEffort->value.problems[0].part, Part::Schematic);
    CHECK(!bestEffort->value.hasSchematic);
    CHECK(bestEffort->value.block.board.has_value());

    // So is a directory at the metadata name.
    const fs::path oddMetadata = temporaryLibrary.block("OddMeta", {{"OddMeta.kicad_pcb", boardText}});
    fs::create_directories(oddMetadata / "OddMeta.json");
    CHECK_EQ(qicad::DesignBlock::read(oddMetadata).error().code, ErrorCode::IoError);

    // A dangling link is absent; a link to a file is present.
    const fs::path linked = temporaryLibrary.block("Linked", {{"target.pcb", boardText}});
    std::error_code ec;
    fs::create_symlink("target.pcb", linked / "Linked.kicad_pcb", ec);
    REQUIRE(!ec);
    fs::create_symlink("missing.sch", linked / "Linked.kicad_sch", ec);
    REQUIRE(!ec);
    const auto read = qicad::DesignBlock::read(linked);
    REQUIRE_OK(read);
    CHECK(read->hasBoard);
    CHECK(!read->hasSchematic);
    CHECK(read->block.board.has_value());

    // Neither payload, best-effort: kept, but it offers nothing to place.
    const fs::path dangling = temporaryLibrary.block("Dangling", {{"Dangling.json", "{}"}});
    fs::create_symlink("missing.pcb", dangling / "Dangling.kicad_pcb", ec);
    REQUIRE(!ec);
    CHECK_EQ(qicad::DesignBlock::read(dangling).error().code, ErrorCode::MissingRequiredField);
    const auto unusable = qicad::DesignBlock::read(dangling, lenient);
    REQUIRE_OK(unusable);
    REQUIRE(unusable->value.problems.size() == 1);
    CHECK_EQ(unusable->value.problems[0].part, Part::Directory);
    CHECK(!unusable->value.block.schematic && !unusable->value.block.board);
}

// --- writing -----------------------------------------------------------------------

TEST_CASE("design block: writing a new block") {
    TempLibrary temporaryLibrary;
    const auto block = sampleBlock();
    REQUIRE(block.schematic().has_value());
    REQUIRE_OK(block.writeToLibrary(temporaryLibrary.path(), "Led"));
    // Only the block: the staging directory is gone.
    CHECK_EQ(entries(temporaryLibrary.path()), std::vector<std::string>{"Led.kicad_block"});
    const fs::path directory = temporaryLibrary.path() / "Led.kicad_block";
    CHECK_EQ(entries(directory), (std::vector<std::string>{"Led.json", "Led.kicad_pcb", "Led.kicad_sch"}));
    CHECK_EQ(readFile(directory / "Led.json"), std::string("{\n"
                                                           "  \"description\": \"LED with resistor\",\n"
                                                           "  \"keywords\": \"led indicator\",\n"
                                                           "  \"fields\": {\n"
                                                           "    \"Zeta\": \"first\",\n"
                                                           "    \"Alpha\": \"second\"\n"
                                                           "  }\n"
                                                           "}\n"));
    CHECK_EQ(readFile(directory / "Led.kicad_sch"), *qicad::Schematic(*block.schematic()).serialize());
    CHECK_EQ(readFile(directory / "Led.kicad_pcb"), *qicad::Board(*block.board()).serialize());

    const auto reread = qicad::DesignBlockLibrary::readItem(temporaryLibrary.path(), "Led");
    REQUIRE_OK(reread);
    CHECK(reread->block == block.content());

    // Metadata is written even when empty; a missing payload is not written.
    qicad::DesignBlock boardOnly;
    REQUIRE_OK(boardOnly.transaction("Edit", [&](auto& m) { m.setBoard(block.board()); }));
    REQUIRE_OK(boardOnly.writeToLibrary(temporaryLibrary.path(), "Pins"));
    CHECK_EQ(entries(temporaryLibrary.path() / "Pins.kicad_block"), (std::vector<std::string>{"Pins.json", "Pins.kicad_pcb"}));
    CHECK_EQ(readFile(temporaryLibrary.path() / "Pins.kicad_block" / "Pins.json"),
             std::string("{\n  \"description\": \"\",\n  \"keywords\": \"\",\n  \"fields\": {}\n}\n"));
}

TEST_CASE("design block: rewriting an existing block") {
    TempLibrary temporaryLibrary;
    const fs::path directory = temporaryLibrary.block("Led", {{"Led.kicad_sch", schematicText}, {"Led.kicad_pcb", boardText}, {"notes.txt", "mine"}});
    fs::create_directories(directory / "3d");

    qicad::DesignBlock schematicOnly = sampleBlock();
    REQUIRE_OK(schematicOnly.transaction("Edit", [](auto& m) { m.setBoard(std::nullopt); }));
    REQUIRE_OK(schematicOnly.writeToLibrary(temporaryLibrary.path(), "Led"));
    // The board the new block lacks is removed; unrelated entries remain.
    CHECK_EQ(entries(directory), (std::vector<std::string>{"3d", "Led.json", "Led.kicad_sch", "notes.txt"}));
    CHECK_EQ(readFile(directory / "notes.txt"), std::string("mine"));
    const auto reread = qicad::DesignBlock::read(directory);
    REQUIRE_OK(reread);
    CHECK(reread->block == schematicOnly.content());
}

TEST_CASE("design block: newer payloads are not overwritten or removed") {
    TempLibrary temporaryLibrary;
    const std::string newer = "(kicad_pcb (version 20990101))";
    const fs::path directory = temporaryLibrary.block("Led", {{"Led.kicad_sch", schematicText}, {"Led.kicad_pcb", newer}});
    qicad::DesignBlock block = sampleBlock();
    {
        auto changed = block.metadata();
        changed.description = "changed";
        REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }

    const auto refused = block.writeToLibrary(temporaryLibrary.path(), "Led");
    REQUIRE(!refused);
    CHECK_EQ(refused.error().code, ErrorCode::UnsupportedVersion);
    // Nothing was changed, not even the files checked first.
    CHECK_EQ(entries(directory), (std::vector<std::string>{"Led.kicad_pcb", "Led.kicad_sch"}));
    CHECK_EQ(readFile(directory / "Led.kicad_sch"), schematicText);

    REQUIRE_OK(block.transaction("Edit", [](auto& m) { m.setBoard(std::nullopt); }));
    CHECK_EQ(block.writeToLibrary(temporaryLibrary.path(), "Led").error().code, ErrorCode::UnsupportedVersion);
    CHECK_EQ(readFile(directory / "Led.kicad_pcb"), newer);

    REQUIRE_OK(block.writeToLibrary(temporaryLibrary.path(), "Led", {.allowVersionDowngrade = true}));
    CHECK(!fs::exists(directory / "Led.kicad_pcb"));
}

TEST_CASE("design block: writing refuses invalid blocks before touching the disk") {
    TempLibrary temporaryLibrary;
    const auto block = sampleBlock();
    for (const auto* name : {"", "a/b", "a:b", "a\\b", "x\ny", "a?b", "end.", "COM1", "nul"}) {
        CHECK_EQ(block.writeToLibrary(temporaryLibrary.path(), name).error().code, ErrorCode::InvalidFileName);
    }
    CHECK_EQ(block.writeToLibrary(temporaryLibrary.root() / "Missing.kicad_blocks", "Led").error().code, ErrorCode::IoError);

    // Neither payload: refused strictly, written leniently.
    qicad::DesignBlock empty;
    CHECK_EQ(empty.writeToLibrary(temporaryLibrary.path(), "Empty").error().code, ErrorCode::MissingRequiredField);
    REQUIRE_OK(empty.writeToLibrary(temporaryLibrary.path(), "Empty", {.validation = qicad::Validation::Lenient}));
    CHECK_EQ(entries(temporaryLibrary.path() / "Empty.kicad_block"), std::vector<std::string>{"Empty.json"});

    // Invalid metadata fails the whole write.
    qicad::DesignBlock duplicates{block};
    {
        auto changed = duplicates.metadata();
        changed.fields.push_back({"Zeta", "again"});
        REQUIRE_OK(duplicates.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }
    CHECK_EQ(duplicates.writeToLibrary(temporaryLibrary.path(), "Dup").error().code, ErrorCode::DuplicateEntry);
    CHECK(!fs::exists(temporaryLibrary.path() / "Dup.kicad_block"));
    CHECK_EQ(entries(temporaryLibrary.path()), std::vector<std::string>{"Empty.kicad_block"});

    // A regular file in the way is not replaced.
    std::ofstream(temporaryLibrary.path() / "File.kicad_block") << "x";
    CHECK_EQ(block.writeToLibrary(temporaryLibrary.path(), "File").error().code, ErrorCode::IoError);
}

TEST_CASE("design block: writing a name differing only by case") {
    TempLibrary temporaryLibrary;
    if (!caseInsensitive(temporaryLibrary.path())) {
        return;
    }
    const auto block = sampleBlock();
    REQUIRE_OK(block.writeToLibrary(temporaryLibrary.path(), "Led"));
    CHECK_EQ(block.writeToLibrary(temporaryLibrary.path(), "LED").error().code, ErrorCode::DuplicateEntry);
}

TEST_CASE("design block: validation") {
    CHECK(sampleBlock().validate().empty());
    qicad::DesignBlock bad;
    {
        auto changed = bad.metadata();
        changed.fields = {{"A", "1"}, {"A", "2"}};
        REQUIRE_OK(bad.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }
    const auto problems = bad.validate();
    REQUIRE(problems.size() == 2);
    CHECK_EQ(problems[0].code, ErrorCode::MissingRequiredField);
    CHECK_EQ(problems[1].code, ErrorCode::DuplicateEntry);
    CHECK(problems[1].message.starts_with("metadata: "));
}

// --- libraries and deleting --------------------------------------------------------

TEST_CASE("design block library: creating") {
    TempLibrary temporaryLibrary;
    REQUIRE_OK(qicad::DesignBlockLibrary::create(temporaryLibrary.root() / "a" / "New.kicad_blocks"));
    CHECK(fs::is_directory(temporaryLibrary.root() / "a" / "New.kicad_blocks"));
    REQUIRE_OK(qicad::DesignBlockLibrary::create(temporaryLibrary.path()));
    CHECK_EQ(qicad::DesignBlockLibrary::create(temporaryLibrary.root() / "New.pretty").error().code, ErrorCode::InvalidFileName);
    // Reading accepts any directory.
    fs::create_directories(temporaryLibrary.root() / "plain");
    CHECK(qicad::DesignBlockLibrary::read(temporaryLibrary.root() / "plain").has_value());
    CHECK_EQ(qicad::DesignBlockLibrary::read(temporaryLibrary.root() / "missing").error().code, ErrorCode::IoError);
}

TEST_CASE("design block: deleting") {
    TempLibrary temporaryLibrary;
    temporaryLibrary.block("Plain", {{"Plain.kicad_sch", schematicText}, {"Plain.json", "{}"}});
    const fs::path busy = temporaryLibrary.block("Busy", {{"Busy.kicad_pcb", boardText}, {"notes.txt", "mine"}});

    REQUIRE_OK(qicad::DesignBlockLibrary::deleteItem(temporaryLibrary.path(), "Plain"));
    CHECK(!fs::exists(temporaryLibrary.path() / "Plain.kicad_block"));
    CHECK_EQ(qicad::DesignBlockLibrary::deleteItem(temporaryLibrary.path(), "Plain").error().code, ErrorCode::IoError);

    const auto refused = qicad::DesignBlockLibrary::deleteItem(temporaryLibrary.path(), "Busy");
    REQUIRE(!refused);
    CHECK_EQ(refused.error().code, ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("notes.txt") != std::string::npos);
    CHECK(fs::exists(busy / "Busy.kicad_pcb"));
    REQUIRE_OK(qicad::DesignBlockLibrary::deleteItem(temporaryLibrary.path(), "Busy", /*removeUnrelated=*/true));
    CHECK(entries(temporaryLibrary.path()).empty());
}
