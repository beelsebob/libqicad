/// @file
/// The entries of a symbol library.  The conventions of SymbolLibrary.hpp apply.
#pragma once

#include <variant>

#include "QiCad/Symbol.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::symbolLibrary {

    /// A child of `kicad_symbol_lib`: a symbol, or kept verbatim (comments and
    /// unknown root members).
    using Entry = std::variant<Symbol, Comment, Unrecognized>;

}  // namespace qicad::symbolLibrary
