// Hierarchical sheets and their pins.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PositionedItem.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/ShapeItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"

namespace kicad::schematic {

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
    /// `text` holds the text and its effects (see kicad::Text); the item's
    /// position is its placement.
    struct SheetPin : kicad::PositionedItem {
    public:
        explicit SheetPin(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.

        friend bool operator==(const SheetPin&, const SheetPin&) = default;

    private:
        /// The smallest axis-aligned box containing the text, from
        /// kicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors), and the stylesheet's prototypes for the pin's shape
        /// (see Stylesheet::sheetPins).  The pin is hit in the text's box or
        /// anywhere inside the shape.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.  The
    /// assembly flags, stroke and fill are required, so are always written.
    struct SheetItem : kicad::PositionedItem {
    public:
        explicit SheetItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        Vector2d size;
        bool excludeFromSimulation = false;
        bool inBom = true;
        bool onBoard = true;
        bool doNotPopulate = false;
        bool fieldsAutoplaced = false;
        Stroke stroke;
        Fill fill;
        std::vector<Property> properties;
        std::vector<SheetPin> pins;
        std::vector<InstanceProject<SheetInstance>> instances;
        CustomProperties customProperties;

        /// The `Sheetname` and `Sheetfile` property values, if present.
        [[nodiscard]] std::optional<std::string> sheetName() const;
        [[nodiscard]] std::optional<std::string> sheetFile() const;

        friend bool operator==(const SheetItem&, const SheetItem&) = default;

    private:
        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.  Pins and properties are not
        /// included.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::schematic
