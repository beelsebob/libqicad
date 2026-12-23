/// @file
/// A schematic drawn as pages of painting operations: its items, each as the
/// format documents describe what it means, in shapes of this library's own.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/Drawing.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Worksheet.hpp"

namespace qicad {
    class Schematic;
    class Symbol;
}

namespace qicad::detail {

    /// `image` added to `images` and placed as the format describes it:
    /// centred on its position, its size its pixel size at its horizontal
    /// resolution (300 pixels per inch when it records none that is usable)
    /// times its scale (1 when it has none).  Its position's angle, which
    /// the format never stores, turns it as it turns its bounding box.
    /// Fails with ErrorCode::InvalidValue when its data is not base64, or no
    /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
    /// decode it.
    [[nodiscard]] Result<DrawnPage::Image> drawImage(const schematic::ImageItem& image, ImageSet& images);

    /// A selected library pin of a placed symbol, with what its placed pin
    /// changes.
    struct ResolvedPin {
        const schematic::LibraryPin* library = nullptr;
        /// The placed `(pin NUMBER ...)` with the library pin's number, if any.
        const schematic::SymbolInstancePin* placed = nullptr;
        /// The library alternate the placed pin names; null when it names none,
        /// or one the library pin does not have (which then changes nothing).
        const schematic::PinAlternate* alternate = nullptr;
        /// The name, number, electrical type and graphic style in effect: the
        /// alternate's where there is one.  A name or number of `~` in a file
        /// before 20250318 is empty.
        std::string name;
        std::string number;
        schematic::PinElectricalType type = schematic::PinElectricalType::Passive;
        schematic::PinGraphicStyle style = schematic::PinGraphicStyle::Line;
    };

    /// A placed symbol with its definition found and its artwork selected.
    struct ResolvedSymbol {
        /// The definition the symbol names, and the one its bodies come from
        /// (the same: cached definitions are flattened).
        const Symbol* definition = nullptr;
        const Symbol* artwork = nullptr;
        /// The format of the schematic, which its pins' numbers are spelled in.
        std::int64_t version = 0;
        /// The unit and body style selected.
        std::int64_t unit = 1;
        std::int64_t bodyStyle = 1;
        /// The selected bodies' items other than pins, in document order.
        std::vector<const schematic::SymbolBodyItem*> items;
        /// The selected bodies' pins, in document order.
        std::vector<ResolvedPin> pins;
        /// The definition's `pin_names` and `pin_numbers`, if it has them.
        const schematic::PinNames* pinNames = nullptr;
        const schematic::PinNumbers* pinNumbers = nullptr;
        /// Library coordinates (y up) to schematic coordinates (y down): the
        /// rotation, then the mirror in page axes about the anchor, then the
        /// move to `at`, as the format documents.
        geo::Matrix3x3d matrix;
    };

    /// `symbol`, placed in `schematic` and drawn on the use of its sheet whose
    /// instance path is `sheetPath`, resolved for drawing.
    ///
    /// Its unit is the one its `instances` record for `sheetPath` (in any
    /// project), else its own `unit`, else 1; its body style its own, else 1.
    /// An explicit 0 for either selects the artwork of every unit or style.
    /// Bodies whose names do not encode a unit and style are left out.
    ///
    /// Cached definitions are flattened: a cached `extends` is not followed.
    ///
    /// Fails with ErrorCode::InvalidValue when the definition is not in the
    /// schematic's cache.
    [[nodiscard]] Result<ResolvedSymbol> resolveSymbol(const Schematic& schematic, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath);

    /// A placed symbol as drawn on a page, for finding it: its reference on
    /// that page, its value (empty without one), and the extent of its
    /// body and pins in drawing coordinates (its position alone when it
    /// draws nothing).
    struct SymbolMark {
        std::string reference;
        std::string value;
        geo::Box2d box;
    };

    /// A label as drawn on a page: its kind, its shown text (escapes
    /// resolved), the extent of its shape and text, in drawing
    /// coordinates, the label itself, one of the page's items, and whether
    /// it lies along a wire or pin (linesUnderLabel()).
    struct LabelMark {
        schematic::TextKind kind = schematic::TextKind::Label;
        std::string text;
        geo::Box2d box;
        const schematic::TextItem* item = nullptr;
        bool standing = false;
    };

    /// A sheet pin as drawn on a page: the sheet symbol it is on, its shown
    /// name, and the extent of its shape and name.
    struct SheetPinMark {
        const schematic::SheetItem* sheet = nullptr;
        std::string name;
        geo::Box2d box;
    };

    /// What a page's drawing records for finding things on it.
    struct PageMarks {
        std::vector<SymbolMark> symbols;
        std::vector<LabelMark> labels;
        std::vector<SheetPinMark> pins;
        /// The extent of everything drawn for each placed symbol and sheet
        /// symbol (body, pins and shown fields, not a DNP cross), in page
        /// coordinates: before the drawing transform.
        std::map<const schematic::SymbolInstanceItem*, geo::Box2d> symbolExtents;
        std::map<const schematic::SheetItem*, geo::Box2d> sheetExtents;
        /// For each operation drawSchematicItems() gave, in order, the index
        /// among the page's document's items of the item it draws, or
        /// noItem: so that what an item drew can be found among them.
        std::vector<std::size_t> operationItems;
        static constexpr std::size_t noItem = static_cast<std::size_t>(-1);
        /// Where among operationItems the symbols' background fills, the
        /// symbols themselves, and the pins and fields of those that overlap,
        /// drawn again, each end: what a symbol added after the page's other
        /// items draws goes at these places.
        std::size_t symbolBackgroundsEnd = 0;
        std::size_t symbolsEnd = 0;
        std::size_t symbolOverlaysEnd = 0;
        /// The extent of everything drawn for each placed symbol, its DNP
        /// cross too, by its index among the document's items, before the
        /// drawing transform: two that overlap are drawn again.
        std::vector<std::pair<std::size_t, geo::Box2d>> symbolBoxes;

        /// The extent of `symbol` and of `sheet`, or where that is not known its anchor and its box.
        [[nodiscard]] geo::Box2d extentOf(const schematic::SymbolInstanceItem& symbol) const;
        [[nodiscard]] geo::Box2d extentOf(const schematic::SheetItem& sheet) const;
    };

    /// What the rule areas of `document` that have flags to give touch, by overlap or
    /// contact of their outlines with the extents `marks` has.
    [[nodiscard]] RuleAreaReach ruleAreaReach(const Schematic& document, const PageMarks& marks);

    /// The operations that draw the items of `pages[index]` (see
    /// schematicPages()) in `environment.stylesheet.schematic`'s styles,
    /// mapped by its `drawing.transform`.  `environment` must show the root
    /// (Environment::forSchematic), so that text is shown with the page's,
    /// sheet's and symbol's values (inSheetScope(), inSymbolScope()).
    ///
    /// The order is the documents': images; a background pass (background,
    /// colour and hatch fills, sheet fills included) and a foreground pass
    /// (strokes and outline fills), each over sheets (box, pins, fields),
    /// symbols (body, pins, fields), directive labels, rule areas,
    /// hierarchical, global and local labels, tables, wires, buses and
    /// graphic lines, bus entries and no-connect flags, then text boxes, free
    /// text and other graphic shapes; the pins and fields of symbols whose
    /// boxes overlap another's, again (without searchable text); then
    /// junctions.  Within a kind items go in document order.  An item's own
    /// stroke width, colour and fill win over its kind's style
    /// (SchematicStyles::colour()); a width of 0 is the style's, and a
    /// negative one draws no stroke.  Each text is drawn as filled glyphs with
    /// its searchable lines over them.
    ///
    /// As the documents give them, with the project's drawing settings: the
    /// symbol transform (rotation, then the mirror in page axes); dash, dot
    /// and gap lengths; hatching; junction diameters; pin decorations and the
    /// placement of pin names and numbers; text pens and label offsets;
    /// hierarchical-label and sheet-pin flags (a sheet pin's extending inward,
    /// input and output exchanged); global label frames and intersheet
    /// references; directive stems and marks (a directive label showing only
    /// its fields); default sizes; and DNP symbols and sheets, dimmed (HSL
    /// lightness, mixed equally with the background, or a sheet's with its
    /// fill) and crossed, unless `show_dnp_markers` is off.
    ///
    /// Our conventions, where the documents leave the drawing to its program:
    ///
    ///  * Text is turned to read left to right or bottom to top, never
    ///    mirrored, its justification following so it covers the same side of
    ///    its anchor.
    ///  * Text with no face of its own is set in the stylesheet's
    ///    `drawing.font`, where that face is found.
    ///  * Flag shapes are the stylesheet's prototypes (the documented shapes
    ///    by default), one text height long.
    ///  * The `Intersheetrefs` field shows as the project's
    ///    `intersheets_ref_show` says when it gives it, else as stored.
    ///  * A net class's colour, like an item's own, is used only with the
    ///    stylesheet's `drawing.itemColours` (on by default, as native plots
    ///    always use both; turning it off is ours, like a monochrome plot).
    ///
    /// Where we depart from the documents on purpose:
    ///
    ///  * A local, hierarchical or global label lying along a wire, bus or
    ///    symbol's pin (linesUnderLabel(); "wire" here is any) stands above a horizontal wire when its text is
    ///    justified to the bottom, hangs below it for the top and lies over it
    ///    for the centre; or is left of a vertical one, right of it or over it
    ///    when justified left, right or to the centre (its vertical
    ///    justification then changing nothing).  Justified left, it extends
    ///    right or up from its anchor; justified right, left or down.
    ///    Beside the wire, a hierarchical label's flag is turned to point at
    ///    it, its text beside the flag as near the wire as a local label's; a
    ///    global label's frame has a pointer to the anchor, by the start of
    ///    its text, its end or, justified to the centre, the frame's middle.
    ///    A local label is its text alone, centred on its anchor when
    ///    justified to the centre.
    ///    A global label, and any other over the wire, has a
    ///    background 60% opaque.  These labels come after the no-connect
    ///    flags, down the page, so that each covers the wires and labels
    ///    above it.
    ///  * A label (of any kind) or sheet pin whose effects say `hide yes`
    ///    draws nothing: no text, flag, frame, stem, mark or field.  It still
    ///    connects, and a hidden global label still counts in intersheet
    ///    references.  KiCad ignores the flag on labels and plots sheet pins
    ///    in full; the stylesheet's schematic::KiCadQuirk::VisibleHiddenLabels
    ///    does the same.
    ///
    /// With `connectivity` (of the hierarchy `pages` are of), a wire, bus or
    /// bus entry with no width, colour or style of its own (a style of
    /// `default`) takes its net class's (`bus_width` for a bus, `wire_width`
    /// otherwise, `schematic_color`, `line_style`), a bus entry through its
    /// wire side; a junction with no colour of its own, and the text (not
    /// the flag) of a label or sheet pin with none, take the class's colour,
    /// a junction touching a bus falling back on `bus_junction`.  A junction
    /// is at least 1.7 times its class's wire width across (truncated to
    /// internal units, its radius at least one), unless its diameter is one
    /// unit.  The project's `net_colors` are not used.  Without it they
    /// take their kind's.
    ///
    /// When `marks` is given, each symbol drawn that is not a power symbol,
    /// each label drawn but a directive label, and each sheet pin drawn is
    /// added to it, in the order drawn.
    ///
    /// With `only`, the items at those indices alone are drawn, as they are
    /// among the others (but that only those drawn count as overlapping).
    ///
    /// Fails when a symbol cannot be resolved, an image decoded or text laid
    /// out.
    [[nodiscard]] Result<std::vector<DrawnPage::Operation>> drawSchematicItems(const std::vector<SchematicPage>& pages, std::size_t index,
                                                                             const Environment& environment, ImageSet& images,
                                                                             PageMarks* marks = nullptr,
                                                                             const schematic::Connectivity* connectivity = nullptr,
                                                                             const std::set<std::size_t>* only = nullptr);

    /// A straight line of a page that labels may stand on: a segment of a
    /// wire or bus, or a shown pin of a symbol, from its connecting end to its
    /// body.
    struct ConnectedLine {
        Point2d start;
        Point2d end;
        /// Which of the document's items it is of, and the wire, if it is one's.
        std::size_t item = 0;
        const schematic::WireItem* wire = nullptr;
    };

    /// The lines of `item`, item `index` of `document` or one to be: a symbol
    /// is as `document` defines it, on the use of its sheet at `sheetPath`.
    [[nodiscard]] std::vector<ConnectedLine> connectedLines(const schematic::Item& item, std::size_t index, const Schematic& document,
                                                            std::string_view sheetPath);
    /// Those of all its items.
    [[nodiscard]] std::vector<ConnectedLine> connectedLines(const Schematic& document, std::string_view sheetPath);

    /// Those of `lines` that `label`, a local, global or hierarchical one,
    /// lies along: that pass through its anchor and run on beneath its text.
    /// None for a label of another kind, or one at the end of a wire or pin
    /// reading away from it.
    [[nodiscard]] std::vector<ConnectedLine> linesUnderLabel(const std::vector<ConnectedLine>& lines, const schematic::TextItem& label);

    /// Whether wires and buses hop over those they cross, as `environment`'s
    /// stylesheet and project have them.
    [[nodiscard]] bool wiresHop(const Environment& environment);

    /// Where `wire`, a wire or bus, hops over the wires and buses among
    /// `others` when wires hop (wiresHop()): segment by segment, in order
    /// along it.  None for one with an arc, which is drawn without hops.
    [[nodiscard]] std::vector<geo::Point2d> wireHops(const schematic::WireItem& wire, const std::vector<schematic::Item>& others);

    /// The project `root` is a top-level sheet of drawn as pages: one for each
    /// use of a sheet (a sheet used twice gives two), in schematicPages() order.
    /// Each page shows its own use's references, values and
    /// page values (drawSchematicItems()) and is:
    ///
    ///  * the size of its document's paper (paperSize()), at full size, its
    ///    drawing coordinates the paper's millimetres (as they are with
    ///    `drawing.transform` left at the identity);
    ///  * named by its sheet's instance path (SchematicSheet::path), which
    ///    is unique, for links and a PDF's destinations;
    ///  * titled by its human-readable sheet path (SchematicPage::sheetPath);
    ///  * linked to from its sheet symbol's box on its parent's page.
    ///
    /// A hierarchical label leads, when clicked, to its parent page, and a
    /// sheet pin to the child page its sheet places; local and global labels
    /// lead nowhere.  Each target is a place (DrawnPage::places) zoomed to it.
    ///
    /// The drawing's outline has an entry for each page, nested as the sheets
    /// are, titled `SHEETNAME (Page PAGE)`, or `Page PAGE` for a sheet with no
    /// name (that of the only top-level sheet, which has none, is `Root`).  Under each are a
    /// `Hierarchical Labels` group and a `Symbols` group (drawSchematicItems()
    /// marks, power symbols excluded), each sorted lexically and zoomed to
    /// the item's exact box, then the pages it places.
    ///
    /// The background is `environment.stylesheet.schematic.background`.
    /// `environment` must show the root (Environment::forSchematic).  Items
    /// are styled by their nets' classes (drawSchematicItems()) as
    /// `connectivity` gives them, which must be of this hierarchy under
    /// `environment`; derived with schematicConnectivity() when not given.
    ///
    /// Fails when a sheet cannot be read (rather than leaving its pages out),
    /// a paper size is unknown, or a page cannot be drawn.
    ///
    /// With `marks`, each page's marks (drawSchematicItems()) are given
    /// there, in page order; a page's operationItems leave out its
    /// worksheet's operations, which come first.
    [[nodiscard]] Result<Drawing> drawSchematic(const Schematic& root, const Environment& environment,
                                                const schematic::Connectivity* connectivity = nullptr,
                                                std::vector<PageMarks>* marks = nullptr);

    /// The worksheet a schematic's pages are drawn on: none when
    /// `environment.stylesheet` draws none; else the project's schematic
    /// drawing sheet when it names one (none for `empty.kicad_wks`) that can be
    /// read; else the stylesheet's.  Fails when the named sheet is there but
    /// cannot be read.
    [[nodiscard]] Result<std::optional<worksheet::Content>> schematicWorksheet(const Environment& environment);

    /// The fonts the text of a schematic is drawn in, each once, for
    /// Font::prepareGlyphs():
    ///
    ///  * the stylesheet's face (`schematic.drawing.font`), which text naming
    ///    no face of its own is set in, when it names one;
    ///  * the worksheet's (schematicWorksheet()), each at the size and pen
    ///    its text is drawn at, before any `maxlen` or `maxheight` narrows it;
    ///  * when `environment.schematic` is set, those naming a face of their
    ///    own in every sheet of its hierarchy: of text, labels, text boxes,
    ///    table cells, sheet pins, and symbols' and sheets' fields.  Text in
    ///    library symbols (pin names, say) is left out.
    ///
    /// Only what each is drawn in is kept: face, size, thickness, bold and
    /// italic.  Fails when the worksheet cannot be read.
    [[nodiscard]] Result<std::vector<Font>> schematicFonts(const Environment& environment);

    /// The scope of the worksheet's text on page `index` of a hierarchy: the
    /// page's (inSheetScope()), with `PAPER` and `KICAD_VERSION`.
    [[nodiscard]] Environment worksheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index);

}  // namespace qicad::detail
