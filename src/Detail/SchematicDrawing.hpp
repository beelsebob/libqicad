// A schematic drawn as pages of painting operations: its items, each as the
// format documents describe what it means, in shapes of this library's own.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/Drawing.hpp"
#include "Detail/SchematicText.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
#include "KiCad/Schematic/Symbol.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"

namespace kicad {
    class Schematic;
    class Symbol;
}

namespace kicad::detail {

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
        /// The definition the symbol names, and the one its bodies come from:
        /// the same unless it `extends` another (its root ancestor then).
        const Symbol* definition = nullptr;
        const Symbol* artwork = nullptr;
        /// The unit and body style selected.
        std::int64_t unit = 1;
        std::int64_t bodyStyle = 1;
        /// The selected bodies' items other than pins, in document order.
        std::vector<const schematic::SymbolBodyItem*> items;
        /// The selected bodies' pins, in document order.
        std::vector<ResolvedPin> pins;
        /// `pin_names` and `pin_numbers`, from the nearest of the definition
        /// and its ancestors that has them.
        const schematic::PinNames* pinNames = nullptr;
        const schematic::PinNumbers* pinNumbers = nullptr;
        /// Library coordinates (y up) to schematic coordinates (y down): the
        /// rotation, then the mirror in page axes about the anchor, then the
        /// move to `at` (our order; see resolveSymbol()).
        geo::Matrix3x3d matrix;
    };

    /// `symbol`, placed in `schematic` and drawn on the use of its sheet whose
    /// instance path is `sheetPath`, resolved for drawing.
    ///
    /// Its unit is the one its `instances` record for `sheetPath` (in any
    /// project), else its own `unit`, else 1; the format does not say which of
    /// the two wins, so this is our convention.  A body style that is absent or
    /// below 1 is 1 (style 0 means "every style" only on library items, so we
    /// take it as the normal style on a placed symbol).  Bodies whose names do
    /// not encode a unit and style are left out.
    ///
    /// A definition that `extends` another takes its bodies, `pin_names` and
    /// `pin_numbers` from its ancestors.  A parent is found under the id
    /// `extends` gives, else under that id with the child's library prefix
    /// (`Lib:`), since library `extends` names are local; also our convention.
    ///
    /// Fails with ErrorCode::InvalidValue when the definition, or an ancestor,
    /// is not in the schematic's cache, or the ancestry is circular.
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
    /// resolved) and the extent of its shape and text, in drawing
    /// coordinates.
    struct LabelMark {
        schematic::TextKind kind = schematic::TextKind::Label;
        std::string text;
        geo::Box2d box;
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
    };

    /// The operations that draw the items of `pages[index]` (see
    /// schematicPages()) in `environment.stylesheet.schematic`'s styles,
    /// mapped by its `drawing.transform`.  `environment` must show the root
    /// (Environment::forSchematic), so that text is shown with the page's,
    /// sheet's and symbol's values (inSheetScope(), inSymbolScope()).
    ///
    /// The order of the passes is our convention; the format documents only
    /// that images come first and stored junctions last:
    ///
    ///  1. Graphics: images (drawImage()), wires and buses, bus entries,
    ///     shapes, free text, text boxes, tables and rule areas.
    ///  2. Labels, then sheets: each sheet's box, its pins and its fields.
    ///  3. Symbols (resolveSymbol()): each one's body, pins and fields.
    ///  4. Junctions.
    ///  5. No-connect flags (the stylesheet's prototype, turned with the
    ///     flag), over the wires, pins and symbols they mark.
    ///  6. Overlays: a cross over each DNP symbol's body.
    ///
    /// Within a pass items go in document order.  An item's own stroke width,
    /// colour and fill win over its kind's style (SchematicStyles::colour());
    /// a width of 0 is the style's, and a negative one draws no stroke.  Each
    /// text is drawn as filled glyphs with its searchable lines over them.
    ///
    /// Our conventions, where the format leaves the drawing to its program:
    ///
    ///  * Text, fields and pin text are turned to read left to right or
    ///    bottom to top, never mirrored, their justification following so they
    ///    cover the same side of their anchor.  A symbol's fields turn with its
    ///    rotation and mirror, from their stored places.
    ///  * Text with no size is 1.27 mm; a pin with no length 2.54 mm; a
    ///    symbol with no `pin_names` has its names inside at 0.5 mm; a junction
    ///    with no diameter is 0.9 mm across; a directive label with no length
    ///    has a 2.54 mm stem.
    ///  * Text with no face of its own is set in the stylesheet's
    ///    `drawing.font`, where that face is found.
    ///  * Label and sheet-pin text shows the name escapes (`{slash}` and the
    ///    others the symbol library directory format lists) as the characters
    ///    they stand for.
    ///  * Labels sit beside their anchor along their direction: a local label
    ///    just above (or left of) its line, a hierarchical label after its
    ///    shape, a global label in one outline round its text as drawn
    ///    (pointed at the anchor for input, at the far end for output, at both
    ///    for bidirectional and tri-state, square otherwise), a directive
    ///    label's shape at the end of its stem.  Shapes are the stylesheet's
    ///    sheet-pin prototypes, at 1.4 times the text height (ours for
    ///    directive shapes it lacks).  A sheet pin's shape lies inside the
    ///    sheet against its edge, facing out, with its name inside it.
    ///  * Pin decorations are ours; inside names lie past the body end by the
    ///    offset with the number over the pin, outside names over the pin
    ///    and numbers under it.
    ///  * A field showing its name reads `NAME: VALUE`.
    ///  * Hatching is 0.5 mm apart, turned with the item.
    ///  * A DNP symbol or sheet (its variant's override winning) is drawn at
    ///    35% opacity, then crossed over its body (a sheet over its box).
    ///  * Wires and buses take no width, colour or style from their net class.
    ///
    /// When `marks` is given, each symbol drawn whose reference does not
    /// start with `#` (power and other virtual symbols; our convention),
    /// each label but a directive label, and each sheet pin is added to it,
    /// in document order.
    ///
    /// Fails when a symbol cannot be resolved, an image decoded or text laid
    /// out.
    [[nodiscard]] Result<std::vector<DrawnPage::Operation>> drawSchematicItems(const std::vector<SchematicPage>& pages, std::size_t index,
                                                                             const Environment& environment, ImageSet& images,
                                                                             PageMarks* marks = nullptr);

    /// The hierarchy with `root` as its root drawn as pages: one for each use
    /// of a sheet (a sheet used twice gives two), in schematicPages() order,
    /// the root first.  Each page shows its own use's references, values and
    /// page values (drawSchematicItems()) and is:
    ///
    ///  * the size of its document's paper (paperSize()), at full size, its
    ///    drawing coordinates the paper's millimetres (as they are with
    ///    `drawing.transform` left at the identity);
    ///  * named by its sheet's instance path (SchematicSheet::path), which
    ///    is unique, for links and a PDF's destinations;
    ///  * titled by its human-readable sheet path (`/`, `/A/`, ...);
    ///  * linked to from its sheet symbol's box on its parent's page.
    ///
    /// Labels lead elsewhere when clicked (our convention): a local label
    /// to the next local label with the same text on its page, a global
    /// label to the next with the same text in the hierarchy (pages in
    /// order, then document order), each wrapping round to the first; a
    /// hierarchical label to the pin of the same name on the sheet symbol
    /// placing its page, and that pin to the first such label.  A label
    /// alone in its group leads nowhere.  Each target is a place
    /// (DrawnPage::places) zoomed to it.
    ///
    /// The drawing's outline (our convention) has an entry for each page,
    /// nested as the sheets are: the root's titled by the root file's name
    /// (`/` when it has none), a sheet's by its sheet name.  Under each are
    /// the pages it places, then its symbols (drawSchematicItems() marks),
    /// in natural order of reference (digit runs compared as numbers), each
    /// titled `REFERENCE` or `REFERENCE (VALUE)` and zoomed to its extent
    /// grown by half its size on every side.
    ///
    /// The background is `environment.stylesheet.schematic.background`.
    /// `environment` must show the root (Environment::forSchematic).
    ///
    /// Fails when a sheet cannot be read (rather than leaving its pages out),
    /// a paper size is unknown, or a page cannot be drawn.
    [[nodiscard]] Result<Drawing> drawSchematic(const Schematic& root, const Environment& environment);

}  // namespace kicad::detail
