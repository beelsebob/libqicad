// Data model of the KiCad worksheet (drawing sheet) file (`*.kicad_wks`): the
// page border, title-block graphics, text and logos drawn around schematics
// and boards.  It does not define the paper size: the consuming document
// supplies it, and the title-block values its text refers to.
//
// Conventions:
//  * Distances, coordinates, text sizes, margins and widths are millimetres;
//    angles are degrees.  X increases to the right and Y downward.
//  * Items keep their drawing order.  An unknown root child (read leniently)
//    is kept verbatim among the items; an unknown member of a typed item or
//    of the setup is kept in its `extra`.  Kept material is written back
//    as it is by lenient writing and refused by strict writing.
//  * Comments in the source text are not worksheet data: they are dropped
//    when reading and never written.
//  * A member given more than once is compatibility input: the last value
//    wins (font and justification records, and setup records anywhere in the
//    root, are applied in order on top of each other).
//  * Legacy input (the `page_layout` root, read as version 0, and the
//    `drawing_sheet` root) is converted: text older than
//    wks_versions::first_versioned has its paired-tilde overbars and percent
//    substitutions converted, and hexadecimal `pngdata` bitmaps are decoded.
//    Writing always produces the current `kicad_wks` form.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/sexpr.hpp"
#include "kicad/worksheet/coordinate.hpp"
#include "kicad/worksheet/item_base.hpp"
#include "kicad/worksheet/setup.hpp"
#include "kicad/worksheet/shapes.hpp"
#include "kicad/worksheet/text.hpp"
#include "kicad/worksheet/versions.hpp"

namespace kicad {

    /// A typed item, or (when read leniently) an unknown root child kept as it is.
    using WorksheetItem = std::variant<WorksheetLine, WorksheetRect, WorksheetPolygon, WorksheetBitmap, WorksheetText, sexpr::Node>;

    /// A whole `.kicad_wks` document.
    struct Worksheet {
        /// The root it was read from (always written as `kicad_wks`).
        WorksheetRoot root = WorksheetRoot::KicadWks;
        /// The declared version (0 for `page_layout`); always written as
        /// wks_versions::current.
        std::int64_t version = wks_versions::current;
        /// The producer recorded in the file read.  A writer must identify
        /// itself, so "kicad_rw" and this library's version are always written.
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        WorksheetSetup setup;
        std::vector<WorksheetItem> items;

        /// An empty worksheet with the default setup.
        [[nodiscard]] static Worksheet make_new();

        friend bool operator==(const Worksheet&, const Worksheet&) = default;
    };

}  // namespace kicad
