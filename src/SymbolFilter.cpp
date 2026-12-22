/// @file
/// Choosing library symbols: see SymbolLibrary/Filter.hpp, and
/// SymbolLibrary::filter and SymbolLibrary::filterAll.
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/LibraryManager.hpp"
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

        namespace {

            /// The bytes of source `library` has: its file's size, or the sum
            /// of its members' for a directory; 0 for what cannot be had.
            std::uintmax_t sourceBytes(const InstalledSymbolLibrary& library) {
                std::error_code error;
                if (!library.isDirectory()) {
                    const std::uintmax_t size = fs::file_size(library.path(), error);
                    return error ? 0 : size;
                }
                std::uintmax_t total = 0;
                for (fs::directory_iterator it(library.path(), error), end; !error && it != end; it.increment(error)) {
                    std::error_code sizeError;
                    const std::uintmax_t size = it->is_regular_file(sizeError) ? it->file_size(sizeError) : 0;
                    total += sizeError ? 0 : size;
                }
                return total;
            }

            /// The bytes of source librarySymbolFacts reads at once.  A library
            /// read takes some twenty times its source, so this holds the
            /// libraries being read to some 650 MB: indexing KiCad's own
            /// (225 MB of source, the largest 15 MB) then peaks at a footprint
            /// of 0.6 GB rather than 2.4 GB, and takes 2.3 s on 18 cores
            /// rather than 1.7 s.
            constexpr std::uintmax_t readingBudget = std::uintmax_t{32} << 20;

            /// Hands out libraries to be read so that those being read at once
            /// have no more than `budget` bytes of source between them: the
            /// largest left that fits in what is free, waiting for one to when
            /// none does.  One larger than the whole budget is read alone, once
            /// no other is left that fits.
            class ReadingBudget {
            public:
                ReadingBudget(std::span<const InstalledSymbolLibrary> libraries, std::uintmax_t budget) : _budget(budget) {
                    _left.reserve(libraries.size());
                    for (std::size_t i = 0; i < libraries.size(); ++i) {
                        _left.emplace_back(sourceBytes(libraries[i]), i);
                    }
                    std::ranges::sort(_left);
                }

                /// The library to read next (each is given once), held against
                /// the budget until the holder ends.
                class Held {
                public:
                    Held(ReadingBudget& owner, std::uintmax_t bytes, std::size_t index) : _owner(&owner), _bytes(bytes), _index(index) {}
                    Held(const Held&) = delete;
                    Held& operator=(const Held&) = delete;
                    ~Held() { _owner->release(_bytes); }
                    [[nodiscard]] std::size_t index() const noexcept { return _index; }

                private:
                    ReadingBudget* _owner;
                    std::uintmax_t _bytes;
                    std::size_t _index;
                };

                /// Called once for each library.
                [[nodiscard]] Held take() {
                    std::unique_lock lock(_mutex);
                    auto chosen = _left.end();
                    _freed.wait(lock, [&] {
                        // The largest that fits; with none held and none
                        // fitting, the largest left, larger than the budget.
                        const std::uintmax_t free = _budget > _held ? _budget - _held : 0;
                        const auto past = std::ranges::upper_bound(_left, Entry{free, std::numeric_limits<std::size_t>::max()});
                        chosen = past != _left.begin() ? std::prev(past) : _held == 0 ? std::prev(_left.end()) : _left.end();
                        return chosen != _left.end();
                    });
                    const auto [bytes, index] = *chosen;
                    _left.erase(chosen);
                    _held += bytes;
                    return Held(*this, bytes, index);
                }

            private:
                void release(std::uintmax_t bytes) {
                    {
                        const std::scoped_lock lock(_mutex);
                        _held -= bytes;
                    }
                    _freed.notify_all();
                }

                using Entry = std::pair<std::uintmax_t, std::size_t>;

                std::mutex _mutex;
                std::condition_variable _freed;
                /// (source bytes, index) of those not yet given, smallest first.
                std::vector<Entry> _left;
                std::uintmax_t _budget;
                std::uintmax_t _held = 0;
            };

        }  // namespace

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
            ReadingBudget budget(found, readingBudget);
            threadPool().forEach(found.size(), [&](std::size_t) {
                const auto held = budget.take();
                const std::size_t i = held.index();
                // Read as the manager reads it, but apart from it: the manager
                // would keep every library it read, where this lets each go
                // once its facts are had.
                InstalledSymbolLibraryState library;
                library.name = found[i].name();
                library.path = found[i].path();
                library.directory = found[i].isDirectory();
                library.load();
                out[i].reserve(library.symbols.size());
                for (const auto& symbol : library.symbols) {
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
