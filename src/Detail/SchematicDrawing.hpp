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
        /// mirror, then the rotation, then the move to `at`.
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
    ///  2. No-connect flags (the stylesheet's prototype, turned with the flag).
    ///  3. Labels, then sheets: each sheet's box, its pins and its fields.
    ///  4. Symbols (resolveSymbol()): each one's body, pins and fields.
    ///  5. Junctions.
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
    ///  * Labels sit beside their anchor along their direction: a local label
    ///    just above (or left of) its line, a hierarchical label after its
    ///    shape, a global label in a frame running on from its shape round
    ///    the text, a directive label's shape at the end of its stem.  Shapes
    ///    are the stylesheet's sheet-pin prototypes, at 1.4 times the text
    ///    height (ours for directive shapes it lacks).  A sheet pin's name
    ///    lies on the sheet's inner side of it.
    ///  * Pin decorations are ours; inside names lie past the body end by the
    ///    offset with the number over the pin, outside names over the pin
    ///    and numbers under it.
    ///  * A field showing its name reads `NAME: VALUE`.
    ///  * Hatching is 0.5 mm apart, turned with the item.
    ///  * A DNP symbol or sheet (its variant's override winning) is drawn at
    ///    35% opacity, then crossed over its body (a sheet over its box).
    ///  * Wires and buses take no width, colour or style from their net class.
    ///
    /// Fails when a symbol cannot be resolved, an image decoded or text laid
    /// out.
    [[nodiscard]] Result<std::vector<DrawnPage::Operation>> drawSchematicItems(const std::vector<SchematicPage>& pages, std::size_t index,
                                                                             const Environment& environment, ImageSet& images);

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
    ///  * titled by its human-readable sheet path (`/`, `/A/`, ...).
    ///
    /// The background is `environment.stylesheet.schematic.background`.
    /// `environment` must show the root (Environment::forSchematic).
    ///
    /// Fails when a sheet cannot be read (rather than leaving its pages out),
    /// a paper size is unknown, or a page cannot be drawn.
    [[nodiscard]] Result<Drawing> drawSchematic(const Schematic& root, const Environment& environment);

}  // namespace kicad::detail
