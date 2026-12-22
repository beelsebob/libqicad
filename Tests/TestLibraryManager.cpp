/// @file
/// LibraryManager: where libraries are kept, finding and listing them and their
/// contents, and installing them from archives and repositories.
#include <archive.h>
#include <archive_entry.h>
#include <git2.h>
#include <sqlite3.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <locale.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "Detail/LibraryManager.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::LibraryManager;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";

    /// A symbol named `name` with one pin; derived from `parent` when given.
    std::string symbolText(const std::string& name, const std::string& parent = "") {
        const std::string field = [&] {
            return "(property \"Reference\" \"U\" (at 0 0 0) " + std::string(effects) + ") (property \"Value\" \"" + name + "\" (at 0 0 0) " + effects + ")";
        }();
        if (!parent.empty()) {
            return "(symbol \"" + name + "\" (extends \"" + parent + "\") " + field + ")";
        }
        return "(symbol \"" + name + "\" (in_bom yes) (on_board yes) " + field + " (symbol \"" + name +
               "_1_1\" (pin input line (at -2.54 0 0) (length 2.54) (name \"A\" " + effects + ") (number \"1\" " + effects + "))))";
    }

    std::string libraryText(const std::string& symbols) {
        return "(kicad_symbol_lib (version 20261130) (generator \"test\")\n" + symbols + "\n)\n";
    }

    std::string footprintText(const std::string& name) {
        return "(footprint \"" + name + "\" (version 20260206) (layer \"F.Cu\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\")))\n";
    }

    void write(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::vector<std::string> namesOf(const auto& range) {
        std::vector<std::string> out;
        for (const auto& entry : range) {
            out.push_back(entry.name());
        }
        return out;
    }

    std::vector<std::string> idsOf(const auto& range) {
        std::vector<std::string> out;
        for (const auto& entry : range) {
            out.push_back(entry.libraryId());
        }
        return out;
    }

    /// Sets an environment variable for as long as it lives.
    struct Variable {
        std::string name;
        std::optional<std::string> was;

        Variable(std::string variable, const std::optional<std::string>& value) : name(std::move(variable)) {
            if (const char* old = std::getenv(name.c_str())) {
                was = old;
            }
            set(value);
        }

        ~Variable() { set(was); }

        void set(const std::optional<std::string>& value) const {
#if defined(_WIN32)
            _putenv_s(name.c_str(), value ? value->c_str() : "");
#else
            if (value) {
                setenv(name.c_str(), value->c_str(), 1);
            } else {
                unsetenv(name.c_str());
            }
#endif
        }
    };

    /// Two search roots: A (Device, a Power directory library, Passive
    /// footprints, an unreadable library, and libraries that must not be found)
    /// and B (another Device).
    fs::path fixture(const std::string& test) {
        const fs::path root = fs::temp_directory_path() / ("qicad_library_manager_" + test);
        fs::remove_all(root);
        write(root / "A" / "Device.kicad_sym", libraryText(symbolText("R") + symbolText("Base") + symbolText("Child", "Base")));
        write(root / "A" / "sub" / "Power.kicad_symdir" / "power.kicad_sym", libraryText(symbolText("GND") + symbolText("R")));
        write(root / "A" / "Passive.pretty" / "R_0603.kicad_mod", footprintText("R_0603"));
        write(root / "A" / "Passive.pretty" / "C_0603.kicad_mod", footprintText("C_0603"));
        write(root / "A" / "Passive.pretty" / "Bad.kicad_mod", "(not a footprint");
        write(root / "A" / "Broken.kicad_sym", "(this is not a library");
        write(root / "A" / ".hidden" / "Hidden.kicad_sym", libraryText(symbolText("H")));
        write(root / "A" / "3dmodels" / "Thing.3dshapes" / "Inside.pretty" / "X.kicad_mod", footprintText("X"));
        write(root / "A" / "readme.txt", "not a library");
        write(root / "B" / "Device.kicad_sym", libraryText(symbolText("R") + symbolText("L")));
        return root;
    }

    // --- archives and repositories ---------------------------------------------------------------

    enum class Packing {
        Zip,
        TarGz,
        SevenZip,
        TarLz,
        RawGz
    };

    /// An archive at `path` holding `files` (path, then text).
    void makeArchive(const fs::path& path, Packing packing, const std::vector<std::pair<std::string, std::string>>& files) {
#if !defined(_WIN32)
        // Names given as UTF-8 are written as such whatever this process's locale.
        struct Utf8 {
            locale_t made = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
            locale_t was = made ? uselocale(made) : nullptr;

            ~Utf8() {
                if (made) {
                    uselocale(was);
                    freelocale(made);
                }
            }
        } utf8;
#endif
        ::archive* a = archive_write_new();
        switch (packing) {
            case Packing::Zip:
                archive_write_set_format_zip(a);
                break;
            case Packing::TarGz:
                archive_write_set_format_pax_restricted(a);
                archive_write_add_filter_gzip(a);
                break;
            case Packing::SevenZip:
                archive_write_set_format_7zip(a);
                break;
            case Packing::TarLz:
                archive_write_set_format_pax_restricted(a);
                archive_write_add_filter_lzip(a);
                break;
            case Packing::RawGz:
                archive_write_set_format_raw(a);
                archive_write_add_filter_gzip(a);
                break;
        }
        REQUIRE(archive_write_open_filename(a, path.string().c_str()) == ARCHIVE_OK);
        for (const auto& [name, text] : files) {
            archive_entry* entry = archive_entry_new();
            archive_entry_set_pathname_utf8(entry, name.c_str());
            archive_entry_set_filetype(entry, AE_IFREG);
            archive_entry_set_perm(entry, 0644);
            archive_entry_set_size(entry, static_cast<la_int64_t>(text.size()));
            REQUIRE(archive_write_header(a, entry) == ARCHIVE_OK);
            archive_write_data(a, text.data(), text.size());
            archive_entry_free(entry);
        }
        archive_write_close(a);
        archive_write_free(a);
    }

    /// Installs the local archive `file` at `destination` as install() does a download.
    qicad::Result<qicad::libraryManager::Installed> installArchive(const fs::path& file, const std::string& url, const fs::path& destination) {
        return qicad::detail::installStaged(destination, true, [&](const fs::path& staging) -> qicad::Result<fs::path> {
            const fs::path into = staging / "contents";
            fs::create_directories(into);
            if (auto unpacked = qicad::detail::unpack(file, into, qicad::detail::unpackedName(url)); !unpacked) {
                return std::unexpected(unpacked.error());
            }
            return into;
        });
    }

    /// A repository at `root` with `files` committed.
    void repository(const fs::path& root, const std::vector<std::pair<std::string, std::string>>& files) {
        git_libgit2_init();
        fs::remove_all(root);
        fs::create_directories(root);
        git_repository* repo = nullptr;
        REQUIRE(git_repository_init(&repo, root.string().c_str(), 0) == 0);
        for (const auto& [name, text] : files) {
            write(root / name, text);
        }
        git_index* index = nullptr;
        git_repository_index(&index, repo);
        git_index_add_all(index, nullptr, 0, nullptr, nullptr);
        git_index_write(index);
        git_oid treeId;
        git_index_write_tree(&treeId, index);
        git_index_free(index);
        git_tree* tree = nullptr;
        git_tree_lookup(&tree, repo, &treeId);
        git_signature* signature = nullptr;
        git_signature_new(&signature, "Ada Author", "ada@example.com", 86400 * 10957, 0);
        git_oid id;
        REQUIRE(git_commit_create(&id, repo, "HEAD", signature, signature, nullptr, "libraries", tree, 0, nullptr) == 0);
        git_signature_free(signature);
        git_tree_free(tree);
        git_repository_free(repo);
        git_libgit2_shutdown();
    }

#if !defined(_WIN32)
    /// An HTTP server on the loopback interface serving `files` by path, for
    /// as long as it lives.
    class Server {
    public:
        explicit Server(std::map<std::string, std::string> files) : _files(std::move(files)) {
            _socket = ::socket(AF_INET, SOCK_STREAM, 0);
            REQUIRE(_socket >= 0);
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            address.sin_port = 0;
            REQUIRE(::bind(_socket, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0);
            socklen_t length = sizeof address;
            ::getsockname(_socket, reinterpret_cast<sockaddr*>(&address), &length);
            _port = ntohs(address.sin_port);
            REQUIRE(::listen(_socket, 8) == 0);
            _thread = std::thread([this] { serve(); });
        }

        ~Server() {
            _stopping = true;
            ::shutdown(_socket, SHUT_RDWR);
            ::close(_socket);
            _thread.join();
        }

        [[nodiscard]] std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(_port) + path; }

        /// Paths beginning `prefix` answer 401, asking for HTTP basic
        /// authentication, unless given `authorization` (then 404).
        void protect(std::string prefix, std::string authorization) {
            const std::scoped_lock lock(_mutex);
            _protected = std::move(prefix);
            _authorization = std::move(authorization);
        }

        /// The Authorization headers given so far, in order.
        [[nodiscard]] std::vector<std::string> authorizations() const {
            const std::scoped_lock lock(_mutex);
            return _given;
        }

    private:
        void serve() {
            while (!_stopping) {
                const int client = ::accept(_socket, nullptr, nullptr);
                if (client < 0) {
                    return;
                }
                std::string request;
                char buffer[4096];
                while (request.find("\r\n\r\n") == std::string::npos) {
                    const auto count = ::recv(client, buffer, sizeof buffer, 0);
                    if (count <= 0) {
                        break;
                    }
                    request.append(buffer, static_cast<std::size_t>(count));
                }
                const std::size_t start = request.find(' ') + 1;
                const std::string path = request.substr(start, request.find(' ', start) - start);
                std::string authorization;
                if (const std::size_t at = request.find("\r\nAuthorization: "); at != std::string::npos) {
                    const std::size_t from = at + 17;
                    authorization = request.substr(from, request.find("\r\n", from) - from);
                }
                std::string status = "200 OK";
                std::string headers;
                std::string body;
                {
                    const std::scoped_lock lock(_mutex);
                    if (!authorization.empty()) {
                        _given.push_back(authorization);
                    }
                    const auto found = _files.find(path);
                    if (!_protected.empty() && path.starts_with(_protected) && authorization != _authorization) {
                        status = "401 Unauthorized";
                        headers = "WWW-Authenticate: Basic realm=\"libraries\"\r\n";
                        body = "who are you?";
                    } else if (found == _files.end()) {
                        status = "404 Not Found";
                        body = "missing";
                    } else {
                        body = found->second;
                    }
                }
                const std::string response =
                    "HTTP/1.0 " + status + "\r\n" + headers + "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                std::size_t sent = 0;
                while (sent < response.size()) {
                    const auto count = ::send(client, response.data() + sent, response.size() - sent, 0);
                    if (count <= 0) {
                        break;
                    }
                    sent += static_cast<std::size_t>(count);
                }
                ::close(client);
            }
        }

        std::map<std::string, std::string> _files;
        mutable std::mutex _mutex;
        std::string _protected;
        std::string _authorization;
        std::vector<std::string> _given;
        int _socket = -1;
        int _port = 0;
        std::atomic<bool> _stopping{false};
        std::thread _thread;
    };
#endif

    std::string contentsOf(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

}  // namespace

TEST_CASE("library manager: where libraries are kept") {
    using qicad::libraryManager::Owner;
    using qicad::libraryManager::Scope;
    const fs::path temporary = fs::temp_directory_path() / "qicad_library_manager_places";
    const Variable config("KICAD_CONFIG_HOME", (temporary / "config").string());
    const Variable documents("KICAD_DOCUMENTS_HOME", (temporary / "documents").string());
    const Variable home("HOME", (temporary / "home").string());
    const Variable data("XDG_DATA_HOME", std::nullopt);
#if defined(_WIN32)
    const Variable local("LOCALAPPDATA", (temporary / "local").string());
    CHECK(LibraryManager::storageDirectory(Owner::LibQiCad, Scope::User) == temporary / "local" / "libqicad");
    CHECK(LibraryManager::storageDirectory(Owner::Application, Scope::User) == temporary / "local" / "qicad_tests");
#endif

    CHECK_EQ(LibraryManager::processIdentifier(), std::string("qicad_tests"));
#if defined(__APPLE__)
    CHECK(LibraryManager::storageDirectory(Owner::LibQiCad, Scope::User) == temporary / "home" / "Library" / "Application Support" / "libqicad");
    CHECK(LibraryManager::storageDirectory(Owner::LibQiCad, Scope::System) == fs::path("/Library/Application Support/libqicad"));
    CHECK(LibraryManager::storageDirectory(Owner::Application, Scope::User) == temporary / "home" / "Library" / "Application Support" / "qicad_tests");
    CHECK(LibraryManager::storageDirectory(Owner::Application, Scope::System) == fs::path("/Library/Application Support/qicad_tests"));
#elif !defined(_WIN32)
    CHECK(LibraryManager::storageDirectory(Owner::LibQiCad, Scope::User) == temporary / "home" / ".local" / "share" / "libqicad");
    CHECK(LibraryManager::storageDirectory(Owner::LibQiCad, Scope::System) == fs::path("/usr/local/share/libqicad"));
#endif
    // User before system, the application's before libqicad's.
    const auto storage = LibraryManager::storageDirectories();
    REQUIRE(storage.size() == 4);
    CHECK(storage[0] == *LibraryManager::storageDirectory(Owner::Application, Scope::User));
    CHECK(storage[1] == *LibraryManager::storageDirectory(Owner::LibQiCad, Scope::User));
    CHECK(storage[3] == *LibraryManager::storageDirectory(Owner::LibQiCad, Scope::System));

    // KiCad's: the stock symbols and footprints, and each version's 3rdparty.
    const auto kicad = LibraryManager::kicadDirectories();
    const auto has = [&](const fs::path& path) {
        return std::ranges::find(kicad, path.lexically_normal()) != kicad.end();
    };
    if (const auto stock = qicad::libraryPaths::defaultStockLibraryRoot()) {
        CHECK(has(*stock / "symbols"));
        CHECK(has(*stock / "footprints"));
    }
    CHECK(has(temporary / "documents" / "9.0" / "3rdparty" / "symbols"));
    CHECK(has(temporary / "documents" / "10.0" / "3rdparty" / "footprints"));
    // And where KiCad's configuration says, once.
    const Variable configured("KICAD10_SYMBOL_DIR", (temporary / "configured").string());
    const auto withVariable = LibraryManager::kicadDirectories();
    CHECK(std::ranges::count(withVariable, (temporary / "configured").lexically_normal()) == 1);

    // Only those that exist are searched by default.
    fs::remove_all(temporary);
    fs::create_directories(temporary / "home" / "Library" / "Application Support" / "libqicad");
    fs::create_directories(temporary / "home" / ".local" / "share" / "libqicad");
    fs::create_directories(temporary / "local" / "libqicad");
    fs::create_directories(temporary / "documents" / "8.0" / "3rdparty" / "symbols");
    const auto searched = LibraryManager::defaultSearchPaths();
    CHECK(std::ranges::find(searched, *LibraryManager::storageDirectory(Owner::LibQiCad, Scope::User)) != searched.end());
    CHECK(std::ranges::find(searched, (temporary / "documents" / "8.0" / "3rdparty" / "symbols").lexically_normal()) != searched.end());
    CHECK(std::ranges::find(searched, (temporary / "documents" / "9.0" / "3rdparty" / "symbols").lexically_normal()) == searched.end());
    fs::remove_all(temporary);
}

TEST_CASE("library manager: libraries found in the search paths") {
    const fs::path root = fixture("found");
    // A library named directly is found once; a path that is not there is passed over.
    const LibraryManager manager({root / "A", root / "B", root / "A" / "Passive.pretty", root / "nowhere"});
    CHECK((namesOf(manager.symbolLibraries()) == std::vector<std::string>{"Broken", "Device", "Power", "Device"}));
    CHECK((namesOf(manager.footprintLibraries()) == std::vector<std::string>{"Passive"}));
    CHECK(manager.symbolLibraries()[2].isDirectory());
    CHECK(manager.symbolLibraries()[3].path() == root / "B" / "Device.kicad_sym");

    // A library's contents, in name order, and found by name, qualified or not.
    const auto& device = manager.symbolLibraries()[1];
    CHECK((namesOf(device.symbols()) == std::vector<std::string>{"Base", "Child", "R"}));
    REQUIRE(device.find("R") != nullptr);
    CHECK(device.find("R")->libraryId() == "Device:R");
    CHECK(device.find("Device:R") == device.find("R"));
    CHECK(device.find("Power:R") == nullptr);
    CHECK(device.find("r") == nullptr);
    CHECK(!device.error());
    // A derived symbol as stored, and in effect.
    const auto* child = device.find("Child");
    REQUIRE(child != nullptr);
    CHECK(child->symbol().extends().has_value());
    const auto effective = child->effectiveSymbol();
    REQUIRE_OK(effective);
    CHECK(!effective->extends().has_value());

    // A library that cannot be read has nothing in it, and says why.
    const auto& broken = manager.symbolLibraries()[0];
    CHECK(broken.symbols().empty());
    CHECK(broken.error().has_value());

    const auto& passive = manager.footprintLibraries()[0];
    CHECK((namesOf(passive.footprints()) == std::vector<std::string>{"Bad", "C_0603", "R_0603"}));
    const auto* footprint = passive.find("Passive:R_0603");
    REQUIRE(footprint != nullptr);
    CHECK(footprint->path() == root / "A" / "Passive.pretty" / "R_0603.kicad_mod");
    const auto read = footprint->footprint();
    REQUIRE_OK(read);
    CHECK(*read == *footprint->footprint());  // Kept.
    CHECK(!passive.find("Bad")->footprint().has_value());
    CHECK(passive.find("Other:R_0603") == nullptr);
    fs::remove_all(root);
}

TEST_CASE("library manager: every symbol and footprint, and searches across libraries") {
    const fs::path root = fixture("search");
    LibraryManager manager({root / "A", root / "B"});
    CHECK((idsOf(manager.symbols()) == std::vector<std::string>{"Device:Base", "Device:Child", "Device:R", "Power:GND", "Power:R", "Device:L", "Device:R"}));
    CHECK((idsOf(manager.footprints()) == std::vector<std::string>{"Passive:Bad", "Passive:C_0603", "Passive:R_0603"}));

    // Unqualified: every library's.
    const auto r = manager.findSymbols("R");
    CHECK((idsOf(r) == std::vector<std::string>{"Device:R", "Power:R", "Device:R"}));
    CHECK(r[2].libraryPath() == root / "B" / "Device.kicad_sym");
    // Qualified: only the libraries of that name.
    CHECK((idsOf(manager.findSymbols("Device:R")) == std::vector<std::string>{"Device:R", "Device:R"}));
    CHECK((idsOf(manager.findSymbols("Power:R")) == std::vector<std::string>{"Power:R"}));
    CHECK(manager.findSymbols("Nowhere:R").empty());
    CHECK(manager.findSymbols("Missing").empty());
    // The same search gives the same span.
    CHECK(manager.findSymbols("R").data() == r.data());
    CHECK((idsOf(manager.findFootprints("C_0603")) == std::vector<std::string>{"Passive:C_0603"}));
    CHECK((idsOf(manager.findFootprints("Passive:R_0603")) == std::vector<std::string>{"Passive:R_0603"}));
    CHECK(manager.findFootprints("Device:R_0603").empty());

    // A manager that is moved keeps what it found.
    LibraryManager moved = std::move(manager);
    CHECK_EQ(moved.findSymbols("GND").size(), std::size_t{1});

    // A library added later is found once refreshed.
    write(root / "B" / "Extra.pretty" / "E.kicad_mod", footprintText("E"));
    CHECK(moved.findFootprints("E").empty());
    moved.refresh();
    CHECK((idsOf(moved.findFootprints("E")) == std::vector<std::string>{"Extra:E"}));
    fs::remove_all(root);
}

TEST_CASE("library manager: which URLs can be installed") {
    using qicad::detail::InstallSource;
    using qicad::detail::installSource;
    CHECK(installSource("https://example.com/libs/Lib.zip") == InstallSource::Archive);
    CHECK(installSource("http://example.com/Lib.tar.gz?download=1") == InstallSource::Archive);
    CHECK(installSource("ftp://example.com/Lib.7z") == InstallSource::Archive);
    CHECK(installSource("https://gitlab.com/kicad/libraries/kicad-symbols/-/archive/master/kicad-symbols-master.zip?ref_type=heads") == InstallSource::Archive);
    CHECK(installSource("https://example.com/Lib.zip#top") == InstallSource::Archive);
    CHECK(installSource("HTTPS://example.com/Lib.TAR.LZ") == InstallSource::Archive);
    CHECK(installSource("https://example.com/Device.kicad_sym.gz") == InstallSource::Archive);
    CHECK(installSource("https://example.com/org/libs.git") == InstallSource::Repository);
    CHECK(installSource("ssh://git@example.com/org/libs.git") == InstallSource::Repository);
    CHECK(installSource("git@example.com:org/libs.git") == InstallSource::Repository);
    for (const char* refused :
         {"ftp://example.com/libs.git", "ssh://example.com/Lib.zip", "https://example.com/Lib.kicad_sym", "file:///tmp/Lib.zip", "git://example.com/libs.git",
          "Lib.zip", "https://example.com/.git", "git@example.com:org/libs"}) {
        const auto source = installSource(refused);
        REQUIRE(!source.has_value());
        CHECK(source.error().code == ErrorCode::InvalidArgument);
    }
    CHECK_EQ(qicad::detail::unpackedName("https://example.com/x/Device.kicad_sym.gz?a=b"), std::string("Device.kicad_sym"));
    CHECK_EQ(qicad::detail::unpackedName("https://example.com/x/Device.kicad_sym.lz"), std::string("Device.kicad_sym"));

    // install() refuses them before fetching anything, and leaves the manager as it was.
    LibraryManager manager(std::vector<fs::path>{});
    const auto refused = manager.install("file:///tmp/Lib.zip", fs::temp_directory_path() / "qicad_never_installed");
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == ErrorCode::InvalidArgument);
    CHECK(!fs::exists(fs::temp_directory_path() / "qicad_never_installed"));
    CHECK(manager.searchPaths().empty());

    // The directory names installations are given.
    CHECK_EQ(LibraryManager::installationName("https://example.com/x/KiCad-Libs-1.2.tar.gz?a=b"), std::string("KiCad-Libs-1.2"));
    CHECK_EQ(LibraryManager::installationName("https://example.com/x/Device.kicad_sym.gz"), std::string("Device"));
    CHECK_EQ(LibraryManager::installationName("https://example.com/org/libs.git/"), std::string("libs"));
    CHECK_EQ(LibraryManager::installationName("git@example.com:org/Passive.pretty.git"), std::string("Passive"));
    CHECK_EQ(LibraryManager::installationName("https://example.com/.zip"), std::string("library"));
}

TEST_CASE("library manager: installing archives") {
    const fs::path root = fs::temp_directory_path() / "qicad_library_manager_archives";
    fs::remove_all(root);
    fs::create_directories(root);
    const std::string device = libraryText(symbolText("R"));
    const std::vector<std::pair<std::string, std::string>> collection{
        {"Libs-main/Device.kicad_sym", device}, {"Libs-main/Passive.pretty/R_0603.kicad_mod", footprintText("R_0603")}, {"Libs-main/README.md", "libraries"}};
    for (const auto& [packing, suffix] :
         {std::pair{Packing::Zip, ".zip"}, std::pair{Packing::TarGz, ".tar.gz"}, std::pair{Packing::SevenZip, ".7z"}, std::pair{Packing::TarLz, ".tar.lz"}}) {
        const fs::path file = root / (std::string("libs") + suffix);
        makeArchive(file, packing, collection);
        const fs::path destination = root / "installed" / std::string(suffix).substr(1);
        const auto installed = installArchive(file, "https://example.com/libs" + std::string(suffix), destination);
        REQUIRE_OK(installed);
        // The single top-level directory's contents are what is installed.
        CHECK(installed->path == destination);
        CHECK((installed->symbolLibraries == std::vector<fs::path>{destination / "Device.kicad_sym"}));
        CHECK((installed->footprintLibraries == std::vector<fs::path>{destination / "Passive.pretty"}));
        CHECK_EQ(contentsOf(destination / "Device.kicad_sym"), device);
        CHECK(fs::exists(destination / "README.md"));
    }
    // Nothing is left beside them.
    CHECK(std::ranges::distance(fs::directory_iterator(root / "installed")) == 4);

    // Names that are not ASCII, as UTF-8, whatever the locale (this process's is "C").
    const std::string accented = "Libs/R\xc3\xa9sistances.kicad_sym";
    makeArchive(root / "accented.zip", Packing::Zip, {{accented, device}});
    const auto unicode = installArchive(root / "accented.zip", "https://example.com/accented.zip?ref_type=heads", root / "accented");
    REQUIRE_OK(unicode);
    CHECK_EQ(contentsOf(root / "accented" / fs::path(std::u8string(u8"R\u00e9sistances.kicad_sym"))), device);

    // A compressed library file is unpacked as the file it names.
    makeArchive(root / "Device.kicad_sym.gz", Packing::RawGz, {{"data", device}});
    const auto raw = installArchive(root / "Device.kicad_sym.gz", "https://example.com/Device.kicad_sym.gz", root / "raw");
    REQUIRE_OK(raw);
    CHECK_EQ(contentsOf(root / "raw" / "Device.kicad_sym"), device);

    // A footprint library at the top is not unwrapped.
    makeArchive(root / "pretty.zip", Packing::Zip, {{"Passive.pretty/R_0603.kicad_mod", footprintText("R_0603")}});
    const auto pretty = installArchive(root / "pretty.zip", "https://example.com/pretty.zip", root / "pretty");
    REQUIRE_OK(pretty);
    CHECK(fs::exists(root / "pretty" / "Passive.pretty" / "R_0603.kicad_mod"));

    // An empty directory may be installed into; one in use may not.
    fs::create_directories(root / "empty");
    CHECK(installArchive(root / "pretty.zip", "https://example.com/pretty.zip", root / "empty").has_value());
    const auto inUse = installArchive(root / "pretty.zip", "https://example.com/pretty.zip", root / "empty");
    REQUIRE(!inUse.has_value());
    CHECK(inUse.error().code == ErrorCode::InvalidArgument);

    // No library, none readable, an entry outside the archive, or not an archive: nothing installed, nothing left.
    const auto refused = [&](const std::string& name, ErrorCode code) {
        const auto result = installArchive(root / name, "https://example.com/" + name, root / ("refused-" + name));
        REQUIRE(!result.has_value());
        CHECK(result.error().code == code);
        CHECK(!fs::exists(root / ("refused-" + name)));
    };
    makeArchive(root / "readme.zip", Packing::Zip, {{"Libs/README.md", "nothing here"}});
    refused("readme.zip", ErrorCode::NotALibrary);
    makeArchive(root / "unreadable.zip", Packing::Zip, {{"Broken.kicad_sym", "(not a library"}, {"Empty.pretty/X.kicad_mod", "(nor a footprint"}});
    refused("unreadable.zip", ErrorCode::NotALibrary);
    makeArchive(root / "climbing.tar.gz", Packing::TarGz, {{"../escaped.kicad_sym", device}});
    refused("climbing.tar.gz", ErrorCode::InvalidArchive);
    CHECK(!fs::exists(root / "escaped.kicad_sym"));
    write(root / "empty.zip", "");
    refused("empty.zip", ErrorCode::InvalidArchive);
    for (const auto& entry : fs::directory_iterator(root)) {
        CHECK(!entry.path().filename().string().starts_with("."));  // No staging left.
    }
    fs::remove_all(root);
}

TEST_CASE("library manager: 3D model libraries") {
    const fs::path root = fs::temp_directory_path() / "qicad_library_manager_models";
    fs::remove_all(root);
    write(root / "A" / "Resistor_SMD.3dshapes" / "R_0603.step", "ISO-10303-21;");
    write(root / "A" / "Passive.pretty" / "R_0603.kicad_mod", footprintText("R_0603"));
    write(root / "B" / "nested" / "Coils.3dshapes" / "sub" / "L.wrl", "#VRML V2.0 utf8");
    write(root / "B" / ".hidden" / "Hidden.3dshapes" / "x.step", "ISO-10303-21;");
    write(root / "C" / "Resistor_SMD.3dshapes" / "R_0805.step", "ISO-10303-21;");

    // Found as libraries of their own, not looked inside, hidden ones passed over.
    const LibraryManager manager({root / "A", root / "B", root / "C"});
    CHECK((namesOf(manager.modelLibraries()) == std::vector<std::string>{"Resistor_SMD", "Coils", "Resistor_SMD"}));
    CHECK(manager.modelLibraries()[1].path() == root / "B" / "nested" / "Coils.3dshapes");
    CHECK((namesOf(manager.footprintLibraries()) == std::vector<std::string>{"Passive"}));

    // A model is found in the first library of its name that holds it.
    CHECK(manager.findModel("Resistor_SMD", "R_0603.step") == root / "A" / "Resistor_SMD.3dshapes" / "R_0603.step");
    CHECK(manager.findModel("Resistor_SMD", "R_0805.step") == root / "C" / "Resistor_SMD.3dshapes" / "R_0805.step");
    CHECK(manager.findModel("Coils", "sub/L.wrl") == root / "B" / "nested" / "Coils.3dshapes" / "sub" / "L.wrl");
    CHECK(!manager.findModel("Resistor_SMD", "R_1206.step"));
    CHECK(!manager.findModel("Hidden", "x.step"));
    CHECK(!manager.findModel("resistor_smd", "R_0603.step"));
    CHECK(!manager.findModel("Resistor_SMD", root / "A" / "Resistor_SMD.3dshapes" / "R_0603.step"));
    CHECK(!manager.findModel("Resistor_SMD", "sub"));

    // A download of models alone installs, its single wrapping directory unwrapped.
    CHECK_EQ(LibraryManager::installationName("https://example.com/Resistor_SMD.3dshapes.zip"), std::string("Resistor_SMD"));
    makeArchive(root / "models.zip", Packing::Zip, {{"pkg/Resistor_SMD.3dshapes/R_0603.step", "ISO-10303-21;"}});
    const auto models = installArchive(root / "models.zip", "https://example.com/models.zip", root / "models");
    REQUIRE_OK(models);
    CHECK(models->symbolLibraries.empty());
    CHECK(models->footprintLibraries.empty());
    CHECK((models->modelLibraries == std::vector<fs::path>{root / "models" / "Resistor_SMD.3dshapes"}));
    // One at the top is not unwrapped.
    makeArchive(root / "one.zip", Packing::Zip, {{"Coils.3dshapes/L.step", "ISO-10303-21;"}});
    const auto one = installArchive(root / "one.zip", "https://example.com/one.zip", root / "one");
    REQUIRE_OK(one);
    CHECK(fs::exists(root / "one" / "Coils.3dshapes" / "L.step"));
    // Alongside footprints, both are listed.
    makeArchive(root / "both.zip", Packing::Zip,
                {{"Passive.pretty/R_0603.kicad_mod", footprintText("R_0603")}, {"Resistor_SMD.3dshapes/R_0603.step", "ISO-10303-21;"}});
    const auto both = installArchive(root / "both.zip", "https://example.com/both.zip", root / "both");
    REQUIRE_OK(both);
    CHECK(both->footprintLibraries.size() == 1);
    CHECK(both->modelLibraries.size() == 1);
    fs::remove_all(root);
}

TEST_CASE("library manager: installing repositories") {
    const fs::path root = fs::temp_directory_path() / "qicad_library_manager_repositories";
    fs::remove_all(root);
    repository(root / "origin",
               {{"symbols/Device.kicad_sym", libraryText(symbolText("R"))}, {"footprints/Passive.pretty/R_0603.kicad_mod", footprintText("R_0603")}});
    const auto clone = [&](const fs::path& from, const fs::path& to) {
        return qicad::detail::installStaged(to, false, [&](const fs::path& staging) -> qicad::Result<fs::path> {
            const fs::path into = staging / "repository";
            if (auto cloned = qicad::detail::clone(from.string(), into, {}); !cloned) {
                return std::unexpected(cloned.error());
            }
            return into;
        });
    };
    const auto installed = clone(root / "origin", root / "installed");
    REQUIRE_OK(installed);
    // How far it got, in detail.
    {
        std::vector<qicad::libraryManager::CloneProgress> reports;
        qicad::libraryManager::InstallOptions watched;
        watched.cloneProgress = [&](const qicad::libraryManager::CloneProgress& progress) {
            reports.push_back(progress);
            return true;
        };
        const fs::path into = root / "watched";
        REQUIRE_OK(qicad::detail::clone((root / "origin").string(), into, watched));
        REQUIRE(!reports.empty());
        // A local clone copies its objects without counting them; the files it checks out are.
        const auto& last = reports.back();
        CHECK(last.receivedObjects == last.totalObjects);
        CHECK(last.totalFiles == 2);
        CHECK(last.checkedOutFiles == 2);
    }
    CHECK((installed->symbolLibraries == std::vector<fs::path>{root / "installed" / "symbols" / "Device.kicad_sym"}));
    CHECK((installed->footprintLibraries == std::vector<fs::path>{root / "installed" / "footprints" / "Passive.pretty"}));
    CHECK(fs::exists(root / "installed" / ".git"));  // Kept, to be updated.
    // And the manager finds what was installed.
    const LibraryManager manager({root / "installed"});
    CHECK((idsOf(manager.findSymbols("R")) == std::vector<std::string>{"Device:R"}));

    repository(root / "plain", {{"README.md", "no libraries"}});
    const auto plain = clone(root / "plain", root / "plain-installed");
    REQUIRE(!plain.has_value());
    CHECK(plain.error().code == ErrorCode::NotALibrary);
    CHECK(!fs::exists(root / "plain-installed"));
    const auto missing = clone(root / "nowhere", root / "missing-installed");
    REQUIRE(!missing.has_value());
    CHECK(missing.error().code == ErrorCode::NetworkError);
    fs::remove_all(root);
}

#if !defined(_WIN32)
TEST_CASE("library manager: installing from an HTTP server") {
    const fs::path root = fs::temp_directory_path() / "qicad_library_manager_http";
    fs::remove_all(root);
    fs::create_directories(root);
    makeArchive(root / "libs.tar.gz", Packing::TarGz, {{"Libs/Device.kicad_sym", libraryText(symbolText("R"))}});
    makeArchive(root / "readme.zip", Packing::Zip, {{"README.md", "nothing"}});
    const Server server({{"/libs.tar.gz", contentsOf(root / "libs.tar.gz")}, {"/readme.zip", contentsOf(root / "readme.zip")}});

    std::uint64_t reported = 0;
    qicad::libraryManager::InstallOptions options;
    options.progress = [&](std::uint64_t done, std::uint64_t) {
        reported = std::max(reported, done);
        return true;
    };
    // The manager has what it installs at once, searching where it was put.
    LibraryManager manager(std::vector<fs::path>{root / "held"});
    // And marks its symbol index invalid.
    manager.setSymbolIndexPath(root / "symbolIndex.sqlite");
    REQUIRE_OK(qicad::SymbolLibrary::generateSymbolIndex(manager));
    const auto indexValidity = [&] {
        sqlite3* db = nullptr;
        REQUIRE(sqlite3_open_v2((root / "symbolIndex.sqlite").string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
        sqlite3_stmt* statement = nullptr;
        REQUIRE(sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key = 'valid'", -1, &statement, nullptr) == SQLITE_OK);
        std::string value = sqlite3_step(statement) == SQLITE_ROW ? reinterpret_cast<const char*>(sqlite3_column_text(statement, 0)) : "";
        sqlite3_finalize(statement);
        sqlite3_close_v2(db);
        return value;
    };
    CHECK_EQ(indexValidity(), std::string("1"));
    const auto installed = manager.install(server.url("/libs.tar.gz"), root / "installed", options);
    REQUIRE_OK(installed);
    CHECK_EQ(indexValidity(), std::string("0"));
    CHECK((installed->symbolLibraries == std::vector<fs::path>{root / "installed" / "Device.kicad_sym"}));
    CHECK(reported == fs::file_size(root / "libs.tar.gz"));
    CHECK((manager.searchPaths() == std::vector<fs::path>{root / "held", root / "installed"}));
    CHECK((idsOf(manager.findSymbols("R")) == std::vector<std::string>{"Device:R"}));
    // Under a search path it is not added again.
    REQUIRE_OK(manager.install(server.url("/libs.tar.gz"), root / "held" / "more"));
    CHECK_EQ(manager.searchPaths().size(), std::size_t{2});
    CHECK_EQ(manager.findSymbols("R").size(), std::size_t{2});

    const auto missing = manager.install(server.url("/missing.zip"), root / "missing");
    REQUIRE(!missing.has_value());
    CHECK(missing.error().code == ErrorCode::NetworkError);
    const auto readme = manager.install(server.url("/readme.zip"), root / "readme");
    REQUIRE(!readme.has_value());
    CHECK(readme.error().code == ErrorCode::NotALibrary);
    // Too big, or abandoned.
    qicad::libraryManager::InstallOptions small;
    small.maximumDownloadBytes = 10;
    CHECK(manager.install(server.url("/libs.tar.gz"), root / "small", small).error().code == ErrorCode::NetworkError);
    qicad::libraryManager::InstallOptions abandoned;
    abandoned.progress = [](std::uint64_t, std::uint64_t) {
        return false;
    };
    CHECK(manager.install(server.url("/libs.tar.gz"), root / "abandoned", abandoned).error().code == ErrorCode::NetworkError);
    CHECK(!fs::exists(root / "missing"));
    CHECK(!fs::exists(root / "small"));
    CHECK(!fs::exists(root / "abandoned"));
    fs::remove_all(root);
}
#endif

#if !defined(_WIN32)
TEST_CASE("library manager: authenticating a clone") {
    using qicad::libraryManager::CredentialRequest;
    using qicad::libraryManager::UsernamePassword;
    const fs::path root = fs::temp_directory_path() / "qicad_library_manager_credentials";
    fs::remove_all(root);
    Server server({});
    server.protect("/org/libs.git", "Basic YWRhOnNlY3JldA==");  // ada:secret
    LibraryManager manager(std::vector<fs::path>{});

    // Asked again when refused; the right password is sent (and then there is no repository).
    std::vector<CredentialRequest> requests;
    qicad::libraryManager::InstallOptions options;
    options.credentials = [&](const CredentialRequest& request) -> std::optional<qicad::libraryManager::Credential> {
        requests.push_back(request);
        return UsernamePassword{"ada", request.attempt == 1 ? "wrong" : "secret"};
    };
    const auto cloned = manager.install(server.url("/org/libs.git"), root / "cloned", options);
    REQUIRE(!cloned.has_value());
    CHECK(cloned.error().code == ErrorCode::NetworkError);
    REQUIRE(requests.size() == 2);
    CHECK(requests[0].url == server.url("/org/libs.git"));
    CHECK(requests[0].password);
    CHECK(!requests[0].sshKey);
    CHECK(!requests[0].username.has_value());
    CHECK(requests[1].attempt == 2);
    const auto given = server.authorizations();
    CHECK(std::ranges::find(given, "Basic YWRhOndyb25n") != given.end());  // ada:wrong
    CHECK(std::ranges::find(given, "Basic YWRhOnNlY3JldA==") != given.end());

    // Abandoned, or nothing to ask.
    qicad::libraryManager::InstallOptions abandoning;
    abandoning.credentials = [](const CredentialRequest&) {
        return std::optional<qicad::libraryManager::Credential>();
    };
    const auto abandoned = manager.install(server.url("/org/libs.git"), root / "abandoned", abandoning);
    REQUIRE(!abandoned.has_value());
    CHECK(abandoned.error().message.find("authentication was abandoned") != std::string::npos);
    const auto unasked = manager.install(server.url("/org/libs.git"), root / "unasked");
    REQUIRE(!unasked.has_value());
    CHECK(unasked.error().message.find("none were given") != std::string::npos);
    CHECK(!fs::exists(root / "cloned"));
    CHECK(manager.searchPaths().empty());
    fs::remove_all(root);
}
#endif
