// File-level reading and writing.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "KiCad/Board.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    /// A fresh, empty directory removed when the test ends.
    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("kicad_rw_test_" + std::to_string(counter()++));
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

    void writeFile(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

}  // namespace

TEST_CASE("files: project write then read") {
    TempDirectory directory;
    const auto source = kicad::Project::read(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pro");
    REQUIRE_OK(source);

    const fs::path target = directory.path() / "copy.kicad_pro";
    REQUIRE_OK(source->write(target));
    CHECK(std::distance(fs::directory_iterator(directory.path()), fs::directory_iterator()) == 1);  // no temporary left

    const auto reread = kicad::Project::read(target);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->metadata()->filename, std::string("copy.kicad_pro"));
    kicad::Project expected{*source};
    {
        auto changed = *expected.metadata();
        changed.filename = "copy.kicad_pro";
        REQUIRE_OK(expected.transaction("Edit", [&](auto& m) { m.setMetadata(changed); }));
    }
    CHECK(*reread == expected);
}

TEST_CASE("files: local state write then read") {
    TempDirectory directory;
    const auto source = kicad::LocalState::read(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_prl");
    REQUIRE_OK(source);
    const fs::path target = directory.path() / "copy.kicad_prl";
    REQUIRE_OK(source->write(target));
    const auto reread = kicad::LocalState::read(target);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->metadata()->filename, std::string("copy.kicad_prl"));
}

TEST_CASE("files: extension is checked") {
    TempDirectory directory;
    const auto wrongRead = kicad::Project::read(directory.path() / "project.json");
    REQUIRE(!wrongRead);
    CHECK(wrongRead.error().code == kicad::ErrorCode::InvalidFileName);
    const auto wrongWrite = kicad::LocalState{}.write(directory.path() / "x.kicad_pro");
    REQUIRE(!wrongWrite);
    CHECK(wrongWrite.error().code == kicad::ErrorCode::InvalidFileName);
}

TEST_CASE("files: missing file is an I/O error") {
    TempDirectory directory;
    const auto result = kicad::Project::read(directory.path() / "absent.kicad_pro");
    REQUIRE(!result);
    CHECK(result.error().code == kicad::ErrorCode::IoError);
}

TEST_CASE("files: parse errors name the file") {
    TempDirectory directory;
    const fs::path file = directory.path() / "broken.kicad_pro";
    writeFile(file, R"({"meta": {"version": "x"}})");
    const auto result = kicad::Project::read(file);
    REQUIRE(!result);
    CHECK(result.error().code == kicad::ErrorCode::TypeMismatch);
    CHECK(result.error().message.find("broken.kicad_pro") != std::string::npos);
}

TEST_CASE("files: newer file on disk is not overwritten") {
    TempDirectory directory;
    const fs::path file = directory.path() / "newer.kicad_pro";
    const std::string newer = R"({"meta": {"version": 99}})";
    writeFile(file, newer);

    const auto refused = kicad::Project().write(file);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    std::ifstream in(file, std::ios::binary);
    const std::string kept{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK_EQ(kept, newer);

    REQUIRE_OK(kicad::Project().write(file, kicad::WriteOptions{.allowVersionDowngrade = true}));
    const auto reread = kicad::Project::read(file);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->metadata()->version, kicad::project::versions::current);
}

TEST_CASE("files: every writer applies the same overwrite policy") {
    TempDirectory directory;
    // One message for every format: the document, the kind of version and both numbers.
    const fs::path project = directory.path() / "newer.kicad_pro";
    writeFile(project, R"({"meta": {"version": 99}})");
    const auto json = kicad::Project().write(project);
    REQUIRE(!json);
    CHECK(json.error().message.ends_with(": refusing to overwrite a project with schema version 99; the newest supported version is " +
                                         std::to_string(kicad::project::versions::current)));

    const fs::path board = directory.path() / "newer.kicad_pcb";
    writeFile(board, "(kicad_pcb (version 20990101))");
    const auto sexpr = kicad::Board{}.write(board);
    REQUIRE(!sexpr);
    CHECK_EQ(sexpr.error().code, kicad::ErrorCode::UnsupportedVersion);
    CHECK(sexpr.error().message.ends_with(": refusing to overwrite a board with format version 20990101; the newest supported version is " +
                                          std::to_string(kicad::board::versions::current)));

    // A version too large for an integer is still newer.
    writeFile(project, R"({"meta": {"version": 18446744073709551615}})");
    CHECK_EQ(kicad::Project().write(project).error().code, kicad::ErrorCode::UnsupportedVersion);

    // A file that declares no usable version, or cannot be read, is not
    // protected: it cannot be preserved anyway.
    writeFile(project, R"({"meta": {"version": "99"}})");
    REQUIRE_OK(kicad::Project().write(project));
    writeFile(board, "(kicad_pcb (version 2099x))");
    REQUIRE_OK(kicad::Board{}.write(board));

    const fs::path unreadable = directory.path() / "unreadable.kicad_pro";
    writeFile(unreadable, R"({"meta": {"version": 99}})");
    fs::permissions(unreadable, fs::perms::none);
    const bool readable = std::ifstream(unreadable).good();  // as root, permissions do not apply
    const auto replaced = kicad::Project().write(unreadable);
    fs::permissions(unreadable, fs::perms::owner_all);
    if (!readable) {
        REQUIRE_OK(replaced);
    }
}
