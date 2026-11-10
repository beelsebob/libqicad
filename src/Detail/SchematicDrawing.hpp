// A schematic drawn as pages of painting operations: its items, each as the
// format documents describe what it means, in shapes of this library's own.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/Drawing.hpp"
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

}  // namespace kicad::detail
