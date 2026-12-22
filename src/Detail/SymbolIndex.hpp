/// @file
/// Internal: what predicates over library symbols read, and the SQLite symbol
/// index (SymbolLibrary::generateSymbolIndex, SymbolLibrary::filterAll).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary/Filter.hpp"

namespace qicad {
    class LibraryManager;
}

namespace qicad::detail {

    /// What the language of library symbols reads of one (SymbolLibrary/Filter.hpp):
    /// the same for a library read now and one in the index.
    struct SymbolFacts {
        std::string library;
        std::string name;
        std::optional<std::string> extends;
        bool power = false;
        /// Distinct pin numbers.
        std::int64_t pinCount = 0;
        /// (number, name) of every pin, in file order.
        std::vector<std::pair<std::string, std::string>> pins;
        /// (name, text) of the first field of each name, in file order.
        std::vector<std::pair<std::string, std::string>> fields;
    };

    /// The facts of `effective`, a symbol's effective definition (or as
    /// stored, when it has none), with `stored`'s `extends`.
    [[nodiscard]] SymbolFacts symbolFacts(const Symbol& effective, const Symbol& stored, std::string library, std::string name);

    /// A symbol as the language of library symbols reads it.
    class SymbolFactsSubject final : public modification::Subject {
    public:
        explicit SymbolFactsSubject(const SymbolFacts& facts) : _facts(&facts) {}

        [[nodiscard]] std::string field(std::string_view name, bool literal = false) const override;
        [[nodiscard]] Result<modification::Value> attribute(std::string_view attribute) const override;
        [[nodiscard]] const SymbolFacts& facts() const noexcept { return *_facts; }

    private:
        const SymbolFacts* _facts;
    };

    /// Whether `facts` pass `test`; an error names the symbol.
    [[nodiscard]] Result<bool> passes(const modification::Test& test, const SymbolFacts& facts);

    /// The facts of every symbol `libraries` finds, library by library, in
    /// manager order: each library's symbols in name order, none for one that
    /// cannot be read.  Every library is read, as the manager reads it but
    /// apart from it: `libraries` is left as it was, each library is let go of
    /// once its facts are had, and no more are read at once than a budget of
    /// their source's bytes allows.
    [[nodiscard]] std::vector<std::vector<SymbolFacts>> librarySymbolFacts(const LibraryManager& libraries);

    /// What the index at `index` gives for `predicate`, if it applies to
    /// `libraries` (same search paths and libraries, unchanged and not marked
    /// invalid); std::nullopt when there is no such index.  Fails as
    /// SymbolLibrary::filterAll does on a symbol the predicate cannot be
    /// worked out on.
    [[nodiscard]] std::optional<Result<std::vector<symbolLibrary::FoundSymbol>>> searchSymbolIndex(const std::filesystem::path& index,
                                                                                                  const modification::Predicate& predicate,
                                                                                                  const LibraryManager& libraries);

    /// The SQL condition, on `s` (symbols) and `l` (libraries), `predicate`
    /// translates to, with `?` for each of `bindings` and `qicad_matches(N, ...)`
    /// for the N-th of `evaluated`, the parts left to the evaluator; for the
    /// tests.
    struct TranslatedPredicate {
        std::string sql;
        std::vector<std::variant<std::string, std::int64_t>> bindings;
        std::vector<modification::Predicate> evaluated;
    };
    [[nodiscard]] TranslatedPredicate translatePredicate(const modification::Predicate& predicate);

    /// Writes the index of `libraries` to `index`, replacing it atomically.
    [[nodiscard]] Result<void> writeSymbolIndex(const std::filesystem::path& index, const LibraryManager& libraries);

    /// Marks the index at `index` invalid, if there is one; removes it when it
    /// cannot be changed.
    void invalidateSymbolIndex(const std::filesystem::path& index);

}  // namespace qicad::detail
