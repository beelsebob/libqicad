// Footprint library directories (.pretty).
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

    /// A fresh, empty `NAME.pretty` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            root_ = fs::temp_directory_path() / ("kicad_rw_lib_test_" + std::to_string(counter()++));
            fs::remove_all(root_);
            path_ = root_ / "Test.pretty";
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

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path root_;
        fs::path path_;
    };

    void write_file(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string read_file(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    std::string footprint(const std::string& name, const std::string& body = "") {
        return "(footprint \"" + name + "\" (version 20260206) (layer \"F.Cu\")" + body + ")";
    }

    std::vector<std::string> member_names(const fs::path& directory) {
        std::vector<std::string> names;
        if (auto members = kicad::list_footprint_library(directory)) {
            for (const auto& member : *members) {
                names.push_back(member.name);
            }
        }
        return names;
    }

    /// Whether the directory's filesystem treats names differing only by case as
    /// the same file.
    bool case_insensitive(const fs::path& directory) {
        const fs::path probe = directory / "CaseProbe";
        write_file(probe, "");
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
    TempLibrary lib;
    write_file(lib.path() / "SOIC-8.kicad_mod", footprint("SOIC-8"));
    write_file(lib.path() / "A.B.kicad_mod", footprint("A.B"));
    write_file(lib.path() / "R.kicad_mod.bak", "not a footprint");
    write_file(lib.path() / "R.kicad_mod~", "not a footprint");
    write_file(lib.path() / "README.md", "docs");
    write_file(lib.path() / ".kicad_mod", "no stem");
    fs::create_directories(lib.path() / "sub");
    write_file(lib.path() / "sub" / "Nested.kicad_mod", footprint("Nested"));
    fs::create_directories(lib.path() / "Dir.kicad_mod");

    const auto members = kicad::list_footprint_library(lib.path());
    REQUIRE_OK(members);
    REQUIRE(members->size() == 2);
    CHECK_EQ((*members)[0].name, std::string("A.B"));
    CHECK((*members)[0].path == lib.path() / "A.B.kicad_mod");
    CHECK_EQ((*members)[1].name, std::string("SOIC-8"));

    const auto library = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(library);
    CHECK(library->items().size() == 2);
    CHECK(library->failures().empty());
    CHECK(library->find("A.B") != nullptr);
    CHECK(library->find("A") == nullptr);
    CHECK(library->find("Nested") == nullptr);
}

TEST_CASE("footprint library: the item name is the file stem, not the record name") {
    TempLibrary lib;
    write_file(lib.path() / "Stem.kicad_mod", footprint("RecordName"));
    const auto library = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(library);
    REQUIRE(library->items().size() == 1);
    CHECK_EQ(library->items()[0].name, std::string("Stem"));
    CHECK_EQ(library->items()[0].file.footprint().lib_id, std::string("RecordName"));
    CHECK(library->find("RecordName") == nullptr);

    const auto item = kicad::read_footprint_library_item(lib.path(), "Stem");
    REQUIRE_OK(item);
    CHECK(*item == library->items()[0].file);
}

TEST_CASE("footprint library: a missing or non-directory library fails") {
    TempLibrary lib;
    CHECK(kicad::list_footprint_library(lib.path() / "missing.pretty").error().code == ErrorCode::IoError);
    write_file(lib.root() / "file.pretty", "");
    CHECK(kicad::read_footprint_library(lib.root() / "file.pretty").error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: an empty directory is an empty library") {
    TempLibrary lib;
    const auto library = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(library);
    CHECK(library->items().empty());
}

TEST_CASE("footprint library: a bad member fails strictly and is reported in lenient mode") {
    TempLibrary lib;
    write_file(lib.path() / "Good.kicad_mod", footprint("Good"));
    write_file(lib.path() / "Bad.kicad_mod", "(footprint \"Bad\"");
    write_file(lib.path() / "Odd.kicad_mod", footprint("Odd", " (attr smd) (solder_mask_margin \"x\")"));

    const auto strict = kicad::read_footprint_library(lib.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("Bad.kicad_mod") != std::string::npos);

    const auto lenient = kicad::read_footprint_library(lib.path(), kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    const auto& library = lenient->value;
    REQUIRE(library.items().size() == 2);
    CHECK_EQ(library.items()[0].name, std::string("Good"));
    CHECK_EQ(library.items()[1].name, std::string("Odd"));
    REQUIRE(library.failures().size() == 1);
    CHECK_EQ(library.failures()[0].name, std::string("Bad"));
    CHECK(library.failures()[0].path == lib.path() / "Bad.kicad_mod");
    CHECK(library.failures()[0].error.code == ErrorCode::InvalidSyntax);
    CHECK(library.find("Bad") == nullptr);
    REQUIRE(!lenient->diagnostics.empty());
    for (const auto& diagnostic : lenient->diagnostics) {
        CHECK(diagnostic.message.find("Odd.kicad_mod") != std::string::npos);
    }

    CHECK(kicad::read_footprint_library_item(lib.path(), "Good").has_value());
    CHECK(!kicad::read_footprint_library_item(lib.path(), "Bad").has_value());
}

TEST_CASE("footprint library: item lookup") {
    TempLibrary lib;
    write_file(lib.path() / "Item.kicad_mod", footprint("Item"));
    write_file(lib.path() / "Ab.kicad_mod", footprint("Ab"));

    CHECK(kicad::read_footprint_library_item(lib.path(), "Item").has_value());
    CHECK(kicad::read_footprint_library_item(lib.path(), "Ab")->footprint().lib_id == "Ab");
    CHECK(kicad::read_footprint_library_item(lib.path(), "Missing").error().code == ErrorCode::IoError);
    CHECK(kicad::read_footprint_library_item(lib.path(), "Item.kicad_mod").error().code == ErrorCode::IoError);
    // Identity is exact and case-sensitive, whatever the filesystem.
    CHECK(kicad::read_footprint_library_item(lib.path(), "ab").error().code == ErrorCode::IoError);
    CHECK(kicad::read_footprint_library_item(lib.path(), "ITEM").error().code == ErrorCode::IoError);
    CHECK(kicad::delete_footprint_library_item(lib.path(), "AB").error().code == ErrorCode::IoError);
    CHECK(fs::exists(lib.path() / "Ab.kicad_mod"));
    if (!case_insensitive(lib.path())) {
        write_file(lib.path() / "aB.kicad_mod", footprint("aB"));
        CHECK(kicad::read_footprint_library_item(lib.path(), "Ab")->footprint().lib_id == "Ab");
        CHECK(kicad::read_footprint_library_item(lib.path(), "aB")->footprint().lib_id == "aB");
        REQUIRE_OK(kicad::delete_footprint_library_item(lib.path(), "aB"));
        CHECK((member_names(lib.path()) == std::vector<std::string>{"Ab", "Item"}));
    }

    const std::vector<std::string> unusable{"", ".", "..", "../Test.pretty/Item", std::string("It\0em", 5)};
    for (const auto& bad : unusable) {
        CHECK(kicad::read_footprint_library_item(lib.path(), bad).error().code == ErrorCode::InvalidArgument);
        CHECK(kicad::delete_footprint_library_item(lib.path(), bad).error().code == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("footprint library: names differing only by case are diagnosed in lenient mode") {
    TempLibrary lib;
    if (case_insensitive(lib.path())) {
        return;  // The two cannot coexist.
    }
    write_file(lib.path() / "Ab.kicad_mod", footprint("Ab"));
    write_file(lib.path() / "aB.kicad_mod", footprint("aB"));
    write_file(lib.path() / "Other.kicad_mod", footprint("Other"));
    const auto strict = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(strict);
    CHECK(strict->items().size() == 3);
    const auto lenient = kicad::read_footprint_library(lib.path(), kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(lenient->value.items().size() == 3);
    REQUIRE(lenient->diagnostics.size() == 1);
    CHECK(lenient->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(lenient->diagnostics[0].message.find("\"Ab\", \"aB\"") != std::string::npos);
}

TEST_CASE("footprint library: writing an item") {
    TempLibrary lib;
    write_file(lib.path() / "Other.kicad_mod", footprint("Other"));
    write_file(lib.path() / "LICENSE", "licence");
    const std::string other_before = read_file(lib.path() / "Other.kicad_mod");

    auto file = kicad::parse_footprint(footprint("lib:Old", R"( (at 3 4) (placed yes) (path "/abc")
        (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "GND")))"));
    REQUIRE_OK(file);
    REQUIRE_OK(kicad::write_footprint_library_item(lib.path(), "New.Part", *file));

    CHECK((entries(lib.path()) == std::vector<std::string>{"LICENSE", "New.Part.kicad_mod", "Other.kicad_mod"}));
    CHECK_EQ(read_file(lib.path() / "Other.kicad_mod"), other_before);

    const std::string text = read_file(lib.path() / "New.Part.kicad_mod");
    CHECK(text.find("(footprint \"New.Part\"") != std::string::npos);
    for (const std::string_view absent : {"lib:", "Old", "(at 3 4)", "placed", "path", "net"}) {
        CHECK(text.find(absent) == std::string::npos);
    }

    const auto reread = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(reread);
    REQUIRE(reread->find("New.Part") != nullptr);
    CHECK_EQ(reread->find("New.Part")->file.footprint().lib_id, std::string("New.Part"));

    // Saving again replaces only that member.
    file->footprint().descr = "updated";
    REQUIRE_OK(kicad::write_footprint_library_item(lib.path(), "New.Part", *file));
    CHECK(kicad::read_footprint_library_item(lib.path(), "New.Part")->footprint().descr == "updated");
    CHECK_EQ(read_file(lib.path() / "Other.kicad_mod"), other_before);
    CHECK(entries(lib.path()).size() == 3);
}

TEST_CASE("footprint library: write refusals") {
    TempLibrary lib;
    write_file(lib.path() / "Part.kicad_mod", footprint("Part"));
    const auto file = kicad::FootprintFile("X");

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
        const auto written = kicad::write_footprint_library_item(lib.path(), bad, file);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidFileName);
    }
    CHECK(kicad::write_footprint_library_item(lib.path(), std::string(245, 'x'), file).has_value());

    // A name differing only by case is a distinct item, unless the filesystem
    // would make its file the existing member's.
    const auto by_case = kicad::write_footprint_library_item(lib.path(), "PART", file);
    if (case_insensitive(lib.path())) {
        REQUIRE(!by_case);
        CHECK(by_case.error().code == ErrorCode::DuplicateEntry);
        CHECK(kicad::read_footprint_library_item(lib.path(), "Part")->footprint().lib_id == "Part");
    } else {
        REQUIRE_OK(by_case);
        CHECK(kicad::read_footprint_library_item(lib.path(), "Part")->footprint().lib_id == "Part");
        CHECK(kicad::read_footprint_library_item(lib.path(), "PART")->footprint().lib_id == "PART");
    }

    const auto instance = kicad::write_footprint_library_item(lib.path(), "Y", file, kicad::WriteOptions{.keep_board_instance_data = true});
    REQUIRE(!instance);
    CHECK(instance.error().code == ErrorCode::InvalidArgument);

    CHECK(kicad::write_footprint_library_item(lib.path() / "missing.pretty", "Y", file).error().code == ErrorCode::IoError);

    // An existing member from a newer format is not downgraded silently.
    write_file(lib.path() / "Future.kicad_mod", "(footprint \"Future\" (version 99999999) (layer \"F.Cu\"))");
    CHECK(kicad::write_footprint_library_item(lib.path(), "Future", file).error().code == ErrorCode::UnsupportedVersion);
    CHECK(kicad::write_footprint_library_item(lib.path(), "Future", file, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());
}

TEST_CASE("footprint library: dot-prefixed files are candidate members") {
    TempLibrary lib;
    write_file(lib.path() / "Good.kicad_mod", footprint("Good"));
    write_file(lib.path() / "._Good.kicad_mod", std::string("\0\5\26\7", 4));  // AppleDouble-style metadata
    CHECK((member_names(lib.path()) == std::vector<std::string>{"._Good", "Good"}));

    const auto strict = kicad::read_footprint_library(lib.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("._Good.kicad_mod") != std::string::npos);

    const auto lenient = kicad::read_footprint_library(lib.path(), kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    REQUIRE(lenient->value.items().size() == 1);
    CHECK_EQ(lenient->value.items()[0].name, std::string("Good"));
    REQUIRE(lenient->value.failures().size() == 1);
    CHECK_EQ(lenient->value.failures()[0].name, std::string("._Good"));

    write_file(lib.path() / ".Hidden.kicad_mod", footprint("Hidden"));
    CHECK(kicad::read_footprint_library_item(lib.path(), ".Hidden").has_value());
}

TEST_CASE("footprint library: the extension is exactly lower-case .kicad_mod") {
    TempLibrary lib;
    write_file(lib.path() / "Lower.kicad_mod", footprint("Lower"));
    if (case_insensitive(lib.path())) {
        // Listing reports the name the file was created with.
        CHECK((member_names(lib.path()) == std::vector<std::string>{"Lower"}));
        return;
    }
    write_file(lib.path() / "Upper.KICAD_MOD", footprint("Upper"));
    write_file(lib.path() / "Mixed.Kicad_Mod", footprint("Mixed"));
    CHECK((member_names(lib.path()) == std::vector<std::string>{"Lower"}));
    CHECK(kicad::read_footprint_library_item(lib.path(), "Upper").error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: existing members are read whatever their names") {
    TempLibrary lib;
    const std::string long_name(244, 'x');  // 254 bytes with the extension
    write_file(lib.path() / "CON.kicad_mod", footprint("CON"));
    write_file(lib.path() / (long_name + ".kicad_mod"), footprint("X"));
    write_file(lib.path() / "a:b.kicad_mod", footprint("a"));
    const auto library = kicad::read_footprint_library(lib.path());
    REQUIRE_OK(library);
    CHECK(library->items().size() == 3);
    CHECK(library->find("CON") != nullptr);
    CHECK(library->find(long_name) != nullptr);
    CHECK(library->find("a:b") != nullptr);
    CHECK(kicad::read_footprint_library_item(lib.path(), "CON").has_value());
    CHECK(kicad::read_footprint_library_item(lib.path(), long_name).has_value());
    // Writing them back under those names is refused by the write policy.
    CHECK(kicad::write_footprint_library_item(lib.path(), "CON", library->find("CON")->file).error().code == ErrorCode::InvalidFileName);
    REQUIRE_OK(kicad::delete_footprint_library_item(lib.path(), "CON"));
}

TEST_CASE("footprint library: portable item names") {
    for (const std::string_view good : {"SOIC-8", "A.B", "R_0603 (1608 Metric)", "µ-part", "CONN", "COM", "LPTX", "x.CON", "...", "a."}) {
        CHECK(kicad::is_portable_footprint_item_name(good));
    }
    for (const std::string_view bad : {"", ".", "..", "a/b", "a:b", "nul", "COM7", "aux.part", "a\x7f"}) {
        CHECK(!kicad::is_portable_footprint_item_name(bad));
    }
}

TEST_CASE("footprint library: deleting items and libraries") {
    TempLibrary lib;
    write_file(lib.path() / "A.kicad_mod", footprint("A"));
    write_file(lib.path() / "B.kicad_mod", footprint("B"));
    write_file(lib.path() / "notes.txt", "keep me");

    REQUIRE_OK(kicad::delete_footprint_library_item(lib.path(), "A"));
    CHECK((entries(lib.path()) == std::vector<std::string>{"B.kicad_mod", "notes.txt"}));
    CHECK(kicad::delete_footprint_library_item(lib.path(), "A").error().code == ErrorCode::IoError);
    CHECK(kicad::delete_footprint_library_item(lib.path(), "notes").error().code == ErrorCode::IoError);

    const auto refused = kicad::delete_footprint_library(lib.path());
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("notes.txt") != std::string::npos);
    CHECK(fs::exists(lib.path() / "B.kicad_mod"));

    fs::create_directories(lib.path() / "sub");
    fs::remove(lib.path() / "notes.txt");
    CHECK(kicad::delete_footprint_library(lib.path()).error().code == ErrorCode::InvalidArgument);
    REQUIRE_OK(kicad::delete_footprint_library(lib.path(), true));
    CHECK(!fs::exists(lib.path()));

    REQUIRE_OK(kicad::create_footprint_library(lib.path()));
    write_file(lib.path() / "C.kicad_mod", footprint("C"));
    REQUIRE_OK(kicad::delete_footprint_library(lib.path()));
    CHECK(!fs::exists(lib.path()));
    CHECK(kicad::delete_footprint_library(lib.path()).error().code == ErrorCode::IoError);
}

TEST_CASE("footprint library: creating a library") {
    TempLibrary lib;
    const fs::path created = lib.root() / "deep" / "New.pretty";
    REQUIRE_OK(kicad::create_footprint_library(created));
    CHECK(fs::is_directory(created));
    REQUIRE_OK(kicad::create_footprint_library(created));  // already exists
    REQUIRE_OK(kicad::create_footprint_library(lib.root() / "Slash.pretty/"));
    CHECK(kicad::create_footprint_library(lib.root() / "NoSuffix").error().code == ErrorCode::InvalidFileName);
    CHECK(!fs::exists(lib.root() / "NoSuffix"));
    write_file(lib.root() / "File.pretty", "");
    CHECK(kicad::create_footprint_library(lib.root() / "File.pretty").error().code == ErrorCode::IoError);

    // A library under any directory name can still be read and written.
    fs::create_directories(lib.root() / "plain");
    REQUIRE_OK(kicad::write_footprint_library_item(lib.root() / "plain", "P", kicad::FootprintFile("P")));
    CHECK((member_names(lib.root() / "plain") == std::vector<std::string>{"P"}));
}

TEST_CASE("footprint library: full fixture round trip through a library") {
    TempLibrary lib;
    const auto source = kicad::read_footprint(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_mod");
    REQUIRE_OK(source);
    REQUIRE_OK(kicad::write_footprint_library_item(lib.path(), "SOIC-8_Test", *source));
    const auto reread = kicad::read_footprint_library_item(lib.path(), "SOIC-8_Test");
    REQUIRE_OK(reread);
    const auto expected = kicad::serialize_footprint(*source);
    const auto actual = kicad::serialize_footprint(*reread);
    REQUIRE_OK(expected);
    REQUIRE_OK(actual);
    CHECK_EQ(*actual, *expected);
}
