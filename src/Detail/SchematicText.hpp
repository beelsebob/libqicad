// The text variables a schematic's text is shown with: those of the page (one
// use of a sheet) it is drawn on, and those of the symbol it belongs to.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"
#include "KiCad/Symbol.hpp"

namespace kicad::detail {

    /// One use of a sheet in a hierarchy: a page of its plot.
    struct SchematicPage {
        SchematicSheet sheet;
        /// The document shown on the page; the root's is the schematic the
        /// pages were found from, which must outlive them.
        const Schematic* document = nullptr;
        /// The sheet symbol placing it, in its parent's document; null for
        /// the root.
        const schematic::SheetItem* placing = nullptr;
        /// The index in the list of the page placing this one; none for the
        /// root.
        std::optional<std::size_t> parent;
        /// The human-readable sheet path: `/`, then each sheet name from the
        /// root down followed by `/` (so `/A/B/`), names inserted literally.
        std::string sheetPath;
    };

    /// The pages of the hierarchy with `root` as its root, each sheet
    /// before the sheets it places (Schematic::forEachSheet, depth first).
    /// A sheet that cannot be read is left out, with the sheets it would
    /// place, and passed to `onError` (when given) with the path of the
    /// sheet placing it.
    [[nodiscard]] std::vector<SchematicPage> schematicPages(const Schematic& root, const Environment& environment,
                                                            const std::function<void(const std::string& parentPath, const Error& error)>& onError = {});

    /// `environment` for text drawn on `pages[index]`, searched before its
    /// other sources: the page's values (`#`, its stored page, empty without
    /// one; `##`, the number of pages; `SHEETNAME`, `Root` on the root, which
    /// has none; `SHEETPATH`; `FILENAME`, of the page's own file, or of
    /// `environment.schematicPath` on the root), its document's title block
    /// (each name, empty when it has no value, so the root's is never
    /// inherited), and the fields of the sheet symbol placing it; then the
    /// fields of the sheet symbols placing each ancestor in turn.
    [[nodiscard]] Environment inSheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index);

    /// The suffix that names unit `unit` of `definition` in a reference: none
    /// for a definition of a single unit (or none); else its body's
    /// `unit_name`, if it has one, or the unit counted from the first
    /// identifier of `environment.project`'s schematic settings (`A` without
    /// one): in decimal when that identifier is a digit, else in letters
    /// continuing `Z`, `AA`, `AB`.  Either follows the settings' separator,
    /// when they give a nonzero one.  The format leaves how decimal
    /// numbering is chosen, and whether a `unit_name` takes the separator,
    /// undocumented: both are our conventions.
    [[nodiscard]] std::string unitSuffix(const Symbol* definition, std::int64_t unit, const Environment& environment);

    /// The values `symbol`, placed in `document` (whose cache holds its
    /// definition), gives its text on the use of its sheet whose instance
    /// path is `sheetPath`, by their own names:
    /// - each non-private field (the first of a name), with
    ///   `environment.variant`'s field values for that use in place of their
    ///   own;
    /// - `Reference` and `REFERENCE`, the displayed reference: the base
    ///   reference recorded for that use (in any project, else the field's)
    ///   followed by unitSuffix(); `SHORT_REFERENCE`, the base reference;
    ///   and `UNIT`, the suffix;
    /// - `VALUE`, `FOOTPRINT`, `DATASHEET` and `DESCRIPTION`, the fields;
    ///   `FOOTPRINT_LIBRARY` and `FOOTPRINT_NAME`, the footprint field split
    ///   at its first `:` (all name and no library without one, our
    ///   convention);
    /// - `SYMBOL_LIBRARY` and `SYMBOL_NAME`, its `lib_id` split the same
    ///   way; `SYMBOL_DESCRIPTION` and `SYMBOL_KEYWORDS`, its definition's
    ///   `Description` and `ki_keywords` fields.
    ///
    /// The status flags (`DNP`, `EXCLUDE_FROM_*`, `SYMBOL_IS_POWER`,
    /// `SYMBOL_IS_LOCAL_POWER`), whose displayed text the format does not
    /// give, and the pin-qualified and simulation forms, are not supplied.
    [[nodiscard]] StringMap symbolValues(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath,
                                         const Environment& environment);

    /// As above without the symbol's definition: as for a single unit, and
    /// without the names its definition gives.
    [[nodiscard]] StringMap symbolValues(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment);

    /// The value of `name` among `values`, as a symbol's text looks it up:
    /// its name matched without regard to case, or `PROPERTY.NAME` with
    /// `NAME`'s underscores standing for spaces, also matched without regard
    /// to case; none when it gives none.
    [[nodiscard]] std::optional<std::string> symbolValue(const StringMap& values, const std::string& name);

    /// `environment` for the text of `symbol`, placed in `document`, drawn on
    /// the use of its sheet whose instance path is `sheetPath`:
    /// symbolValues() searched first, as symbolValue() looks them up.
    [[nodiscard]] Environment inSymbolScope(const Environment& environment, const Schematic& document, const schematic::SymbolInstanceItem& symbol,
                                            std::string_view sheetPath);

    /// As above without the symbol's definition (see symbolValues()).
    [[nodiscard]] Environment inSymbolScope(const Environment& environment, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath);

    /// `environment` for the text of a label or sheet pin with `fields`:
    /// its non-private fields, by name, searched first.
    [[nodiscard]] Environment inFieldScope(const Environment& environment, const std::vector<schematic::Property>& fields);

    /// The value of the cross-reference `TARGET:MEMBER` among `pages`, MEMBER
    /// looked up as symbolValue() does and shown in the target's own symbol
    /// and sheet scope (without the scopes `environment` adds for the text
    /// asking).  TARGET is, first, a symbol's instance path (its sheet's
    /// path, then its UUID); else its displayed reference; else, the last
    /// symbol (in page order, then document order) whose displayed
    /// reference is TARGET followed by one letter `A` to `Z`.
    ///
    /// A target without MEMBER shows `<Unresolved: TARGET:MEMBER>`; a
    /// reference naming no symbol shows `<Unresolved: TARGET>`, and an
    /// instance path naming none (TARGET starting with `/`) `<Unknown
    /// reference: TARGET>`.  None when `name` has no `:`, nests deeper than
    /// `environment.textVariableDepth`, or is already being resolved further
    /// up (a cycle), so that it is left as it is.
    [[nodiscard]] std::optional<std::string> schematicCrossReference(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& name);

}  // namespace kicad::detail
