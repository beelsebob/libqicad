/// @file
/// The footprint libraries an application sees: see FootprintLibraries.hpp.
#include "QiCad/FootprintLibraries.hpp"

#include <string>
#include <system_error>
#include <utility>

#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace footprintLibraries {

        std::string_view to_string(Problem problem) noexcept {
            switch (problem) {
                case Problem::NoLibrary:
                    return "no_library";
                case Problem::LibraryDisabled:
                    return "library_disabled";
                case Problem::LibraryUnavailable:
                    return "library_unavailable";
                case Problem::NoFootprint:
                    return "no_footprint";
                case Problem::Unreadable:
                    return "unreadable";
            }
            return "no_library";
        }

    }  // namespace footprintLibraries

    FootprintLibraries::FootprintLibraries(libraryTable::ResolvedLibraries libraries) : _libraries(std::move(libraries)) {}

    FootprintLibraries::~FootprintLibraries() = default;

    Result<ReadResult<std::shared_ptr<const FootprintLibraries>>> FootprintLibraries::open(const std::optional<std::filesystem::path>& globalTable,
                                                                                           const std::optional<std::filesystem::path>& projectTable,
                                                                                           const libraryTable::ResolveOptions& options) {
        std::optional<std::filesystem::path> global = globalTable;
        std::error_code error;
        if (global && !std::filesystem::exists(*global, error)) {
            global.reset();
        }
        auto resolved = LibraryTable::resolve(libraryTable::Kind::Footprint, global, projectTable, options);
        if (!resolved) {
            return std::unexpected(resolved.error());
        }
        ReadResult<std::shared_ptr<const FootprintLibraries>> out;
        out.value = std::make_shared<const FootprintLibraries>(std::move(resolved->value));
        out.diagnostics = std::move(resolved->diagnostics);
        return out;
    }

    footprintLibraries::Lookup FootprintLibraries::find(std::string_view libraryId) const {
        using footprintLibraries::Missing;
        using footprintLibraries::Problem;
        const std::scoped_lock lock(_mutex);
        if (const auto found = _found.find(libraryId); found != _found.end()) {
            return found->second;
        }
        const auto remember = [&](footprintLibraries::Lookup lookup) {
            _found.emplace(std::string(libraryId), lookup);
            return lookup;
        };
        const auto id = symbolLibraries::splitLibraryId(libraryId);
        const libraryTable::ResolvedLibrary* library = _libraries.find(id.nickname);
        if (library == nullptr) {
            return remember(std::unexpected(Missing{Problem::NoLibrary, "no library has the nickname \"" + id.nickname + "\""}));
        }
        switch (library->availability) {
            case libraryTable::Availability::Available:
                break;
            case libraryTable::Availability::Disabled:
                return remember(std::unexpected(Missing{Problem::LibraryDisabled, "the library \"" + id.nickname + "\" is disabled"}));
            case libraryTable::Availability::UnsupportedType:
                return remember(std::unexpected(Missing{
                    Problem::LibraryUnavailable, "the library \"" + id.nickname + "\" is of a type that cannot be read: " + library->row.type.value_or(""),
                    library->uri.text}));
            case libraryTable::Availability::UnresolvedVariable: {
                std::string names;
                for (const auto& variable : library->uri.unresolved) {
                    names += (names.empty() ? "" : ", ") + variable;
                }
                return remember(std::unexpected(Missing{
                    Problem::LibraryUnavailable, "the location of the library \"" + id.nickname + "\" names a variable with no value: " + names,
                    library->uri.text}));
            }
        }
        const std::filesystem::path directory(library->uri.text);
        std::error_code error;
        if (!std::filesystem::is_directory(directory, error)) {
            return remember(std::unexpected(
                Missing{Problem::LibraryUnavailable, "the library \"" + id.nickname + "\" has no directory at its location", library->uri.text}));
        }
        if (!std::filesystem::exists(directory / (id.item + ".kicad_mod"), error)) {
            return remember(std::unexpected(Missing{Problem::NoFootprint, "the library \"" + id.nickname + "\" has no footprint \"" + id.item + "\""}));
        }
        ReadOptions lenient;
        lenient.validation = Validation::Lenient;
        auto read = FootprintLibrary::readItem(directory, id.item, lenient);
        if (!read) {
            return remember(std::unexpected(Missing{
                Problem::Unreadable, "the footprint \"" + id.item + "\" of the library \"" + id.nickname + "\" cannot be read: " + read.error().message}));
        }
        return remember(std::make_shared<const Footprint>(std::move(read->value)));
    }

}  // namespace qicad
