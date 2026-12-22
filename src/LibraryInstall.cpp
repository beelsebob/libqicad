/// @file
/// LibraryManager::install(): fetching a library over the network, unpacking or
/// cloning it, checking it and putting it in place.  See LibraryManager.hpp.
#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#include <git2.h>

#if !defined(_WIN32)
#include <locale.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <mutex>
#include <random>
#include <system_error>
#include <type_traits>
#include <variant>

#include "Detail/ImageResolution.hpp"
#include "Detail/LibraryManager.hpp"
#include "Detail/SymbolIndex.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/LibraryManager.hpp"

namespace fs = std::filesystem;

namespace qicad {

    namespace {

        Error error(ErrorCode code, std::string message) {
            return Error{code, std::move(message)};
        }

        std::string lower(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        /// A URL's scheme (lower case), and its path without query or fragment;
        /// none when it has no `SCHEME://`.
        struct Url {
            std::string scheme;
            std::string path;
        };

        std::optional<Url> parsed(std::string_view url) {
            const std::size_t separator = url.find("://");
            if (separator == std::string_view::npos || separator == 0) {
                return std::nullopt;
            }
            Url out;
            out.scheme = lower(url.substr(0, separator));
            if (!std::ranges::all_of(out.scheme, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.'; })) {
                return std::nullopt;
            }
            std::string_view rest = url.substr(separator + 3);
            rest = rest.substr(0, rest.find_first_of("?#"));
            const std::size_t slash = rest.find('/');
            out.path = slash == std::string_view::npos ? std::string() : std::string(rest.substr(slash));
            return out;
        }

        /// `user@host:path` (scp-like SSH): its path, when it is one.
        std::optional<std::string> scpPath(std::string_view url) {
            if (url.find("://") != std::string_view::npos) {
                return std::nullopt;
            }
            const std::size_t colon = url.find(':');
            const std::size_t at = url.find('@');
            if (colon == std::string_view::npos || at == std::string_view::npos || at == 0 || at + 1 >= colon ||
                url.substr(0, colon).find('/') != std::string_view::npos) {
                return std::nullopt;
            }
            return std::string(url.substr(colon + 1));
        }

        constexpr std::array archiveSuffixes{".zip",  ".7z", ".tar", ".tgz", ".tbz", ".tbz2", ".txz", ".tlz",
                                             ".tzst", ".gz", ".bz2", ".xz",  ".lz",  ".lzma", ".zst"};
        constexpr std::array compressionSuffixes{".gz", ".bz2", ".xz", ".lz", ".lzma", ".zst"};

        bool hasArchiveSuffix(std::string_view path) {
            const std::string name = lower(path);
            return std::ranges::any_of(archiveSuffixes, [&](std::string_view suffix) { return name.ends_with(suffix) && name.size() > suffix.size(); });
        }

        bool hasGitSuffix(std::string_view path) {
            std::string name = lower(path);
            while (name.ends_with("/")) {
                name.pop_back();
            }
            return name.ends_with(".git") && name.size() > 4 && name[name.size() - 5] != '/';
        }

        /// Removes a directory, whatever is in it, when it goes.
        struct Staging {
            fs::path path;

            ~Staging() {
                std::error_code ignored;
                fs::remove_all(path, ignored);
            }
        };

        fs::path stagingNear(const fs::path& destination) {
            std::random_device random;
            const auto tag = std::to_string(random()) + std::to_string(random());
            return destination.parent_path() / ("." + destination.filename().string() + ".installing-" + tag);
        }

        /// Whether one of `found`'s libraries can be read (a footprint library's
        /// footprints, at least one).
        bool readable(const detail::FoundLibraries& found) {
            ReadOptions lenient;
            lenient.validation = Validation::Lenient;
            for (const auto& path : found.symbolLibraries) {
                const bool read =
                    fs::is_directory(path) ? SymbolLibraryDirectory::read(path, lenient).has_value() : SymbolLibrary::read(path, lenient).has_value();
                if (read) {
                    return true;
                }
            }
            for (const auto& path : found.footprintLibraries) {
                const auto members = FootprintLibrary::list(path);
                if (members && std::ranges::any_of(*members, [&](const footprintLibrary::Member& m) {
                        return FootprintLibrary::readItem(path, m.name, lenient).has_value();
                    })) {
                    return true;
                }
            }
            // A 3D model library holding a file.
            for (const auto& path : found.modelLibraries) {
                std::error_code ec;
                for (const auto& entry : fs::recursive_directory_iterator(path, fs::directory_options::skip_permission_denied, ec)) {
                    std::error_code entryError;
                    if (entry.is_regular_file(entryError)) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// Whether a clock has run out, for `options.timeoutSeconds`.
        struct Deadline {
            std::optional<std::chrono::steady_clock::time_point> at;

            explicit Deadline(std::int64_t seconds) {
                if (seconds > 0) {
                    at = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
                }
            }

            [[nodiscard]] bool passed() const { return at && std::chrono::steady_clock::now() > *at; }
        };

        /// A UTF-8 character type for this thread while it lives (libarchive
        /// converts names through the current locale); the process's locale is
        /// untouched.
        struct Utf8Locale {
#if defined(_WIN32)
            Utf8Locale() = default;
#else
            locale_t made = nullptr;
            locale_t was = nullptr;

            Utf8Locale() {
                for (const char* name : {"C.UTF-8", "en_US.UTF-8", "UTF-8"}) {
                    made = newlocale(LC_CTYPE_MASK, name, nullptr);
                    if (made != nullptr) {
                        was = uselocale(made);
                        return;
                    }
                }
            }

            Utf8Locale(const Utf8Locale&) = delete;
            Utf8Locale& operator=(const Utf8Locale&) = delete;

            ~Utf8Locale() {
                if (made != nullptr) {
                    uselocale(was);
                    freelocale(made);
                }
            }
#endif
        };

    }  // namespace

    namespace detail {

        Result<InstallSource> installSource(std::string_view url) {
            if (const auto path = scpPath(url)) {
                if (hasGitSuffix(*path)) {
                    return InstallSource::Repository;
                }
                return std::unexpected(error(ErrorCode::InvalidArgument, "\"" + std::string(url) + "\" is an SSH location but not of a .git repository"));
            }
            const auto parts = parsed(url);
            if (!parts) {
                return std::unexpected(error(ErrorCode::InvalidArgument, "\"" + std::string(url) + "\" is not a URL"));
            }
            const bool web = parts->scheme == "http" || parts->scheme == "https";
            if ((web || parts->scheme == "ssh") && hasGitSuffix(parts->path)) {
                return InstallSource::Repository;
            }
            if ((web || parts->scheme == "ftp") && hasArchiveSuffix(parts->path)) {
                return InstallSource::Archive;
            }
            return std::unexpected(
                error(ErrorCode::InvalidArgument,
                      "\"" + std::string(url) + "\" is neither an http, https or ftp URL of an archive nor an http, https or ssh URL of a .git repository"));
        }

        std::string unpackedName(std::string_view url) {
            std::string path = scpPath(url).value_or(parsed(url) ? parsed(url)->path : std::string(url));
            std::string name = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
            const std::string lowered = lower(name);
            for (const std::string_view suffix : compressionSuffixes) {
                if (lowered.ends_with(suffix) && lowered.size() > suffix.size()) {
                    name.resize(name.size() - suffix.size());
                    break;
                }
            }
            if (name.empty() || name == "." || name == "..") {
                return "library";
            }
            return name;
        }

        Result<void> unpack(const fs::path& archivePath, const fs::path& into, const std::string& rawName) {
            // Entry names are UTF-8 whatever the process's locale ("C", often,
            // in which libarchive cannot convert a name that is not ASCII).
            [[maybe_unused]] const Utf8Locale utf8;

            struct Reader {
                ::archive* a = archive_read_new();

                ~Reader() { archive_read_free(a); }
            } reader;

            archive_read_support_filter_all(reader.a);
            archive_read_support_format_all(reader.a);
            archive_read_support_format_raw(reader.a);
            if (archive_read_open_filename(reader.a, archivePath.string().c_str(), 64 * 1024) != ARCHIVE_OK) {
                return std::unexpected(error(ErrorCode::InvalidArchive,
                                             "cannot open the archive: " + std::string(archive_error_string(reader.a) ? archive_error_string(reader.a) : "")));
            }
            const auto failed = [&](const std::string& what) {
                const char* why = archive_error_string(reader.a);
                return std::unexpected(error(ErrorCode::InvalidArchive, what + (why ? std::string(": ") + why : std::string())));
            };
            std::size_t entries = 0;
            for (;;) {
                archive_entry* entry = nullptr;
                const int status = archive_read_next_header(reader.a, &entry);
                if (status == ARCHIVE_EOF) {
                    break;
                }
                if (status < ARCHIVE_WARN) {
                    return failed("cannot read the archive");
                }
                ++entries;
                const bool raw = archive_format(reader.a) == ARCHIVE_FORMAT_RAW;
                const char* stored = raw ? rawName.c_str() : archive_entry_pathname_utf8(entry);
                if (stored == nullptr) {
                    stored = archive_entry_pathname(entry);
                }
                if (stored == nullptr) {
                    return failed("an entry of the archive has no name");
                }
                const fs::path relative = fs::path(std::u8string(reinterpret_cast<const char8_t*>(stored))).lexically_normal();
                if (relative.empty() || relative.is_absolute() || relative.has_root_name() || relative.has_root_directory() ||
                    std::ranges::any_of(relative, [](const fs::path& part) { return part == ".."; })) {
                    return std::unexpected(error(ErrorCode::InvalidArchive, "the archive's entry \"" + std::string(stored) + "\" lies outside it"));
                }
                if (relative == ".") {
                    continue;
                }
                const fs::path target = into / relative;
                std::error_code made;
                const auto type = raw ? AE_IFREG : archive_entry_filetype(entry);
                if (type == AE_IFDIR) {
                    fs::create_directories(target, made);
                    if (made) {
                        return std::unexpected(error(ErrorCode::IoError, "cannot make \"" + target.string() + "\": " + made.message()));
                    }
                    continue;
                }
                if (type != AE_IFREG) {
                    continue;  // Links, devices and the like are left out.
                }
                fs::create_directories(target.parent_path(), made);
                std::FILE* file = std::fopen(target.string().c_str(), "wb");
                if (file == nullptr) {
                    return std::unexpected(error(ErrorCode::IoError, "cannot write \"" + target.string() + "\""));
                }
                std::array<char, 64 * 1024> buffer{};
                bool written = true;
                la_ssize_t count = 0;
                while ((count = archive_read_data(reader.a, buffer.data(), buffer.size())) > 0) {
                    written = written && std::fwrite(buffer.data(), 1, static_cast<std::size_t>(count), file) == static_cast<std::size_t>(count);
                }
                written = std::fclose(file) == 0 && written;
                if (count < 0) {
                    return failed("cannot unpack \"" + std::string(stored) + "\"");
                }
                if (!written) {
                    return std::unexpected(error(ErrorCode::IoError, "cannot write \"" + target.string() + "\""));
                }
            }
            if (entries == 0) {
                return std::unexpected(error(ErrorCode::InvalidArchive, "the archive is empty"));
            }
            return {};
        }

        Result<void> download(std::string_view url, const fs::path& to, const libraryManager::InstallOptions& options) {
            static std::once_flag initialised;
            std::call_once(initialised, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });

            struct Handle {
                CURL* curl = curl_easy_init();

                ~Handle() { curl_easy_cleanup(curl); }
            } handle;

            if (handle.curl == nullptr) {
                return std::unexpected(error(ErrorCode::NetworkError, "cannot start a download"));
            }
            std::FILE* file = std::fopen(to.string().c_str(), "wb");
            if (file == nullptr) {
                return std::unexpected(error(ErrorCode::IoError, "cannot write \"" + to.string() + "\""));
            }

            struct Progress {
                const libraryManager::InstallOptions* options;
                bool abandoned = false;
            } progress{&options};

            const std::string address(url);
            char why[CURL_ERROR_SIZE] = {};
            CURL* c = handle.curl;
            curl_easy_setopt(c, CURLOPT_URL, address.c_str());
            curl_easy_setopt(c, CURLOPT_ERRORBUFFER, why);
#if LIBCURL_VERSION_NUM >= 0x075500
            curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https,ftp");
            curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https,ftp");
#else
            curl_easy_setopt(c, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS | CURLPROTO_FTP));
            curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS | CURLPROTO_FTP));
#endif
            curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
            curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
            curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(c, CURLOPT_USERAGENT, "libqicad");
            if (options.timeoutSeconds > 0) {
                curl_easy_setopt(c, CURLOPT_TIMEOUT, static_cast<long>(options.timeoutSeconds));
            }
            if (options.maximumDownloadBytes > 0) {
                curl_easy_setopt(c, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(options.maximumDownloadBytes));
            }
            curl_easy_setopt(c, CURLOPT_WRITEDATA, file);
            curl_easy_setopt(
                c, CURLOPT_WRITEFUNCTION, +[](char* data, std::size_t size, std::size_t count, void* out) {
                    return std::fwrite(data, size, count, static_cast<std::FILE*>(out)) * size;
                });
            curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(c, CURLOPT_XFERINFODATA, &progress);
            curl_easy_setopt(
                c, CURLOPT_XFERINFOFUNCTION, +[](void* data, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t) -> int {
                    auto& p = *static_cast<Progress*>(data);
                    const auto& limit = p.options->maximumDownloadBytes;
                    if (limit > 0 && static_cast<std::uint64_t>(done) > limit) {
                        p.abandoned = true;
                        return 1;
                    }
                    if (p.options->progress && !p.options->progress(static_cast<std::uint64_t>(done), static_cast<std::uint64_t>(total))) {
                        p.abandoned = true;
                        return 1;
                    }
                    return 0;
                });
            const CURLcode result = curl_easy_perform(c);
            const bool closed = std::fclose(file) == 0;
            if (result != CURLE_OK) {
                std::string message = why[0] != '\0' ? std::string(why) : std::string(curl_easy_strerror(result));
                if (progress.abandoned) {
                    message = "the download was abandoned";
                }
                return std::unexpected(error(ErrorCode::NetworkError, "cannot download \"" + address + "\": " + message));
            }
            if (!closed) {
                return std::unexpected(error(ErrorCode::IoError, "cannot write \"" + to.string() + "\""));
            }
            return {};
        }

        Result<void> clone(std::string_view url, const fs::path& into, const libraryManager::InstallOptions& options) {
            static std::once_flag initialised;
            std::call_once(initialised, [] { git_libgit2_init(); });

            struct Payload {
                const libraryManager::InstallOptions* options;
                Deadline deadline;
                std::string url;
                /// How many times credentials were asked for, and the callback asked.
                int asked = 0;
                int callbackAsked = 0;
                bool triedAgent = false;
                /// The user name given for an SSH URL that named none.
                std::optional<std::string> username;
                bool abandoned = false;
                std::optional<std::string> refused;
                libraryManager::CloneProgress progress;
            } payload{&options, Deadline(options.timeoutSeconds), std::string(url), 0, 0, false, std::nullopt, false, std::nullopt, {}};

            git_clone_options cloneOptions{};
            git_clone_options_init(&cloneOptions, GIT_CLONE_OPTIONS_VERSION);
            auto& callbacks = cloneOptions.fetch_opts.callbacks;
            callbacks.payload = &payload;
            callbacks.credentials = [](git_credential** out, const char*, const char* fromUrl, unsigned int allowed, void* data) -> int {
                auto& p = *static_cast<Payload*>(data);
                if (++p.asked > 20) {
                    p.refused = "the server refused every credential given";
                    return GIT_EUSER;
                }
                std::optional<std::string> user = fromUrl && *fromUrl ? std::optional<std::string>(fromUrl) : p.username;
                const bool sshKey = (allowed & GIT_CREDENTIAL_SSH_KEY) != 0;
                const bool password = (allowed & GIT_CREDENTIAL_USERPASS_PLAINTEXT) != 0;
                const bool usernameOnly = (allowed & GIT_CREDENTIAL_USERNAME) != 0 && !sshKey && !password;
                // The agent's keys first.
                if (sshKey && p.options->useSshAgent && !p.triedAgent) {
                    p.triedAgent = true;
                    return git_credential_ssh_key_from_agent(out, user.value_or("git").c_str());
                }
                if (!p.options->credentials) {
                    if (usernameOnly) {
                        p.username = user.value_or("git");
                        return git_credential_username_new(out, p.username->c_str());
                    }
                    p.refused = sshKey && p.triedAgent ? "the server refused the SSH agent's keys" : "the server asked for credentials, and none were given";
                    return GIT_EUSER;
                }
                libraryManager::CredentialRequest request;
                request.url = p.url;
                request.username = user;
                request.password = password;
                request.sshKey = sshKey;
                request.usernameOnly = usernameOnly;
                request.attempt = ++p.callbackAsked;
                const std::optional<libraryManager::Credential> given = p.options->credentials(request);
                if (!given) {
                    p.refused = "authentication was abandoned";
                    return GIT_EUSER;
                }
                return std::visit(
                    [&](const auto& credential) -> int {
                        using T = std::decay_t<decltype(credential)>;
                        if constexpr (std::is_same_v<T, libraryManager::Username>) {
                            p.username = credential.username;
                            return git_credential_username_new(out, credential.username.c_str());
                        } else if constexpr (std::is_same_v<T, libraryManager::UsernamePassword>) {
                            return git_credential_userpass_plaintext_new(out, credential.username.c_str(), credential.password.c_str());
                        } else if constexpr (std::is_same_v<T, libraryManager::SshKey>) {
                            const std::string publicKey = credential.publicKey ? credential.publicKey->string() : std::string();
                            return git_credential_ssh_key_new(out, credential.username.c_str(), credential.publicKey ? publicKey.c_str() : nullptr,
                                                              credential.privateKey.string().c_str(), credential.passphrase.c_str());
                        } else {
                            return git_credential_ssh_key_from_agent(out, credential.username.c_str());
                        }
                    },
                    *given);
            };
            callbacks.certificate_check = [](git_cert* certificate, int valid, const char* host, void* data) -> int {
                auto& p = *static_cast<Payload*>(data);
                if (valid) {
                    return 0;
                }
                if (!p.options->unverifiedHost) {
                    return GIT_PASSTHROUGH;  // Refused.
                }
                libraryManager::UnverifiedHost unverified;
                unverified.host = host ? host : "";
                unverified.ssh = certificate->cert_type == GIT_CERT_HOSTKEY_LIBSSH2;
                if (unverified.ssh) {
                    const auto* key = reinterpret_cast<const git_cert_hostkey*>(certificate);
                    if (key->type & GIT_CERT_SSH_SHA256) {
                        std::string encoded = encodeBase64(std::span<const unsigned char>(key->hash_sha256, sizeof key->hash_sha256));
                        while (encoded.ends_with('=')) {
                            encoded.pop_back();
                        }
                        unverified.fingerprint = "SHA256:" + encoded;
                    }
                }
                if (p.options->unverifiedHost(unverified)) {
                    return 0;
                }
                p.refused = "the identity of " + unverified.host + " was not accepted";
                return GIT_ECERTIFICATE;
            };
            callbacks.transfer_progress = [](const git_indexer_progress* stats, void* data) -> int {
                auto& p = *static_cast<Payload*>(data);
                p.progress.receivedObjects = stats->received_objects;
                p.progress.indexedObjects = stats->indexed_objects;
                p.progress.totalObjects = stats->total_objects;
                p.progress.receivedBytes = stats->received_bytes;
                p.progress.resolvedDeltas = stats->indexed_deltas;
                p.progress.totalDeltas = stats->total_deltas;
                const bool carryOn = !p.deadline.passed() && (!p.options->progress || p.options->progress(stats->received_objects, stats->total_objects)) &&
                                     (!p.options->cloneProgress || p.options->cloneProgress(p.progress));
                if (!carryOn) {
                    p.abandoned = true;
                    return -1;
                }
                return 0;
            };
            callbacks.sideband_progress = [](const char* text, int length, void* data) -> int {
                auto& p = *static_cast<Payload*>(data);
                if (p.options->remoteText && text != nullptr && length > 0) {
                    p.options->remoteText(std::string_view(text, static_cast<std::size_t>(length)));
                }
                if (p.deadline.passed()) {
                    p.abandoned = true;
                    return -1;
                }
                return 0;
            };
            cloneOptions.checkout_opts.progress_payload = &payload;
            cloneOptions.checkout_opts.progress_cb = [](const char*, std::size_t completed, std::size_t total, void* data) {
                auto& p = *static_cast<Payload*>(data);
                p.progress.checkedOutFiles = completed;
                p.progress.totalFiles = total;
                if (p.options->cloneProgress) {
                    (void)p.options->cloneProgress(p.progress);
                }
            };
            git_repository* repository = nullptr;
            const int result = git_clone(&repository, payload.url.c_str(), into.string().c_str(), &cloneOptions);
            if (repository != nullptr) {
                git_repository_free(repository);
            }
            if (result != 0) {
                const git_error* last = git_error_last();
                std::string message = payload.abandoned       ? std::string("the clone was abandoned")
                                      : payload.refused       ? *payload.refused
                                      : last && last->message ? std::string(last->message)
                                                              : std::string("failed");
                return std::unexpected(error(ErrorCode::NetworkError, "cannot clone \"" + payload.url + "\": " + message));
            }
            return {};
        }

        Result<libraryManager::Installed> installStaged(const fs::path& destination, bool collapse,
                                                        const std::function<Result<fs::path>(const fs::path& staging)>& fetch) {
            std::error_code ec;
            if (fs::exists(destination, ec)) {
                if (!fs::is_directory(destination, ec) || !fs::is_empty(destination, ec)) {
                    return std::unexpected(error(ErrorCode::InvalidArgument, "\"" + destination.string() + "\" is already in use"));
                }
            }
            if (destination.filename().empty()) {
                return std::unexpected(error(ErrorCode::InvalidArgument, "\"" + destination.string() + "\" names no directory"));
            }
            const fs::path parent = destination.parent_path().empty() ? fs::path(".") : destination.parent_path();
            fs::create_directories(parent, ec);
            if (ec) {
                return std::unexpected(error(ErrorCode::IoError, "cannot make \"" + parent.string() + "\": " + ec.message()));
            }
            const Staging staging{stagingNear(parent / destination.filename())};
            fs::create_directories(staging.path, ec);
            if (ec) {
                return std::unexpected(error(ErrorCode::IoError, "cannot make \"" + staging.path.string() + "\": " + ec.message()));
            }
            auto fetched = fetch(staging.path);
            if (!fetched) {
                return std::unexpected(fetched.error());
            }
            fs::path root = *fetched;
            if (collapse) {
                // A single directory (macOS's resource forks aside) that is not a library itself.
                std::vector<fs::path> children;
                for (const auto& child : fs::directory_iterator(root, ec)) {
                    const std::string name = child.path().filename().string();
                    if (name != "__MACOSX" && !name.starts_with(".")) {
                        children.push_back(child.path());
                    }
                }
                if (children.size() == 1 && fs::is_directory(children[0], ec) && !children[0].string().ends_with(".pretty") &&
                    !children[0].string().ends_with(".kicad_symdir") && !children[0].string().ends_with(".3dshapes")) {
                    root = children[0];
                }
            }
            const FoundLibraries found = findLibraries(root);
            if (found.symbolLibraries.empty() && found.footprintLibraries.empty() && found.modelLibraries.empty()) {
                return std::unexpected(error(ErrorCode::NotALibrary,
                                             "it holds no symbol library (.kicad_sym, .kicad_symdir), footprint library (.pretty) or 3D model library (.3dshapes)"));
            }
            if (!readable(found)) {
                return std::unexpected(error(ErrorCode::NotALibrary, "none of the libraries it holds can be read"));
            }
            if (fs::exists(destination, ec)) {
                fs::remove(destination, ec);  // Empty, as checked.
            }
            fs::rename(root, destination, ec);
            if (ec) {
                return std::unexpected(error(ErrorCode::IoError, "cannot move the library to \"" + destination.string() + "\": " + ec.message()));
            }
            const FoundLibraries placed = findLibraries(destination);
            return libraryManager::Installed{destination, placed.symbolLibraries, placed.footprintLibraries, placed.modelLibraries};
        }

    }  // namespace detail

    Result<libraryManager::Installed> LibraryManager::install(std::string_view url, const fs::path& destination,
                                                              const libraryManager::InstallOptions& options) {
        const auto source = detail::installSource(url);
        if (!source) {
            return std::unexpected(source.error());
        }
        auto installed = *source == detail::InstallSource::Repository
                             ? detail::installStaged(destination, false,
                                                     [&](const fs::path& staging) -> Result<fs::path> {
                                                         const fs::path into = staging / "repository";
                                                         if (auto cloned = detail::clone(url, into, options); !cloned) {
                                                             return std::unexpected(cloned.error());
                                                         }
                                                         return into;
                                                     })
                             : detail::installStaged(destination, true, [&](const fs::path& staging) -> Result<fs::path> {
                                   const fs::path file = staging / "download";
                                   if (auto downloaded = detail::download(url, file, options); !downloaded) {
                                       return std::unexpected(downloaded.error());
                                   }
                                   const fs::path into = staging / "contents";
                                   std::error_code ec;
                                   fs::create_directories(into, ec);
                                   if (auto unpacked = detail::unpack(file, into, detail::unpackedName(url)); !unpacked) {
                                       return std::unexpected(unpacked.error());
                                   }
                                   return into;
                               });
        if (!installed) {
            return installed;
        }
        // Searched from now on, if no search path holds it already.
        std::error_code ec;
        const fs::path placed = fs::weakly_canonical(installed->path, ec);
        const bool held = std::ranges::any_of(_state->searchPaths, [&](const fs::path& searched) {
            std::error_code ignored;
            const fs::path root = fs::weakly_canonical(searched, ignored);
            return std::ranges::mismatch(root, placed).in1 == root.end();
        });
        if (!held) {
            _state->searchPaths.push_back(installed->path);
        }
        refresh();
        if (_state->symbolIndexPath) {
            detail::invalidateSymbolIndex(*_state->symbolIndexPath);
        }
        return installed;
    }

    std::string LibraryManager::installationName(std::string_view url) {
        std::string path = scpPath(url).value_or(parsed(url) ? parsed(url)->path : std::string(url));
        while (path.ends_with('/')) {
            path.pop_back();
        }
        std::string name = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
        for (bool stripped = true; stripped;) {
            stripped = false;
            const std::string lowered = lower(name);
            for (const std::string_view suffix : {".git", ".kicad_sym", ".kicad_symdir", ".pretty", ".3dshapes"}) {
                if (lowered.ends_with(suffix) && lowered.size() > suffix.size()) {
                    name.resize(name.size() - suffix.size());
                    stripped = true;
                    break;
                }
            }
            if (!stripped) {
                for (const std::string_view suffix : archiveSuffixes) {
                    if (lowered.ends_with(suffix) && lowered.size() > suffix.size()) {
                        name.resize(name.size() - suffix.size());
                        stripped = true;
                        break;
                    }
                }
            }
        }
        if (name.empty() || name == "." || name == ".." || name.starts_with(".")) {
            return "library";
        }
        return name;
    }

}  // namespace qicad
