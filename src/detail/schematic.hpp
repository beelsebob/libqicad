// Internal: binding between S-expression trees and the Schematic model.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "detail/sexpr_bind.hpp"
#include "kicad/schematic.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::detail::sch {

/// State shared while binding one schematic.
struct Ctx : sx::BindContext {
    explicit Ctx(ParseContext& context, std::string project = {})
        : sx::BindContext(context), project_name(std::move(project)) {
        version = sch_versions::current;
        tstamp_is_uuid = false; // schematics have no `tstamp` spelling
    }

    /// The project that legacy root instance data is filed under.
    std::string project_name;
    /// Conversions found while upgrading an older file that cannot be done
    /// (none of the specified conversions currently refuses).
    std::vector<Error> blockers;
};

/// Bind a `(kicad_sch ...)` tree.  Returns std::nullopt only after reporting.
std::optional<Schematic> bind_schematic(Ctx& ctx, const sexpr::List& root);

/// Encode a schematic as a `(kicad_sch ...)` tree declaring `version`.
/// Values that cannot be written fail; `violations` receives writer-policy
/// problems (such as non-cardinal label angles) that strict writing refuses.
Result<sexpr::List> encode_schematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations);

} // namespace kicad::detail::sch
