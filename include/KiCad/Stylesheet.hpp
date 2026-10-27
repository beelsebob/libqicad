// The drawings a document's format does not store but its items are drawn
// with, such as a no-connect flag's cross.
#pragma once

#include <map>
#include <vector>

#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"

namespace kicad {

    /// Prototype graphics for items whose shape the file leaves to the
    /// program drawing it.  Each prototype is drawn in the item's own frame,
    /// as the item's member docs describe, and then placed with the item.
    ///
    /// The defaults are this library's own choice (the file formats do not
    /// describe these drawings); replace them to match another program.
    struct Stylesheet {
        /// A no-connect flag, in millimetres about the flag's position before
        /// it is turned by the flag's angle.  By default a cross 1.2 mm across.
        std::vector<schematic::GraphicItem> noConnect;
        /// A sheet pin's shape by its LabelShape, in units of the pin's text
        /// height, in the frame of the pin text's placement: the pin's
        /// position at the origin and x along the text's angle.  By default
        /// each shape spans x from 0 to 1 and y from -0.5 to 0.5: an arrow
        /// pointing toward the origin for input, away from it for output, a
        /// point at each end for bidirectional and tri-state, and a square for
        /// passive.
        std::map<schematic::LabelShape, std::vector<schematic::GraphicItem>> sheetPins;

        /// The defaults described above.
        Stylesheet();

        friend bool operator==(const Stylesheet&, const Stylesheet&) = default;
    };

}  // namespace kicad
