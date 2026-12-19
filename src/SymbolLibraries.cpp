/// @file
/// The symbol libraries an application sees: see SymbolLibraries.hpp.
#include "QiCad/SymbolLibraries.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/SymbolParity.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"

namespace qicad {

    namespace symbolLibraries {

        std::string_view to_string(Problem problem) noexcept {
            switch (problem) {
                case Problem::NoLibrary:
                    return "no_library";
                case Problem::LibraryDisabled:
                    return "library_disabled";
                case Problem::LibraryUnavailable:
                    return "library_unavailable";
                case Problem::NoSymbol:
                    return "no_symbol";
            }
            return "no_library";
        }

        LibraryId splitLibraryId(std::string_view id) {
            const auto colon = id.find(':');
            if (colon == std::string_view::npos) {
                return {{}, std::string(id)};
            }
            return {std::string(id.substr(0, colon)), std::string(id.substr(colon + 1))};
        }

    }  // namespace symbolLibraries

    namespace {

        using schematic::Property;
        using schematic::SymbolBody;

        constexpr std::array<std::string_view, 5> mandatoryFields{"Reference", "Value", "Footprint", "Datasheet", "Description"};

        bool isMandatory(std::string_view name) {
            return std::ranges::find(mandatoryFields, name) != mandatoryFields.end();
        }

        /// Keywords and footprint filters, which only text overrides.
        bool isListAttribute(std::string_view name) {
            return name == "ki_keywords" || name == "ki_fp_filters";
        }

        /// `symbol`'s field named `name`, if it has one.
        Property* fieldOf(Symbol& symbol, std::string_view name) {
            for (auto& item : symbol.items()) {
                if (auto* property = std::get_if<Property>(&item); property && property->name == name) {
                    return property;
                }
            }
            return nullptr;
        }

        /// Replace `symbol`'s field of the same name with `field`, or add it after its last field.
        void putField(Symbol& symbol, const Property& field) {
            if (Property* existing = fieldOf(symbol, field.name)) {
                *existing = field;
                return;
            }
            auto& items = symbol.items();
            auto last = items.end();
            for (auto it = items.begin(); it != items.end(); ++it) {
                if (std::holds_alternative<Property>(*it)) {
                    last = it;
                }
            }
            items.insert(last == items.end() ? items.end() : last + 1, schematic::SymbolItem(field));
        }

    }  // namespace

    Result<Symbol> flattenedSymbol(std::string_view name, const std::function<const Symbol*(std::string_view)>& find) {
        const Symbol* requested = find(name);
        if (requested == nullptr) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the library has no symbol \"" + std::string(name) + "\""});
        }
        // The requested symbol, then its parent, and so on to the root.
        std::vector<const Symbol*> chain{requested};
        std::set<std::string, std::less<>> seen{std::string(name)};
        while (const auto& parent = chain.back()->extends()) {
            if (!seen.insert(*parent).second) {
                return std::unexpected(
                    Error{ErrorCode::InvalidValue, "the symbol \"" + std::string(name) + "\" is derived from itself, through \"" + *parent + "\""});
            }
            const Symbol* found = find(*parent);
            if (found == nullptr) {
                return std::unexpected(
                    Error{ErrorCode::InvalidValue, "the library has no symbol \"" + *parent + "\", the parent of \"" + chain.back()->libraryId() + "\""});
            }
            chain.push_back(found);
        }
        // Each definition's fields as parsed: every mandatory field there, the
        // legacy description folded in.
        const Symbol& root = *chain.back();
        Symbol out = detail::withEffectiveFields(root);
        for (auto descendant = chain.rbegin() + 1; descendant != chain.rend(); ++descendant) {
            for (const auto& item : detail::withEffectiveFields(**descendant).items()) {
                const auto* field = std::get_if<Property>(&item);
                // The unit lock is the root's.
                if (field == nullptr || field->name == "ki_locked") {
                    continue;
                }
                // Only text overrides a mandatory field (replacing it whole,
                // even when the text came from `ki_description`), keywords or filters.
                if ((isMandatory(field->name) || isListAttribute(field->name)) && field->text.text.empty()) {
                    continue;
                }
                putField(out, *field);
            }
        }
        // Pin maps and footprint associations together: the nearest
        // definition's with either, from the requested symbol up.
        const auto hasEither = [](const Symbol* symbol) {
            return (symbol->pinMaps() && !symbol->pinMaps()->maps.empty()) ||
                   (symbol->associatedFootprints() && !symbol->associatedFootprints()->footprints.empty());
        };
        const auto bundle = std::ranges::find_if(chain, hasEither);
        const Symbol& owner = bundle == chain.end() ? root : **bundle;
        out.setPinMaps(owner.pinMaps());
        out.setAssociatedFootprints(owner.associatedFootprints());
        // Its bodies named after it.
        const std::string own(name);
        for (auto& item : out.items()) {
            if (auto* body = std::get_if<SymbolBody>(&item)) {
                if (const auto unitAndStyle = schematic::bodyUnitAndStyle(root, *body)) {
                    body->name = own + "_" + std::to_string(unitAndStyle->first) + "_" + std::to_string(unitAndStyle->second);
                }
            }
        }
        out.setLibraryId(own);
        out.setExtends(std::nullopt);
        return out;
    }

    /// A library read: a file, or a directory of files.
    struct SymbolLibraries::Loaded {
        std::variant<SymbolLibrary, SymbolLibraryDirectory> library;

        [[nodiscard]] const Symbol* find(std::string_view name) const {
            return std::visit([&](const auto& held) { return held.find(name); }, library);
        }
    };

    SymbolLibraries::SymbolLibraries(libraryTable::ResolvedLibraries libraries) : _libraries(std::move(libraries)) {}

    SymbolLibraries::~SymbolLibraries() = default;

    Result<ReadResult<std::shared_ptr<const SymbolLibraries>>> SymbolLibraries::open(const std::optional<std::filesystem::path>& globalTable,
                                                                                     const std::optional<std::filesystem::path>& projectTable,
                                                                                     const libraryTable::ResolveOptions& options) {
        std::optional<std::filesystem::path> global = globalTable;
        std::error_code error;
        if (global && !std::filesystem::exists(*global, error)) {
            global.reset();
        }
        auto resolved = LibraryTable::resolve(libraryTable::Kind::Symbol, global, projectTable, options);
        if (!resolved) {
            return std::unexpected(resolved.error());
        }
        ReadResult<std::shared_ptr<const SymbolLibraries>> out;
        out.value = std::make_shared<const SymbolLibraries>(std::move(resolved->value));
        out.diagnostics = std::move(resolved->diagnostics);
        return out;
    }

    symbolLibraries::Lookup SymbolLibraries::find(std::string_view libraryId) const {
        using symbolLibraries::Missing;
        using symbolLibraries::Problem;
        const std::scoped_lock lock(_mutex);
        if (const auto found = _found.find(libraryId); found != _found.end()) {
            return found->second;
        }
        const auto remember = [&](symbolLibraries::Lookup lookup) {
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
        auto loaded = _loaded.find(id.nickname);
        if (loaded == _loaded.end()) {
            const std::filesystem::path path(library->uri.text);
            ReadOptions lenient;
            lenient.validation = Validation::Lenient;
            std::error_code error;
            std::shared_ptr<const Loaded> held;
            std::string failure;
            if (std::filesystem::is_directory(path, error)) {
                if (auto read = SymbolLibraryDirectory::read(path, lenient)) {
                    held = std::make_shared<const Loaded>(Loaded{std::move(read->value)});
                } else {
                    failure = read.error().message;
                }
            } else if (auto read = SymbolLibrary::read(path, lenient)) {
                held = std::make_shared<const Loaded>(Loaded{std::move(read->value)});
            } else {
                failure = read.error().message;
            }
            if (!held) {
                return remember(std::unexpected(
                    Missing{Problem::LibraryUnavailable, "the library \"" + id.nickname + "\" could not be read: " + failure, library->uri.text}));
            }
            loaded = _loaded.emplace(id.nickname, std::move(held)).first;
        }
        const Loaded& from = *loaded->second;
        auto flattened = flattenedSymbol(id.item, [&](std::string_view name) { return from.find(name); });
        if (!flattened) {
            return remember(std::unexpected(Missing{Problem::NoSymbol, flattened.error().message}));
        }
        return remember(std::make_shared<const Symbol>(std::move(*flattened)));
    }

}  // namespace qicad
