// Symbol library directories (.kicad_symdir).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "kicad/kicad.hpp"
#include "testFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::ErrorCode;

    const kicad::ReadOptions lenient{.validation = kicad::Validation::Lenient};

    /// A fresh, empty `NAME.kicad_symdir` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            _root = fs::temp_directory_path() / ("kicad_rw_symdir_test_" + std::to_string(counter()++));
            fs::remove_all(_root);
            _path = _root / "Test.kicad_symdir";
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

    /// Whether removeSymbol succeeded and found the symbol.
    bool removed(kicad::SymbolLibraryDirectory& library, const std::string& name) {
        const auto result = library.removeSymbol(name);
        return result && *result;
    }

    kicad::Symbol named(const std::string& name) {
        kicad::Symbol symbol;
        symbol.libId() = name;
        return symbol;
    }

    std::vector<std::string> fileNames(const fs::path& directory) {
        std::vector<std::string> names;
        if (auto members = kicad::listSymbolLibraryDirectory(directory)) {
            for (const auto& member : *members) {
                names.push_back(member.fileName);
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
    bool caseInsensitive(const fs::path& directory) {
        const fs::path probe = directory / "CaseProbe";
        writeFile(probe, "");
        const bool result = fs::exists(directory / "caseprobe");
        fs::remove(probe);
        return result;
    }

    /// The names of the typed symbols of a library, in order.
    std::vector<std::string> symbolOrder(const kicad::SymbolLibrary& library) {
        std::vector<std::string> names;
        for (const auto& entry : library.symbols()) {
            if (const auto* s = std::get_if<kicad::Symbol>(&entry)) {
                names.push_back(s->libId());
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
    writeFile(dir.path() / "passives.kicad_sym", lib(sym("R") + sym("C")));
    writeFile(dir.path() / ".hidden.kicad_sym", lib(sym("H")));
    writeFile(dir.path() / ".kicad_sym", lib(sym("Bare")));
    writeFile(dir.path() / "R.kicad_sym.bak", "not a library");
    writeFile(dir.path() / "README.md", "docs");
    fs::create_directories(dir.path() / "sub");
    writeFile(dir.path() / "sub" / "Nested.kicad_sym", lib(sym("Nested")));
    fs::create_directories(dir.path() / "Dir.kicad_sym");

    const auto members = kicad::listSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(members);
    CHECK((fileNames(dir.path()) == std::vector<std::string>{".hidden.kicad_sym", ".kicad_sym", "passives.kicad_sym"}));
    CHECK((*members)[2].path == dir.path() / "passives.kicad_sym");

    const auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    CHECK(library->members().size() == 3);
    CHECK(library->failures().empty());
    CHECK((library->symbolNames() == std::vector<std::string>{"Bare", "C", "H", "R"}));
    CHECK(library->find("Nested") == nullptr);
}

TEST_CASE("symbol library directory: the extension is exactly lower-case .kicad_sym") {
    TempLibrary dir;
    writeFile(dir.path() / "lower.kicad_sym", lib(sym("L")));
    if (caseInsensitive(dir.path())) {
        return;
    }
    writeFile(dir.path() / "upper.KICAD_SYM", lib(sym("U")));
    writeFile(dir.path() / "mixed.Kicad_Sym", lib(sym("M")));
    CHECK((fileNames(dir.path()) == std::vector<std::string>{"lower.kicad_sym"}));
}

TEST_CASE("symbol library directory: symbol identity comes from the symbols, not file names") {
    TempLibrary dir;
    writeFile(dir.path() / "passives.kicad_sym", lib(sym("R") + sym("C")));
    writeFile(dir.path() / "Other.kicad_sym", lib(sym("Q")));
    const auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    CHECK(library->find("passives") == nullptr);
    CHECK(library->find("Other") == nullptr);
    REQUIRE(library->find("R") != nullptr);
    CHECK_EQ(library->memberOf("R")->fileName, std::string("passives.kicad_sym"));
    CHECK_EQ(library->memberOf("C")->fileName, std::string("passives.kicad_sym"));
    CHECK_EQ(library->memberOf("Q")->fileName, std::string("Other.kicad_sym"));
    // Exact names: no case folding.
    CHECK(library->find("r") == nullptr);
    CHECK(library->find("q") == nullptr);
}

TEST_CASE("symbol library directory: names differing only by case are distinct symbols") {
    TempLibrary dir;
    writeFile(dir.path() / "a.kicad_sym", lib(sym("Ab")));
    writeFile(dir.path() / "b.kicad_sym", lib(sym("aB")));
    const auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    CHECK((library->symbolNames() == std::vector<std::string>{"Ab", "aB"}));
}

TEST_CASE("symbol library directory: a missing or non-directory library fails; an empty one is empty") {
    TempLibrary dir;
    CHECK(kicad::listSymbolLibraryDirectory(dir.path() / "missing.kicad_symdir").error().code == ErrorCode::IoError);
    writeFile(dir.root() / "file.kicad_symdir", "");
    CHECK(kicad::readSymbolLibraryDirectory(dir.root() / "file.kicad_symdir").error().code == ErrorCode::IoError);
    const auto empty = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(empty);
    CHECK(empty->members().empty());
    CHECK(empty->failures().empty());
}

TEST_CASE("symbol library directory: inheritance crosses member files") {
    TempLibrary dir;
    // The derived symbol's member comes first in any order.
    writeFile(dir.path() / "a.kicad_sym", lib(derived("D", "P") + derived("E", "D")));
    writeFile(dir.path() / "z.kicad_sym", lib(sym("P")));
    const auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    CHECK_EQ(*library->find("D")->extends(), std::string("P"));
    CHECK(kicad::validateSymbolLibraryDirectory(*library).empty());

    // The same file alone is not a valid standalone library.
    CHECK(!kicad::readSymbolLibrary(dir.path() / "a.kicad_sym").has_value());
}

TEST_CASE("symbol library directory: inheritance problems") {
    {
        TempLibrary dir;
        writeFile(dir.path() / "a.kicad_sym", lib(derived("D", "Nowhere")));
        const auto strict = kicad::readSymbolLibraryDirectory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().code == ErrorCode::InvalidValue);
        CHECK(strict.error().message.find("\"Nowhere\", which is not defined in this library") != std::string::npos);
        CHECK(strict.error().message.find("Test.kicad_symdir") != std::string::npos);
        const auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
        REQUIRE_OK(read);
        REQUIRE(read->diagnostics.size() == 1);
        CHECK(read->value.find("D") != nullptr);
        CHECK(!kicad::writeSymbolLibraryDirectory(dir.path(), read->value).has_value());
    }
    {
        // Within one member, the parent comes first.
        TempLibrary dir;
        writeFile(dir.path() / "a.kicad_sym", lib(derived("D", "P") + sym("P")));
        const auto strict = kicad::readSymbolLibraryDirectory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("which this member defines after it") != std::string::npos);
    }
    {
        TempLibrary dir;
        writeFile(dir.path() / "a.kicad_sym", lib(derived("A", "B")));
        writeFile(dir.path() / "b.kicad_sym", lib(derived("B", "A")));
        writeFile(dir.path() / "s.kicad_sym", lib(derived("S", "S")));
        const auto strict = kicad::readSymbolLibraryDirectory(dir.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("inherits from itself") != std::string::npos);
        const auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
        REQUIRE_OK(read);
        CHECK(read->diagnostics.size() == 2);  // each cycle once
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"A\" -> \"B\" -> \"A\")"));
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"S\" -> \"S\")"));
        CHECK(!kicad::packSymbolLibraryDirectory(read->value).has_value());
    }
}

TEST_CASE("symbol library directory: duplicate definitions") {
    TempLibrary dir;
    writeFile(dir.path() / "a.kicad_sym", lib(sym("R", " (property \"Value\" \"first\" (at 0 0 0))")));
    writeFile(dir.path() / "b.kicad_sym", lib(sym("R", " (property \"Value\" \"second\" (at 0 0 0))")));
    writeFile(dir.path() / "c.kicad_sym", lib(sym("C")));

    const auto strict = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    CHECK(strict.error().message.find("(\"a.kicad_sym\", \"b.kicad_sym\")") != std::string::npos);

    const auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(read->diagnostics.size() == 1);
    CHECK(read->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(read->diagnostics[0].message.find("the definition in \"b.kicad_sym\" is used") != std::string::npos);
    // The later member in file-name order wins; both definitions are kept.
    CHECK_EQ(read->value.memberOf("R")->fileName, std::string("b.kicad_sym"));
    CHECK(read->value.members()[0].library.find("R") != nullptr);
    CHECK(read->value.members()[1].library.find("R") != nullptr);
    // The file names decide, not the order of `members`.
    auto reversed = read->value;
    std::ranges::reverse(reversed.members());
    CHECK_EQ(reversed.memberOf("R")->fileName, std::string("b.kicad_sym"));
    CHECK(reversed.find("R") == reversed.members()[1].library.find("R"));  // [c, b, a]
    REQUIRE(removed(reversed, "R"));
    CHECK_EQ(reversed.memberOf("R")->fileName, std::string("a.kicad_sym"));

    CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), read->value).error().code == ErrorCode::DuplicateEntry);
    CHECK(kicad::packSymbolLibraryDirectory(read->value).error().code == ErrorCode::DuplicateEntry);
    CHECK(mentions(kicad::validateSymbolLibraryDirectory(read->value), ErrorCode::DuplicateEntry, "\"R\""));
    // Lenient writing keeps both.
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), read->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK(kicad::readSymbolLibrary(dir.path() / "a.kicad_sym")->find("R") != nullptr);

    // Removing the used definition exposes the other one.
    auto edited = read->value;
    REQUIRE(removed(edited, "R"));
    CHECK_EQ(edited.memberOf("R")->fileName, std::string("a.kicad_sym"));
    CHECK((fileNames(dir.path()).size() == 3));
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), edited));
    CHECK((fileNames(dir.path()) == std::vector<std::string>{"a.kicad_sym", "c.kicad_sym"}));
}

TEST_CASE("symbol library directory: a bad member fails strictly and is kept in lenient mode") {
    TempLibrary dir;
    writeFile(dir.path() / "good.kicad_sym", lib(sym("G") + derived("D", "InBad")));
    writeFile(dir.path() / "bad.kicad_sym", "(kicad_symbol_lib (version 20261015) (symbol \"InBad\"");
    writeFile(dir.path() / "._good.kicad_sym", std::string("\0\5\26\7", 4));  // AppleDouble-style metadata
    const std::string badBefore = readFile(dir.path() / "bad.kicad_sym");

    const auto strict = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("._good.kicad_sym") != std::string::npos);

    const auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(read);
    const auto& library = read->value;
    REQUIRE(library.members().size() == 1);
    REQUIRE(library.failures().size() == 2);
    CHECK_EQ(library.failures()[0].fileName, std::string("._good.kicad_sym"));
    CHECK_EQ(library.failures()[1].fileName, std::string("bad.kicad_sym"));
    CHECK(library.failures()[1].error.code == ErrorCode::InvalidSyntax);
    // The parent may be in the unread member: reported, not guessed.
    CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "\"InBad\", which is not defined"));

    // Editing the readable members leaves the unread ones untouched.
    auto edited = library;
    REQUIRE(removed(edited, "D"));
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), edited));
    CHECK_EQ(readFile(dir.path() / "bad.kicad_sym"), badBefore);
    CHECK(fs::exists(dir.path() / "._good.kicad_sym"));

    // No member may be stored over an unread one.
    auto clobber = edited;
    clobber.members().push_back(kicad::symbolLibraryDirectory::Member{"bad.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
    CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), clobber).error().code == ErrorCode::DuplicateEntry);
    CHECK_EQ(readFile(dir.path() / "bad.kicad_sym"), badBefore);
    CHECK(kicad::packSymbolLibraryDirectory(edited).error().code == ErrorCode::ConversionRefused);
}

TEST_CASE("symbol library directory: member diagnostics name their file") {
    TempLibrary dir;
    writeFile(dir.path() / "odd.kicad_sym", lib(sym("A") + sym("A")) /* a duplicate within one member is that member's problem */);
    const auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(!read->diagnostics.empty());
    for (const auto& diagnostic : read->diagnostics) {
        CHECK(diagnostic.message.find("odd.kicad_sym") != std::string::npos);
    }
}

TEST_CASE("symbol library directory: member file names for new symbols") {
    CHECK_EQ(kicad::symbolLibraryMemberFileName("R_Small"), std::string("R_Small.kicad_sym"));
    CHECK_EQ(kicad::symbolLibraryMemberFileName("a/b\\c\"d<e>f|g:h\ti\rj\nk"),
             std::string("a{slash}b{backslash}c{dblquote}d{lt}e{gt}f{bar}g{colon}h{tab}i{return}j{return}k.kicad_sym"));
    // Not reversible: literal escape text stays as it is.
    CHECK_EQ(kicad::symbolLibraryMemberFileName("a{slash}b"), std::string("a{slash}b.kicad_sym"));
    CHECK_EQ(kicad::symbolLibraryMemberFileName("A.B"), std::string("A.B.kicad_sym"));
}

TEST_CASE("symbol library directory: adding and removing symbols") {
    kicad::SymbolLibraryDirectory library;
    kicad::Symbol symbol;
    symbol.libId() = "a/b";
    REQUIRE_OK(library.addSymbol(symbol));
    REQUIRE(library.members().size() == 1);
    CHECK_EQ(library.members()[0].fileName, std::string("a{slash}b.kicad_sym"));
    CHECK(library.find("a/b") != nullptr);

    CHECK(library.addSymbol(symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.libId() = "a{slash}b";  // a different symbol mapping to the same file
    const auto collision = library.addSymbol(symbol);
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);
    CHECK(library.members().size() == 1);
    library.failures().push_back(kicad::symbolLibraryDirectory::MemberFailure{"X.kicad_sym", {}});
    symbol.libId() = "X";
    CHECK(library.addSymbol(symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.libId() = std::string("nul\0", 4);
    CHECK(library.addSymbol(symbol).error().code == ErrorCode::InvalidFileName);

    symbol.libId() = "B";
    REQUIRE_OK(library.addSymbol(symbol));
    symbol.libId() = "0";
    REQUIRE_OK(library.addSymbol(symbol));
    CHECK_EQ(library.members()[0].fileName, std::string("0.kicad_sym"));  // kept sorted
    CHECK_EQ(library.members()[1].fileName, std::string("B.kicad_sym"));

    CHECK(removed(library, "B"));
    const auto again = library.removeSymbol("B");
    REQUIRE_OK(again);
    CHECK(!*again);
    CHECK(library.members().size() == 2);
    CHECK((library.removedMembers() == std::vector<std::string>{"B.kicad_sym"}));
}

TEST_CASE("symbol library directory: removing symbols never loses kept material") {
    TempLibrary dir;
    writeFile(dir.path() / "group.kicad_sym", lib(sym("A") + "(future_thing 1)" + sym("B")));
    writeFile(dir.path() / "kept.kicad_sym", lib(sym("K") + "(future_thing 2)"));
    writeFile(dir.path() / "lone.kicad_sym", lib("# about L\n" + sym("L")) + "\n# trailing\n");
    auto library = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(library);
    auto& model = library->value;

    // A member keeping other symbols is rewritten with its kept material.
    REQUIRE(removed(model, "A"));
    // The last symbol of a member with kept material cannot be removed.
    const auto refused = model.removeSymbol("K");
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("kept.kicad_sym") != std::string::npos);
    CHECK(model.find("K") != nullptr);
    // Comments do not keep a member.
    REQUIRE(removed(model, "L"));
    CHECK(model.members().size() == 2);
    CHECK((model.removedMembers() == std::vector<std::string>{"lone.kicad_sym"}));

    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), model, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK((fileNames(dir.path()) == std::vector<std::string>{"group.kicad_sym", "kept.kicad_sym"}));
    CHECK((symbolOrder(*kicad::readSymbolLibrary(dir.path() / "group.kicad_sym", lenient).transform([](const auto& r) { return r.value; })) ==
           std::vector<std::string>{"B"}));
    CHECK(readFile(dir.path() / "group.kicad_sym").find("future_thing 1") != std::string::npos);
    // The refused removal left the member as it was, so it is saved as usual.
    const std::string keptAfter = readFile(dir.path() / "kept.kicad_sym");
    CHECK(keptAfter.find("(symbol \"K\"") != std::string::npos);
    CHECK(keptAfter.find("future_thing 2") != std::string::npos);
}

TEST_CASE("symbol library directory: a removed member's file is deleted only if nothing would be lost") {
    for (const std::string& changed : {lib(sym("L") + "(future_thing 1)"), std::string("(kicad_symbol_lib")}) {
        TempLibrary dir;
        writeFile(dir.path() / "keep.kicad_sym", lib(sym("Keep")));
        writeFile(dir.path() / "lone.kicad_sym", lib(sym("L")));
        const std::string keepBefore = readFile(dir.path() / "keep.kicad_sym");
        auto library = kicad::readSymbolLibraryDirectory(dir.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        library->find("Keep")->inBom() = false;

        // The file changed on disk after it was read.
        writeFile(dir.path() / "lone.kicad_sym", changed);
        const auto written = kicad::writeSymbolLibraryDirectory(dir.path(), *library);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidArgument);
        CHECK(written.error().message.find("not deleted") != std::string::npos);
        // Nothing was changed.
        CHECK_EQ(readFile(dir.path() / "lone.kicad_sym"), changed);
        CHECK_EQ(readFile(dir.path() / "keep.kicad_sym"), keepBefore);
    }
    {
        TempLibrary dir;
        writeFile(dir.path() / "lone.kicad_sym", lib(sym("L")));
        auto library = kicad::readSymbolLibraryDirectory(dir.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *library));
        CHECK(fileNames(dir.path()).empty());
        REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *library));  // already gone
        // Adding a symbol stored under the removed name writes it instead.
        REQUIRE_OK(library->addSymbol(named("lone")));
        REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *library));
        CHECK((fileNames(dir.path()) == std::vector<std::string>{"lone.kicad_sym"}));
    }
    {
        // Removed names must be member file names, and never a failure's.
        auto model = kicad::SymbolLibraryDirectory{};
        model.removedMembers() = {"../elsewhere.kicad_sym"};
        TempLibrary dir;
        CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), model).error().code == ErrorCode::InvalidFileName);
        model.removedMembers() = {"bad.kicad_sym"};
        model.failures().push_back(kicad::symbolLibraryDirectory::MemberFailure{"bad.kicad_sym", {}});
        CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), model).error().code == ErrorCode::DuplicateEntry);
    }
}

TEST_CASE("symbol library directory: files the model does not know are left alone") {
    TempLibrary dir;
    writeFile(dir.path() / "known.kicad_sym", lib(sym("Known")));
    auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    writeFile(dir.path() / "later.kicad_sym", lib(sym("Later")));
    library->members().clear();  // dropped from the model, not removed
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *library));
    CHECK((fileNames(dir.path()) == std::vector<std::string>{"known.kicad_sym", "later.kicad_sym"}));
}

TEST_CASE("symbol library directory: writing a library") {
    TempLibrary dir;
    writeFile(dir.path() / "passives.kicad_sym", lib(sym("R") + derived("R_Small", "R")));
    writeFile(dir.path() / "derived.kicad_sym", lib(derived("C_Small", "C")));
    writeFile(dir.path() / "C.kicad_sym", lib(sym("C")));
    writeFile(dir.path() / "old.kicad_sym", lib(sym("Old")));
    writeFile(dir.path() / "LICENSE", "licence");
    fs::create_directories(dir.path() / ".git");
    writeFile(dir.path() / ".git" / "HEAD", "ref");

    const std::string cBefore = readFile(dir.path() / "C.kicad_sym");
    const std::string derivedBefore = readFile(dir.path() / "derived.kicad_sym");

    auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    REQUIRE(removed(*library, "Old"));
    library->find("R")->inBom() = false;
    kicad::Symbol added;
    added.libId() = "L/Coil";
    REQUIRE_OK(library->addSymbol(added));
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *library));

    CHECK((entries(dir.path()) ==
           std::vector<std::string>{".git", "C.kicad_sym", "LICENSE", "L{slash}Coil.kicad_sym", "derived.kicad_sym", "passives.kicad_sym"}));
    CHECK_EQ(readFile(dir.path() / "LICENSE"), std::string("licence"));
    CHECK(fs::exists(dir.path() / ".git" / "HEAD"));
    // Unchanged members are not rewritten.
    CHECK_EQ(readFile(dir.path() / "C.kicad_sym"), cBefore);
    CHECK_EQ(readFile(dir.path() / "derived.kicad_sym"), derivedBefore);
    // An edited one is rewritten as a complete document with its own header,
    // in the current format, keeping its generator.
    const std::string text = readFile(dir.path() / "passives.kicad_sym");
    CHECK(text.starts_with("(kicad_symbol_lib"));
    CHECK(text.find("(version 20261015)") != std::string::npos);
    CHECK(text.find("(generator \"test\")") != std::string::npos);
    CHECK(text.find("(in_bom no)") != std::string::npos);

    const auto reread = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbolNames() == std::vector<std::string>{"C", "C_Small", "L/Coil", "R", "R_Small"}));
    CHECK(reread->find("R")->inBom() == std::optional<bool>(false));
    // Member grouping is preserved.
    CHECK_EQ(reread->memberOf("R_Small")->fileName, std::string("passives.kicad_sym"));
    CHECK((symbolOrder(reread->memberOf("R")->library) == std::vector<std::string>{"R", "R_Small"}));
    CHECK(documents(*reread) == documents(*library));
}

TEST_CASE("symbol library directory: unchanged members are left as they are") {
    TempLibrary dir;
    // Neither canonical nor current: rewriting would change every byte.
    const std::string odd =
        "# hand-written\n(kicad_symbol_lib (version 20211014) (host eeschema \"5.99\")\n"
        "  (symbol \"Odd\"   (in_bom yes) (on_board yes))\n)\n";
    writeFile(dir.path() / "odd.kicad_sym", odd);
    writeFile(dir.path() / "edit.kicad_sym", lib(sym("Edit")));
    writeFile(dir.path() / "future.kicad_sym", lib(sym("Future"), "99999999"));
    writeFile(dir.path() / "outside.kicad_sym", lib(sym("Outside")));
    const std::string futureBefore = readFile(dir.path() / "future.kicad_sym");

    auto read = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(read);
    auto& library = read->value;
    for (const auto& member : library.members()) {
        REQUIRE(member.source.has_value());
        CHECK(member.source->path == dir.path() / member.fileName);
        CHECK(member.unchangedIn(dir.path()));
    }
    library.find("Edit")->inBom() = false;
    CHECK(!library.memberOf("Edit")->unchangedIn(dir.path()));

    // A change made on disk after reading survives: the model did not change.
    const std::string outside = lib(sym("Outside") + sym("AddedElsewhere"));
    writeFile(dir.path() / "outside.kicad_sym", outside);

    // Unchanged members are not serialized or version-checked either: the one
    // from a newer format is not a downgrade, since it is not written.
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), library));
    CHECK_EQ(readFile(dir.path() / "odd.kicad_sym"), odd);
    CHECK_EQ(readFile(dir.path() / "future.kicad_sym"), futureBefore);
    CHECK_EQ(readFile(dir.path() / "outside.kicad_sym"), outside);
    CHECK(readFile(dir.path() / "edit.kicad_sym").find("(in_bom no)") != std::string::npos);

    // An edit undone before saving leaves the file alone too.
    auto reverted = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(reverted);
    const std::string editBefore = readFile(dir.path() / "edit.kicad_sym");
    reverted->value.find("Edit")->inBom() = true;
    reverted->value.find("Edit")->inBom() = false;
    writeFile(dir.path() / "edit.kicad_sym", editBefore + "\n# marker\n");
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), reverted->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient}));
    CHECK_EQ(readFile(dir.path() / "edit.kicad_sym"), editBefore + "\n# marker\n");

    // Saving into another directory writes every member, unchanged or not.
    TempLibrary other;
    CHECK(!library.members().front().unchangedIn(other.path()));
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(other.path(), library,
                                                  kicad::WriteOptions{.validation = kicad::Validation::Lenient, .allowVersionDowngrade = true}));
    CHECK((fileNames(other.path()) == std::vector<std::string>{"edit.kicad_sym", "future.kicad_sym", "odd.kicad_sym", "outside.kicad_sym"}));
    CHECK(readFile(other.path() / "odd.kicad_sym").find("(version 20261015)") != std::string::npos);
}

TEST_CASE("symbol library directory: write refusals") {
    TempLibrary dir;
    writeFile(dir.path() / "keep.kicad_sym", lib(sym("Keep")));
    const std::string keepBefore = readFile(dir.path() / "keep.kicad_sym");
    auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);

    CHECK(kicad::writeSymbolLibraryDirectory(dir.path() / "missing.kicad_symdir", *library).error().code == ErrorCode::IoError);

    const std::vector<std::string> unusable{"x.kicad_mod",   "sub/x.kicad_sym", "x.KICAD_SYM", "x.kicad_sym.bak", std::string("n\0.kicad_sym", 12),
                                            "\xff.kicad_sym"};
    for (const auto& bad : unusable) {
        auto model = *library;
        model.members().push_back(kicad::symbolLibraryDirectory::Member{bad, kicad::SymbolLibrary(), std::nullopt});
        const auto written = kicad::writeSymbolLibraryDirectory(dir.path(), model);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidFileName);
        CHECK(mentions(kicad::validateSymbolLibraryDirectory(model), ErrorCode::InvalidFileName, "member file"));
    }
    {
        auto model = *library;
        model.members().push_back(model.members().front());
        model.members().back().library.symbols().clear();
        CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), model).error().code == ErrorCode::DuplicateEntry);
    }
    {
        // Nothing is changed when any member cannot be written.
        auto model = *library;
        model.members().front().library.symbols().clear();
        kicad::Symbol invalid;
        invalid.libId() = "bad:name";
        model.members().push_back(kicad::symbolLibraryDirectory::Member{"z.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
        model.members().back().library.symbols().emplace_back(invalid);
        REQUIRE(!kicad::writeSymbolLibraryDirectory(dir.path(), model).has_value());
        CHECK_EQ(readFile(dir.path() / "keep.kicad_sym"), keepBefore);
        CHECK((fileNames(dir.path()) == std::vector<std::string>{"keep.kicad_sym"}));
    }
    {
        // An existing member from a newer format is not downgraded silently,
        // and nothing else is written first.
        writeFile(dir.path() / "future.kicad_sym", lib(sym("F"), "99999999"));
        auto model = *library;
        model.members().front().library.symbols().clear();
        model.members().push_back(kicad::symbolLibraryDirectory::Member{"future.kicad_sym", kicad::SymbolLibrary(), std::nullopt});
        CHECK(kicad::writeSymbolLibraryDirectory(dir.path(), model).error().code == ErrorCode::UnsupportedVersion);
        CHECK_EQ(readFile(dir.path() / "keep.kicad_sym"), keepBefore);
        REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), model, kicad::WriteOptions{.allowVersionDowngrade = true}));
        CHECK(readFile(dir.path() / "future.kicad_sym").find("99999999") == std::string::npos);
    }
}

TEST_CASE("symbol library directory: file names differing only by case") {
    TempLibrary dir;
    writeFile(dir.path() / "Part.kicad_sym", lib(sym("Part")));
    auto library = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(library);
    kicad::Symbol other;
    other.libId() = "PART";
    REQUIRE_OK(library->addSymbol(other));  // distinct in the model
    const auto written = kicad::writeSymbolLibraryDirectory(dir.path(), *library);
    if (caseInsensitive(dir.path())) {
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::DuplicateEntry);
        CHECK(kicad::readSymbolLibraryDirectory(dir.path())->find("Part") != nullptr);
    } else {
        REQUIRE_OK(written);
        CHECK((fileNames(dir.path()) == std::vector<std::string>{"PART.kicad_sym", "Part.kicad_sym"}));
    }
}

TEST_CASE("symbol library directory: packing") {
    TempLibrary dir;
    writeFile(dir.path() / "a.kicad_sym", "# leading\n" + lib(derived("D", "P") + "(future_thing 1)" + derived("E", "D") + sym("Q")));
    writeFile(dir.path() / "b.kicad_sym", lib(sym("P") + derived("P2", "P"), "20250901"));
    const auto library = kicad::readSymbolLibraryDirectory(dir.path(), lenient);
    REQUIRE_OK(library);
    REQUIRE(library->diagnostics.empty());

    const auto packed = kicad::packSymbolLibraryDirectory(library->value);
    REQUIRE_OK(packed);
    // Parents move ahead of the symbols extending them; nothing else moves.
    CHECK((symbolOrder(*packed) == std::vector<std::string>{"Q", "P", "D", "E", "P2"}));
    CHECK(packed->version() == kicad::symbolLibrary::versions::current);
    CHECK(packed->leadingComments().size() == 1);
    CHECK(packed->symbols().size() == 6);  // the unknown form is kept
    const auto text = kicad::serializeSymbolLibrary(*packed, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(text);
    const auto reparsed = kicad::parseSymbolLibrary(*text, lenient);
    REQUIRE_OK(reparsed);
    CHECK(reparsed->diagnostics.empty());
    CHECK(reparsed->value.find("E") != nullptr);

    const auto empty = kicad::packSymbolLibraryDirectory(kicad::SymbolLibraryDirectory{});
    REQUIRE_OK(empty);
    CHECK(empty->symbols().empty());
}

TEST_CASE("symbol library directory: unpacking") {
    const auto packed = kicad::parseSymbolLibrary(lib("# about R\n" + sym("R") + derived("R/Small", "R") + sym("C") + "\n# the end"), lenient);
    REQUIRE_OK(packed);
    const auto unpacked = kicad::unpackSymbolLibrary(packed->value);
    REQUIRE_OK(unpacked);
    REQUIRE(unpacked->members().size() == 3);
    CHECK_EQ(unpacked->members()[0].fileName, std::string("C.kicad_sym"));
    CHECK_EQ(unpacked->members()[1].fileName, std::string("R.kicad_sym"));
    CHECK_EQ(unpacked->members()[2].fileName, std::string("R{slash}Small.kicad_sym"));
    CHECK(unpacked->members()[1].library.symbols().size() == 2);  // with its comment
    CHECK(unpacked->members()[0].library.symbols().size() == 2);  // the trailing comment
    CHECK(kicad::validateSymbolLibraryDirectory(*unpacked).empty());

    TempLibrary dir;
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *unpacked));
    const auto reread = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbolNames() == std::vector<std::string>{"C", "R", "R/Small"}));
    CHECK_EQ(*reread->find("R/Small")->extends(), std::string("R"));

    auto colliding = kicad::SymbolLibrary();
    colliding.symbols() = {named("a/b"), named("a{slash}b")};
    const auto collision = kicad::unpackSymbolLibrary(colliding);
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);

    const auto onlyKept = kicad::parseSymbolLibrary(lib("(future_thing 1)"), lenient);
    REQUIRE_OK(onlyKept);
    CHECK(kicad::unpackSymbolLibrary(onlyKept->value).error().code == ErrorCode::ConversionRefused);
    const auto nothing = kicad::unpackSymbolLibrary(kicad::SymbolLibrary());
    REQUIRE_OK(nothing);
    CHECK(nothing->members().empty());
}

TEST_CASE("symbol library directory: full fixture round trip through a directory") {
    const auto source = kicad::readSymbolLibrary(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_sym");
    REQUIRE_OK(source);
    const auto unpacked = kicad::unpackSymbolLibrary(*source);
    REQUIRE_OK(unpacked);
    TempLibrary dir;
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.path(), *unpacked));
    const auto reread = kicad::readSymbolLibraryDirectory(dir.path());
    REQUIRE_OK(reread);
    const auto repacked = kicad::packSymbolLibraryDirectory(*reread);
    REQUIRE_OK(repacked);
    for (const auto& name : reread->symbolNames()) {
        REQUIRE(source->find(name) != nullptr);
        CHECK(*repacked->find(name) == *source->find(name));
    }
    CHECK(symbolOrder(*repacked).size() == symbolOrder(*source).size());
}

TEST_CASE("symbol library directory: creating a library") {
    TempLibrary dir;
    const fs::path created = dir.root() / "deep" / "New.kicad_symdir";
    REQUIRE_OK(kicad::createSymbolLibraryDirectory(created));
    CHECK(fs::is_directory(created));
    REQUIRE_OK(kicad::createSymbolLibraryDirectory(created));  // already exists
    REQUIRE_OK(kicad::createSymbolLibraryDirectory(dir.root() / "Slash.kicad_symdir/"));
    CHECK(kicad::createSymbolLibraryDirectory(dir.root() / "NoSuffix").error().code == ErrorCode::InvalidFileName);
    CHECK(!fs::exists(dir.root() / "NoSuffix"));

    // A library under any directory name can still be read and written.
    fs::create_directories(dir.root() / "plain");
    kicad::SymbolLibraryDirectory library;
    REQUIRE_OK(library.addSymbol(named("P")));
    REQUIRE_OK(kicad::writeSymbolLibraryDirectory(dir.root() / "plain", library));
    CHECK((fileNames(dir.root() / "plain") == std::vector<std::string>{"P.kicad_sym"}));
}
