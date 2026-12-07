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
#include "KiCad/Schematic/Connectivity.hpp"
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
        /// Its place in the depth-first walk of the hierarchy, the root
        /// first and each sheet's children in the order of its items.
        std::size_t walk = 0;
    };

    /// The pages of the hierarchy with `root` as its root. A parent is before
    /// all of its descendants; sibling subtrees are ordered by the placed
    /// sheet's page value using KiCad's integer-then-natural comparison, then
    /// by the original depth-first walk.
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
    /// `unit_name`, if it has one; else, when the first identifier of
    /// `environment.project`'s schematic settings is a digit, the unit's
    /// one-based decimal number; else the unit counted in letters from that
    /// identifier (`A` without one), continuing `Z`, `AA`, `AB`.  Either
    /// follows the settings' separator, when they give a nonzero one.
    [[nodiscard]] std::string unitSuffix(const Symbol* definition, std::int64_t unit, const Environment& environment);

    /// Status a symbol takes from the sheets enclosing it: each flag set when
    /// any sheet symbol placing the page or an ancestor sets it (a variant's
    /// overrides winning).
    struct SheetStatus {
        bool dnp = false;
        bool excludeFromBom = false;
        bool excludeFromBoard = false;
        bool excludeFromSim = false;
    };

    /// The status the sheets placing `pages[index]` give its symbols, drawn
    /// in `variant`.
    [[nodiscard]] SheetStatus sheetStatus(const std::vector<SchematicPage>& pages, std::size_t index, const std::optional<std::string>& variant);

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
    ///   at its first `:` (all library and no name without one);
    /// - `SYMBOL_LIBRARY` and `SYMBOL_NAME`, its `lib_id` split at its first
    ///   `:` (all name without one); `SYMBOL_DESCRIPTION` and
    ///   `SYMBOL_KEYWORDS`, its definition's `Description` and `ki_keywords`
    ///   fields;
    /// - the status flags, each its text when set (by the symbol, the
    ///   variant drawn, or `status`) and empty when not: `DNP` (`DNP`),
    ///   `EXCLUDE_FROM_BOM` (`Excluded from BOM`), `EXCLUDE_FROM_BOARD`
    ///   (`Excluded from board`), `EXCLUDE_FROM_SIM` (`Excluded from
    ///   simulation`), `SYMBOL_IS_POWER` (`Power Symbol`) and
    ///   `SYMBOL_IS_LOCAL_POWER` (`Local Power Symbol`).
    ///
    /// The pin-qualified and simulation forms are not supplied.
    [[nodiscard]] StringMap symbolValues(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath,
                                         const Environment& environment, const SheetStatus& status = {});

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
                                            std::string_view sheetPath, const SheetStatus& status = {});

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

    /// The values a label or sheet pin on `net`, with local name `local`,
    /// gives its text: `NET_NAME`, the net's full name; `SHORT_NET_NAME`,
    /// `local`; `NET_CLASS`, its effective class; all empty without a net.
    /// For a global or hierarchical label or sheet pin, `shape` gives
    /// `CONNECTION_TYPE`: `Input`, `Output`, `Bidirectional`, `Tri-State` or
    /// `Passive` (none for the directive shapes).  Names stay encoded,
    /// `{slash}` and all.  Searched before the item's own fields.
    [[nodiscard]] StringMap netValues(const schematic::ConnectedNet* net, const std::string& local, std::optional<schematic::LabelShape> shape = std::nullopt);

    /// The pin-qualified values `NET_NAME(PIN)`, `SHORT_NET_NAME(PIN)` and
    /// `NET_CLASS(PIN)`, all empty, for each of `numbers`: what they are
    /// while connectivity's input names are worked out.
    [[nodiscard]] StringMap unresolvedPinNets(const std::vector<std::string>& numbers);

    /// While one is alive on a thread, the connectivity-derived values
    /// resolve empty there, through cross-references too: the scope of
    /// connectivity's input names.
    struct ConnectivityInputScope {
        ConnectivityInputScope();
        ~ConnectivityInputScope();
        ConnectivityInputScope(const ConnectivityInputScope&) = delete;
        ConnectivityInputScope& operator=(const ConnectivityInputScope&) = delete;
    };

    /// The pin-qualified net function `member` (`NET_NAME(PIN)`,
    /// `SHORT_NET_NAME(PIN)`, `NET_CLASS(PIN)`) of `symbol` on `pages[page]`,
    /// from `environment.connectivity`; none when `member` is not one.  PIN
    /// is the complete stored number, matched exactly.  It is looked for
    /// among the symbol's active pins, then its definition's other units,
    /// resolved on the first placed symbol (page order, then document
    /// order) with the same base reference showing that unit, whatever its
    /// `lib_id`; a legacy `~` number is empty (`NET_NAME()`):
    /// `<Unit U not placed>` when none is, `<Unresolved: pin PIN>` when no
    /// unit has the pin.  `SHORT_NET_NAME(PIN)` is the pin's local name, `NC`
    /// when that starts with `unconnected` (in any case).  Empty without a
    /// connection, and inside a ConnectivityInputScope.
    [[nodiscard]] std::optional<std::string> symbolPinNet(const std::vector<SchematicPage>& pages, std::size_t page, const schematic::SymbolInstanceItem& symbol,
                                                          const std::string& member, const Environment& environment);

    /// `text` with the shared brace escapes (KiCad File-Format Conventions)
    /// decoded: `{slash}` as `/` and so on.  Unknown tokens keep their
    /// braces, a brace just after `$`, `~`, `^` or `_` keeps its variable or
    /// markup role (escapes inside it are still decoded), and what is decoded
    /// is not decoded again.  Stored label and sheet-pin text is decoded
    /// before its variables are resolved.
    std::string decodedBraceEscapes(const std::string& text);

    /// `text` as the project alone shows it: `environment`'s own scopes, the
    /// built-in names that need no document (`PROJECTNAME`, the date and time,
    /// the version-control hash) and the project's text variables, but no
    /// sheet, title block or schematic values.
    [[nodiscard]] std::string projectShownText(std::string_view text, const Environment& environment);

}  // namespace kicad::detail
