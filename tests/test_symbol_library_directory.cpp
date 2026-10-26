// Symbol library directories (.kicad_symdir).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;

    const kicad::ReadOptions lenient{.validation = kicad::Validation::Lenient};

    /// A fresh, empty `NAME.kicad_symdir` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            root_ = fs::temp_directory_path() / ("kicad_rw_symdir_test_" + std::to_string(counter()++));
            fs::remove_all(root_);
            path_ = root_ / "Test.kicad_symdir";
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

    /// A member document around `body`.
    std::string lib(const std::string& body, const std::string& version = "20261015") {
        return "(kicad_symbol_lib (version " + version + ") (generator \"test\")\n" + body + "\n)";
    }

    std::string sym(const std::string& name, const std::string& more = "") {
        return "(symbol \"" + name + "\"" + more + ")";
    }

    std::string derived(const std::string& name, const std::string& parent) {
        return sym(name, " (extends \"" + parent + "\")");
    }

    /// The documents of a library's members, in order.
    std::vector<kicad::SymbolLibrary> documents(const kicad::SymbolLibraryDirectory& library) {
        std::vector<kicad::SymbolLibrary> out;
        for (const auto& member : library.members()) {
            out.push_back(member.library);
        }
        return out;
    }

    /// Whether remove_symbol succeeded and found the symbol.
    bool removed(kicad::SymbolLibraryDirectory& library, const std::string& name) {
        const auto result = library.remove_symbol(name);
        return result && *result;
    }

    kicad::schematic::LibSymbol named(const std::string& name) {
        kicad::schematic::LibSymbol symbol;
        symbol.lib_id = name;
        return symbol;
    }

    std::vector<std::string> file_names(const fs::path& directory) {
        std::vector<std::string> names;
        if (auto members = kicad::list_symbol_library_directory(directory)) {
            for (const auto& member : *members) {
                names.push_back(member.file_name);
            }
        }
        return names;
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
        write_file(probe, "");
        const bool result = fs::exists(directory / "caseprobe");
        fs::remove(probe);
        return result;
    }

    /// The names of the typed symbols of a library, in order.
    std::vector<std::string> symbol_order(const kicad::SymbolLibrary& library) {
        std::vector<std::string> names;
        for (const auto& entry : library.symbols()) {
            if (const auto* s = std::get_if<kicad::schematic::LibSymbol>(&entry)) {
                names.push_back(s->lib_id);
            }
        }
        return names;
    }

    bool mentions(const std::vector<kicad::Error>& errors, ErrorCode code, const std::string& fragment) {
        return std::ranges::any_of(errors, [&](const kicad::Error& e) { return e.code == code && e.message.find(fragment) != std::string::npos; });
    }

}  // namespace

TEST_CASE("symbol library directory: only immediate .kicad_sym files are members") {
    TempLibrary dir;
    write_file(dir.path() / "passives.kicad_sym", lib(sym("R") + sym("C")));
    write_file(dir.path() / ".hidden.kicad_sym", lib(sym("H")));
    write_file(dir.path() / ".kicad_sym", lib(sym("Bare")));
    write_file(dir.path() / "R.kicad_sym.bak", "not a library");
    write_file(dir.path() / "README.md", "docs");
    fs::create_directories(dir.path() / "sub");
    write_file(dir.path() / "sub" / "Nested.kicad_sym", lib(sym("Nested")));
    fs::create_directories(dir.path() / "Dir.kicad_sym");

    const auto members = kicad::list_symbol_library_directory(dir.path());
    REQUIRE_OK(members);
    CHECK((file_names(dir.path()) == std::vector<std::string>{".hidden.kicad_sym", ".kicad_sym", "passives.kicad_sym"}));
    CHECK((*members)[2].path == dir.path() / "passives.kicad_sym");

    const auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    CHECK(library->members().size() == 3);
    CHECK(library->failures().empty());
    CHECK((library->symbol_names() == std::vector<std::string>{"Bare", "C", "H", "R"}));
    CHECK(library->find("Nested") == nullptr);
}

TEST_CASE("symbol library directory: the extension is exactly lower-case .kicad_sym") {
    TempLibrary dir;
    write_file(dir.path() / "lower.kicad_sym", lib(sym("L")));
    if (case_insensitive(dir.path())) {
        return;
    }
    write_file(dir.path() / "upper.KICAD_SYM", lib(sym("U")));
    write_file(dir.path() / "mixed.Kicad_Sym", lib(sym("M")));
    CHECK((file_names(dir.path()) == std::vector<std::string>{"lower.kicad_sym"}));
}

TEST_CASE("symbol library directory: symbol identity comes from the symbols, not file names") {
    TempLibrary dir;
    write_file(dir.path() / "passives.kicad_sym", lib(sym("R") + sym("C")));
    write_file(dir.path() / "Other.kicad_sym", lib(sym("Q")));
    const auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    CHECK(library->find("passives") == nullptr);
    CHECK(library->find("Other") == nullptr);
    REQUIRE(library->find("R") != nullptr);
    CHECK_EQ(library->member_of("R")->file_name, std::string("passives.kicad_sym"));
    CHECK_EQ(library->member_of("C")->file_name, std::string("passives.kicad_sym"));
    CHECK_EQ(library->member_of("Q")->file_name, std::string("Other.kicad_sym"));
    // Exact names: no case folding.
    CHECK(library->find("r") == nullptr);
    CHECK(library->find("q") == nullptr);
}

TEST_CASE("symbol library directory: names differing only by case are distinct symbols") {
    TempLibrary dir;
    write_file(dir.path() / "a.kicad_sym", lib(sym("Ab")));
    write_file(dir.path() / "b.kicad_sym", lib(sym("aB")));
    const auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    CHECK((library->symbol_names() == std::vector<std::string>{"Ab", "aB"}));
}

TEST_CASE("symbol library directory: a missing or non-directory library fails; an empty one is empty") {
    TempLibrary dir;
    CHECK(kicad::list_symbol_library_directory(dir.path() / "missing.kicad_symdir").error().code == ErrorCode::IoError);
    write_file(dir.root() / "file.kicad_symdir", "");
    CHECK(kicad::read_symbol_library_directory(dir.root() / "file.kicad_symdir").error().code == ErrorCode::IoError);
    const auto empty = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(empty);
    CHECK(empty->members().empty());
    CHECK(empty->failures().empty());
}

TEST_CASE("symbol library directory: inheritance crosses member files") {
    TempLibrary dir;
    // The derived symbol's member comes first in any order.
    write_file(dir.path() / "a.kicad_sym", lib(derived("D", "P") + derived("E", "D")));
    write_file(dir.path() / "z.kicad_sym", lib(sym("P")));
    const auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    CHECK_EQ(*library->find("D")->extends, std::string("P"));
    CHECK(kicad::validate_symbol_library_directory(*library).empty());

    // The same file alone is not a valid standalone library.
    CHECK(!kicad::read_symbol_library(dir.path() / "a.kicad_sym").has_value());
}

TEST_CASE("symbol library directory: inheritance problems") {
    {
        TempLibrary dir;
        write_file(dir.path() / "a.kicad_sym", lib(derived("D", "Nowhere")));
        const auto strict = kicad::read_symbol_library_directory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().code == ErrorCode::InvalidValue);
        CHECK(strict.error().message.find("\"Nowhere\", which is not defined in this library") != std::string::npos);
        CHECK(strict.error().message.find("Test.kicad_symdir") != std::string::npos);
        const auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
        REQUIRE_OK(read);
        REQUIRE(read->diagnostics.size() == 1);
        CHECK(read->value.find("D") != nullptr);
        CHECK(!kicad::write_symbol_library_directory(dir.path(), read->value).has_value());
    }
    {
        // Within one member, the parent comes first.
        TempLibrary dir;
        write_file(dir.path() / "a.kicad_sym", lib(derived("D", "P") + sym("P")));
        const auto strict = kicad::read_symbol_library_directory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("which this member defines after it") != std::string::npos);
    }
    {
        TempLibrary dir;
        write_file(dir.path() / "a.kicad_sym", lib(derived("A", "B")));
        write_file(dir.path() / "b.kicad_sym", lib(derived("B", "A")));
        write_file(dir.path() / "s.kicad_sym", lib(derived("S", "S")));
        const auto strict = kicad::read_symbol_library_directory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("inherits from itself") != std::string::npos);
        const auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
        REQUIRE_OK(read);
        CHECK(read->diagnostics.size() == 2);  // each cycle once
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"A\" -> \"B\" -> \"A\")"));
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"S\" -> \"S\")"));
        CHECK(!kicad::pack_symbol_library_directory(read->value).has_value());
    }
}

TEST_CASE("symbol library directory: duplicate definitions") {
    TempLibrary dir;
    write_file(dir.path() / "a.kicad_sym", lib(sym("R", " (property \"Value\" \"first\" (at 0 0 0))")));
    write_file(dir.path() / "b.kicad_sym", lib(sym("R", " (property \"Value\" \"second\" (at 0 0 0))")));
    write_file(dir.path() / "c.kicad_sym", lib(sym("C")));

    const auto strict = kicad::read_symbol_library_directory(dir.path());
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    CHECK(strict.error().message.find("(\"a.kicad_sym\", \"b.kicad_sym\")") != std::string::npos);

    const auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(read->diagnostics.size() == 1);
    CHECK(read->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(read->diagnostics[0].message.find("the definition in \"b.kicad_sym\" is used") != std::string::npos);
    // The later member in file-name order wins; both definitions are kept.
    CHECK_EQ(read->value.member_of("R")->file_name, std::string("b.kicad_sym"));
    CHECK(read->value.members()[0].library.find("R") != nullptr);
    CHECK(read->value.members()[1].library.find("R") != nullptr);
    // The file names decide, not the order of `members`.
    auto reversed = read->value;
    std::ranges::reverse(reversed.members());
    CHECK_EQ(reversed.member_of("R")->file_name, std::string("b.kicad_sym"));
    CHECK(reversed.find("R") == reversed.members()[1].library.find("R"));  // [c, b, a]
    REQUIRE(removed(reversed, "R"));
    CHECK_EQ(reversed.member_of("R")->file_name, std::string("a.kicad_sym"));

    CHECK(kicad::write_symbol_library_directory(dir.path(), read->value).error().code == ErrorCode::DuplicateEntry);
    CHECK(kicad::pack_symbol_library_directory(read->value).error().code == ErrorCode::DuplicateEntry);
    CHECK(mentions(kicad::validate_symbol_library_directory(read->value), ErrorCode::DuplicateEntry, "\"R\""));
    // Lenient writing keeps both.
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), read->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK(kicad::read_symbol_library(dir.path() / "a.kicad_sym")->find("R") != nullptr);

    // Removing the used definition exposes the other one.
    auto edited = read->value;
    REQUIRE(removed(edited, "R"));
    CHECK_EQ(edited.member_of("R")->file_name, std::string("a.kicad_sym"));
    CHECK((file_names(dir.path()).size() == 3));
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), edited));
    CHECK((file_names(dir.path()) == std::vector<std::string>{"a.kicad_sym", "c.kicad_sym"}));
}

TEST_CASE("symbol library directory: a bad member fails strictly and is kept in lenient mode") {
    TempLibrary dir;
    write_file(dir.path() / "good.kicad_sym", lib(sym("G") + derived("D", "InBad")));
    write_file(dir.path() / "bad.kicad_sym", "(kicad_symbol_lib (version 20261015) (symbol \"InBad\"");
    write_file(dir.path() / "._good.kicad_sym", std::string("\0\5\26\7", 4));  // AppleDouble-style metadata
    const std::string bad_before = read_file(dir.path() / "bad.kicad_sym");

    const auto strict = kicad::read_symbol_library_directory(dir.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("._good.kicad_sym") != std::string::npos);

    const auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(read);
    const auto& library = read->value;
    REQUIRE(library.members().size() == 1);
    REQUIRE(library.failures().size() == 2);
    CHECK_EQ(library.failures()[0].file_name, std::string("._good.kicad_sym"));
    CHECK_EQ(library.failures()[1].file_name, std::string("bad.kicad_sym"));
    CHECK(library.failures()[1].error.code == ErrorCode::InvalidSyntax);
    // The parent may be in the unread member: reported, not guessed.
    CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "\"InBad\", which is not defined"));

    // Editing the readable members leaves the unread ones untouched.
    auto edited = library;
    REQUIRE(removed(edited, "D"));
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), edited));
    CHECK_EQ(read_file(dir.path() / "bad.kicad_sym"), bad_before);
    CHECK(fs::exists(dir.path() / "._good.kicad_sym"));

    // No member may be stored over an unread one.
    auto clobber = edited;
    clobber.members().push_back(kicad::symbol_library_directory::Member{"bad.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
    CHECK(kicad::write_symbol_library_directory(dir.path(), clobber).error().code == ErrorCode::DuplicateEntry);
    CHECK_EQ(read_file(dir.path() / "bad.kicad_sym"), bad_before);
    CHECK(kicad::pack_symbol_library_directory(edited).error().code == ErrorCode::ConversionRefused);
}

TEST_CASE("symbol library directory: member diagnostics name their file") {
    TempLibrary dir;
    write_file(dir.path() / "odd.kicad_sym", lib(sym("A") + sym("A")) /* a duplicate within one member is that member's problem */);
    const auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(!read->diagnostics.empty());
    for (const auto& diagnostic : read->diagnostics) {
        CHECK(diagnostic.message.find("odd.kicad_sym") != std::string::npos);
    }
}

TEST_CASE("symbol library directory: member file names for new symbols") {
    CHECK_EQ(kicad::symbol_library_member_file_name("R_Small"), std::string("R_Small.kicad_sym"));
    CHECK_EQ(kicad::symbol_library_member_file_name("a/b\\c\"d<e>f|g:h\ti\rj\nk"),
             std::string("a{slash}b{backslash}c{dblquote}d{lt}e{gt}f{bar}g{colon}h{tab}i{return}j{return}k.kicad_sym"));
    // Not reversible: literal escape text stays as it is.
    CHECK_EQ(kicad::symbol_library_member_file_name("a{slash}b"), std::string("a{slash}b.kicad_sym"));
    CHECK_EQ(kicad::symbol_library_member_file_name("A.B"), std::string("A.B.kicad_sym"));
}

TEST_CASE("symbol library directory: adding and removing symbols") {
    kicad::SymbolLibraryDirectory library;
    kicad::schematic::LibSymbol symbol;
    symbol.lib_id = "a/b";
    REQUIRE_OK(library.add_symbol(symbol));
    REQUIRE(library.members().size() == 1);
    CHECK_EQ(library.members()[0].file_name, std::string("a{slash}b.kicad_sym"));
    CHECK(library.find("a/b") != nullptr);

    CHECK(library.add_symbol(symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.lib_id = "a{slash}b";  // a different symbol mapping to the same file
    const auto collision = library.add_symbol(symbol);
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);
    CHECK(library.members().size() == 1);
    library.failures().push_back(kicad::symbol_library_directory::MemberFailure{"X.kicad_sym", {}});
    symbol.lib_id = "X";
    CHECK(library.add_symbol(symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.lib_id = std::string("nul\0", 4);
    CHECK(library.add_symbol(symbol).error().code == ErrorCode::InvalidFileName);

    symbol.lib_id = "B";
    REQUIRE_OK(library.add_symbol(symbol));
    symbol.lib_id = "0";
    REQUIRE_OK(library.add_symbol(symbol));
    CHECK_EQ(library.members()[0].file_name, std::string("0.kicad_sym"));  // kept sorted
    CHECK_EQ(library.members()[1].file_name, std::string("B.kicad_sym"));

    CHECK(removed(library, "B"));
    const auto again = library.remove_symbol("B");
    REQUIRE_OK(again);
    CHECK(!*again);
    CHECK(library.members().size() == 2);
    CHECK((library.removed_members() == std::vector<std::string>{"B.kicad_sym"}));
}

TEST_CASE("symbol library directory: removing symbols never loses kept material") {
    TempLibrary dir;
    write_file(dir.path() / "group.kicad_sym", lib(sym("A") + "(future_thing 1)" + sym("B")));
    write_file(dir.path() / "kept.kicad_sym", lib(sym("K") + "(future_thing 2)"));
    write_file(dir.path() / "lone.kicad_sym", lib("# about L\n" + sym("L")) + "\n# trailing\n");
    auto library = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(library);
    auto& model = library->value;

    // A member keeping other symbols is rewritten with its kept material.
    REQUIRE(removed(model, "A"));
    // The last symbol of a member with kept material cannot be removed.
    const auto refused = model.remove_symbol("K");
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("kept.kicad_sym") != std::string::npos);
    CHECK(model.find("K") != nullptr);
    // Comments do not keep a member.
    REQUIRE(removed(model, "L"));
    CHECK(model.members().size() == 2);
    CHECK((model.removed_members() == std::vector<std::string>{"lone.kicad_sym"}));

    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), model, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK((file_names(dir.path()) == std::vector<std::string>{"group.kicad_sym", "kept.kicad_sym"}));
    CHECK((symbol_order(*kicad::read_symbol_library(dir.path() / "group.kicad_sym", lenient).transform([](const auto& r) { return r.value; })) ==
           std::vector<std::string>{"B"}));
    CHECK(read_file(dir.path() / "group.kicad_sym").find("future_thing 1") != std::string::npos);
    // The refused removal left the member as it was, so it is saved as usual.
    const std::string kept_after = read_file(dir.path() / "kept.kicad_sym");
    CHECK(kept_after.find("(symbol \"K\"") != std::string::npos);
    CHECK(kept_after.find("future_thing 2") != std::string::npos);
}

TEST_CASE("symbol library directory: a removed member's file is deleted only if nothing would be lost") {
    for (const std::string& changed : {lib(sym("L") + "(future_thing 1)"), std::string("(kicad_symbol_lib")}) {
        TempLibrary dir;
        write_file(dir.path() / "keep.kicad_sym", lib(sym("Keep")));
        write_file(dir.path() / "lone.kicad_sym", lib(sym("L")));
        const std::string keep_before = read_file(dir.path() / "keep.kicad_sym");
        auto library = kicad::read_symbol_library_directory(dir.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        library->find("Keep")->in_bom = false;

        // The file changed on disk after it was read.
        write_file(dir.path() / "lone.kicad_sym", changed);
        const auto written = kicad::write_symbol_library_directory(dir.path(), *library);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidArgument);
        CHECK(written.error().message.find("not deleted") != std::string::npos);
        // Nothing was changed.
        CHECK_EQ(read_file(dir.path() / "lone.kicad_sym"), changed);
        CHECK_EQ(read_file(dir.path() / "keep.kicad_sym"), keep_before);
    }
    {
        TempLibrary dir;
        write_file(dir.path() / "lone.kicad_sym", lib(sym("L")));
        auto library = kicad::read_symbol_library_directory(dir.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *library));
        CHECK(file_names(dir.path()).empty());
        REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *library));  // already gone
        // Adding a symbol stored under the removed name writes it instead.
        REQUIRE_OK(library->add_symbol(named("lone")));
        REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *library));
        CHECK((file_names(dir.path()) == std::vector<std::string>{"lone.kicad_sym"}));
    }
    {
        // Removed names must be member file names, and never a failure's.
        auto model = kicad::SymbolLibraryDirectory{};
        model.removed_members() = {"../elsewhere.kicad_sym"};
        TempLibrary dir;
        CHECK(kicad::write_symbol_library_directory(dir.path(), model).error().code == ErrorCode::InvalidFileName);
        model.removed_members() = {"bad.kicad_sym"};
        model.failures().push_back(kicad::symbol_library_directory::MemberFailure{"bad.kicad_sym", {}});
        CHECK(kicad::write_symbol_library_directory(dir.path(), model).error().code == ErrorCode::DuplicateEntry);
    }
}

TEST_CASE("symbol library directory: files the model does not know are left alone") {
    TempLibrary dir;
    write_file(dir.path() / "known.kicad_sym", lib(sym("Known")));
    auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    write_file(dir.path() / "later.kicad_sym", lib(sym("Later")));
    library->members().clear();  // dropped from the model, not removed
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *library));
    CHECK((file_names(dir.path()) == std::vector<std::string>{"known.kicad_sym", "later.kicad_sym"}));
}

TEST_CASE("symbol library directory: writing a library") {
    TempLibrary dir;
    write_file(dir.path() / "passives.kicad_sym", lib(sym("R") + derived("R_Small", "R")));
    write_file(dir.path() / "derived.kicad_sym", lib(derived("C_Small", "C")));
    write_file(dir.path() / "C.kicad_sym", lib(sym("C")));
    write_file(dir.path() / "old.kicad_sym", lib(sym("Old")));
    write_file(dir.path() / "LICENSE", "licence");
    fs::create_directories(dir.path() / ".git");
    write_file(dir.path() / ".git" / "HEAD", "ref");

    const std::string c_before = read_file(dir.path() / "C.kicad_sym");
    const std::string derived_before = read_file(dir.path() / "derived.kicad_sym");

    auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    REQUIRE(removed(*library, "Old"));
    library->find("R")->in_bom = false;
    kicad::schematic::LibSymbol added;
    added.lib_id = "L/Coil";
    REQUIRE_OK(library->add_symbol(added));
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *library));

    CHECK((entries(dir.path()) ==
           std::vector<std::string>{".git", "C.kicad_sym", "LICENSE", "L{slash}Coil.kicad_sym", "derived.kicad_sym", "passives.kicad_sym"}));
    CHECK_EQ(read_file(dir.path() / "LICENSE"), std::string("licence"));
    CHECK(fs::exists(dir.path() / ".git" / "HEAD"));
    // Unchanged members are not rewritten.
    CHECK_EQ(read_file(dir.path() / "C.kicad_sym"), c_before);
    CHECK_EQ(read_file(dir.path() / "derived.kicad_sym"), derived_before);
    // An edited one is rewritten as a complete document with its own header,
    // in the current format, keeping its generator.
    const std::string text = read_file(dir.path() / "passives.kicad_sym");
    CHECK(text.starts_with("(kicad_symbol_lib"));
    CHECK(text.find("(version 20261015)") != std::string::npos);
    CHECK(text.find("(generator \"test\")") != std::string::npos);
    CHECK(text.find("(in_bom no)") != std::string::npos);

    const auto reread = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbol_names() == std::vector<std::string>{"C", "C_Small", "L/Coil", "R", "R_Small"}));
    CHECK(reread->find("R")->in_bom == std::optional<bool>(false));
    // Member grouping is preserved.
    CHECK_EQ(reread->member_of("R_Small")->file_name, std::string("passives.kicad_sym"));
    CHECK((symbol_order(reread->member_of("R")->library) == std::vector<std::string>{"R", "R_Small"}));
    CHECK(documents(*reread) == documents(*library));
}

TEST_CASE("symbol library directory: unchanged members are left as they are") {
    TempLibrary dir;
    // Neither canonical nor current: rewriting would change every byte.
    const std::string odd =
        "# hand-written\n(kicad_symbol_lib (version 20211014) (host eeschema \"5.99\")\n"
        "  (symbol \"Odd\"   (in_bom yes) (on_board yes))\n)\n";
    write_file(dir.path() / "odd.kicad_sym", odd);
    write_file(dir.path() / "edit.kicad_sym", lib(sym("Edit")));
    write_file(dir.path() / "future.kicad_sym", lib(sym("Future"), "99999999"));
    write_file(dir.path() / "outside.kicad_sym", lib(sym("Outside")));
    const std::string future_before = read_file(dir.path() / "future.kicad_sym");

    auto read = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(read);
    auto& library = read->value;
    for (const auto& member : library.members()) {
        REQUIRE(member.source.has_value());
        CHECK(member.source->path == dir.path() / member.file_name);
        CHECK(member.unchanged_in(dir.path()));
    }
    library.find("Edit")->in_bom = false;
    CHECK(!library.member_of("Edit")->unchanged_in(dir.path()));

    // A change made on disk after reading survives: the model did not change.
    const std::string outside = lib(sym("Outside") + sym("AddedElsewhere"));
    write_file(dir.path() / "outside.kicad_sym", outside);

    // Unchanged members are not serialized or version-checked either: the one
    // from a newer format is not a downgrade, since it is not written.
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), library));
    CHECK_EQ(read_file(dir.path() / "odd.kicad_sym"), odd);
    CHECK_EQ(read_file(dir.path() / "future.kicad_sym"), future_before);
    CHECK_EQ(read_file(dir.path() / "outside.kicad_sym"), outside);
    CHECK(read_file(dir.path() / "edit.kicad_sym").find("(in_bom no)") != std::string::npos);

    // An edit undone before saving leaves the file alone too.
    auto reverted = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(reverted);
    const std::string edit_before = read_file(dir.path() / "edit.kicad_sym");
    reverted->value.find("Edit")->in_bom = true;
    reverted->value.find("Edit")->in_bom = false;
    write_file(dir.path() / "edit.kicad_sym", edit_before + "\n# marker\n");
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), reverted->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK_EQ(read_file(dir.path() / "edit.kicad_sym"), edit_before + "\n# marker\n");

    // Saving into another directory writes every member, unchanged or not.
    TempLibrary other;
    CHECK(!library.members().front().unchanged_in(other.path()));
    REQUIRE_OK(kicad::write_symbol_library_directory(other.path(), library,
                                                     kicad::WriteOptions{.validation = kicad::Validation::Lenient, .allow_version_downgrade = true}));
    CHECK((file_names(other.path()) == std::vector<std::string>{"edit.kicad_sym", "future.kicad_sym", "odd.kicad_sym", "outside.kicad_sym"}));
    CHECK(read_file(other.path() / "odd.kicad_sym").find("(version 20261015)") != std::string::npos);
}

TEST_CASE("symbol library directory: write refusals") {
    TempLibrary dir;
    write_file(dir.path() / "keep.kicad_sym", lib(sym("Keep")));
    const std::string keep_before = read_file(dir.path() / "keep.kicad_sym");
    auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);

    CHECK(kicad::write_symbol_library_directory(dir.path() / "missing.kicad_symdir", *library).error().code == ErrorCode::IoError);

    const std::vector<std::string> unusable{"x.kicad_mod",   "sub/x.kicad_sym", "x.KICAD_SYM", "x.kicad_sym.bak", std::string("n\0.kicad_sym", 12),
                                            "\xff.kicad_sym"};
    for (const auto& bad : unusable) {
        auto model = *library;
        model.members().push_back(kicad::symbol_library_directory::Member{bad, kicad::SymbolLibrary(), std::nullopt});
        const auto written = kicad::write_symbol_library_directory(dir.path(), model);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidFileName);
        CHECK(mentions(kicad::validate_symbol_library_directory(model), ErrorCode::InvalidFileName, "member file"));
    }
    {
        auto model = *library;
        model.members().push_back(model.members().front());
        model.members().back().library.symbols().clear();
        CHECK(kicad::write_symbol_library_directory(dir.path(), model).error().code == ErrorCode::DuplicateEntry);
    }
    {
        // Nothing is changed when any member cannot be written.
        auto model = *library;
        model.members().front().library.symbols().clear();
        kicad::schematic::LibSymbol invalid;
        invalid.lib_id = "bad:name";
        model.members().push_back(kicad::symbol_library_directory::Member{"z.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
        model.members().back().library.symbols().emplace_back(invalid);
        REQUIRE(!kicad::write_symbol_library_directory(dir.path(), model).has_value());
        CHECK_EQ(read_file(dir.path() / "keep.kicad_sym"), keep_before);
        CHECK((file_names(dir.path()) == std::vector<std::string>{"keep.kicad_sym"}));
    }
    {
        // An existing member from a newer format is not downgraded silently,
        // and nothing else is written first.
        write_file(dir.path() / "future.kicad_sym", lib(sym("F"), "99999999"));
        auto model = *library;
        model.members().front().library.symbols().clear();
        model.members().push_back(kicad::symbol_library_directory::Member{"future.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
        CHECK(kicad::write_symbol_library_directory(dir.path(), model).error().code == ErrorCode::UnsupportedVersion);
        CHECK_EQ(read_file(dir.path() / "keep.kicad_sym"), keep_before);
        REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), model, kicad::WriteOptions{.allow_version_downgrade = true}));
        CHECK(read_file(dir.path() / "future.kicad_sym").find("99999999") == std::string::npos);
    }
}

TEST_CASE("symbol library directory: file names differing only by case") {
    TempLibrary dir;
    write_file(dir.path() / "Part.kicad_sym", lib(sym("Part")));
    auto library = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(library);
    kicad::schematic::LibSymbol other;
    other.lib_id = "PART";
    REQUIRE_OK(library->add_symbol(other));  // distinct in the model
    const auto written = kicad::write_symbol_library_directory(dir.path(), *library);
    if (case_insensitive(dir.path())) {
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::DuplicateEntry);
        CHECK(kicad::read_symbol_library_directory(dir.path())->find("Part") != nullptr);
    } else {
        REQUIRE_OK(written);
        CHECK((file_names(dir.path()) == std::vector<std::string>{"PART.kicad_sym", "Part.kicad_sym"}));
    }
}

TEST_CASE("symbol library directory: packing") {
    TempLibrary dir;
    write_file(dir.path() / "a.kicad_sym", "# leading\n" + lib(derived("D", "P") + "(future_thing 1)" + derived("E", "D") + sym("Q")));
    write_file(dir.path() / "b.kicad_sym", lib(sym("P") + derived("P2", "P"), "20250901"));
    const auto library = kicad::read_symbol_library_directory(dir.path(), lenient);
    REQUIRE_OK(library);
    REQUIRE(library->diagnostics.empty());

    const auto packed = kicad::pack_symbol_library_directory(library->value);
    REQUIRE_OK(packed);
    // Parents move ahead of the symbols extending them; nothing else moves.
    CHECK((symbol_order(*packed) == std::vector<std::string>{"Q", "P", "D", "E", "P2"}));
    CHECK(packed->version() == kicad::symbol_library::versions::current);
    CHECK(packed->leading_comments().size() == 1);
    CHECK(packed->symbols().size() == 6);  // the unknown form is kept
    const auto text = kicad::serialize_symbol_library(*packed, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(text);
    const auto reparsed = kicad::parse_symbol_library(*text, lenient);
    REQUIRE_OK(reparsed);
    CHECK(reparsed->diagnostics.empty());
    CHECK(reparsed->value.find("E") != nullptr);

    const auto empty = kicad::pack_symbol_library_directory(kicad::SymbolLibraryDirectory{});
    REQUIRE_OK(empty);
    CHECK(empty->symbols().empty());
}

TEST_CASE("symbol library directory: unpacking") {
    const auto packed = kicad::parse_symbol_library(lib("# about R\n" + sym("R") + derived("R/Small", "R") + sym("C") + "\n# the end"), lenient);
    REQUIRE_OK(packed);
    const auto unpacked = kicad::unpack_symbol_library(packed->value);
    REQUIRE_OK(unpacked);
    REQUIRE(unpacked->members().size() == 3);
    CHECK_EQ(unpacked->members()[0].file_name, std::string("C.kicad_sym"));
    CHECK_EQ(unpacked->members()[1].file_name, std::string("R.kicad_sym"));
    CHECK_EQ(unpacked->members()[2].file_name, std::string("R{slash}Small.kicad_sym"));
    CHECK(unpacked->members()[1].library.symbols().size() == 2);  // with its comment
    CHECK(unpacked->members()[0].library.symbols().size() == 2);  // the trailing comment
    CHECK(kicad::validate_symbol_library_directory(*unpacked).empty());

    TempLibrary dir;
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *unpacked));
    const auto reread = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbol_names() == std::vector<std::string>{"C", "R", "R/Small"}));
    CHECK_EQ(*reread->find("R/Small")->extends, std::string("R"));

    auto colliding = kicad::SymbolLibrary();
    colliding.symbols() = {named("a/b"), named("a{slash}b")};
    const auto collision = kicad::unpack_symbol_library(colliding);
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);

    const auto only_kept = kicad::parse_symbol_library(lib("(future_thing 1)"), lenient);
    REQUIRE_OK(only_kept);
    CHECK(kicad::unpack_symbol_library(only_kept->value).error().code == ErrorCode::ConversionRefused);
    const auto nothing = kicad::unpack_symbol_library(kicad::SymbolLibrary());
    REQUIRE_OK(nothing);
    CHECK(nothing->members().empty());
}

TEST_CASE("symbol library directory: full fixture round trip through a directory") {
    const auto source = kicad::read_symbol_library(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_sym");
    REQUIRE_OK(source);
    const auto unpacked = kicad::unpack_symbol_library(*source);
    REQUIRE_OK(unpacked);
    TempLibrary dir;
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.path(), *unpacked));
    const auto reread = kicad::read_symbol_library_directory(dir.path());
    REQUIRE_OK(reread);
    const auto repacked = kicad::pack_symbol_library_directory(*reread);
    REQUIRE_OK(repacked);
    for (const auto& name : reread->symbol_names()) {
        REQUIRE(source->find(name) != nullptr);
        CHECK(*repacked->find(name) == *source->find(name));
    }
    CHECK(symbol_order(*repacked).size() == symbol_order(*source).size());
}

TEST_CASE("symbol library directory: creating a library") {
    TempLibrary dir;
    const fs::path created = dir.root() / "deep" / "New.kicad_symdir";
    REQUIRE_OK(kicad::create_symbol_library_directory(created));
    CHECK(fs::is_directory(created));
    REQUIRE_OK(kicad::create_symbol_library_directory(created));  // already exists
    REQUIRE_OK(kicad::create_symbol_library_directory(dir.root() / "Slash.kicad_symdir/"));
    CHECK(kicad::create_symbol_library_directory(dir.root() / "NoSuffix").error().code == ErrorCode::InvalidFileName);
    CHECK(!fs::exists(dir.root() / "NoSuffix"));

    // A library under any directory name can still be read and written.
    fs::create_directories(dir.root() / "plain");
    kicad::SymbolLibraryDirectory library;
    REQUIRE_OK(library.add_symbol(named("P")));
    REQUIRE_OK(kicad::write_symbol_library_directory(dir.root() / "plain", library));
    CHECK((file_names(dir.root() / "plain") == std::vector<std::string>{"P.kicad_sym"}));
}
