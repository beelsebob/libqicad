/// @file
/// The text variables a schematic's text is shown with: those of the page (one
/// use of a sheet) it is drawn on, and those of the symbol it belongs to.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    /// One use of a sheet in a project's hierarchy: a page of its plot.  A
    /// top-level sheet is the root of a tree of them; a project can have
    /// several.
    struct SchematicPage {
        /// Its `page` is the number the sheet has once repaired
        /// (schematicPages()), or only as recorded (recordedPages()).  A
        /// top-level sheet of several has its name in the project's list, and
        /// each but the one the pages were found from its file and document.
        SchematicSheet sheet;
        /// The document shown on the page: the schematic the pages were found
        /// from, which must outlive them, or `sheet.schematic`.
        const Schematic* document = nullptr;
        /// The sheet symbol placing it, in its parent's document; null for
        /// a top-level sheet.
        const schematic::SheetItem* placing = nullptr;
        /// The index in the list of the page placing this one; none for a
        /// top-level sheet.
        std::optional<std::size_t> parent;
        /// The human-readable sheet path: `/`, then each sheet name from the
        /// top-level sheet down followed by `/`, names inserted literally: the
        /// names of the sheets below it (so `/A/B/`), after its own if it is one
        /// of several (`/Logic/A/B/`).
        std::string sheetPath;
        /// Its place in the depth-first walk of the files, each top-level sheet's
        /// hierarchy in turn, in the order of the project's list, and each
        /// sheet's children in the order of its items.
        std::size_t walk = 0;
    };

    /// Given the error in reading a sheet, with the instance path of the sheet
    /// placing it, empty for a top-level sheet.
    using UnreadSheet = std::function<void(const std::string& parentPath, const Error& error)>;

    /// What to call a sheet passed to UnreadSheet in a message.
    [[nodiscard]] std::string unreadSheetName(const std::string& parentPath);

    /// The pages of the project `root` is a top-level sheet of, in the order of
    /// the walk (SchematicPage::walk), their page numbers as recorded.  They are
    /// those of its own hierarchy, and when `environment.project` lists it with
    /// others, of theirs (projectTrees()).
    /// A sheet that cannot be read is left out, with the sheets it would
    /// place, and passed to `onError` (when given).  `warnings` (when given)
    /// gets what is odd in the project's list.
    [[nodiscard]] std::vector<SchematicPage> recordedPages(const Schematic& root, const Environment& environment, const UnreadSheet& onError = {},
                                                           std::vector<Error>* warnings = nullptr);

    /// `pages` in the order of the walk (SchematicPage::walk), whatever order
    /// they are in.
    [[nodiscard]] std::vector<const SchematicPage*> pagesAsWalked(const std::vector<SchematicPage>& pages);

    /// The page number each of `pages` has once those missing or repeated are
    /// repaired, as KiCad does on loading: in pageNumberOrder() of the numbers
    /// recorded, each is kept by the first page to have it, as it is written,
    /// and every other page takes the lowest whole number from 1 that none
    /// records.
    ///
    /// Our convention: two sheet symbols with one UUID on one sheet are one use
    /// of it, with one number, as nothing tells their records apart.
    [[nodiscard]] std::vector<std::string> repairedPageNumbers(const std::vector<SchematicPage>& pages);

    /// The pages of the project `root` is a top-level sheet of (recordedPages()),
    /// their page numbers repaired (repairedPageNumbers()), in the order it is
    /// plotted (inPlotOrder()).
    [[nodiscard]] std::vector<SchematicPage> schematicPages(const Schematic& root, const Environment& environment, const UnreadSheet& onError = {},
                                                            std::vector<Error>* warnings = nullptr);

    /// `pages` as they are plotted.  A parent is before all of its descendants;
    /// sibling subtrees, and those of several top-level sheets, are ordered by the
    /// sheet's page number using KiCad's integer-then-natural comparison, then
    /// as pageNumberOrder() breaks ties.
    [[nodiscard]] std::vector<SchematicPage> inPlotOrder(std::vector<SchematicPage> pages);

    /// The index of the root above `pages[index]`, then of each page placing the
    /// next, down to `index` itself.
    [[nodiscard]] std::vector<std::size_t> pageAncestry(const std::vector<SchematicPage>& pages, std::size_t index);

    /// Each page's place, counted from 0, in the depth-first walk of its
    /// top-level sheet's hierarchy that takes each sheet's children by increasing
    /// X, then Y, then UUID.  Each top-level sheet has a walk of its own.
    [[nodiscard]] std::vector<std::size_t> hierarchyWalk(const std::vector<SchematicPage>& pages);

    /// Each page's place, counted from 0, in those walks one after another, in
    /// the order of the project's list.
    [[nodiscard]] std::vector<std::size_t> projectWalk(const std::vector<SchematicPage>& pages);

    /// The indices of `pages` in the order of their page values alone, whatever
    /// sheet places them (schematicPages() keeps subtrees together), then of
    /// hierarchyWalk().  A sheet can so be before the one placing it, and the
    /// root need not be first.
    ///
    /// Our convention: equal places in two top-level sheets' walks are in the
    /// order of the project's list.  KiCad's can vary between its builds, so the
    /// documents leave this last tie to the reader.
    [[nodiscard]] std::vector<std::size_t> pageNumberOrder(const std::vector<SchematicPage>& pages);

    /// The place of each of `pages` in pageNumberOrder(), counted from 0: one
    /// less than its virtual page number.
    [[nodiscard]] std::vector<std::size_t> pageNumberPlaces(const std::vector<SchematicPage>& pages);

    /// `pages` in pageNumberOrder(): the order ERC and netlists take them in.
    [[nodiscard]] std::vector<SchematicPage> byPageNumber(std::vector<SchematicPage> pages);

    /// The number annotation counts each page as: its page value when that is a
    /// whole number; else its one-based place in pageNumberOrder().
    [[nodiscard]] std::vector<std::int64_t> sheetNumbers(const std::vector<SchematicPage>& pages);

    /// `environment` for text drawn on `pages[index]`, searched before its
    /// other sources: the page's values (`#`, its page number, empty without
    /// one; `##`, the number of pages; `SHEETNAME`, `Root` on the only
    /// top-level sheet, which has none; `SHEETPATH`; `FILENAME`, of the page's
    /// own file, or of `environment.schematicPath` on the schematic shown), its
    /// document's title block (each name, empty when it has no value, so the
    /// root's is never inherited), and the fields of the sheet symbol placing
    /// it; then the fields of the sheet symbols placing each ancestor in turn.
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
    /// symbol whose displayed reference is TARGET followed by one letter `A`
    /// to `Z`.  Symbols are looked through in pageNumberOrder(), whatever
    /// order `pages` are in, then document order.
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
    /// resolved on the first placed symbol (pageNumberOrder(), then document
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

}  // namespace qicad::detail
