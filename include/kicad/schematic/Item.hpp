// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <variant>

#include "kicad/Unrecognized.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/Graphic.hpp"
#include "kicad/schematic/Image.hpp"
#include "kicad/schematic/RuleArea.hpp"
#include "kicad/schematic/Sheet.hpp"
#include "kicad/schematic/SymbolInstance.hpp"
#include "kicad/schematic/Table.hpp"
#include "kicad/schematic/Text.hpp"
#include "kicad/schematic/connectivity.hpp"

namespace kicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using Item = std::variant<SymbolInstance, Wire, Graphic, Junction, NoConnect, BusEntry, Text, TextBox, Table, Image, RuleArea, Sheet, Group, BusAlias,
                              NetChain, Comment, Unrecognized>;

}  // namespace kicad::schematic
