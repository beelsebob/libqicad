// Internal: binding between S-expression trees and the Schematic model.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SExpression.hpp"
#include "Detail/SExpressionBind.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"

namespace kicad::detail::sch {

    /// State shared while binding one schematic.
    struct Ctx : sx::BindContext {
        explicit Ctx(ParseContext& context, std::string project = {}) : sx::BindContext(context), projectName(std::move(project)) {
            version = schematic::versions::current;
            tstampIsUuid = false;  // schematics have no `tstamp` spelling
        }

        /// The project that legacy root instance data is filed under.
        std::string projectName;
        /// Binding a symbol library (`kicad_symbol_lib`) rather than a
        /// schematic: selects that format's version milestones and members.
        bool library = false;
        /// Binding a member of a symbol-library directory (`.kicad_symdir`): an
        /// `extends` parent the file does not define before the symbol may be in
        /// another member, so it is resolved by the directory reader instead.
        bool directoryMember = false;
        /// Conversions found while upgrading an older file that cannot be done
        /// (none of the specified conversions currently refuses; a degenerate
        /// legacy arc is dropped instead).
        std::vector<Error> blockers;
    };

    /// Bind a `(kicad_sch ...)` tree.  Returns std::nullopt only after reporting.
    std::optional<Schematic> bindSchematic(Ctx& ctx, const sexpr::List& root);

    /// Encode a schematic as a `(kicad_sch ...)` tree declaring `version`.
    /// Values that cannot be written fail; `violations` receives writer-policy
    /// problems (such as non-cardinal label angles) that strict writing refuses.
    Result<sexpr::List> encodeSchematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations);

    /// Lexical options for symbol libraries: lists without a head are accepted
    /// (and then refused everywhere but in `jumper_pin_groups`).
    inline constexpr sexpr::ParseOptions libraryParseOptions{.allowHeadlessLists = true};

    /// Bind a `(kicad_symbol_lib ...)` tree; `ctx.library` must be set.  Returns
    /// std::nullopt only after reporting.
    std::optional<SymbolLibrary> bindSymbolLibrary(Ctx& ctx, const sexpr::List& root);

    /// Encode a symbol library as a `(kicad_symbol_lib ...)` tree declaring
    /// `version`.  Values that cannot be written fail; `violations` receives
    /// writer-policy problems (non-cardinal pin angles, pins without the
    /// members a current writer emits) that strict writing refuses.
    Result<sexpr::List> encodeSymbolLibrary(const SymbolLibrary& library, std::int64_t version, std::vector<Error>& violations);

}  // namespace kicad::detail::sch
