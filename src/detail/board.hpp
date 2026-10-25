// Internal: binding between S-expression trees and the Board model.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "detail/reader.hpp"
#include "detail/sexpr_bind.hpp"
#include "kicad/board.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::detail::pcb {

/// State shared while binding one board.
struct Ctx : sx::BindContext {
    explicit Ctx(ParseContext& context) : sx::BindContext(context) { version = pcb_versions::current; }

    std::map<std::int64_t, std::string> nets; ///< Net code -> name.
};

/// Bind a `(kicad_pcb ...)` tree.  Returns std::nullopt only after reporting.
std::optional<Board> bind_board(Ctx& ctx, const sexpr::List& root);

/// Encode a board as a `(kicad_pcb ...)` tree declaring `version`.  Fails
/// only for values that cannot be written at all (non-finite numbers,
/// enumerators without a spelling, footprints left in legacy form).
Result<sexpr::List> encode_board(const Board& board, std::int64_t version);

} // namespace kicad::detail::pcb
