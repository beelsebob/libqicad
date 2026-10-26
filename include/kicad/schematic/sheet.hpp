// Hierarchical sheets and their pins.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/instances.hpp"
#include "kicad/schematic/property.hpp"
#include "kicad/schematic/text.hpp"

namespace kicad {

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
    struct SchSheetPin {
        std::string text;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.
        Placement at;
        std::optional<Uuid> uuid;
        std::optional<Effects> effects;
        Extra extra;

        friend bool operator==(const SchSheetPin&, const SchSheetPin&) = default;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.
    struct SchSheet {
        Placement at;
        Size size;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> dnp;
        std::optional<bool> fields_autoplaced;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<Uuid> uuid;
        std::vector<SchProperty> properties;
        std::vector<SchSheetPin> pins;
        std::optional<std::vector<InstanceProject<SheetInstance>>> instances;
        CustomProperties custom_properties;
        Extra extra;

        /// The `Sheetname` and `Sheetfile` property values, if present.
        [[nodiscard]] std::optional<std::string> sheet_name() const;
        [[nodiscard]] std::optional<std::string> sheet_file() const;

        friend bool operator==(const SchSheet&, const SchSheet&) = default;
    };

}  // namespace kicad
