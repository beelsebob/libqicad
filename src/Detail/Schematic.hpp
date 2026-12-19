/// @file
/// Internal: binding between S-expression trees and the Schematic model.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/SExpression.hpp"
#include "Detail/SExpressionBind.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibrary.hpp"

namespace qicad::detail::sch {

    /// State shared while binding one schematic.
    struct Ctx : sx::BindContext {
        /// A context for reading a schematic as `project` uses it.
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
    };

    /// Bind a `(kicad_sch ...)` tree.  Returns std::nullopt only after reporting.
    std::optional<schematic::Content> bindSchematic(Ctx& ctx, const sexpr::List& root);

    /// Encode a schematic as a `(kicad_sch ...)` tree declaring `version`.
    /// Values that cannot be written fail; `violations` receives writer-policy
    /// problems (such as non-cardinal label angles) that strict writing refuses.
    Result<sexpr::List> encodeSchematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations);

    /// `text`, in the overbar notation schematics had before format 20210606, in
    /// the current one.
    std::string modernOverbar(std::string_view text);

    /// Why `schematic` cannot be written in the current format: it is older, and
    /// what it records of the uses of symbols and sheets has nowhere to go in it
    /// alone (see Schematic::upgradeInstances()).  None if it can be.
    std::optional<Error> unmovedInstances(const Schematic& schematic);

    /// Converts `root`, a schematic encoded in the current format from one that
    /// declared `source`, to `release`'s format, and declares that.  What it
    /// cannot hold goes into `out`, which the tree is not to be written without
    /// (see refusal()).
    void downgradeSchematic(sexpr::List& root, std::int64_t source, KiCadRelease release, Compatibility& out);

    /// As downgradeSchematic(), for a symbol library.
    void downgradeSymbolLibrary(sexpr::List& root, std::int64_t source, KiCadRelease release, Compatibility& out);

    /// Lexical options for symbol libraries: lists without a head are accepted
    /// (and then refused everywhere but in `jumper_pin_groups`).
    inline constexpr sexpr::ParseOptions libraryParseOptions{.allowHeadlessLists = true};

    /// Bind a `(kicad_symbol_lib ...)` tree; `ctx.library` must be set.  Returns
    /// std::nullopt only after reporting.
    std::optional<symbolLibrary::Content> bindSymbolLibrary(Ctx& ctx, const sexpr::List& root);

    /// Encode a symbol library as a `(kicad_symbol_lib ...)` tree declaring
    /// `version`.  Values that cannot be written fail; `violations` receives
    /// writer-policy problems (non-cardinal pin angles, pins without the
    /// members a current writer emits) that strict writing refuses.
    Result<sexpr::List> encodeSymbolLibrary(const SymbolLibrary& library, std::int64_t version, std::vector<Error>& violations);

}  // namespace qicad::detail::sch
