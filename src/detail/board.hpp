// Internal: binding between S-expression trees and the Board model.
#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "detail/reader.hpp"
#include "detail/sexpr.hpp"
#include "detail/sexpr_bind.hpp"
#include "kicad/board.hpp"

namespace kicad::detail::pcb {

    /// Rotate `p` about `centre` by `degrees` with the format's convention:
    /// x' = x cos a - y sin a, y' = x sin a + y cos a on the stored coordinates,
    /// so with Y growing downward a positive angle is clockwise on screen.
    /// Results are rounded to 1e-6 mm to drop floating-point noise.
    inline Point rotate(const Point& p, const Point& centre, double degrees) {
        constexpr double pi = 3.14159265358979323846;
        const double a = degrees * pi / 180.0;
        const double dx = p.x - centre.x;
        const double dy = p.y - centre.y;
        const auto snap = [](double v) {
            const double r = std::round(v * 1e6) / 1e6;
            return r == 0.0 ? 0.0 : r;
        };
        return Point{snap(centre.x + dx * std::cos(a) - dy * std::sin(a)), snap(centre.y + dx * std::sin(a) + dy * std::cos(a))};
    }

    /// State shared while binding one board.
    struct Ctx : sx::BindContext {
        explicit Ctx(ParseContext& context) : sx::BindContext(context) { version = board::versions::current; }

        std::map<std::int64_t, std::string> nets;  ///< Net code -> name.
        /// Binding a footprint-library file (no board, no net table).
        bool library = false;
    };

    /// Lexical options for board and footprint text: lists without a head are
    /// accepted (and then refused everywhere but in `jumper_pad_groups`).
    inline constexpr sexpr::ParseOptions parse_options{.allow_headless_lists = true};

    /// Bind a `(kicad_pcb ...)` tree.  Returns std::nullopt only after reporting.
    std::optional<Board> bind_board(Ctx& ctx, const sexpr::List& root);

    /// Bind a footprint-library file's `(footprint ...)` (or legacy `module`)
    /// tree.  Returns std::nullopt only after reporting.
    std::optional<board::Footprint> bind_footprint_file(Ctx& ctx, const sexpr::List& root);

    /// Encode a board as a `(kicad_pcb ...)` tree declaring `version`.  Fails
    /// only for values that cannot be written at all (non-finite numbers,
    /// enumerators without a spelling, footprints left in legacy form).
    Result<sexpr::List> encode_board(const Board& board, std::int64_t version);

    /// Encode a footprint-library file's root list declaring `version`.  Without
    /// `board_instance_data`, the members describing a placed footprint are
    /// omitted.  Fails only for values that cannot be written at all.
    Result<sexpr::List> encode_footprint_file(const board::Footprint& footprint, std::int64_t version, bool board_instance_data);

}  // namespace kicad::detail::pcb
