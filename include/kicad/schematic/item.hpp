// The top-level objects of a schematic.  The conventions of schematic.hpp apply.
#pragma once

#include <variant>

#include "kicad/drawing.hpp"
#include "kicad/schematic/connectivity.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/image.hpp"
#include "kicad/schematic/rule_area.hpp"
#include "kicad/schematic/sheet.hpp"
#include "kicad/schematic/symbol_instance.hpp"
#include "kicad/schematic/table.hpp"
#include "kicad/schematic/text.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using Item = std::variant<SymbolInstance, Wire, Graphic, Junction, NoConnect, BusEntry, Text, TextBox, Table, Image, RuleArea, Sheet, Group, BusAlias,
                              NetChain, Comment, Unrecognized>;

}  // namespace kicad::schematic
