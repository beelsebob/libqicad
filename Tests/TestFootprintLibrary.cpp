/// @file
/// Footprint library directories (.pretty).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;

    /// A fresh, empty `NAME.pretty` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            _root = fs::temp_directory_path() / ("qicad_lib_test_" + std::to_string(counter()++));
            fs::remove_all(_root);
            _path = _root / "Test.pretty";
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

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _root;
        fs::path _path;
    };

    void writeFile(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string readFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    std::string footprint(const std::string& name, const std::string& body = "") {
        return "(footprint \"" + name + "\" (version 20260206) (layer \"F.Cu\")" + body + ")";
    }

    std::vector<std::string> memberNames(const fs::path& directory) {
        std::vector<std::string> names;
        if (auto members = qicad::FootprintLibrary::list(directory)) {
            for (const auto& member : *members) {
                names.push_back(member.name);
            }
        }
        return names;
    }

    /// Whether the directory's filesystem treats names differing only by case as
    /// the same file.
    bool caseInsensitive(const fs::path& directory) {
        const fs::path probe = directory / "CaseProbe";
        writeFile(probe, "");
        const bool result = fs::exists(directory / "caseprobe");
        fs::remove(probe);
        return result;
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

}  // namespace

TEST_CASE("footprint library: only immediate .kicad_mod files are members") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "SOIC-8.kicad_mod", footprint("SOIC-8"));
    writeFile(temporaryLibrary.path() / "A.B.kicad_mod", footprint("A.B"));
    writeFile(temporaryLibrary.path() / "R.kicad_mod.bak", "not a footprint");
    writeFile(temporaryLibrary.path() / "R.kicad_mod~", "not a footprint");
    writeFile(temporaryLibrary.path() / "README.md", "docs");
    writeFile(temporaryLibrary.path() / ".kicad_mod", "no stem");
    fs::create_directories(temporaryLibrary.path() / "sub");
    writeFile(temporaryLibrary.path() / "sub" / "Nested.kicad_mod", footprint("Nested"));
    fs::create_directories(temporaryLibrary.path() / "Dir.kicad_mod");

    const auto members = qicad::FootprintLibrary::list(temporaryLibrary.path());
    REQUIRE_OK(members);
    REQUIRE(members->size() == 2);
    CHECK_EQ((*members)[0].name, std::string("A.B"));
    CHECK((*members)[0].path == temporaryLibrary.path() / "A.B.kicad_mod");
    CHECK_EQ((*members)[1].name, std::string("SOIC-8"));

    const auto library = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(library);
    CHECK(library->items().size() == 2);
    CHECK(library->failures().empty());
    CHECK(library->find("A.B") != nullptr);
    CHECK(library->find("A") == nullptr);
    CHECK(library->find("Nested") == nullptr);
}

TEST_CASE("footprint library: the item name is the file stem, not the record name") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Stem.kicad_mod", footprint("RecordName"));
    const auto library = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(library);
    REQUIRE(library->items().size() == 1);
    CHECK_EQ(library->items()[0].name, std::string("Stem"));
    CHECK_EQ(library->items()[0].file.libraryId, std::string("RecordName"));
    CHECK(library->find("RecordName") == nullptr);

    const auto item = qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Stem");
    REQUIRE_OK(item);
    CHECK(item->content() == library->items()[0].file);
}

TEST_CASE("footprint library: a missing or non-directory library fails") {
    TempLibrary temporaryLibrary;
    CHECK(qicad::FootprintLibrary::list(temporaryLibrary.path() / "missing.pretty").error().code == ErrorCode::IoError);
    writeFile(temporaryLibrary.root() / "file.pretty", "");
    CHECK(qicad::FootprintLibrary::read(temporaryLibrary.root() / "file.pretty").error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: an empty directory is an empty library") {
    TempLibrary temporaryLibrary;
    const auto library = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(library);
    CHECK(library->items().empty());
}

TEST_CASE("footprint library: a bad member fails strictly and is reported in lenient mode") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Good.kicad_mod", footprint("Good"));
    writeFile(temporaryLibrary.path() / "Bad.kicad_mod", "(footprint \"Bad\"");
    writeFile(temporaryLibrary.path() / "Odd.kicad_mod", footprint("Odd", " (attr smd) (solder_mask_margin \"x\")"));

    const auto strict = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("Bad.kicad_mod") != std::string::npos);

    const auto lenient = qicad::FootprintLibrary::read(temporaryLibrary.path(), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    const auto& library = lenient->value;
    REQUIRE(library.items().size() == 2);
    CHECK_EQ(library.items()[0].name, std::string("Good"));
    CHECK_EQ(library.items()[1].name, std::string("Odd"));
    REQUIRE(library.failures().size() == 1);
    CHECK_EQ(library.failures()[0].name, std::string("Bad"));
    CHECK(library.failures()[0].path == temporaryLibrary.path() / "Bad.kicad_mod");
    CHECK(library.failures()[0].error.code == ErrorCode::InvalidSyntax);
    CHECK(library.find("Bad") == nullptr);
    REQUIRE(!lenient->diagnostics.empty());
    for (const auto& diagnostic : lenient->diagnostics) {
        CHECK(diagnostic.message.find("Odd.kicad_mod") != std::string::npos);
    }

    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Good").has_value());
    CHECK(!qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Bad").has_value());
}

TEST_CASE("footprint library: item lookup") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Item.kicad_mod", footprint("Item"));
    writeFile(temporaryLibrary.path() / "Ab.kicad_mod", footprint("Ab"));

    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Item").has_value());
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Ab")->libraryId() == "Ab");
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Missing").error().code == ErrorCode::IoError);
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Item.kicad_mod").error().code == ErrorCode::IoError);
    // Identity is exact and case-sensitive, whatever the filesystem.
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "ab").error().code == ErrorCode::IoError);
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "ITEM").error().code == ErrorCode::IoError);
    CHECK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "AB").error().code == ErrorCode::IoError);
    CHECK(fs::exists(temporaryLibrary.path() / "Ab.kicad_mod"));
    if (!caseInsensitive(temporaryLibrary.path())) {
        writeFile(temporaryLibrary.path() / "aB.kicad_mod", footprint("aB"));
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Ab")->libraryId() == "Ab");
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "aB")->libraryId() == "aB");
        REQUIRE_OK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "aB"));
        CHECK((memberNames(temporaryLibrary.path()) == std::vector<std::string>{"Ab", "Item"}));
    }

    const std::vector<std::string> unusable{"", ".", "..", "../Test.pretty/Item", std::string("It\0em", 5)};
    for (const auto& bad : unusable) {
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), bad).error().code == ErrorCode::InvalidArgument);
        CHECK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), bad).error().code == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("footprint library: names differing only by case are diagnosed in lenient mode") {
    TempLibrary temporaryLibrary;
    if (caseInsensitive(temporaryLibrary.path())) {
        return;  // The two cannot coexist.
    }
    writeFile(temporaryLibrary.path() / "Ab.kicad_mod", footprint("Ab"));
    writeFile(temporaryLibrary.path() / "aB.kicad_mod", footprint("aB"));
    writeFile(temporaryLibrary.path() / "Other.kicad_mod", footprint("Other"));
    const auto strict = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(strict);
    CHECK(strict->items().size() == 3);
    const auto lenient = qicad::FootprintLibrary::read(temporaryLibrary.path(), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->value.items().size() == 3);
    REQUIRE(lenient->diagnostics.size() == 1);
    CHECK(lenient->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(lenient->diagnostics[0].message.find("\"Ab\", \"aB\"") != std::string::npos);
}

TEST_CASE("footprint library: writing an item") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Other.kicad_mod", footprint("Other"));
    writeFile(temporaryLibrary.path() / "LICENSE", "licence");
    const std::string otherBefore = readFile(temporaryLibrary.path() / "Other.kicad_mod");

    auto file = qicad::Footprint::parse(footprint("lib:Old", R"( (at 3 4) (placed yes) (path "/abc")
        (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "GND")))"));
    REQUIRE_OK(file);
    REQUIRE_OK(file->writeToLibrary(temporaryLibrary.path(), "New.Part"));

    CHECK((entries(temporaryLibrary.path()) == std::vector<std::string>{"LICENSE", "New.Part.kicad_mod", "Other.kicad_mod"}));
    CHECK_EQ(readFile(temporaryLibrary.path() / "Other.kicad_mod"), otherBefore);

    const std::string text = readFile(temporaryLibrary.path() / "New.Part.kicad_mod");
    CHECK(text.find("(footprint \"New.Part\"") != std::string::npos);
    for (const std::string_view absent : {"lib:", "Old", "(at 3 4)", "placed", "path", "net"}) {
        CHECK(text.find(absent) == std::string::npos);
    }

    const auto reread = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(reread);
    REQUIRE(reread->find("New.Part") != nullptr);
    CHECK_EQ(reread->find("New.Part")->file.libraryId, std::string("New.Part"));

    // Saving again replaces only that member.
    REQUIRE_OK(file->transaction("Edit", [&](auto& m) { m.setDescription("updated"); }));
    REQUIRE_OK(file->writeToLibrary(temporaryLibrary.path(), "New.Part"));
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "New.Part")->description() == "updated");
    CHECK_EQ(readFile(temporaryLibrary.path() / "Other.kicad_mod"), otherBefore);
    CHECK(entries(temporaryLibrary.path()).size() == 3);
}

TEST_CASE("footprint library: write refusals") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Part.kicad_mod", footprint("Part"));
    const auto file = qicad::Footprint("X");

    const std::vector<std::string> unportable{
        "",
        ".",
        "..",
        "a/b",
        "a\\b",
        "a:b",
        "a*b",
        "a?b",
        "a\"b",
        "a<b",
        "a>b",
        "a|b",
        "tab\there",
        std::string("nul\0", 4),
        "CON",
        "con.x",
        "Lpt1",
        "\xff",
        std::string(246, 'x')};
    for (const auto& bad : unportable) {
        const auto written = file.writeToLibrary(temporaryLibrary.path(), bad);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidFileName);
    }
#if !defined(_WIN32)  // where the whole path may usually have only 259 characters
    CHECK(file.writeToLibrary(temporaryLibrary.path(), std::string(245, 'x')).has_value());
#endif

    // A name differing only by case is a distinct item, unless the filesystem
    // would make its file the existing member's.
    const auto byCase = file.writeToLibrary(temporaryLibrary.path(), "PART");
    if (caseInsensitive(temporaryLibrary.path())) {
        REQUIRE(!byCase);
        CHECK(byCase.error().code == ErrorCode::DuplicateEntry);
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Part")->libraryId() == "Part");
    } else {
        REQUIRE_OK(byCase);
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Part")->libraryId() == "Part");
        CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "PART")->libraryId() == "PART");
    }

    const auto instance = file.writeToLibrary(temporaryLibrary.path(), "Y", qicad::WriteOptions{.keepBoardInstanceData = true});
    REQUIRE(!instance);
    CHECK(instance.error().code == ErrorCode::InvalidArgument);

    CHECK(file.writeToLibrary(temporaryLibrary.path() / "missing.pretty", "Y").error().code == ErrorCode::IoError);

    // An existing member from a newer format is not downgraded silently.
    writeFile(temporaryLibrary.path() / "Future.kicad_mod", "(footprint \"Future\" (version 99999999) (layer \"F.Cu\"))");
    CHECK(file.writeToLibrary(temporaryLibrary.path(), "Future").error().code == ErrorCode::UnsupportedVersion);
    CHECK(file.writeToLibrary(temporaryLibrary.path(), "Future", qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
}

TEST_CASE("footprint library: dot-prefixed files are candidate members") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Good.kicad_mod", footprint("Good"));
    writeFile(temporaryLibrary.path() / "._Good.kicad_mod", std::string("\0\5\26\7", 4));  // AppleDouble-style metadata
    CHECK((memberNames(temporaryLibrary.path()) == std::vector<std::string>{"._Good", "Good"}));

    const auto strict = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("._Good.kicad_mod") != std::string::npos);

    const auto lenient = qicad::FootprintLibrary::read(temporaryLibrary.path(), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    REQUIRE(lenient->value.items().size() == 1);
    CHECK_EQ(lenient->value.items()[0].name, std::string("Good"));
    REQUIRE(lenient->value.failures().size() == 1);
    CHECK_EQ(lenient->value.failures()[0].name, std::string("._Good"));

    writeFile(temporaryLibrary.path() / ".Hidden.kicad_mod", footprint("Hidden"));
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), ".Hidden").has_value());
}

TEST_CASE("footprint library: the extension is exactly lower-case .kicad_mod") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "Lower.kicad_mod", footprint("Lower"));
    if (caseInsensitive(temporaryLibrary.path())) {
        // Listing reports the name the file was created with.
        CHECK((memberNames(temporaryLibrary.path()) == std::vector<std::string>{"Lower"}));
        return;
    }
    writeFile(temporaryLibrary.path() / "Upper.KICAD_MOD", footprint("Upper"));
    writeFile(temporaryLibrary.path() / "Mixed.Kicad_Mod", footprint("Mixed"));
    CHECK((memberNames(temporaryLibrary.path()) == std::vector<std::string>{"Lower"}));
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "Upper").error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: existing members are read whatever their names") {
    TempLibrary temporaryLibrary;
#if defined(_WIN32)
    // The whole path may usually have only 259 characters, and no name a colon.
    const std::string longName(100, 'x');
    const std::string punctuated = "a\x7f" "b";
#else
    const std::string longName(244, 'x');  // 254 bytes with the extension
    const std::string punctuated = "a:b";
#endif
    writeFile(temporaryLibrary.path() / "CON.kicad_mod", footprint("CON"));
    writeFile(temporaryLibrary.path() / (longName + ".kicad_mod"), footprint("X"));
    writeFile(temporaryLibrary.path() / (punctuated + ".kicad_mod"), footprint("a"));
    const auto library = qicad::FootprintLibrary::read(temporaryLibrary.path());
    REQUIRE_OK(library);
    CHECK(library->items().size() == 3);
    CHECK(library->find("CON") != nullptr);
    CHECK(library->find(longName) != nullptr);
    CHECK(library->find(punctuated) != nullptr);
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "CON").has_value());
    CHECK(qicad::FootprintLibrary::readItem(temporaryLibrary.path(), longName).has_value());
    // Writing them back under those names is refused by the write policy.
    CHECK(qicad::Footprint(library->find("CON")->file).writeToLibrary(temporaryLibrary.path(), "CON").error().code == ErrorCode::InvalidFileName);
    REQUIRE_OK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "CON"));
}

TEST_CASE("footprint library: portable item names") {
    for (const std::string_view good : {"SOIC-8", "A.B", "R_0603 (1608 Metric)", "µ-part", "CONN", "COM", "LPTX", "x.CON", "...", "a."}) {
        CHECK(qicad::isPortableFootprintItemName(good));
    }
    for (const std::string_view bad : {"", ".", "..", "a/b", "a:b", "nul", "COM7", "aux.part", "a\x7f"}) {
        CHECK(!qicad::isPortableFootprintItemName(bad));
    }
}

TEST_CASE("footprint library: deleting items and libraries") {
    TempLibrary temporaryLibrary;
    writeFile(temporaryLibrary.path() / "A.kicad_mod", footprint("A"));
    writeFile(temporaryLibrary.path() / "B.kicad_mod", footprint("B"));
    writeFile(temporaryLibrary.path() / "notes.txt", "keep me");

    REQUIRE_OK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "A"));
    CHECK((entries(temporaryLibrary.path()) == std::vector<std::string>{"B.kicad_mod", "notes.txt"}));
    CHECK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "A").error().code == ErrorCode::IoError);
    CHECK(qicad::FootprintLibrary::deleteItem(temporaryLibrary.path(), "notes").error().code == ErrorCode::IoError);

    const auto refused = qicad::FootprintLibrary::deleteLibrary(temporaryLibrary.path());
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("notes.txt") != std::string::npos);
    CHECK(fs::exists(temporaryLibrary.path() / "B.kicad_mod"));

    fs::create_directories(temporaryLibrary.path() / "sub");
    fs::remove(temporaryLibrary.path() / "notes.txt");
    CHECK(qicad::FootprintLibrary::deleteLibrary(temporaryLibrary.path()).error().code == ErrorCode::InvalidArgument);
    REQUIRE_OK(qicad::FootprintLibrary::deleteLibrary(temporaryLibrary.path(), true));
    CHECK(!fs::exists(temporaryLibrary.path()));

    REQUIRE_OK(qicad::FootprintLibrary::create(temporaryLibrary.path()));
    writeFile(temporaryLibrary.path() / "C.kicad_mod", footprint("C"));
    REQUIRE_OK(qicad::FootprintLibrary::deleteLibrary(temporaryLibrary.path()));
    CHECK(!fs::exists(temporaryLibrary.path()));
    CHECK(qicad::FootprintLibrary::deleteLibrary(temporaryLibrary.path()).error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: creating a library") {
    TempLibrary temporaryLibrary;
    const fs::path created = temporaryLibrary.root() / "deep" / "New.pretty";
    REQUIRE_OK(qicad::FootprintLibrary::create(created));
    CHECK(fs::is_directory(created));
    REQUIRE_OK(qicad::FootprintLibrary::create(created));  // already exists
    REQUIRE_OK(qicad::FootprintLibrary::create(temporaryLibrary.root() / "Slash.pretty/"));
    CHECK(qicad::FootprintLibrary::create(temporaryLibrary.root() / "NoSuffix").error().code == ErrorCode::InvalidFileName);
    CHECK(!fs::exists(temporaryLibrary.root() / "NoSuffix"));
    writeFile(temporaryLibrary.root() / "File.pretty", "");
    CHECK(qicad::FootprintLibrary::create(temporaryLibrary.root() / "File.pretty").error().code == ErrorCode::IoError);

    // A library under any directory name can still be read and written.
    fs::create_directories(temporaryLibrary.root() / "plain");
    REQUIRE_OK(qicad::Footprint("P").writeToLibrary(temporaryLibrary.root() / "plain", "P"));
    CHECK((memberNames(temporaryLibrary.root() / "plain") == std::vector<std::string>{"P"}));
}

TEST_CASE("footprint library: full fixture round trip through a library") {
    TempLibrary temporaryLibrary;
    const auto source = qicad::Footprint::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_mod");
    REQUIRE_OK(source);
    REQUIRE_OK(source->writeToLibrary(temporaryLibrary.path(), "SOIC-8_Test"));
    const auto reread = qicad::FootprintLibrary::readItem(temporaryLibrary.path(), "SOIC-8_Test");
    REQUIRE_OK(reread);
    const auto expected = source->serialize();
    const auto actual = reread->serialize();
    REQUIRE_OK(expected);
    REQUIRE_OK(actual);
    CHECK_EQ(*actual, *expected);
}
