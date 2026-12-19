/// @file
/// Internal: binding between S-expression trees and the Board model.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "Detail/Reader.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/SExpressionBind.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"

namespace qicad::detail::pcb {

    /// Whether two custom-property names are the same, ignoring the case of
    /// ASCII letters only (whatever the locale).
    inline bool sameNameIgnoringAsciiCase(std::string_view a, std::string_view b) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        return std::ranges::equal(a, b, [&](char x, char y) { return lower(x) == lower(y); });
    }

    /// Rotate `p` about `centre` by `angle` with the format's convention:
    /// x' = x cos a + y sin a, y' = -x sin a + y cos a on the stored coordinates,
    /// so with Y growing downward a positive angle is anticlockwise on screen.
    /// Results are rounded to 1e-6 mm to drop floating-point noise.
    inline Point2d rotate(const Point2d& p, const Point2d& centre, const Angled& angle) {
        const double cos = angle.cos();
        const double sin = angle.sin();
        const double dx = p.x() - centre.x();
        const double dy = p.y() - centre.y();
        const auto snap = [](double v) {
            const double r = std::round(v * 1e6) / 1e6;
            return r == 0.0 ? 0.0 : r;
        };
        return Point2d{snap(centre.x() + dx * cos + dy * sin), snap(centre.y() - dx * sin + dy * cos)};
    }

    /// State shared while binding one board.
    struct Ctx : sx::BindContext {
        /// A context for the board format's current version, until the file gives its own.
        explicit Ctx(ParseContext& context) : sx::BindContext(context) { version = board::versions::current; }

        std::map<std::int64_t, std::string> nets;  ///< Net code -> name.
        /// Binding a footprint-library file (no board, no net table).
        bool library = false;
    };

    /// Lexical options for board and footprint text: lists without a head are
    /// accepted (and then refused everywhere but in `jumper_pad_groups`).
    inline constexpr sexpr::ParseOptions parseOptions{.allowHeadlessLists = true};

    /// Bind a `(kicad_pcb ...)` tree.  Returns std::nullopt only after reporting.
    std::optional<board::Content> bindBoard(Ctx& ctx, const sexpr::List& root);

    /// The copper layers of `layers` (a board's table, or without one F.Cu,
    /// B.Cu and the inner layers the zone names) that `zone` names, wildcards spelled out, in the editor's
    /// order: F.Cu, the inner layers by number, B.Cu.
    StringList zoneCopperLayers(const board::ZoneItem& zone, const std::vector<board::LayerDefinition>& layers);

    /// Bind a footprint-library file's `(footprint ...)` (or legacy `module`)
    /// tree.  Returns std::nullopt only after reporting.
    std::optional<board::FootprintContent> bindFootprintFile(Ctx& ctx, const sexpr::List& root);

    /// Encode a board as a `(kicad_pcb ...)` tree declaring `version`, zone
    /// fills flattened to within `maxError` (see WriteOptions::maxError).
    /// Fails only for values that cannot be written at all (non-finite
    /// numbers, enumerators without a spelling, footprints left in legacy
    /// form).
    Result<sexpr::List> encodeBoard(const Board& board, std::int64_t version, double maxError);

    /// Encode a footprint-library file's root list declaring `version`.  Without
    /// `boardInstanceData`, the members describing a placed footprint are
    /// omitted.  Zone fills are flattened to within `maxError`.  Fails only
    /// for values that cannot be written at all.
    Result<sexpr::List> encodeFootprintFile(const board::FootprintContent& footprint, std::int64_t version, bool boardInstanceData, double maxError);

}  // namespace qicad::detail::pcb
