/// @file
/// Choosing library symbols: see SymbolLibrary/Filter.hpp, and
/// SymbolLibrary::filter and SymbolLibrary::filterAll.
#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/SymbolIndex.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "QiCad/SymbolLibrary.hpp"

#if defined(__APPLE__)
#include <limits.h>
#include <pwd.h>
#include <sysdir.h>
#include <unistd.h>

#include <cstdlib>
#endif

namespace fs = std::filesystem;

namespace qicad {

    namespace symbolLibrary {

        const modification::Language& filterLanguage() {
            using modification::Attribute;
            using modification::ValueType;
            static const modification::Language language = [] {
                modification::Language out;
                out.subject = "library symbol";
                const Attribute text{ValueType::Text, false, false, false, ValueType::Text};
                const Attribute texts{ValueType::Array, false, false, false, ValueType::Text};
                out.attributes = {
                    {"library", text},
                    {"name", text},
                    {"symbol", text},
                    {"extends", Attribute{ValueType::Text, false, false, true, ValueType::Text}},
                    {"power", Attribute{ValueType::Boolean, false, false, false, ValueType::Text}},
                    {"pinCount", Attribute{ValueType::Number, false, false, false, ValueType::Text}},
                    {"pinNames", texts},
                    {"pinNumbers", texts},
                };
                modification::LanguageFunction pinName;
                pinName.name = "pinName";
                pinName.takes = {ValueType::Text};
                pinName.least = 1;
                pinName.most = 1;
                pinName.gives = ValueType::Text;
                pinName.call = [](const modification::Subject& subject, const std::vector<modification::Value>& values,
                                  bool) -> Result<modification::Value> {
                    const auto* symbol = dynamic_cast<const detail::SymbolFactsSubject*>(&subject);
                    if (symbol == nullptr || values.size() != 1) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, "pinName reads only library symbols"});
                    }
                    const std::string number = modification::textOf(values.front());
                    for (const auto& [pinNumber, name] : symbol->facts().pins) {
                        if (pinNumber == number) {
                            return modification::Value(name);
                        }
                    }
                    return modification::Value(std::string());
                };
                out.functions = {std::move(pinName)};
                return out;
            }();
            return language;
        }

        Result<modification::Predicate> parseFilter(std::string_view text) {
            return modification::parsePredicate(text, filterLanguage());
        }

    }  // namespace symbolLibrary

    namespace detail {

        SymbolFacts symbolFacts(const Symbol& effective, const Symbol& stored, std::string library, std::string name) {
            SymbolFacts facts;
            facts.library = std::move(library);
            facts.name = std::move(name);
            facts.extends = stored.extends();
            facts.power = effective.power().has_value();
            std::set<std::string, std::less<>> numbers;
            std::set<std::string, std::less<>> fieldNames;
            for (const auto& item : effective.items()) {
                if (const auto* field = qicad::getIf<schematic::Property>(&item)) {
                    if (fieldNames.insert(field->name).second) {
                        facts.fields.emplace_back(field->name, field->text.text);
                    }
                } else if (const auto* body = qicad::getIf<schematic::SymbolBody>(&item)) {
                    for (const auto& bodyItem : body->items) {
                        if (const auto* pin = qicad::getIf<schematic::LibraryPin>(&bodyItem)) {
                            std::string number = pin->number ? pin->number->text.text : std::string();
                            std::string pinName = pin->name && pin->name->text.text != "~" ? pin->name->text.text : std::string();
                            numbers.insert(number);
                            facts.pins.emplace_back(std::move(number), std::move(pinName));
                        }
                    }
                }
            }
            facts.pinCount = static_cast<std::int64_t>(numbers.size());
            return facts;
        }

        std::string SymbolFactsSubject::field(std::string_view name, bool) const {
            for (const auto& [fieldName, text] : _facts->fields) {
                if (fieldName == name) {
                    return text;
                }
            }
            return {};
        }

        Result<modification::Value> SymbolFactsSubject::attribute(std::string_view attribute) const {
            using modification::Value;
            const auto texts = [&](bool names) {
                modification::ArrayValue array;
                for (const auto& [number, name] : _facts->pins) {
                    array.elements.emplace_back(names ? name : number);
                }
                return Value(Indirect<modification::ArrayValue>(std::move(array)));
            };
            if (attribute == "library") {
                return Value(_facts->library);
            }
            if (attribute == "name") {
                return Value(_facts->name);
            }
            if (attribute == "symbol") {
                return Value(_facts->library + ":" + _facts->name);
            }
            if (attribute == "extends") {
                return _facts->extends ? Value(*_facts->extends) : Value(modification::NullValue{});
            }
            if (attribute == "power") {
                return Value(_facts->power);
            }
            if (attribute == "pinCount") {
                return Value(modification::Number{static_cast<double>(_facts->pinCount), 0});
            }
            if (attribute == "pinNames" || attribute == "pinNumbers") {
                return texts(attribute == "pinNames");
            }
            return Value(modification::NullValue{});
        }

        Result<bool> passes(const modification::Test& test, const SymbolFacts& facts) {
            auto passed = test(SymbolFactsSubject(facts));
            if (!passed) {
                return std::unexpected(Error{passed.error().code, std::format("{}:{}: {}", facts.library, facts.name, passed.error().message)});
            }
            return *passed;
        }

        std::vector<std::vector<SymbolFacts>> librarySymbolFacts(const LibraryManager& libraries) {
            const auto found = libraries.symbolLibraries();
            std::vector<std::vector<SymbolFacts>> out(found.size());
            threadPool().forEach(found.size(), [&](std::size_t i) {
                for (const auto& symbol : found[i].symbols()) {
                    auto effective = symbol.effectiveSymbol();
                    out[i].push_back(symbolFacts(effective ? *effective : symbol.symbol(), symbol.symbol(), symbol.library(), symbol.name()));
                }
            });
            return out;
        }

    }  // namespace detail

    Result<std::vector<const Symbol*>> SymbolLibrary::filter(const modification::Predicate& predicate, std::string_view libraryName) const {
        auto test = modification::compile(predicate, symbolLibrary::filterLanguage());
        if (!test) {
            return std::unexpected(std::move(test.error()));
        }
        std::map<std::string_view, const Symbol*, std::less<>> byName;
        for (const auto& entry : symbols()) {
            if (const auto* symbol = qicad::getIf<Symbol>(&entry)) {
                byName.emplace(symbol->libraryId(), symbol);
            }
        }
        const auto find = [&](std::string_view name) -> const Symbol* {
            const auto found = byName.find(name);
            return found == byName.end() ? nullptr : found->second;
        };
        std::vector<const Symbol*> out;
        for (const auto& entry : symbols()) {
            const auto* symbol = qicad::getIf<Symbol>(&entry);
            if (symbol == nullptr) {
                continue;
            }
            std::optional<Symbol> flattened;
            if (symbol->extends()) {
                if (auto made = flattenedSymbol(symbol->libraryId(), find)) {
                    flattened = std::move(*made);
                }
            }
            const auto facts = detail::symbolFacts(flattened ? *flattened : *symbol, *symbol, std::string(libraryName), symbol->libraryId());
            auto passed = detail::passes(*test, facts);
            if (!passed) {
                return std::unexpected(std::move(passed.error()));
            }
            if (*passed) {
                out.push_back(symbol);
            }
        }
        return out;
    }

    Result<std::vector<symbolLibrary::FoundSymbol>> SymbolLibrary::filterAll(const modification::Predicate& predicate) {
        return filterAll(predicate, LibraryManager());
    }

    Result<std::vector<symbolLibrary::FoundSymbol>> SymbolLibrary::filterAll(const modification::Predicate& predicate, const LibraryManager& libraries) {
        // A predicate that is not of the language fails before anything is read.
        auto test = modification::compile(predicate, symbolLibrary::filterLanguage());
        if (!test) {
            return std::unexpected(std::move(test.error()));
        }
        if (const auto& index = libraries.symbolIndexPath()) {
            if (auto found = detail::searchSymbolIndex(*index, predicate, libraries)) {
                return std::move(*found);
            }
            // None that applies: made, then searched.
            if (detail::writeSymbolIndex(*index, libraries)) {
                if (auto found = detail::searchSymbolIndex(*index, predicate, libraries)) {
                    return std::move(*found);
                }
            }
        }
        // No index can be had: the libraries are read.
        const auto facts = detail::librarySymbolFacts(libraries);
        const auto found = libraries.symbolLibraries();
        std::vector<symbolLibrary::FoundSymbol> out;
        for (std::size_t i = 0; i < facts.size(); ++i) {
            for (const auto& symbol : facts[i]) {
                auto passed = detail::passes(*test, symbol);
                if (!passed) {
                    return std::unexpected(std::move(passed.error()));
                }
                if (*passed) {
                    out.push_back({symbol.library, found[i].path(), symbol.name});
                }
            }
        }
        return out;
    }

    std::optional<fs::path> SymbolLibrary::defaultSymbolIndexPath() {
        constexpr std::string_view fileName = "symbolIndex.sqlite";
#if defined(__APPLE__)
        // The user's Application Support directory as the system names it, `~`
        // standing for the home directory: in a sandboxed application HOME is
        // its container's, which the sandbox lets it write.
        char buffer[PATH_MAX] = {};
        const sysdir_search_path_enumeration_state state =
            sysdir_start_search_path_enumeration(SYSDIR_DIRECTORY_APPLICATION_SUPPORT, SYSDIR_DOMAIN_MASK_USER);
        if (sysdir_get_next_search_path_enumeration(state, buffer) != 0 && buffer[0] != '\0') {
            std::string directory = buffer;
            if (directory.starts_with('~')) {
                const char* home = std::getenv("HOME");
                if (home == nullptr || *home == '\0') {
                    const passwd* user = getpwuid(getuid());
                    home = user != nullptr ? user->pw_dir : nullptr;
                }
                if (home == nullptr) {
                    return std::nullopt;
                }
                directory = home + directory.substr(1);
            }
            return fs::path(directory) / LibraryManager::processIdentifier() / fileName;
        }
#endif
        if (auto directory = LibraryManager::storageDirectory(libraryManager::Owner::Application, libraryManager::Scope::User)) {
            return *directory / fileName;
        }
        return std::nullopt;
    }

    Result<fs::path> SymbolLibrary::generateSymbolIndex() {
        return generateSymbolIndex(LibraryManager());
    }

    Result<fs::path> SymbolLibrary::generateSymbolIndex(const LibraryManager& libraries) {
        const auto& index = libraries.symbolIndexPath();
        if (!index) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the library manager has no symbol index path"});
        }
        if (auto written = detail::writeSymbolIndex(*index, libraries); !written) {
            return std::unexpected(std::move(written.error()));
        }
        return *index;
    }

}  // namespace qicad
