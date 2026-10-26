// File-level reading and writing.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    namespace fs = std::filesystem;

    /// A fresh, empty directory removed when the test ends.
    class TempDir {
    public:
        TempDir() {
            path_ = fs::temp_directory_path() / ("kicad_rw_test_" + std::to_string(counter()++));
            fs::remove_all(path_);
            fs::create_directories(path_);
        }

        ~TempDir() {
            std::error_code ignored;
            fs::remove_all(path_, ignored);
        }

        TempDir(const TempDir&) = delete;
        TempDir& operator=(const TempDir&) = delete;

        [[nodiscard]] const fs::path& path() const { return path_; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path path_;
    };

    void write_file(const fs::path& path, const std::string& text) {
        std::ofstream(path, std::ios::binary) << text;
    }

}  // namespace

TEST_CASE("files: project write then read") {
    TempDir dir;
    const auto source = kicad::read_project(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pro");
    REQUIRE_OK(source);

    const fs::path target = dir.path() / "copy.kicad_pro";
    REQUIRE_OK(kicad::write_project(target, *source));
    CHECK(std::distance(fs::directory_iterator(dir.path()), fs::directory_iterator()) == 1);  // no temporary left

    const auto reread = kicad::read_project(target);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->meta->filename, std::string("copy.kicad_pro"));
    kicad::Project expected = *source;
    expected.meta->filename = "copy.kicad_pro";
    CHECK(*reread == expected);
}

TEST_CASE("files: local state write then read") {
    TempDir dir;
    const auto source = kicad::read_local_state(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_prl");
    REQUIRE_OK(source);
    const fs::path target = dir.path() / "copy.kicad_prl";
    REQUIRE_OK(kicad::write_local_state(target, *source));
    const auto reread = kicad::read_local_state(target);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->meta->filename, std::string("copy.kicad_prl"));
}

TEST_CASE("files: extension is checked") {
    TempDir dir;
    const auto wrong_read = kicad::read_project(dir.path() / "project.json");
    REQUIRE(!wrong_read);
    CHECK(wrong_read.error().code == kicad::ErrorCode::InvalidFileName);
    const auto wrong_write = kicad::write_local_state(dir.path() / "x.kicad_pro", kicad::LocalState{});
    REQUIRE(!wrong_write);
    CHECK(wrong_write.error().code == kicad::ErrorCode::InvalidFileName);
}

TEST_CASE("files: missing file is an I/O error") {
    TempDir dir;
    const auto result = kicad::read_project(dir.path() / "absent.kicad_pro");
    REQUIRE(!result);
    CHECK(result.error().code == kicad::ErrorCode::IoError);
}

TEST_CASE("files: parse errors name the file") {
    TempDir dir;
    const fs::path file = dir.path() / "broken.kicad_pro";
    write_file(file, R"({"meta": {"version": "x"}})");
    const auto result = kicad::read_project(file);
    REQUIRE(!result);
    CHECK(result.error().code == kicad::ErrorCode::TypeMismatch);
    CHECK(result.error().message.find("broken.kicad_pro") != std::string::npos);
}

TEST_CASE("files: newer file on disk is not overwritten") {
    TempDir dir;
    const fs::path file = dir.path() / "newer.kicad_pro";
    const std::string newer = R"({"meta": {"version": 99}})";
    write_file(file, newer);

    const auto refused = kicad::write_project(file, kicad::Project::make_new());
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    std::ifstream in(file, std::ios::binary);
    const std::string kept{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK_EQ(kept, newer);

    REQUIRE_OK(kicad::write_project(file, kicad::Project::make_new(), kicad::WriteOptions{.allow_version_downgrade = true}));
    const auto reread = kicad::read_project(file);
    REQUIRE_OK(reread);
    CHECK_EQ(*reread->meta->version, kicad::project::versions::current);
}

TEST_CASE("files: every writer applies the same overwrite policy") {
    TempDir dir;
    // One message for every format: the document, the kind of version and both numbers.
    const fs::path project = dir.path() / "newer.kicad_pro";
    write_file(project, R"({"meta": {"version": 99}})");
    const auto json = kicad::write_project(project, kicad::Project::make_new());
    REQUIRE(!json);
    CHECK(json.error().message.ends_with(": refusing to overwrite a project with schema version 99; the newest supported version is " +
                                         std::to_string(kicad::project::versions::current)));

    const fs::path board = dir.path() / "newer.kicad_pcb";
    write_file(board, "(kicad_pcb (version 20990101))");
    const auto sexpr = kicad::write_board(board, kicad::Board{});
    REQUIRE(!sexpr);
    CHECK_EQ(sexpr.error().code, kicad::ErrorCode::UnsupportedVersion);
    CHECK(sexpr.error().message.ends_with(": refusing to overwrite a board with format version 20990101; the newest supported version is " +
                                          std::to_string(kicad::board::versions::current)));

    // A version too large for an integer is still newer.
    write_file(project, R"({"meta": {"version": 18446744073709551615}})");
    CHECK_EQ(kicad::write_project(project, kicad::Project::make_new()).error().code, kicad::ErrorCode::UnsupportedVersion);

    // A file that declares no usable version, or cannot be read, is not
    // protected: it cannot be preserved anyway.
    write_file(project, R"({"meta": {"version": "99"}})");
    REQUIRE_OK(kicad::write_project(project, kicad::Project::make_new()));
    write_file(board, "(kicad_pcb (version 2099x))");
    REQUIRE_OK(kicad::write_board(board, kicad::Board{}));

    const fs::path unreadable = dir.path() / "unreadable.kicad_pro";
    write_file(unreadable, R"({"meta": {"version": 99}})");
    fs::permissions(unreadable, fs::perms::none);
    const bool readable = std::ifstream(unreadable).good();  // as root, permissions do not apply
    const auto replaced = kicad::write_project(unreadable, kicad::Project::make_new());
    fs::permissions(unreadable, fs::perms::owner_all);
    if (!readable) {
        REQUIRE_OK(replaced);
    }
}
