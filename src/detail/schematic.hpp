// Internal: binding between S-expression trees and the Schematic model.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "detail/sexpr_bind.hpp"
#include "kicad/schematic.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::detail::sch {

/// State shared while binding one schematic.
struct Ctx : sx::BindContext {
    explicit Ctx(ParseContext& context) : sx::BindContext(context) { version = sch_versions::current; }

    /// Undefined conversions found while upgrading an older file.
    std::vector<Error> blockers;
    bool saw_image = false;
    bool saw_variant = false;
};

/// Bind a `(kicad_sch ...)` tree.  Returns std::nullopt only after reporting.
std::optional<Schematic> bind_schematic(Ctx& ctx, const sexpr::List& root);

/// Encode a schematic as a `(kicad_sch ...)` tree declaring `version`.
/// Values that cannot be written fail; `violations` receives writer-policy
/// problems (such as non-cardinal label angles) that strict writing refuses.
Result<sexpr::List> encode_schematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations);

} // namespace kicad::detail::sch
