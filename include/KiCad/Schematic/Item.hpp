// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <variant>

#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/Connectivity.hpp"
#include "KiCad/Schematic/Graphic.hpp"
#include "KiCad/Schematic/Image.hpp"
#include "KiCad/Schematic/RuleArea.hpp"
#include "KiCad/Schematic/Sheet.hpp"
#include "KiCad/Schematic/SymbolInstance.hpp"
#include "KiCad/Schematic/Table.hpp"
#include "KiCad/Schematic/Text.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using Item = std::variant<SymbolInstance, Wire, Graphic, Junction, NoConnect, BusEntry, TextItem, TextBoxItem, Table, Image, RuleArea, Sheet, Group,
                              BusAlias, NetChain, Comment, Unrecognized>;

}  // namespace kicad::schematic
