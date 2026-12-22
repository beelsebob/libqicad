/// @file
/// Choosing library symbols with the expression language of
/// QiCad/Modification.hpp, the one Schematic::modifyItems() and
/// Board::modifyItems() choose items with: the language of library symbols
/// (filterLanguage()), which SymbolLibrary::filter and SymbolLibrary::filterAll
/// take predicates of.  The conventions of SymbolLibrary.hpp apply.
///
///     @library == 'Device' && (@pinCount == 2 || contains(@pinNames, 'GND'))
///     $(Value) ~~ 'LM3.*' && pinName('4') == 'V-'
///
/// A symbol is read by its effective definition (flattenedSymbol()), so a
/// derived symbol has its root's pins and the fields it does not override.
/// `$(FIELD)` is the text of its first field of that name (`Value`,
/// `Footprint`, `ki_keywords`, `MPN`, ...), the empty string when it has none;
/// a library symbol's fields have no text variables expanded, so `$$(FIELD)`
/// and the literal comparisons read the same.
///
/// Its attributes (our own names, as placed symbols' where they mean the same),
/// none of which can be set:
///
///  * `@library` (text), the name of its library; `@name` (text), its name in
///    it; `@symbol` (text), both, `LIBRARY:NAME`.
///  * `@extends` (text), the symbol it is derived from, as stored; null for a
///    root symbol.
///  * `@power` (true or false), whether it is a power symbol.
///  * `@pinCount` (a number), how many pins it has, each number counted once,
///    across every unit and body style; numbers taken as written, so a
///    stacked number counts once.
///  * `@pinNames` and `@pinNumbers` (arrays of text), the names and numbers of
///    its pins, of every unit and body style, in file order; a pin with no
///    name (one written `~`) has the empty name.
///
/// and its function:
///
///  * `pinName` takes a pin number (text, or a number written as `string`
///    writes it), and gives the name of its first pin of that number, the
///    empty string when it has none.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/Modification.hpp"

namespace qicad::symbolLibrary {

    /// The language of library symbols: the attributes and function above,
    /// and fields.
    [[nodiscard]] const modification::Language& filterLanguage();

    /// `text`, a predicate of filterLanguage() (modification::parsePredicate()).
    [[nodiscard]] Result<modification::Predicate> parseFilter(std::string_view text);

    /// A symbol SymbolLibrary::filterAll found.
    struct FoundSymbol {
        std::string library;                ///< Its library's name.
        std::filesystem::path libraryPath;  ///< Where its library is.
        std::string name;                   ///< Its name in its library.

        /// `LIBRARY:NAME`.
        [[nodiscard]] std::string libraryId() const { return library + ":" + name; }

        friend bool operator==(const FoundSymbol&, const FoundSymbol&) = default;
    };

}  // namespace qicad::symbolLibrary
