/// @file
/// The libraries installed on a machine: see LibraryManager.hpp.
#include "QiCad/LibraryManager.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <system_error>
#include <utility>

#include "Detail/LibraryManager.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/SymbolLibraries.hpp"

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace qicad {

    namespace {

        std::optional<std::string> fromProcess(const char* name) {
            const char* value = std::getenv(name);
            if (value == nullptr || *value == '\0') {
                return std::nullopt;
            }
            return std::string(value);
        }

        /// `name` split at its first colon: the library (none without one) and the item.
        std::pair<std::optional<std::string_view>, std::string_view> qualified(std::string_view name) {
            const std::size_t colon = name.find(':');
            if (colon == std::string_view::npos) {
                return {std::nullopt, name};
            }
            return {name.substr(0, colon), name.substr(colon + 1)};
        }

        /// A name made safe as one path segment.
        std::string segment(std::string name) {
            for (char& c : name) {
                if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) {
                    c = '_';
                }
            }
            if (name.empty() || name == "." || name == "..") {
                return "unknown";
            }
            return name;
        }

        bool endsWith(const fs::path& path, std::string_view suffix) {
            return path.filename().string().ends_with(suffix);
        }

        std::string stem(const fs::path& path, std::string_view suffix) {
            const std::string name = path.filename().string();
            return name.substr(0, name.size() - suffix.size());
        }

        template <typename Entry>
        const Entry* findSorted(const std::vector<Entry>& entries, std::string_view name) {
            const auto found = std::ranges::lower_bound(entries, name, std::less<>{}, [](const Entry& e) -> std::string_view { return e.name(); });
            return found != entries.end() && found->name() == name ? &*found : nullptr;
        }

        constexpr std::string_view versions[] = {"6.0", "7.0", "8.0", "9.0", "10.0"};

    }  // namespace

    // --- the symbols and footprints ------------------------------------------------------------

    InstalledSymbol::InstalledSymbol(std::string library, fs::path libraryPath, std::string name, const Symbol* symbol,
                                     const detail::InstalledSymbolLibraryState* state)
        : _library(std::move(library)), _libraryPath(std::move(libraryPath)), _name(std::move(name)), _symbol(symbol), _state(state) {}

    Result<Symbol> InstalledSymbol::effectiveSymbol() const {
        return flattenedSymbol(_name, [&](std::string_view name) { return _state->stored(name); });
    }

    InstalledFootprint::InstalledFootprint(std::string library, fs::path libraryPath, std::string name, const detail::InstalledFootprintLibraryState* state)
        : _library(std::move(library)), _libraryPath(std::move(libraryPath)), _name(std::move(name)), _state(state) {}

    fs::path InstalledFootprint::path() const {
        return _libraryPath / (_name + ".kicad_mod");
    }

    Result<std::shared_ptr<const Footprint>> InstalledFootprint::footprint() const {
        return _state->footprint(_name);
    }

    namespace detail {

        void InstalledSymbolLibraryState::load() const {
            std::call_once(loadedOnce, [&] {
                ReadOptions lenient;
                lenient.validation = Validation::Lenient;
                std::vector<std::pair<std::string, const Symbol*>> found;
                if (directory) {
                    auto read = SymbolLibraryDirectory::read(path, lenient);
                    if (!read) {
                        error = read.error();
                        return;
                    }
                    loaded = std::move(read->value);
                    const auto& library = std::get<SymbolLibraryDirectory>(loaded);
                    for (const auto& member : library.members()) {
                        for (const auto& entry : member.library.symbols) {
                            if (const auto* symbol = std::get_if<Symbol>(&entry)) {
                                found.emplace_back(symbol->libraryId(), symbol);
                            }
                        }
                    }
                } else {
                    auto read = SymbolLibrary::read(path, lenient);
                    if (!read) {
                        error = read.error();
                        return;
                    }
                    loaded = std::move(read->value);
                    for (const auto& entry : std::get<SymbolLibrary>(loaded).symbols()) {
                        if (const auto* symbol = std::get_if<Symbol>(&entry)) {
                            found.emplace_back(symbol->libraryId(), symbol);
                        }
                    }
                }
                // In name order; the first of any two with one name.
                std::ranges::stable_sort(found, {}, &std::pair<std::string, const Symbol*>::first);
                for (auto& [symbolName, symbol] : found) {
                    if (symbols.empty() || symbols.back().name() != symbolName) {
                        symbols.push_back(InstalledSymbol(name, path, std::move(symbolName), symbol, this));
                    }
                }
            });
        }

        const Symbol* InstalledSymbolLibraryState::stored(std::string_view symbolName) const {
            load();
            const InstalledSymbol* found = findSorted(symbols, symbolName);
            return found ? &found->symbol() : nullptr;
        }

        const InstalledSymbol* InstalledSymbolLibraryState::find(std::string_view symbolName) const {
            const auto [library, item] = qualified(symbolName);
            if (library && *library != name) {
                return nullptr;
            }
            load();
            return findSorted(symbols, item);
        }

        void InstalledFootprintLibraryState::list() const {
            std::call_once(listedOnce, [&] {
                auto members = FootprintLibrary::list(path);
                if (!members) {
                    error = members.error();
                    return;
                }
                std::ranges::sort(*members, {}, &footprintLibrary::Member::name);
                for (auto& member : *members) {
                    footprints.push_back(InstalledFootprint(name, path, std::move(member.name), this));
                }
            });
        }

        const InstalledFootprint* InstalledFootprintLibraryState::find(std::string_view footprintName) const {
            const auto [library, item] = qualified(footprintName);
            if (library && *library != name) {
                return nullptr;
            }
            list();
            return findSorted(footprints, item);
        }

        Result<std::shared_ptr<const Footprint>> InstalledFootprintLibraryState::footprint(const std::string& footprintName) const {
            const std::scoped_lock lock(readMutex);
            if (const auto found = read.find(footprintName); found != read.end()) {
                return found->second;
            }
            ReadOptions lenient;
            lenient.validation = Validation::Lenient;
            Result<std::shared_ptr<const Footprint>> out = FootprintLibrary::readItem(path, footprintName, lenient).transform([](ReadResult<Footprint> r) {
                return std::make_shared<const Footprint>(std::move(r.value));
            });
            return read.emplace(footprintName, std::move(out)).first->second;
        }

        FoundLibraries findLibraries(const fs::path& root) {
            FoundLibraries out;
            std::error_code error;
            const auto classify = [&](const fs::path& path, bool isDirectory) {
                if (isDirectory && endsWith(path, ".kicad_symdir")) {
                    out.symbolLibraries.push_back(path);
                    return true;
                }
                if (isDirectory && endsWith(path, ".pretty")) {
                    out.footprintLibraries.push_back(path);
                    return true;
                }
                if (isDirectory && endsWith(path, ".3dshapes")) {
                    out.modelLibraries.push_back(path);
                    return true;
                }
                if (!isDirectory && endsWith(path, ".kicad_sym")) {
                    out.symbolLibraries.push_back(path);
                    return true;
                }
                return false;
            };
            const bool rootIsDirectory = fs::is_directory(root, error);
            if (!rootIsDirectory && !fs::is_regular_file(root, error)) {
                return out;
            }
            if (classify(root, rootIsDirectory) || !rootIsDirectory) {
                return out;
            }
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
            for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
                const fs::path& path = it->path();
                const std::string name = path.filename().string();
                std::error_code entryError;
                const bool isDirectory = it->is_directory(entryError);
                if (name.starts_with(".")) {
                    if (isDirectory) {
                        it.disable_recursion_pending();
                    }
                    continue;
                }
                if (classify(path, isDirectory)) {
                    if (isDirectory) {
                        it.disable_recursion_pending();
                    }
                }
            }
            std::ranges::sort(out.symbolLibraries);
            std::ranges::sort(out.footprintLibraries);
            std::ranges::sort(out.modelLibraries);
            return out;
        }

    }  // namespace detail

    // --- the libraries ---------------------------------------------------------------------------

    InstalledSymbolLibrary::InstalledSymbolLibrary(std::shared_ptr<detail::InstalledSymbolLibraryState> state) : _state(std::move(state)) {}

    const std::string& InstalledSymbolLibrary::name() const noexcept {
        return _state->name;
    }

    const fs::path& InstalledSymbolLibrary::path() const noexcept {
        return _state->path;
    }

    bool InstalledSymbolLibrary::isDirectory() const noexcept {
        return _state->directory;
    }

    std::span<const InstalledSymbol> InstalledSymbolLibrary::symbols() const {
        _state->load();
        return _state->symbols;
    }

    const InstalledSymbol* InstalledSymbolLibrary::find(std::string_view name) const {
        return _state->find(name);
    }

    std::optional<Error> InstalledSymbolLibrary::error() const {
        _state->load();
        return _state->error;
    }

    InstalledFootprintLibrary::InstalledFootprintLibrary(std::shared_ptr<detail::InstalledFootprintLibraryState> state) : _state(std::move(state)) {}

    const std::string& InstalledFootprintLibrary::name() const noexcept {
        return _state->name;
    }

    const fs::path& InstalledFootprintLibrary::path() const noexcept {
        return _state->path;
    }

    std::span<const InstalledFootprint> InstalledFootprintLibrary::footprints() const {
        _state->list();
        return _state->footprints;
    }

    const InstalledFootprint* InstalledFootprintLibrary::find(std::string_view name) const {
        return _state->find(name);
    }

    std::optional<Error> InstalledFootprintLibrary::error() const {
        _state->list();
        return _state->error;
    }

    // --- where libraries are kept --------------------------------------------------------------

    std::vector<fs::path> LibraryManager::kicadDirectories() {
        std::vector<fs::path> roots;
        if (auto stock = libraryPaths::defaultStockLibraryRoot()) {
            roots.push_back(*stock);
        }
#if defined(__APPLE__)
        if (const auto home = fromProcess("HOME")) {
            roots.push_back(fs::path(*home) / "Applications" / "KiCad" / "KiCad.app" / "Contents" / "SharedSupport");
        }
#elif defined(_WIN32)
        if (const auto programs = fromProcess("ProgramFiles")) {
            for (const auto version : versions) {
                roots.push_back(fs::path(*programs) / "KiCad" / version / "share" / "kicad");
            }
        }
#else
        roots.push_back("/usr/local/share/kicad");
        if (const auto appDirectory = fromProcess("APPDIR")) {
            roots.push_back(fs::path(*appDirectory) / "usr" / "share" / "kicad");
            roots.push_back(fs::path(*appDirectory) / "share" / "kicad");
        }
        roots.push_back("/var/lib/flatpak/app/org.kicad.KiCad/current/active/files/share/kicad");
        if (const auto home = fromProcess("HOME")) {
            roots.push_back(fs::path(*home) / ".local" / "share" / "flatpak" / "app" / "org.kicad.KiCad" / "current" / "active" / "files" / "share" / "kicad");
        }
        roots.push_back("/snap/kicad/current/usr/share/kicad");
#endif
        // Each version's plugin-and-content-manager directory.
        if (const auto documents = libraryPaths::userDocumentsDirectory()) {
            for (const auto version : versions) {
                roots.push_back(documents->parent_path() / version / "3rdparty");
            }
        }
        // What KiCad's configuration says.
        const StringMap variables = libraryPaths::pathVariables();
        std::vector<fs::path> out;
        for (const auto& root : roots) {
            out.push_back(root / "symbols");
            out.push_back(root / "footprints");
            out.push_back(root / "3dmodels");
        }
        const std::string prefix(libraryPaths::variablePrefix);
        for (const auto& [name, child] :
             {std::pair<std::string, const char*>{prefix + "SYMBOL_DIR", nullptr},
              {prefix + "FOOTPRINT_DIR", nullptr},
              {prefix + "3DMODEL_DIR", nullptr},
              {prefix + "3RD_PARTY", "symbols"},
              {prefix + "3RD_PARTY", "footprints"},
              {prefix + "3RD_PARTY", "3dmodels"}}) {
            if (const auto found = variables.find(name); found != variables.end() && !found->second.empty()) {
                out.push_back(child ? fs::path(found->second) / child : fs::path(found->second));
            }
        }
        std::vector<fs::path> unique;
        for (auto& path : out) {
            path = path.lexically_normal();
            if (std::ranges::find(unique, path) == unique.end()) {
                unique.push_back(std::move(path));
            }
        }
        return unique;
    }

    std::optional<fs::path> LibraryManager::storageDirectory(libraryManager::Owner owner, libraryManager::Scope scope) {
        const std::string name = owner == libraryManager::Owner::LibQiCad ? std::string("libqicad") : processIdentifier();
        const bool user = scope == libraryManager::Scope::User;
#if defined(__APPLE__)
        if (!user) {
            return fs::path("/Library/Application Support") / name;
        }
        if (const auto home = fromProcess("HOME")) {
            return fs::path(*home) / "Library" / "Application Support" / name;
        }
        return std::nullopt;
#elif defined(_WIN32)
        if (const auto base = fromProcess(user ? "LOCALAPPDATA" : "ProgramData")) {
            return fs::path(*base) / name;
        }
        return std::nullopt;
#else
        if (!user) {
            return fs::path("/usr/local/share") / name;
        }
        if (const auto data = fromProcess("XDG_DATA_HOME")) {
            return fs::path(*data) / name;
        }
        if (const auto home = fromProcess("HOME")) {
            return fs::path(*home) / ".local" / "share" / name;
        }
        return std::nullopt;
#endif
    }

    std::vector<fs::path> LibraryManager::storageDirectories() {
        using libraryManager::Owner;
        using libraryManager::Scope;
        std::vector<fs::path> out;
        for (const Scope scope : {Scope::User, Scope::System}) {
            for (const Owner owner : {Owner::Application, Owner::LibQiCad}) {
                if (auto path = storageDirectory(owner, scope); path && std::ranges::find(out, *path) == out.end()) {
                    out.push_back(std::move(*path));
                }
            }
        }
        return out;
    }

    std::string LibraryManager::processIdentifier() {
#if defined(__APPLE__)
        if (CFBundleRef bundle = CFBundleGetMainBundle()) {
            if (CFStringRef identifier = CFBundleGetIdentifier(bundle)) {
                char buffer[1024] = {};
                if (CFStringGetCString(identifier, buffer, sizeof buffer, kCFStringEncodingUTF8) && buffer[0] != '\0') {
                    return segment(buffer);
                }
            }
        }
        if (const char* name = getprogname(); name != nullptr && *name != '\0') {
            return segment(fs::path(name).stem().string());
        }
#elif defined(_WIN32)
        wchar_t buffer[32768] = {};
        if (const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer))); length > 0 && length < std::size(buffer)) {
            return segment(fs::path(buffer).stem().string());
        }
#else
        std::error_code error;
        if (const fs::path executable = fs::read_symlink("/proc/self/exe", error); !error && !executable.empty()) {
            return segment(executable.filename().string());
        }
#endif
        return "unknown";
    }

    std::vector<fs::path> LibraryManager::defaultSearchPaths() {
        std::vector<fs::path> out;
        std::error_code error;
        for (auto& path : storageDirectories()) {
            if (fs::exists(path, error) && std::ranges::find(out, path) == out.end()) {
                out.push_back(std::move(path));
            }
        }
        for (auto& path : kicadDirectories()) {
            if (fs::exists(path, error) && std::ranges::find(out, path) == out.end()) {
                out.push_back(std::move(path));
            }
        }
        return out;
    }

    // --- the manager -----------------------------------------------------------------------------

    LibraryManager::LibraryManager() : LibraryManager(defaultSearchPaths()) {
        _state->symbolIndexPath = SymbolLibrary::defaultSymbolIndexPath();
    }

    LibraryManager::LibraryManager(std::vector<fs::path> searchPaths) : _state(std::make_unique<detail::LibraryManagerState>()) {
        _state->searchPaths = std::move(searchPaths);
        refresh();
    }

    LibraryManager::LibraryManager(LibraryManager&&) noexcept = default;
    LibraryManager& LibraryManager::operator=(LibraryManager&&) noexcept = default;
    LibraryManager::~LibraryManager() = default;

    const std::vector<fs::path>& LibraryManager::searchPaths() const noexcept {
        return _state->searchPaths;
    }

    const std::optional<fs::path>& LibraryManager::symbolIndexPath() const noexcept {
        return _state->symbolIndexPath;
    }

    void LibraryManager::setSymbolIndexPath(std::optional<fs::path> path) {
        _state->symbolIndexPath = std::move(path);
    }

    void LibraryManager::refresh() {
        auto& state = *_state;
        const std::scoped_lock lock(state.mutex);
        state.symbolLibraries.clear();
        state.footprintLibraries.clear();
        state.modelLibraries.clear();
        state.allSymbols.reset();
        state.allFootprints.reset();
        state.symbolSearches.clear();
        state.footprintSearches.clear();
        std::set<fs::path> seen;
        const auto once = [&](const fs::path& path) {
            std::error_code error;
            fs::path identity = fs::weakly_canonical(path, error);
            return seen.insert(error ? path : identity).second;
        };
        for (const auto& root : state.searchPaths) {
            const detail::FoundLibraries found = detail::findLibraries(root);
            for (const auto& path : found.symbolLibraries) {
                if (once(path)) {
                    auto library = std::make_shared<detail::InstalledSymbolLibraryState>();
                    library->directory = endsWith(path, ".kicad_symdir");
                    library->name = stem(path, library->directory ? ".kicad_symdir" : ".kicad_sym");
                    library->path = path;
                    state.symbolLibraries.push_back(InstalledSymbolLibrary(std::move(library)));
                }
            }
            for (const auto& path : found.footprintLibraries) {
                if (once(path)) {
                    auto library = std::make_shared<detail::InstalledFootprintLibraryState>();
                    library->name = stem(path, ".pretty");
                    library->path = path;
                    state.footprintLibraries.push_back(InstalledFootprintLibrary(std::move(library)));
                }
            }
            for (const auto& path : found.modelLibraries) {
                if (once(path)) {
                    state.modelLibraries.push_back(InstalledModelLibrary(stem(path, ".3dshapes"), path));
                }
            }
        }
    }

    std::span<const InstalledSymbolLibrary> LibraryManager::symbolLibraries() const noexcept {
        return _state->symbolLibraries;
    }

    std::span<const InstalledFootprintLibrary> LibraryManager::footprintLibraries() const noexcept {
        return _state->footprintLibraries;
    }

    std::span<const InstalledModelLibrary> LibraryManager::modelLibraries() const noexcept {
        return _state->modelLibraries;
    }

    std::optional<fs::path> LibraryManager::findModel(std::string_view library, const fs::path& file) const {
        if (file.empty() || file.is_absolute()) {
            return std::nullopt;
        }
        for (const InstalledModelLibrary& candidate : _state->modelLibraries) {
            if (candidate.name() != library) {
                continue;
            }
            std::error_code error;
            const fs::path path = candidate.path() / file;
            if (fs::is_regular_file(path, error)) {
                return path;
            }
        }
        return std::nullopt;
    }

    InstalledModelLibrary::InstalledModelLibrary(std::string name, fs::path path) : _name(std::move(name)), _path(std::move(path)) {}

    const std::string& InstalledModelLibrary::name() const noexcept {
        return _name;
    }

    const fs::path& InstalledModelLibrary::path() const noexcept {
        return _path;
    }

    std::span<const InstalledSymbol> LibraryManager::symbols() const {
        auto& state = *_state;
        const std::scoped_lock lock(state.mutex);
        if (!state.allSymbols) {
            const auto& libraries = state.symbolLibraries;
            detail::threadPool().forEach(libraries.size(), [&](std::size_t i) { libraries[i]._state->load(); });
            std::vector<InstalledSymbol> all;
            for (const auto& library : libraries) {
                all.insert(all.end(), library._state->symbols.begin(), library._state->symbols.end());
            }
            state.allSymbols = std::move(all);
        }
        return *state.allSymbols;
    }

    std::span<const InstalledFootprint> LibraryManager::footprints() const {
        auto& state = *_state;
        const std::scoped_lock lock(state.mutex);
        if (!state.allFootprints) {
            const auto& libraries = state.footprintLibraries;
            detail::threadPool().forEach(libraries.size(), [&](std::size_t i) { libraries[i]._state->list(); });
            std::vector<InstalledFootprint> all;
            for (const auto& library : libraries) {
                all.insert(all.end(), library._state->footprints.begin(), library._state->footprints.end());
            }
            state.allFootprints = std::move(all);
        }
        return *state.allFootprints;
    }

    std::span<const InstalledSymbol> LibraryManager::findSymbols(std::string_view name) const {
        if (!qualified(name).first) {
            (void)symbols();  // Reads every library, in parallel.
        }
        auto& state = *_state;
        const std::scoped_lock lock(state.mutex);
        if (const auto found = state.symbolSearches.find(name); found != state.symbolSearches.end()) {
            return found->second;
        }
        std::vector<InstalledSymbol> out;
        for (const auto& library : state.symbolLibraries) {
            if (const InstalledSymbol* symbol = library.find(name)) {
                out.push_back(*symbol);
            }
        }
        return state.symbolSearches.emplace(std::string(name), std::move(out)).first->second;
    }

    std::span<const InstalledFootprint> LibraryManager::findFootprints(std::string_view name) const {
        if (!qualified(name).first) {
            (void)footprints();
        }
        auto& state = *_state;
        const std::scoped_lock lock(state.mutex);
        if (const auto found = state.footprintSearches.find(name); found != state.footprintSearches.end()) {
            return found->second;
        }
        std::vector<InstalledFootprint> out;
        for (const auto& library : state.footprintLibraries) {
            if (const InstalledFootprint* footprint = library.find(name)) {
                out.push_back(*footprint);
            }
        }
        return state.footprintSearches.emplace(std::string(name), std::move(out)).first->second;
    }

}  // namespace qicad
