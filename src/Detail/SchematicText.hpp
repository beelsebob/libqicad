// The text variables a schematic's text is shown with: those of the page (one
// use of a sheet) it is drawn on, and those of the symbol it belongs to.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"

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
        /// root down followed by `/` (so `/A/B/`).  The format documents no
        /// form for it; this is our convention, matching the sheet-name
        /// qualification of Schematic::nets.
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
    /// one; `##`, the number of pages; `SHEETNAME`, empty on the root, which
    /// has none; `SHEETPATH`; `FILENAME`, of the page's own file, or of
    /// `environment.schematicPath` on the root), its document's title block
    /// (each name, empty when it has no value, so the root's is never
    /// inherited), and the fields of the sheet symbol placing it; then the
    /// fields of the sheet symbols placing each ancestor in turn.
    [[nodiscard]] Environment inSheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index);

    /// The values `symbol` gives the text of its fields on the use of its
    /// sheet whose instance path is `sheetPath`: each of its fields by name
    /// (the first of a name), with `environment.variant`'s field values for
    /// that use in place of their own; `Reference` and `REFERENCE` the
    /// reference recorded for that use (in any project), else the field's;
    /// `VALUE` and `FOOTPRINT` the `Value` and `Footprint` fields; and
    /// `UNIT` the unit recorded for that use, else the symbol's own, in
    /// decimal.  The format leaves the form of `UNIT`, and whether a
    /// multi-unit symbol's reference carries its unit, undocumented: this
    /// shows the unit as a number and the reference without it, our
    /// convention.
    [[nodiscard]] StringMap symbolValues(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment);

    /// `environment` for the fields of `symbol` drawn on the use of its sheet
    /// whose instance path is `sheetPath`, symbolValues() searched first.
    [[nodiscard]] Environment inSymbolScope(const Environment& environment, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath);

    /// The value of the cross-reference `REFERENCE:FIELD` among `pages`:
    /// FIELD (any name symbolValues() gives) of the first symbol, in page
    /// order and then document order, whose reference on its page is
    /// REFERENCE, shown in its own symbol and sheet scope (without the
    /// scopes `environment` adds for the text asking).  None when `name` is
    /// not of that form, names no symbol or field, nests deeper than
    /// `environment.textVariableDepth`, or is already being resolved further
    /// up (a cycle).
    [[nodiscard]] std::optional<std::string> schematicCrossReference(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& name);

}  // namespace kicad::detail
