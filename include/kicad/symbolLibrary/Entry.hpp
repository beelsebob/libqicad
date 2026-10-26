// The entries of a symbol library.  The conventions of SymbolLibrary.hpp apply.
#pragma once

#include <variant>

#include "kicad/Symbol.hpp"
#include "kicad/Unrecognized.hpp"

namespace kicad::symbolLibrary {

    /// A child of `kicad_symbol_lib`: a symbol, or kept verbatim (comments and
    /// unknown root members).
    using Entry = std::variant<Symbol, Comment, Unrecognized>;

}  // namespace kicad::symbolLibrary
