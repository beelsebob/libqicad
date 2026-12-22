/// @file
/// The symbol and footprint libraries installed on a machine, found by searching
/// directories for them, and the installation of new ones from the network.
///
/// A LibraryManager searches the directories it is given for libraries:
/// `.kicad_sym` files, `.kicad_symdir` directories (`docs/Symbol Library
/// Directory Format.md`) and `.pretty` directories (`docs/Footprint Library
/// Directory Format.md`).  It needs no library table: each library is named
/// by its file or directory name without the suffix, as KiCad's stock tables
/// name them (`Device.kicad_sym` is `Device`).  Libraries are read when their
/// contents are first wanted, and kept.
///
/// The static methods name the places libraries are usually kept: KiCad's
/// installations and its plugin-and-content-manager directory, and the
/// directories libqicad and applications using it keep their own in.  The
/// latter are out of the way (application-support and data directories), never
/// a documents directory.
///
/// It is not a singleton: make as many as you like (one, kept, is usual, since
/// each keeps what it has read).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad {

    namespace detail {
        struct InstalledSymbolLibraryState;
        struct InstalledFootprintLibraryState;
        struct LibraryManagerState;
    }  // namespace detail

    namespace libraryManager {

        /// Whose directory: the current user's, or every user's.
        enum class Scope {
            User,   ///< The current user's.
            System  ///< Every user's.
        };

        /// Whose libraries a storage directory keeps: libqicad's, shared by
        /// every application that uses it, or the running application's own.
        enum class Owner {
            LibQiCad,    ///< Shared by every application that uses libqicad.
            Application  ///< The running application's own.
        };

        /// What install() put in place.
        struct Installed {
            /// Where the library (or collection of libraries) is now.
            std::filesystem::path path;
            /// The libraries found in it, by path.
            std::vector<std::filesystem::path> symbolLibraries;
            std::vector<std::filesystem::path> footprintLibraries;  ///< The footprint libraries found in it, by path.
            std::vector<std::filesystem::path> modelLibraries;      ///< The 3D model libraries found in it, by path.
        };

        /// What a repository's server asks for when a clone must authenticate.
        struct CredentialRequest {
            /// The URL being cloned.
            std::string url;
            /// The user name the URL gives (`git` in `git@host:path.git`), if any.
            std::optional<std::string> username;
            /// The kinds of credential the server will take: a user name and
            /// password (HTTP), an SSH key, or (SSH, when the URL gives none)
            /// just a user name to go on with.
            bool password = false;
            bool sshKey = false;        ///< Whether it will take an SSH key.
            bool usernameOnly = false;  ///< Whether it first wants just a user name.
            /// How many times this clone has asked (1 the first); a later
            /// request means the credentials given before were refused.
            int attempt = 1;
        };

        /// A user name, to go on with (CredentialRequest::usernameOnly).
        struct Username {
            std::string username;  ///< The user name.
        };

        /// A user name and password, or token (HTTP).
        struct UsernamePassword {
            std::string username;  ///< The user name.
            std::string password;  ///< The password, or a token.
        };

        /// An SSH key in files, with its passphrase (empty for none).  Without a
        /// public key file, the public key is derived from the private one.
        struct SshKey {
            std::string username;                              ///< The user name.
            std::filesystem::path privateKey;                  ///< The private key's file.
            std::optional<std::filesystem::path> publicKey{};  ///< The public key's file.
            std::string passphrase{};                          ///< The private key's passphrase; empty for none.
        };

        /// Whatever keys the SSH agent holds.
        struct SshAgent {
            std::string username;  ///< The user name.
        };

        /// What a server may be given to let a clone in.
        using Credential = std::variant<Username, UsernamePassword, SshKey, SshAgent>;

        /// A server whose identity could not be verified: an SSH host not in
        /// `~/.ssh/known_hosts` (or whose key differs from the one there), or
        /// an HTTPS server whose certificate is not trusted.
        struct UnverifiedHost {
            std::string host;  ///< The host's name.
            /// Whether it is an SSH host (else an HTTPS server).
            bool ssh = true;
            /// An SSH host key's SHA-256 fingerprint, as OpenSSH shows it
            /// (`SHA256:` and unpadded base64); empty when not known.
            std::string fingerprint;
        };

        /// How far a clone has got: the objects and bytes received, the
        /// objects indexed and deltas resolved, and the files checked out.
        /// Totals are 0 until known.
        struct CloneProgress {
            std::uint64_t receivedObjects = 0;  ///< The objects received.
            std::uint64_t indexedObjects = 0;   ///< The objects indexed.
            std::uint64_t totalObjects = 0;     ///< The objects there are.
            std::uint64_t receivedBytes = 0;    ///< The bytes received.
            std::uint64_t resolvedDeltas = 0;   ///< The deltas resolved.
            std::uint64_t totalDeltas = 0;      ///< The deltas there are.
            std::uint64_t checkedOutFiles = 0;  ///< The files checked out.
            std::uint64_t totalFiles = 0;       ///< The files there are.
        };

        /// How install() fetches.
        struct InstallOptions {
            /// Give up on a download or clone that has not finished in this many
            /// seconds; 0 for no limit.
            std::int64_t timeoutSeconds = 0;
            /// Refuse a download larger than this many bytes; 0 for no limit.
            std::uint64_t maximumDownloadBytes = 0;
            /// Told how far a download or clone has got (bytes or objects so far,
            /// and the total, 0 when not known); returning false abandons it.
            std::function<bool(std::uint64_t done, std::uint64_t total)> progress{};
            /// Told, as well, how far a clone has got in detail: as objects
            /// arrive and are indexed, as deltas are resolved, then as files are
            /// checked out (when returning false no longer abandons it).
            std::function<bool(const CloneProgress&)> cloneProgress{};
            /// Given the progress text a repository's server sends while a clone
            /// is fetched (git shows it after `remote: `), as it arrives: pieces
            /// of lines, each line ending in a line feed, or a carriage return
            /// when the next replaces it.
            std::function<void(std::string_view)> remoteText{};
            /// Asked for credentials when a clone must authenticate; none gives
            /// up.  For an SSH key, the SSH agent is tried first (unless
            /// `useSshAgent` is false), and this asked only once its keys are
            /// refused.  Without it, a clone that must authenticate uses the
            /// agent (SSH, as `git` when the URL names no user) or fails.
            std::function<std::optional<Credential>(const CredentialRequest&)> credentials{};
            bool useSshAgent = true;  ///< Whether the SSH agent's keys are tried.
            /// Asked whether to go on with a server whose identity could not be
            /// verified; without it, such a server is refused.  Accepting does
            /// not record an SSH host in `known_hosts`.
            std::function<bool(const UnverifiedHost&)> unverifiedHost{};
        };

    }  // namespace libraryManager

    /// A symbol in an installed library.
    class InstalledSymbol {
    public:
        /// The library's name, and where it is.
        [[nodiscard]] const std::string& library() const noexcept { return _library; }

        /// Where its library is.
        [[nodiscard]] const std::filesystem::path& libraryPath() const noexcept { return _libraryPath; }

        /// The symbol's name in its library.
        [[nodiscard]] const std::string& name() const noexcept { return _name; }

        /// `LIBRARY:NAME`.
        [[nodiscard]] std::string libraryId() const { return _library + ":" + _name; }

        /// The symbol as its library stores it: a derived symbol (one that
        /// `extends()` another) has only what it changes.
        [[nodiscard]] const Symbol& symbol() const noexcept { return *_symbol; }

        /// Its effective definition: for a derived symbol, its root's bodies
        /// and pins with each descendant's changes applied (flattenedSymbol()).
        [[nodiscard]] Result<Symbol> effectiveSymbol() const;

    private:
        friend struct detail::InstalledSymbolLibraryState;
        InstalledSymbol(std::string library, std::filesystem::path libraryPath, std::string name, const Symbol* symbol,
                        const detail::InstalledSymbolLibraryState* state);

        std::string _library;
        std::filesystem::path _libraryPath;
        std::string _name;
        const Symbol* _symbol = nullptr;
        const detail::InstalledSymbolLibraryState* _state = nullptr;
    };

    /// A footprint in an installed library: its file, read when first wanted.
    class InstalledFootprint {
    public:
        /// The name of its library.
        [[nodiscard]] const std::string& library() const noexcept { return _library; }

        /// Where its library is.
        [[nodiscard]] const std::filesystem::path& libraryPath() const noexcept { return _libraryPath; }

        /// The footprint's name: its file's name without `.kicad_mod`.
        [[nodiscard]] const std::string& name() const noexcept { return _name; }

        /// `LIBRARY:NAME`.
        [[nodiscard]] std::string libraryId() const { return _library + ":" + _name; }

        /// Its `.kicad_mod` file.
        [[nodiscard]] std::filesystem::path path() const;
        /// The footprint, read (leniently) the first time and kept; or why it
        /// cannot be read.
        [[nodiscard]] Result<std::shared_ptr<const Footprint>> footprint() const;

    private:
        friend struct detail::InstalledFootprintLibraryState;
        InstalledFootprint(std::string library, std::filesystem::path libraryPath, std::string name, const detail::InstalledFootprintLibraryState* state);

        std::string _library;
        std::filesystem::path _libraryPath;
        std::string _name;
        const detail::InstalledFootprintLibraryState* _state = nullptr;
    };

    /// An installed symbol library: a `.kicad_sym` file or `.kicad_symdir`
    /// directory.  Read (leniently) when its contents are first wanted.
    class InstalledSymbolLibrary {
    public:
        /// Its file or directory name without the suffix.
        [[nodiscard]] const std::string& name() const noexcept;
        /// Where it is.
        [[nodiscard]] const std::filesystem::path& path() const noexcept;
        /// Whether it is a `.kicad_symdir` directory.
        [[nodiscard]] bool isDirectory() const noexcept;

        /// Its symbols, in name order; none when it cannot be read (error()).
        [[nodiscard]] std::span<const InstalledSymbol> symbols() const;
        /// The symbol named `name` (`NAME`, or `LIBRARY:NAME` when LIBRARY is
        /// this library's name), if it has one.  Names are matched exactly.
        [[nodiscard]] const InstalledSymbol* find(std::string_view name) const;
        /// Why it could not be read, once something has asked for its contents.
        [[nodiscard]] std::optional<Error> error() const;

    private:
        friend class LibraryManager;
        explicit InstalledSymbolLibrary(std::shared_ptr<detail::InstalledSymbolLibraryState> state);
        std::shared_ptr<detail::InstalledSymbolLibraryState> _state;
    };

    /// An installed footprint library: a `.pretty` directory.  Its footprints
    /// are listed when first wanted, and each read when it is.
    class InstalledFootprintLibrary {
    public:
        /// Its directory name without `.pretty`.
        [[nodiscard]] const std::string& name() const noexcept;
        /// Where it is.
        [[nodiscard]] const std::filesystem::path& path() const noexcept;

        /// Its footprints, in name order; none when it cannot be listed (error()).
        [[nodiscard]] std::span<const InstalledFootprint> footprints() const;
        /// The footprint named `name` (`NAME`, or `LIBRARY:NAME` when LIBRARY
        /// is this library's name), if it has one.  Names are matched exactly.
        [[nodiscard]] const InstalledFootprint* find(std::string_view name) const;
        /// Why it could not be listed, once something has asked for its contents.
        [[nodiscard]] std::optional<Error> error() const;

    private:
        friend class LibraryManager;
        explicit InstalledFootprintLibrary(std::shared_ptr<detail::InstalledFootprintLibraryState> state);
        std::shared_ptr<detail::InstalledFootprintLibraryState> _state;
    };

    /// An installed 3D model library: a `.3dshapes` directory, holding the
    /// model files (STEP, VRML and so on) footprints name as
    /// `NAME.3dshapes/FILE`.
    class InstalledModelLibrary {
    public:
        /// Its directory name without `.3dshapes`.
        [[nodiscard]] const std::string& name() const noexcept;
        /// Where it is.
        [[nodiscard]] const std::filesystem::path& path() const noexcept;

    private:
        friend class LibraryManager;
        InstalledModelLibrary(std::string name, std::filesystem::path path);
        std::string _name;
        std::filesystem::path _path;
    };

    /// The libraries in a list of directories.  Safe to use from several
    /// threads at once.  The spans it returns stay valid as long as it does.
    class LibraryManager {
    public:

        /// @name Where libraries are kept
        /// @{

        /// Where KiCad's libraries usually are, whether or not they exist:
        /// the `symbols`, `footprints` and `3dmodels` directories of each usual stock
        /// installation (libraryPaths::defaultStockLibraryRoot(), and others
        /// for older versions and other packagings), of each version's
        /// plugin-and-content-manager directory (`3rdparty`), and those
        /// `KICAD10_SYMBOL_DIR`, `KICAD10_FOOTPRINT_DIR`,
        /// `KICAD10_3DMODEL_DIR` and `KICAD10_3RD_PARTY` are set to
        /// (libraryPaths::pathVariables()).
        [[nodiscard]] static std::vector<std::filesystem::path> kicadDirectories();

        /// Where `owner`'s libraries are kept for `scope`, whether or not it
        /// exists; none when what it is under cannot be found.
        ///
        ///  * macOS: `~/Library/Application Support/NAME` (user) or
        ///    `/Library/Application Support/NAME` (system);
        ///  * Linux: `$XDG_DATA_HOME/NAME` (else `~/.local/share/NAME`) (user)
        ///    or `/usr/local/share/NAME` (system);
        ///  * Windows: `%LOCALAPPDATA%\NAME` (user) or `%ProgramData%\NAME`
        ///    (system).
        ///
        /// NAME is `libqicad` for libqicad's own, or processIdentifier()
        /// for the application's.
        [[nodiscard]] static std::optional<std::filesystem::path> storageDirectory(libraryManager::Owner owner, libraryManager::Scope scope);

        /// All four storage directories that can be found, user before system,
        /// the application's before libqicad's.
        [[nodiscard]] static std::vector<std::filesystem::path> storageDirectories();

        /// The running application's identifier, for its storage directories:
        /// its bundle identifier on macOS when it has one, else its
        /// executable's name without extension.  Never empty (`unknown`).
        [[nodiscard]] static std::string processIdentifier();

        /// storageDirectories() then kicadDirectories(), those that exist,
        /// each once.
        [[nodiscard]] static std::vector<std::filesystem::path> defaultSearchPaths();
        /// @}

        /// @name The libraries
        /// @{

        /// The libraries in defaultSearchPaths(), with
        /// SymbolLibrary::defaultSymbolIndexPath() as symbolIndexPath().
        LibraryManager();
        /// The libraries in `searchPaths`: each a library itself, or a
        /// directory searched (through subdirectories, not into libraries, nor
        /// into hidden directories, nor through links) for libraries:
        /// symbol, footprint and 3D model (`.3dshapes`) libraries.  A path that does not exist is passed over.
        /// It has no symbolIndexPath() until one is set.
        explicit LibraryManager(std::vector<std::filesystem::path> searchPaths);

        LibraryManager(LibraryManager&&) noexcept;
        LibraryManager& operator=(LibraryManager&&) noexcept;
        LibraryManager(const LibraryManager&) = delete;
        LibraryManager& operator=(const LibraryManager&) = delete;
        ~LibraryManager();

        /// The paths searched, as they were given.
        [[nodiscard]] const std::vector<std::filesystem::path>& searchPaths() const noexcept;

        /// The symbol index (SymbolLibrary::generateSymbolIndex) that
        /// SymbolLibrary::filterAll searches for this manager, generateSymbolIndex
        /// writes and install() marks invalid; none for no index.
        [[nodiscard]] const std::optional<std::filesystem::path>& symbolIndexPath() const noexcept;
        /// Set the symbol index this manager uses.
        void setSymbolIndexPath(std::optional<std::filesystem::path> path);

        /// The libraries found, in search-path order and then path order.  Two
        /// may share a name.
        [[nodiscard]] std::span<const InstalledSymbolLibrary> symbolLibraries() const noexcept;
        /// The footprint libraries found, in the same order.
        [[nodiscard]] std::span<const InstalledFootprintLibrary> footprintLibraries() const noexcept;
        /// The 3D model libraries found, in the same order.
        [[nodiscard]] std::span<const InstalledModelLibrary> modelLibraries() const noexcept;

        /// The file `file` (a name, or a relative path) in the first 3D model
        /// library named `library` that holds it as a regular file, if any.
        [[nodiscard]] std::optional<std::filesystem::path> findModel(std::string_view library, const std::filesystem::path& file) const;

        /// Every symbol and footprint of every library, in library order.  The
        /// first call reads every library.
        [[nodiscard]] std::span<const InstalledSymbol> symbols() const;
        /// Every footprint of every library, in library order.
        [[nodiscard]] std::span<const InstalledFootprint> footprints() const;

        /// Each symbol or footprint named `name`: `NAME` in any library, or
        /// `LIBRARY:NAME` in the libraries named LIBRARY.  Names are matched
        /// exactly.  An unqualified search reads every library; a qualified
        /// one only those it names.
        [[nodiscard]] std::span<const InstalledSymbol> findSymbols(std::string_view name) const;
        /// Each footprint named `name`, as findSymbols() finds symbols.
        [[nodiscard]] std::span<const InstalledFootprint> findFootprints(std::string_view name) const;

        /// Searches the search paths again, so that libraries added since (by
        /// another program, say) are found.  Invalidates every span and
        /// pointer this manager has returned.
        void refresh();
        /// @}

        /// @name Installing libraries
        /// @{

        /// Fetches a library, or a collection of them, installs it at
        /// `destination`, which must not exist (or be an empty directory), and
        /// adds it to this manager: `destination` becomes a search path, unless
        /// one already holds it, and the search paths are searched again
        /// (invalidating every span and pointer this manager has returned).
        /// The symbol index at symbolIndexPath(), if any, is marked invalid,
        /// so that the next SymbolLibrary::filterAll that uses it generates
        /// it again.
        ///
        ///  * An `http`, `https` or `ftp` URL whose path ends in an archive or
        ///    compressed-file suffix (`.zip`, `.7z`, `.tar`, `.gz`, `.tgz`,
        ///    `.bz2`, `.xz`, `.lz`, `.zst` and their `.tar.` forms) is
        ///    downloaded and unpacked.  A compressed file that is not an
        ///    archive (`Device.kicad_sym.gz`) is unpacked as the file it names.
        ///  * An `http`, `https` or `ssh` URL, or an SSH `user@host:path`,
        ///    whose path ends in `.git` is cloned, authenticating as
        ///    InstallOptions::credentials says.
        ///
        /// What is fetched must hold at least one library that can be read (a
        /// 3D model library counts when it holds at least one file);
        /// when it unpacks to a single directory that is not itself a library,
        /// that directory's contents are what is installed.  Nothing is left
        /// behind when it fails, and the manager is unchanged.  Fails with
        /// ErrorCode::InvalidArgument for a URL of any other kind or a
        /// destination that is in use, ErrorCode::NetworkError when it cannot
        /// be fetched (authentication refused or abandoned among the reasons),
        /// ErrorCode::InvalidArchive when it cannot be unpacked,
        /// ErrorCode::NotALibrary when it holds no library, and
        /// ErrorCode::IoError when it cannot be put in place.
        [[nodiscard]] Result<libraryManager::Installed> install(std::string_view url, const std::filesystem::path& destination,
                                                                const libraryManager::InstallOptions& options = {});

        /// A directory name for what `url` installs: the last segment of its
        /// path without its `.git`, archive, compression and library suffixes
        /// (`.pretty`, `.3dshapes` and the symbol library suffixes)
        /// (`https://host/KiCad-Libs-1.2.tar.gz` gives `KiCad-Libs-1.2`,
        /// `Device.kicad_sym.gz` gives `Device`); `library` when that leaves
        /// nothing.
        [[nodiscard]] static std::string installationName(std::string_view url);
        /// @}

    private:
        std::unique_ptr<detail::LibraryManagerState> _state;
    };

}  // namespace qicad
