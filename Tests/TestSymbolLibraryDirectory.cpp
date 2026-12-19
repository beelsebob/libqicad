/// @file
/// Symbol library directories (.kicad_symdir).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/SymbolLibraryDirectory/Members.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;

    const qicad::ReadOptions lenient{.validation = qicad::Validation::Lenient};

    /// A fresh, empty `NAME.kicad_symdir` directory removed when the test ends.
    class TempLibrary {
    public:
        TempLibrary() {
            _root = fs::temp_directory_path() / ("qicad_symdir_test_" + std::to_string(counter()++));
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
    std::string libraryText(const std::string& body, const std::string& version = "20261015") {
        return "(kicad_symbol_lib (version " + version + ") (generator \"test\")\n" + body + "\n)";
    }

    std::string sym(const std::string& name, const std::string& more = "") {
        return "(symbol \"" + name + "\"" + more + ")";
    }

    std::string derived(const std::string& name, const std::string& parent) {
        return sym(name, " (extends \"" + parent + "\")");
    }

    /// The documents of a library's members, in order.
    std::vector<qicad::SymbolLibrary> documents(const qicad::SymbolLibraryDirectory& library) {
        std::vector<qicad::SymbolLibrary> out;
        for (const auto& member : library.members()) {
            out.emplace_back(member.library);
        }
        return out;
    }

    qicad::Result<void> addSymbol(qicad::SymbolLibraryDirectory& library, const qicad::Symbol& symbol) {
        return library.transaction("Edit", [&](auto& m) { return m.addSymbol(symbol); });
    }

    qicad::Result<bool> removeSymbol(qicad::SymbolLibraryDirectory& library, const std::string& name) {
        qicad::Result<bool> result = false;
        (void)library.transaction("Edit", [&](auto& m) -> qicad::Result<void> {
            result = m.removeSymbol(name);
            return result.transform([](bool) {});
        });
        return result;
    }

    /// Whether removeSymbol succeeded and found the symbol.
    bool removed(qicad::SymbolLibraryDirectory& library, const std::string& name) {
        const auto result = removeSymbol(library, name);
        return result && *result;
    }

    /// Change the member at `index`, through a transaction.
    template <class F>
    void editMember(qicad::SymbolLibraryDirectory& library, std::size_t index, F edit) {
        auto changed = library.members().at(index);
        edit(changed);
        REQUIRE_OK(library.transaction("Edit", [&](auto& m) { return m.replaceMember(library.memberIds()[index], changed); }));
    }

    /// Change the symbol SymbolLibraryDirectory::find(name) returns, through a
    /// transaction.
    template <class F>
    void editSymbol(qicad::SymbolLibraryDirectory& library, const std::string& name, F edit) {
        const auto* member = library.memberOf(name);
        REQUIRE(member != nullptr);
        editMember(library, static_cast<std::size_t>(member - library.members().data()), [&](qicad::symbolLibraryDirectory::Member& changed) {
            for (auto& entry : changed.library.symbols) {
                if (auto* symbol = qicad::getIf<qicad::Symbol>(&entry); symbol && symbol->libraryId() == name) {
                    edit(*symbol);
                }
            }
        });
    }

    /// The typed symbol named `name` in a member's content, or nullptr.
    const qicad::Symbol* findIn(const qicad::symbolLibrary::Content& library, const std::string& name) {
        for (const auto& entry : library.symbols) {
            if (const auto* s = qicad::getIf<qicad::Symbol>(&entry); s && s->libraryId() == name) {
                return s;
            }
        }
        return nullptr;
    }

    qicad::Symbol named(const std::string& name) {
        qicad::Symbol symbol;
        symbol.libraryId() = name;
        return symbol;
    }

    std::vector<std::string> fileNames(const fs::path& directory) {
        std::vector<std::string> names;
        if (auto members = qicad::SymbolLibraryDirectory::list(directory)) {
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
    std::vector<std::string> symbolOrder(const qicad::SymbolLibrary& library) {
        std::vector<std::string> names;
        for (const auto& entry : library.symbols()) {
            if (const auto* s = qicad::getIf<qicad::Symbol>(&entry)) {
                names.push_back(s->libraryId());
            }
        }
        return names;
    }

    bool mentions(const std::vector<qicad::Error>& errors, ErrorCode code, const std::string& fragment) {
        return std::ranges::any_of(errors, [&](const qicad::Error& e) { return e.code == code && e.message.find(fragment) != std::string::npos; });
    }

}  // namespace

TEST_CASE("symbol library directory: only immediate .kicad_sym files are members") {
    TempLibrary directory;
    writeFile(directory.path() / "passives.kicad_sym", libraryText(sym("R") + sym("C")));
    writeFile(directory.path() / ".hidden.kicad_sym", libraryText(sym("H")));
    writeFile(directory.path() / ".kicad_sym", libraryText(sym("Bare")));
    writeFile(directory.path() / "R.kicad_sym.bak", "not a library");
    writeFile(directory.path() / "README.md", "docs");
    fs::create_directories(directory.path() / "sub");
    writeFile(directory.path() / "sub" / "Nested.kicad_sym", libraryText(sym("Nested")));
    fs::create_directories(directory.path() / "Dir.kicad_sym");

    const auto members = qicad::SymbolLibraryDirectory::list(directory.path());
    REQUIRE_OK(members);
    CHECK((fileNames(directory.path()) == std::vector<std::string>{".hidden.kicad_sym", ".kicad_sym", "passives.kicad_sym"}));
    CHECK((*members)[2].path == directory.path() / "passives.kicad_sym");

    const auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    CHECK(library->members().size() == 3);
    CHECK(library->failures().empty());
    CHECK((library->symbolNames() == std::vector<std::string>{"Bare", "C", "H", "R"}));
    CHECK(library->find("Nested") == nullptr);
}

TEST_CASE("symbol library directory: the extension is exactly lower-case .kicad_sym") {
    TempLibrary directory;
    writeFile(directory.path() / "lower.kicad_sym", libraryText(sym("L")));
    if (caseInsensitive(directory.path())) {
        return;
    }
    writeFile(directory.path() / "upper.KICAD_SYM", libraryText(sym("U")));
    writeFile(directory.path() / "mixed.Kicad_Sym", libraryText(sym("M")));
    CHECK((fileNames(directory.path()) == std::vector<std::string>{"lower.kicad_sym"}));
}

TEST_CASE("symbol library directory: symbol identity comes from the symbols, not file names") {
    TempLibrary directory;
    writeFile(directory.path() / "passives.kicad_sym", libraryText(sym("R") + sym("C")));
    writeFile(directory.path() / "Other.kicad_sym", libraryText(sym("Q")));
    const auto library = qicad::SymbolLibraryDirectory::read(directory.path());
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
    TempLibrary directory;
    writeFile(directory.path() / "a.kicad_sym", libraryText(sym("Ab")));
    writeFile(directory.path() / "b.kicad_sym", libraryText(sym("aB")));
    const auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    CHECK((library->symbolNames() == std::vector<std::string>{"Ab", "aB"}));
}

TEST_CASE("symbol library directory: a missing or non-directory library fails; an empty one is empty") {
    TempLibrary directory;
    CHECK(qicad::SymbolLibraryDirectory::list(directory.path() / "missing.kicad_symdir").error().code == ErrorCode::IoError);
    writeFile(directory.root() / "file.kicad_symdir", "");
    CHECK(qicad::SymbolLibraryDirectory::read(directory.root() / "file.kicad_symdir").error().code == ErrorCode::IoError);
    const auto empty = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(empty);
    CHECK(empty->members().empty());
    CHECK(empty->failures().empty());
}

TEST_CASE("symbol library directory: inheritance crosses member files") {
    TempLibrary directory;
    // The derived symbol's member comes first in any order.
    writeFile(directory.path() / "a.kicad_sym", libraryText(derived("D", "P") + derived("E", "D")));
    writeFile(directory.path() / "z.kicad_sym", libraryText(sym("P")));
    const auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    CHECK_EQ(*library->find("D")->extends(), std::string("P"));
    CHECK(library->validate().empty());

    // The same file alone is not a valid standalone library.
    CHECK(!qicad::SymbolLibrary::read(directory.path() / "a.kicad_sym").has_value());
}

TEST_CASE("symbol library directory: inheritance problems") {
    {
        TempLibrary directory;
        writeFile(directory.path() / "a.kicad_sym", libraryText(derived("D", "Nowhere")));
        const auto strict = qicad::SymbolLibraryDirectory::read(directory.path());
        REQUIRE(!strict);
        CHECK(strict.error().code == ErrorCode::InvalidValue);
        CHECK(strict.error().message.find("\"Nowhere\", which is not defined in this library") != std::string::npos);
        CHECK(strict.error().message.find("Test.kicad_symdir") != std::string::npos);
        const auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
        REQUIRE_OK(read);
        REQUIRE(read->diagnostics.size() == 1);
        CHECK(read->value.find("D") != nullptr);
        CHECK(!read->value.write(directory.path()).has_value());
    }
    {
        // Within one member, the parent comes first.
        TempLibrary directory;
        writeFile(directory.path() / "a.kicad_sym", libraryText(derived("D", "P") + sym("P")));
        const auto strict = qicad::SymbolLibraryDirectory::read(directory.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("which this member defines after it") != std::string::npos);
    }
    {
        TempLibrary directory;
        writeFile(directory.path() / "a.kicad_sym", libraryText(derived("A", "B")));
        writeFile(directory.path() / "b.kicad_sym", libraryText(derived("B", "A")));
        writeFile(directory.path() / "s.kicad_sym", libraryText(derived("S", "S")));
        const auto strict = qicad::SymbolLibraryDirectory::read(directory.path());
        REQUIRE(!strict);
        CHECK(strict.error().message.find("inherits from itself") != std::string::npos);
        const auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
        REQUIRE_OK(read);
        CHECK(read->diagnostics.size() == 2);  // each cycle once
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"A\" -> \"B\" -> \"A\")"));
        CHECK(mentions(read->diagnostics, ErrorCode::InvalidValue, "(\"S\" -> \"S\")"));
        CHECK(!read->value.pack().has_value());
    }
}

TEST_CASE("symbol library directory: duplicate definitions") {
    TempLibrary directory;
    writeFile(directory.path() / "a.kicad_sym", libraryText(sym("R", " (property \"Value\" \"first\" (at 0 0 0))")));
    writeFile(directory.path() / "b.kicad_sym", libraryText(sym("R", " (property \"Value\" \"second\" (at 0 0 0))")));
    writeFile(directory.path() / "c.kicad_sym", libraryText(sym("C")));

    const auto strict = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::DuplicateEntry);
    CHECK(strict.error().message.find("(\"a.kicad_sym\", \"b.kicad_sym\")") != std::string::npos);

    const auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(read->diagnostics.size() == 1);
    CHECK(read->diagnostics[0].code == ErrorCode::DuplicateEntry);
    CHECK(read->diagnostics[0].message.find("the definition in \"b.kicad_sym\" is used") != std::string::npos);
    // The later member in file-name order wins; both definitions are kept.
    CHECK_EQ(read->value.memberOf("R")->fileName, std::string("b.kicad_sym"));
    CHECK(findIn(read->value.members()[0].library, "R") != nullptr);
    CHECK(findIn(read->value.members()[1].library, "R") != nullptr);
    // The file names decide, not the order of `members`.
    qicad::SymbolLibraryDirectory reversed{read->value};
    {
        auto members = reversed.members();
        std::ranges::reverse(members);
        REQUIRE_OK(reversed.transaction("Edit", [&](auto& m) { m.setMembers(members); }));
    }
    CHECK_EQ(reversed.memberOf("R")->fileName, std::string("b.kicad_sym"));
    CHECK(reversed.find("R") == findIn(reversed.members()[1].library, "R"));  // [c, b, a]
    REQUIRE(removed(reversed, "R"));
    CHECK_EQ(reversed.memberOf("R")->fileName, std::string("a.kicad_sym"));

    CHECK(read->value.write(directory.path()).error().code == ErrorCode::DuplicateEntry);
    CHECK(read->value.pack().error().code == ErrorCode::DuplicateEntry);
    CHECK(mentions(read->value.validate(), ErrorCode::DuplicateEntry, "\"R\""));
    // Lenient writing keeps both.
    REQUIRE_OK(read->value.write(directory.path(), qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
    CHECK(qicad::SymbolLibrary::read(directory.path() / "a.kicad_sym")->find("R") != nullptr);

    // Removing the used definition exposes the other one.
    qicad::SymbolLibraryDirectory edited{read->value};
    REQUIRE(removed(edited, "R"));
    CHECK_EQ(edited.memberOf("R")->fileName, std::string("a.kicad_sym"));
    CHECK((fileNames(directory.path()).size() == 3));
    REQUIRE_OK(edited.write(directory.path()));
    CHECK((fileNames(directory.path()) == std::vector<std::string>{"a.kicad_sym", "c.kicad_sym"}));
}

TEST_CASE("symbol library directory: a bad member fails strictly and is kept in lenient mode") {
    TempLibrary directory;
    writeFile(directory.path() / "good.kicad_sym", libraryText(sym("G") + derived("D", "InBad")));
    writeFile(directory.path() / "bad.kicad_sym", "(kicad_symbol_lib (version 20261015) (symbol \"InBad\"");
    writeFile(directory.path() / "._good.kicad_sym", std::string("\0\5\26\7", 4));  // AppleDouble-style metadata
    const std::string badBefore = readFile(directory.path() / "bad.kicad_sym");

    const auto strict = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE(!strict);
    CHECK(strict.error().message.find("._good.kicad_sym") != std::string::npos);

    const auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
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
    qicad::SymbolLibraryDirectory edited{library};
    REQUIRE(removed(edited, "D"));
    REQUIRE_OK(edited.write(directory.path()));
    CHECK_EQ(readFile(directory.path() / "bad.kicad_sym"), badBefore);
    CHECK(fs::exists(directory.path() / "._good.kicad_sym"));

    // No member may be stored over an unread one.
    qicad::SymbolLibraryDirectory clobber{edited};
    REQUIRE_OK(clobber.transaction(
        "Edit", [&](auto& m) { m.addMember(qicad::symbolLibraryDirectory::Member{"bad.kicad_sym", qicad::SymbolLibrary().content(), std::nullopt}); }));
    CHECK(clobber.write(directory.path()).error().code == ErrorCode::DuplicateEntry);
    CHECK_EQ(readFile(directory.path() / "bad.kicad_sym"), badBefore);
    CHECK(edited.pack().error().code == ErrorCode::ConversionRefused);
}

TEST_CASE("symbol library directory: member diagnostics name their file") {
    TempLibrary directory;
    writeFile(directory.path() / "odd.kicad_sym", libraryText(sym("A") + sym("A")) /* a duplicate within one member is that member's problem */);
    const auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(read);
    REQUIRE(!read->diagnostics.empty());
    for (const auto& diagnostic : read->diagnostics) {
        CHECK(diagnostic.message.find("odd.kicad_sym") != std::string::npos);
    }
}

TEST_CASE("symbol library directory: member file names for new symbols") {
    CHECK_EQ(qicad::symbolLibraryMemberFileName("R_Small"), std::string("R_Small.kicad_sym"));
    CHECK_EQ(qicad::symbolLibraryMemberFileName("a/b\\c\"d<e>f|g:h\ti\rj\nk"),
             std::string("a{slash}b{backslash}c{dblquote}d{lt}e{gt}f{bar}g{colon}h{tab}i{return}j{return}k.kicad_sym"));
    // Not reversible: literal escape text stays as it is.
    CHECK_EQ(qicad::symbolLibraryMemberFileName("a{slash}b"), std::string("a{slash}b.kicad_sym"));
    CHECK_EQ(qicad::symbolLibraryMemberFileName("A.B"), std::string("A.B.kicad_sym"));
}

TEST_CASE("symbol library directory: adding and removing symbols") {
    qicad::SymbolLibraryDirectory library;
    qicad::Symbol symbol;
    symbol.libraryId() = "a/b";
    REQUIRE_OK(addSymbol(library, symbol));
    REQUIRE(library.members().size() == 1);
    CHECK_EQ(library.members()[0].fileName, std::string("a{slash}b.kicad_sym"));
    CHECK(library.find("a/b") != nullptr);

    CHECK(addSymbol(library, symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.libraryId() = "a{slash}b";  // a different symbol mapping to the same file
    const auto collision = addSymbol(library, symbol);
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);
    CHECK(library.members().size() == 1);
    REQUIRE_OK(library.transaction("Edit", [&](auto& m) { m.addFailure(qicad::symbolLibraryDirectory::MemberFailure{"X.kicad_sym", {}}); }));
    symbol.libraryId() = "X";
    CHECK(addSymbol(library, symbol).error().code == ErrorCode::DuplicateEntry);
    symbol.libraryId() = std::string("nul\0", 4);
    CHECK(addSymbol(library, symbol).error().code == ErrorCode::InvalidFileName);

    symbol.libraryId() = "B";
    REQUIRE_OK(addSymbol(library, symbol));
    symbol.libraryId() = "0";
    REQUIRE_OK(addSymbol(library, symbol));
    CHECK_EQ(library.members()[0].fileName, std::string("0.kicad_sym"));  // kept sorted
    CHECK_EQ(library.members()[1].fileName, std::string("B.kicad_sym"));

    CHECK(removed(library, "B"));
    const auto again = removeSymbol(library, "B");
    REQUIRE_OK(again);
    CHECK(!*again);
    CHECK(library.members().size() == 2);
    CHECK((library.removedMembers() == std::vector<std::string>{"B.kicad_sym"}));
}

TEST_CASE("symbol library directory: removing symbols never loses kept material") {
    TempLibrary directory;
    writeFile(directory.path() / "group.kicad_sym", libraryText(sym("A") + "(future_thing 1)" + sym("B")));
    writeFile(directory.path() / "kept.kicad_sym", libraryText(sym("K") + "(future_thing 2)"));
    writeFile(directory.path() / "lone.kicad_sym", libraryText("# about L\n" + sym("L")) + "\n# trailing\n");
    auto library = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(library);
    auto& model = library->value;

    // A member keeping other symbols is rewritten with its kept material.
    REQUIRE(removed(model, "A"));
    // The last symbol of a member with kept material cannot be removed.
    const auto refused = removeSymbol(model, "K");
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(refused.error().message.find("kept.kicad_sym") != std::string::npos);
    CHECK(model.find("K") != nullptr);
    // Comments do not keep a member.
    REQUIRE(removed(model, "L"));
    CHECK(model.members().size() == 2);
    CHECK((model.removedMembers() == std::vector<std::string>{"lone.kicad_sym"}));

    REQUIRE_OK(model.write(directory.path(), qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
    CHECK((fileNames(directory.path()) == std::vector<std::string>{"group.kicad_sym", "kept.kicad_sym"}));
    CHECK((symbolOrder(*qicad::SymbolLibrary::read(directory.path() / "group.kicad_sym", lenient).transform([](const auto& r) {
               return qicad::SymbolLibrary{r.value};
           })) == std::vector<std::string>{"B"}));
    CHECK(readFile(directory.path() / "group.kicad_sym").find("future_thing 1") != std::string::npos);
    // The refused removal left the member as it was, so it is saved as usual.
    const std::string keptAfter = readFile(directory.path() / "kept.kicad_sym");
    CHECK(keptAfter.find("(symbol \"K\"") != std::string::npos);
    CHECK(keptAfter.find("future_thing 2") != std::string::npos);
}

TEST_CASE("symbol library directory: a removed member's file is deleted only if nothing would be lost") {
    for (const std::string& changed : {libraryText(sym("L") + "(future_thing 1)"), std::string("(kicad_symbol_lib")}) {
        TempLibrary directory;
        writeFile(directory.path() / "keep.kicad_sym", libraryText(sym("Keep")));
        writeFile(directory.path() / "lone.kicad_sym", libraryText(sym("L")));
        const std::string keepBefore = readFile(directory.path() / "keep.kicad_sym");
        auto library = qicad::SymbolLibraryDirectory::read(directory.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        editSymbol(*library, "Keep", [](qicad::Symbol& s) { s.inBom() = false; });

        // The file changed on disk after it was read.
        writeFile(directory.path() / "lone.kicad_sym", changed);
        const auto written = library->write(directory.path());
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidArgument);
        CHECK(written.error().message.find("not deleted") != std::string::npos);
        // Nothing was changed.
        CHECK_EQ(readFile(directory.path() / "lone.kicad_sym"), changed);
        CHECK_EQ(readFile(directory.path() / "keep.kicad_sym"), keepBefore);
    }
    {
        TempLibrary directory;
        writeFile(directory.path() / "lone.kicad_sym", libraryText(sym("L")));
        auto library = qicad::SymbolLibraryDirectory::read(directory.path());
        REQUIRE_OK(library);
        REQUIRE(removed(*library, "L"));
        REQUIRE_OK(library->write(directory.path()));
        CHECK(fileNames(directory.path()).empty());
        REQUIRE_OK(library->write(directory.path()));  // already gone
        // Adding a symbol stored under the removed name writes it instead.
        REQUIRE_OK(addSymbol(*library, named("lone")));
        REQUIRE_OK(library->write(directory.path()));
        CHECK((fileNames(directory.path()) == std::vector<std::string>{"lone.kicad_sym"}));
    }
    {
        // Removed names must be member file names, and never a failure's.
        auto model = qicad::SymbolLibraryDirectory{};
        REQUIRE_OK(model.transaction("Edit", [&](auto& m) { m.setRemovedMembers({"../elsewhere.kicad_sym"}); }));
        TempLibrary directory;
        CHECK(model.write(directory.path()).error().code == ErrorCode::InvalidFileName);
        REQUIRE_OK(model.transaction("Edit", [&](auto& m) { m.setRemovedMembers({"bad.kicad_sym"}); }));
        REQUIRE_OK(model.transaction("Edit", [&](auto& m) { m.addFailure(qicad::symbolLibraryDirectory::MemberFailure{"bad.kicad_sym", {}}); }));
        CHECK(model.write(directory.path()).error().code == ErrorCode::DuplicateEntry);
    }
}

TEST_CASE("symbol library directory: files the model does not know are left alone") {
    TempLibrary directory;
    writeFile(directory.path() / "known.kicad_sym", libraryText(sym("Known")));
    auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    writeFile(directory.path() / "later.kicad_sym", libraryText(sym("Later")));
    REQUIRE_OK(library->transaction("Edit", [](auto& m) { m.setMembers({}); }));  // dropped from the model, not removed
    REQUIRE_OK(library->write(directory.path()));
    CHECK((fileNames(directory.path()) == std::vector<std::string>{"known.kicad_sym", "later.kicad_sym"}));
}

TEST_CASE("symbol library directory: writing a library") {
    TempLibrary directory;
    writeFile(directory.path() / "passives.kicad_sym", libraryText(sym("R") + derived("R_Small", "R")));
    writeFile(directory.path() / "derived.kicad_sym", libraryText(derived("C_Small", "C")));
    writeFile(directory.path() / "C.kicad_sym", libraryText(sym("C")));
    writeFile(directory.path() / "old.kicad_sym", libraryText(sym("Old")));
    writeFile(directory.path() / "LICENSE", "licence");
    fs::create_directories(directory.path() / ".git");
    writeFile(directory.path() / ".git" / "HEAD", "ref");

    const std::string cBefore = readFile(directory.path() / "C.kicad_sym");
    const std::string derivedBefore = readFile(directory.path() / "derived.kicad_sym");

    auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    REQUIRE(removed(*library, "Old"));
    editSymbol(*library, "R", [](qicad::Symbol& s) { s.inBom() = false; });
    qicad::Symbol added;
    added.libraryId() = "L/Coil";
    REQUIRE_OK(addSymbol(*library, added));
    REQUIRE_OK(library->write(directory.path()));

    CHECK((entries(directory.path()) ==
           std::vector<std::string>{".git", "C.kicad_sym", "LICENSE", "L{slash}Coil.kicad_sym", "derived.kicad_sym", "passives.kicad_sym"}));
    CHECK_EQ(readFile(directory.path() / "LICENSE"), std::string("licence"));
    CHECK(fs::exists(directory.path() / ".git" / "HEAD"));
    // Unchanged members are not rewritten.
    CHECK_EQ(readFile(directory.path() / "C.kicad_sym"), cBefore);
    CHECK_EQ(readFile(directory.path() / "derived.kicad_sym"), derivedBefore);
    // An edited one is rewritten as a complete document with its own header,
    // in the current format, keeping its generator.
    const std::string text = readFile(directory.path() / "passives.kicad_sym");
    CHECK(text.starts_with("(kicad_symbol_lib"));
    CHECK(text.find("(version 20261015)") != std::string::npos);
    CHECK(text.find("(generator \"test\")") != std::string::npos);
    CHECK(text.find("(in_bom no)") != std::string::npos);

    const auto reread = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbolNames() == std::vector<std::string>{"C", "C_Small", "L/Coil", "R", "R_Small"}));
    CHECK(reread->find("R")->inBom() == std::optional<bool>(false));
    // Member grouping is preserved.
    CHECK_EQ(reread->memberOf("R_Small")->fileName, std::string("passives.kicad_sym"));
    CHECK((symbolOrder(qicad::SymbolLibrary(reread->memberOf("R")->library)) == std::vector<std::string>{"R", "R_Small"}));
    CHECK(documents(*reread) == documents(*library));
}

TEST_CASE("symbol library directory: unchanged members are left as they are") {
    TempLibrary directory;
    // Neither canonical nor current: rewriting would change every byte.
    const std::string odd =
        "# hand-written\n(kicad_symbol_lib (version 20211014) (host eeschema \"5.99\")\n"
        "  (symbol \"Odd\"   (in_bom yes) (on_board yes))\n)\n";
    writeFile(directory.path() / "odd.kicad_sym", odd);
    writeFile(directory.path() / "edit.kicad_sym", libraryText(sym("Edit")));
    writeFile(directory.path() / "future.kicad_sym", libraryText(sym("Future"), "99999999"));
    writeFile(directory.path() / "outside.kicad_sym", libraryText(sym("Outside")));
    const std::string futureBefore = readFile(directory.path() / "future.kicad_sym");

    auto read = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(read);
    auto& library = read->value;
    for (const auto& member : library.members()) {
        REQUIRE(member.source.has_value());
        CHECK(member.source->path == directory.path() / member.fileName);
        CHECK(member.unchangedIn(directory.path()));
    }
    editSymbol(library, "Edit", [](qicad::Symbol& s) { s.inBom() = false; });
    CHECK(!library.memberOf("Edit")->unchangedIn(directory.path()));

    // A change made on disk after reading survives: the model did not change.
    const std::string outside = libraryText(sym("Outside") + sym("AddedElsewhere"));
    writeFile(directory.path() / "outside.kicad_sym", outside);

    // Unchanged members are not serialized or version-checked either: the one
    // from a newer format is not a downgrade, since it is not written.
    REQUIRE_OK(library.write(directory.path()));
    CHECK_EQ(readFile(directory.path() / "odd.kicad_sym"), odd);
    CHECK_EQ(readFile(directory.path() / "future.kicad_sym"), futureBefore);
    CHECK_EQ(readFile(directory.path() / "outside.kicad_sym"), outside);
    CHECK(readFile(directory.path() / "edit.kicad_sym").find("(in_bom no)") != std::string::npos);

    // An edit undone before saving leaves the file alone too.
    auto reverted = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(reverted);
    const std::string editBefore = readFile(directory.path() / "edit.kicad_sym");
    editSymbol(reverted->value, "Edit", [](qicad::Symbol& s) { s.inBom() = true; });
    editSymbol(reverted->value, "Edit", [](qicad::Symbol& s) { s.inBom() = false; });
    writeFile(directory.path() / "edit.kicad_sym", editBefore + "\n# marker\n");
    REQUIRE_OK(reverted->value.write(directory.path(), qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
    CHECK_EQ(readFile(directory.path() / "edit.kicad_sym"), editBefore + "\n# marker\n");

    // Saving into another directory writes every member, unchanged or not.
    TempLibrary other;
    CHECK(!library.members().front().unchangedIn(other.path()));
    REQUIRE_OK(library.write(other.path(), qicad::WriteOptions{.validation = qicad::Validation::Lenient, .allowVersionDowngrade = true}));
    CHECK((fileNames(other.path()) == std::vector<std::string>{"edit.kicad_sym", "future.kicad_sym", "odd.kicad_sym", "outside.kicad_sym"}));
    CHECK(readFile(other.path() / "odd.kicad_sym").find("(version 20261015)") != std::string::npos);
}

TEST_CASE("symbol library directory: write refusals") {
    TempLibrary directory;
    writeFile(directory.path() / "keep.kicad_sym", libraryText(sym("Keep")));
    const std::string keepBefore = readFile(directory.path() / "keep.kicad_sym");
    auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);

    CHECK(library->write(directory.path() / "missing.kicad_symdir").error().code == ErrorCode::IoError);

    const std::vector<std::string> unusable{"x.kicad_mod",   "sub/x.kicad_sym", "x.KICAD_SYM", "x.kicad_sym.bak", std::string("n\0.kicad_sym", 12),
                                            "\xff.kicad_sym"};
    for (const auto& bad : unusable) {
        qicad::SymbolLibraryDirectory model{*library};
        REQUIRE_OK(model.transaction(
            "Edit", [&](auto& m) { m.addMember(qicad::symbolLibraryDirectory::Member{bad, qicad::SymbolLibrary().content(), std::nullopt}); }));
        const auto written = model.write(directory.path());
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::InvalidFileName);
        CHECK(mentions(model.validate(), ErrorCode::InvalidFileName, "member file"));
    }
    {
        qicad::SymbolLibraryDirectory model{*library};
        REQUIRE_OK(model.transaction("Edit", [&](auto& m) { m.addMember(model.members().front()); }));
        editMember(model, model.members().size() - 1, [](auto& member) { member.library.symbols.clear(); });
        CHECK(model.write(directory.path()).error().code == ErrorCode::DuplicateEntry);
    }
    {
        // Nothing is changed when any member cannot be written.
        qicad::SymbolLibraryDirectory model{*library};
        editMember(model, 0, [](auto& member) { member.library.symbols.clear(); });
        qicad::Symbol invalid;
        invalid.libraryId() = "bad:name";
        REQUIRE_OK(model.transaction(
            "Edit", [&](auto& m) { m.addMember(qicad::symbolLibraryDirectory::Member{"z.kicad_sym", qicad::SymbolLibrary().content(), std::nullopt}); }));
        editMember(model, model.members().size() - 1, [&](auto& member) { member.library.symbols.emplace_back(invalid); });
        REQUIRE(!model.write(directory.path()).has_value());
        CHECK_EQ(readFile(directory.path() / "keep.kicad_sym"), keepBefore);
        CHECK((fileNames(directory.path()) == std::vector<std::string>{"keep.kicad_sym"}));
    }
    {
        // An existing member from a newer format is not downgraded silently,
        // and nothing else is written first.
        writeFile(directory.path() / "future.kicad_sym", libraryText(sym("F"), "99999999"));
        qicad::SymbolLibraryDirectory model{*library};
        editMember(model, 0, [](auto& member) { member.library.symbols.clear(); });
        REQUIRE_OK(model.transaction(
            "Edit", [](auto& m) { m.addMember(qicad::symbolLibraryDirectory::Member{"future.kicad_sym", qicad::SymbolLibrary().content(), std::nullopt}); }));
        CHECK(model.write(directory.path()).error().code == ErrorCode::UnsupportedVersion);
        CHECK_EQ(readFile(directory.path() / "keep.kicad_sym"), keepBefore);
        REQUIRE_OK(model.write(directory.path(), qicad::WriteOptions{.allowVersionDowngrade = true}));
        CHECK(readFile(directory.path() / "future.kicad_sym").find("99999999") == std::string::npos);
    }
}

TEST_CASE("symbol library directory: file names differing only by case") {
    TempLibrary directory;
    writeFile(directory.path() / "Part.kicad_sym", libraryText(sym("Part")));
    auto library = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(library);
    qicad::Symbol other;
    other.libraryId() = "PART";
    REQUIRE_OK(addSymbol(*library, other));  // distinct in the model
    const auto written = library->write(directory.path());
    if (caseInsensitive(directory.path())) {
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::DuplicateEntry);
        CHECK(qicad::SymbolLibraryDirectory::read(directory.path())->find("Part") != nullptr);
    } else {
        REQUIRE_OK(written);
        CHECK((fileNames(directory.path()) == std::vector<std::string>{"PART.kicad_sym", "Part.kicad_sym"}));
    }
}

TEST_CASE("symbol library directory: packing") {
    TempLibrary directory;
    writeFile(directory.path() / "a.kicad_sym", "# leading\n" + libraryText(derived("D", "P") + "(future_thing 1)" + derived("E", "D") + sym("Q")));
    writeFile(directory.path() / "b.kicad_sym", libraryText(sym("P") + derived("P2", "P"), "20250901"));
    const auto library = qicad::SymbolLibraryDirectory::read(directory.path(), lenient);
    REQUIRE_OK(library);
    REQUIRE(library->diagnostics.empty());

    const auto packed = library->value.pack();
    REQUIRE_OK(packed);
    // Parents move ahead of the symbols extending them; nothing else moves.
    CHECK((symbolOrder(*packed) == std::vector<std::string>{"Q", "P", "D", "E", "P2"}));
    CHECK(packed->version() == qicad::symbolLibrary::versions::current);
    CHECK(packed->leadingComments().size() == 1);
    CHECK(packed->symbols().size() == 6);  // the unknown form is kept
    const auto text = packed->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(text);
    const auto reparsed = qicad::SymbolLibrary::parse(*text, lenient);
    REQUIRE_OK(reparsed);
    CHECK(reparsed->diagnostics.empty());
    CHECK(reparsed->value.find("E") != nullptr);

    const auto empty = qicad::SymbolLibraryDirectory{}.pack();
    REQUIRE_OK(empty);
    CHECK(empty->symbols().empty());
}

TEST_CASE("symbol library directory: unpacking") {
    const auto packed = qicad::SymbolLibrary::parse(libraryText("# about R\n" + sym("R") + derived("R/Small", "R") + sym("C") + "\n# the end"), lenient);
    REQUIRE_OK(packed);
    const auto unpacked = packed->value.unpack();
    REQUIRE_OK(unpacked);
    REQUIRE(unpacked->members().size() == 3);
    CHECK_EQ(unpacked->members()[0].fileName, std::string("C.kicad_sym"));
    CHECK_EQ(unpacked->members()[1].fileName, std::string("R.kicad_sym"));
    CHECK_EQ(unpacked->members()[2].fileName, std::string("R{slash}Small.kicad_sym"));
    CHECK(unpacked->members()[1].library.symbols.size() == 2);  // with its comment
    CHECK(unpacked->members()[0].library.symbols.size() == 2);  // the trailing comment
    CHECK(unpacked->validate().empty());

    TempLibrary directory;
    REQUIRE_OK(unpacked->write(directory.path()));
    const auto reread = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(reread);
    CHECK((reread->symbolNames() == std::vector<std::string>{"C", "R", "R/Small"}));
    CHECK_EQ(*reread->find("R/Small")->extends(), std::string("R"));

    auto colliding = qicad::SymbolLibrary();
    REQUIRE_OK(colliding.transaction("Edit", [](auto& m) { m.setSymbols({named("a/b"), named("a{slash}b")}); }));
    const auto collision = colliding.unpack();
    REQUIRE(!collision);
    CHECK(collision.error().code == ErrorCode::DuplicateEntry);

    const auto onlyKept = qicad::SymbolLibrary::parse(libraryText("(future_thing 1)"), lenient);
    REQUIRE_OK(onlyKept);
    CHECK(onlyKept->value.unpack().error().code == ErrorCode::ConversionRefused);
    const auto nothing = qicad::SymbolLibrary().unpack();
    REQUIRE_OK(nothing);
    CHECK(nothing->members().empty());
}

TEST_CASE("symbol library directory: full fixture round trip through a directory") {
    const auto source = qicad::SymbolLibrary::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_sym");
    REQUIRE_OK(source);
    const auto unpacked = source->unpack();
    REQUIRE_OK(unpacked);
    TempLibrary directory;
    REQUIRE_OK(unpacked->write(directory.path()));
    const auto reread = qicad::SymbolLibraryDirectory::read(directory.path());
    REQUIRE_OK(reread);
    const auto repacked = reread->pack();
    REQUIRE_OK(repacked);
    for (const auto& name : reread->symbolNames()) {
        REQUIRE(source->find(name) != nullptr);
        CHECK(*repacked->find(name) == *source->find(name));
    }
    CHECK(symbolOrder(*repacked).size() == symbolOrder(*source).size());
}

TEST_CASE("symbol library directory: creating a library") {
    TempLibrary directory;
    const fs::path created = directory.root() / "deep" / "New.kicad_symdir";
    REQUIRE_OK(qicad::SymbolLibraryDirectory::create(created));
    CHECK(fs::is_directory(created));
    REQUIRE_OK(qicad::SymbolLibraryDirectory::create(created));  // already exists
    REQUIRE_OK(qicad::SymbolLibraryDirectory::create(directory.root() / "Slash.kicad_symdir/"));
    CHECK(qicad::SymbolLibraryDirectory::create(directory.root() / "NoSuffix").error().code == ErrorCode::InvalidFileName);
    CHECK(!fs::exists(directory.root() / "NoSuffix"));

    // A library under any directory name can still be read and written.
    fs::create_directories(directory.root() / "plain");
    qicad::SymbolLibraryDirectory library;
    REQUIRE_OK(addSymbol(library, named("P")));
    REQUIRE_OK(library.write(directory.root() / "plain"));
    CHECK((fileNames(directory.root() / "plain") == std::vector<std::string>{"P.kicad_sym"}));
}
