/// @file
/// documentModificationState and revert, which compare a document with, and
/// return it to, the point in its undo history where it was read or saved.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/Worksheet.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    /// A copy of a fixture (file or directory) in a fresh directory, removed
    /// when the test ends.
    class FixtureCopy {
    public:
        explicit FixtureCopy(const std::string& name) {
            _directory = fs::temp_directory_path() / ("qicad_revert_test_" + std::to_string(counter()++));
            fs::remove_all(_directory);
            fs::create_directories(_directory);
            _path = _directory / name;
            fs::copy(fs::path(QICAD_TEST_DATA_DIR) / name, _path, fs::copy_options::recursive);
        }

        ~FixtureCopy() {
            std::error_code ignored;
            fs::remove_all(_directory, ignored);
        }

        FixtureCopy(const FixtureCopy&) = delete;
        FixtureCopy& operator=(const FixtureCopy&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _directory;
        fs::path _path;
    };

    /// Read, change through a transaction, check the state, revert, check again.
    template <class T, class Modify>
    void checkRoundTrip(T document, Modify modify) {
        const T asRead{document};
        CHECK(!document.documentModificationState());
        REQUIRE_OK(document.transaction("Edit", [&](auto& m) { return modify(document, m); }));
        CHECK(!(document == asRead));
        CHECK(document.documentModificationState());
        document.revert();
        CHECK(document == asRead);
        CHECK(!document.documentModificationState());
    }

    template <class T>
    T value(qicad::Result<T> result) {
        REQUIRE_OK(result);
        return std::move(*result);
    }

}  // namespace

TEST_CASE("every document reports and reverts changes made through transactions") {
    const auto removeFirstItem = [](const auto& d, auto& m) {
        return m.removeItem(d.itemIds().front());
    };
    {
        FixtureCopy file("full.kicad_pcb");
        checkRoundTrip(value(qicad::Board::read(file.path())), removeFirstItem);
    }
    {
        FixtureCopy file("full.kicad_sch");
        checkRoundTrip(value(qicad::Schematic::read(file.path())), removeFirstItem);
    }
    {
        FixtureCopy file("full.kicad_mod");
        checkRoundTrip(value(qicad::Footprint::read(file.path())), removeFirstItem);
    }
    {
        FixtureCopy file("full.kicad_sym");
        checkRoundTrip(value(qicad::SymbolLibrary::read(file.path())), [](const auto& d, auto& m) { return m.removeSymbol(d.symbolIds().front()); });
    }
    {
        FixtureCopy file("full.kicad_dru");
        checkRoundTrip(value(qicad::CustomRules::read(file.path())), removeFirstItem);
    }
    {
        FixtureCopy file("full.kicad_wks");
        checkRoundTrip(value(qicad::Worksheet::read(file.path())), removeFirstItem);
    }
    {
        FixtureCopy file("full.kicad_pro");
        checkRoundTrip(value(qicad::Project::read(file.path())), [](const auto&, auto& m) -> qicad::Result<void> {
            m.setMetadata(std::nullopt);
            return {};
        });
    }
    {
        FixtureCopy file("full.kicad_prl");
        checkRoundTrip(value(qicad::LocalState::read(file.path())), [](const auto&, auto& m) -> qicad::Result<void> {
            m.setMetadata(std::nullopt);
            return {};
        });
    }
    {
        FixtureCopy file("full.kicad_jobset");
        checkRoundTrip(value(qicad::Jobset::read(file.path())), [](const auto& d, auto& m) { return m.removeJob(d.jobIds().front()); });
    }
    {
        FixtureCopy file("full.kicad_dbl");
        checkRoundTrip(value(qicad::DatabaseLibrary::read(file.path())), [](const auto&, auto& m) -> qicad::Result<void> {
            m.setDescription("changed");
            return {};
        });
    }
    {
        FixtureCopy file("fp-lib-table");
        checkRoundTrip(value(qicad::LibraryTable::read(file.path(), qicad::libraryTable::Kind::Footprint)),
                       [](const auto& d, auto& m) { return m.removeRow(d.rowIds().front()); });
    }
    {
        FixtureCopy directory("full.kicad_symdir");
        checkRoundTrip(value(qicad::SymbolLibraryDirectory::read(directory.path())),
                       [](const auto& d, auto& m) { return m.removeMember(d.memberIds().front()); });
    }
    {
        FixtureCopy directory("full.kicad_blocks");
        checkRoundTrip(value(qicad::DesignBlockLibrary::read(directory.path())), removeFirstItem);
    }
}

TEST_CASE("a footprint library reports and reverts changes") {
    const fs::path pretty = fs::temp_directory_path() / "qicad_revert_test.pretty";
    fs::remove_all(pretty);
    fs::create_directories(pretty);
    fs::copy_file(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_mod", pretty / "Item.kicad_mod");
    checkRoundTrip(value(qicad::FootprintLibrary::read(pretty)), [](const auto& d, auto& m) { return m.removeItem(d.itemIds().front()); });
    fs::remove_all(pretty);
}

TEST_CASE("saving marks the point a document is compared with") {
    FixtureCopy file("full.kicad_sch");
    auto schematic = value(qicad::Schematic::read(file.path()));
    const qicad::Schematic asRead{schematic};

    REQUIRE_OK(schematic.transaction("Edit", [](auto& m) { m.setItems({}); }));
    CHECK(schematic.documentModificationState());
    REQUIRE_OK(schematic.write(file.path().parent_path() / "elsewhere.kicad_sch"));
    CHECK(!schematic.documentModificationState());

    // Undoing the saved change modifies the document again; revert redoes it.
    REQUIRE(schematic.undo());
    CHECK(schematic == asRead);
    CHECK(schematic.documentModificationState());
    schematic.revert();
    CHECK(schematic.items().empty());
    CHECK(!schematic.documentModificationState());

    // A failed write marks nothing.
    REQUIRE(schematic.undo());
    REQUIRE(!schematic.write(file.path().parent_path() / "wrong.extension").has_value());
    CHECK(schematic.documentModificationState());
}

TEST_CASE("a design block is unmodified once written") {
    FixtureCopy directory("full.kicad_blocks");
    const auto item = value(qicad::DesignBlock::read(directory.path() / "Divider.kicad_block"));
    qicad::DesignBlock block(item.block);
    CHECK(block.documentModificationState());  // made from content: no saved point
    REQUIRE_OK(block.writeToLibrary(directory.path(), "Copy"));
    CHECK(!block.documentModificationState());
    auto metadata = block.metadata();
    metadata.description += " (changed)";
    REQUIRE_OK(block.transaction("Edit", [&](auto& m) { m.setMetadata(metadata); }));
    CHECK(block.documentModificationState());
    block.revert();
    CHECK(block.content() == item.block);
}

TEST_CASE("documents not read or saved are modified and do not revert") {
    qicad::Board board;
    CHECK(board.documentModificationState());
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setProperties({{}}); }));
    const qicad::Board before{board};
    board.revert();
    CHECK(board == before);

    auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206))");
    REQUIRE_OK(parsed);
    CHECK(parsed->documentModificationState());
}

TEST_CASE("comparison ignores history") {
    FixtureCopy file("full.kicad_pcb");
    auto board = value(qicad::Board::read(file.path()));
    const qicad::Board fresh(board.contentWithFills());
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setProperties({}); }));
    REQUIRE(board.undo());
    CHECK(board == fresh);
    CHECK(board.canRedo());
    CHECK(!fresh.canRedo());
}
