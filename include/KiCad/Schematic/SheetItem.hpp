// Hierarchical sheets and their pins.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/TextItem.hpp"
#include "KiCad/Item.hpp"

namespace kicad::schematic {

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
    /// `text` holds the text, its placement and its effects (see kicad::Text).
    struct SheetPin : kicad::Item {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.
        std::optional<Uuid> uuid;
        Extra extra;

        /// The smallest axis-aligned box containing the text as placed, from
        /// kicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors), and the stylesheet's prototypes for the pin's shape
        /// (see Stylesheet::sheetPins).  The pin is hit in the text's box or
        /// anywhere inside the shape.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const SheetPin&, const SheetPin&) = default;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.
    struct SheetItem : kicad::Item {
        geometry::RigidTransform at;
        Vector2d size;
        std::optional<bool> excludeFromSimulation;
        std::optional<bool> inBom;
        std::optional<bool> onBoard;
        std::optional<bool> dnp;
        std::optional<bool> fieldsAutoplaced;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        std::optional<Uuid> uuid;
        std::vector<Property> properties;
        std::vector<SheetPin> pins;
        std::vector<InstanceProject<SheetInstance>> instances;
        CustomProperties customProperties;
        Extra extra;

        /// The `Sheetname` and `Sheetfile` property values, if present.
        [[nodiscard]] std::optional<std::string> sheetName() const;
        [[nodiscard]] std::optional<std::string> sheetFile() const;

        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.  Pins and properties are not
        /// included.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const SheetItem&, const SheetItem&) = default;
    };

}  // namespace kicad::schematic
