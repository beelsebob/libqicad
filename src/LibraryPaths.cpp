/// @file
/// Where KiCad's libraries are: see LibraryPaths.hpp and `docs/Library Table
/// File Format.md`.
#include "QiCad/LibraryPaths.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>

#include "Detail/Files.hpp"
#include "QiCad/Json.hpp"

namespace qicad::libraryPaths {

    namespace {

        /// The process environment's value of `name`, when it is set and not empty.
        std::optional<std::string> fromProcess(const std::string& name) {
            const char* value = std::getenv(name.c_str());
            if (value == nullptr || *value == '\0') {
                return std::nullopt;
            }
            return std::string(value);
        }

        /// The stock paths with versioned historical names, and the directory
        /// each defaults to under the stock library root (none for third-party
        /// libraries, which default under the documents directory).
        struct StockPath {
            std::string_view suffix;
            std::string_view directory;
        };

        constexpr std::array<StockPath, 4> stockPaths{{
            {"SYMBOL_DIR", "symbols"},
            {"FOOTPRINT_DIR", "footprints"},
            {"3DMODEL_DIR", "3dmodels"},
            {"3RD_PARTY", ""},
        }};

        /// `kicad_common.json`'s `environment.vars`, as names and string values.
        StringMap configured(const std::filesystem::path& directory, std::vector<Error>* warnings) {
            StringMap out;
            const std::filesystem::path file = directory / "kicad_common.json";
            std::error_code error;
            if (!std::filesystem::exists(file, error)) {
                return out;
            }
            auto text = detail::readFile(file);
            if (!text) {
                if (warnings) {
                    warnings->push_back({text.error().code, "the configured paths could not be read, so none are used: " + text.error().message});
                }
                return out;
            }
            const Json parsed = Json::parse(*text, nullptr, false);
            if (parsed.is_discarded()) {
                if (warnings) {
                    warnings->push_back(
                        {ErrorCode::InvalidSyntax, "the configured paths could not be read, so none are used: " + file.string() + " is not JSON"});
                }
                return out;
            }
            const auto environment = parsed.find("environment");
            if (environment == parsed.end() || !environment->is_object()) {
                return out;
            }
            const auto vars = environment->find("vars");
            if (vars == environment->end() || !vars->is_object()) {
                return out;
            }
            for (const auto& [name, value] : vars->items()) {
                if (value.is_string()) {
                    out[name] = value.get<std::string>();
                }
            }
            return out;
        }

    }  // namespace

    std::optional<std::filesystem::path> userSettingsDirectory() {
        if (const auto home = fromProcess("KICAD_CONFIG_HOME")) {
            return std::filesystem::path(*home) / settingsVersion;
        }
#if defined(_WIN32)
        if (const auto appData = fromProcess("APPDATA")) {
            return std::filesystem::path(*appData) / "kicad" / settingsVersion;
        }
        return std::nullopt;
#elif defined(__APPLE__)
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / "Library" / "Preferences" / "kicad" / settingsVersion;
        }
        return std::nullopt;
#else
        if (const auto config = fromProcess("XDG_CONFIG_HOME")) {
            return std::filesystem::path(*config) / "kicad" / settingsVersion;
        }
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / ".config" / "kicad" / settingsVersion;
        }
        return std::nullopt;
#endif
    }

    std::optional<std::filesystem::path> userDocumentsDirectory() {
        if (const auto home = fromProcess("KICAD_DOCUMENTS_HOME")) {
            return std::filesystem::path(*home) / settingsVersion;
        }
#if defined(_WIN32)
        if (const auto profile = fromProcess("USERPROFILE")) {
            return std::filesystem::path(*profile) / "Documents" / "KiCad" / settingsVersion;
        }
        return std::nullopt;
#elif defined(__APPLE__)
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / "Documents" / "KiCad" / settingsVersion;
        }
        return std::nullopt;
#else
        // The XDG user data directory, not the documents one.
        if (const auto data = fromProcess("XDG_DATA_HOME")) {
            return std::filesystem::path(*data) / "kicad" / settingsVersion;
        }
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / ".local" / "share" / "kicad" / settingsVersion;
        }
        return std::nullopt;
#endif
    }

    std::optional<std::filesystem::path> userCacheDirectory() {
#if defined(_WIN32) || defined(__APPLE__)
        constexpr std::string_view name = "KiCad";
#else
        constexpr std::string_view name = "kicad";
#endif
        if (const auto home = fromProcess("KICAD_CACHE_HOME")) {
            return std::filesystem::path(*home) / name / settingsVersion;
        }
#if defined(_WIN32)
        if (const auto local = fromProcess("LOCALAPPDATA")) {
            return std::filesystem::path(*local) / name / settingsVersion;
        }
        return std::nullopt;
#elif defined(__APPLE__)
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / "Library" / "Caches" / name / settingsVersion;
        }
        return std::nullopt;
#else
        if (const auto cache = fromProcess("XDG_CACHE_HOME")) {
            return std::filesystem::path(*cache) / name / settingsVersion;
        }
        if (const auto home = fromProcess("HOME")) {
            return std::filesystem::path(*home) / ".cache" / name / settingsVersion;
        }
        return std::nullopt;
#endif
    }

    std::optional<std::filesystem::path> defaultStockLibraryRoot() {
#if defined(_WIN32)
        if (const auto stock = fromProcess("KICAD_STOCK_DATA_HOME")) {
            return std::filesystem::path(*stock);
        }
        const std::filesystem::path programs = fromProcess("ProgramFiles").value_or("C:\\Program Files");
        return programs / "KiCad" / settingsVersion / "share" / "kicad";
#elif defined(__APPLE__)
        return std::filesystem::path("/Applications/KiCad/KiCad.app/Contents/SharedSupport");
#else
        return std::filesystem::path("/usr/share/kicad");
#endif
    }

    std::optional<std::string> historicalAlias(std::string_view name) {
        const auto current = [](std::string_view suffix) {
            return std::string(variablePrefix) + std::string(suffix);
        };
        if (name == "KICAD_SYMBOL_DIR") {
            return current("SYMBOL_DIR");
        }
        if (name == "KISYS3DMOD") {
            return current("3DMODEL_DIR");
        }
        constexpr std::string_view stem = "KICAD";
        if (!name.starts_with(stem)) {
            return std::nullopt;
        }
        const std::string_view rest = name.substr(stem.size());
        std::size_t digits = 0;
        while (digits < rest.size() && rest[digits] >= '0' && rest[digits] <= '9') {
            ++digits;
        }
        if (digits == 0 || digits >= rest.size() || rest[digits] != '_') {
            return std::nullopt;
        }
        const std::string_view suffix = rest.substr(digits + 1);
        if (std::ranges::none_of(stockPaths, [&](const StockPath& stock) { return stock.suffix == suffix; }) || current(suffix) == name) {
            return std::nullopt;
        }
        return current(suffix);
    }

    StringMap pathVariables(const VariableOptions& options, std::vector<Error>* warnings) {
        const StringMap saved = options.settingsDirectory ? configured(*options.settingsDirectory, warnings) : StringMap{};
        const auto process = [&](const std::string& name) {
            return options.useProcessEnvironment ? fromProcess(name) : std::nullopt;
        };
        StringMap out;
        // What KiCad is configured with: the process environment wins over it
        // only for the built-in names.
        for (const auto& [name, value] : saved) {
            const bool builtIn = name.starts_with(variablePrefix);
            const auto external = builtIn ? process(name) : std::nullopt;
            out[name] = external.value_or(value);
        }
        // The built-in stock paths: the process environment, else the
        // configured value (above), else the default.
        for (const auto& stock : stockPaths) {
            const std::string name = std::string(variablePrefix) + std::string(stock.suffix);
            if (const auto external = process(name)) {
                out[name] = *external;
            } else if (out.contains(name)) {
                continue;
            } else if (!stock.directory.empty() && options.stockLibraryRoot) {
                out[name] = (*options.stockLibraryRoot / stock.directory).generic_string();
            } else if (stock.directory.empty() && options.documentsDirectory) {
                out[name] = (*options.documentsDirectory / "3rdparty").generic_string();
            }
        }
        for (const auto& [name, value] : options.overrides) {
            out[name] = value;
        }
        return out;
    }

}  // namespace qicad::libraryPaths
