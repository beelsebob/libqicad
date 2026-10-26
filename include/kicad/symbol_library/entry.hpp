// The entries of a symbol library.  The conventions of symbol_library.hpp apply.
#pragma once

#include <variant>

#include "kicad/symbol.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::symbol_library {

    /// A child of `kicad_symbol_lib`: a symbol, or kept verbatim (comments and
    /// unknown root members).
    using Entry = std::variant<Symbol, Comment, Unrecognized>;

}  // namespace kicad::symbol_library
