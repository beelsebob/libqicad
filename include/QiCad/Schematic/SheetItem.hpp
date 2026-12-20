/// @file
/// Hierarchical sheets and their pins.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"

namespace qicad::schematic {

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...)
    /// [(custom_property "KEY" "VALUE") ...])` on a sheet.  `text` holds the
    /// text and its effects (see qicad::Text); the item's position is its
    /// placement, and the properties belong to this sheet port.
    struct SheetPin : qicad::PositionedItem {
    public:
        /// A pin at `position`.
        explicit SheetPin(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        qicad::Text text;  ///< The pin's name and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.
        CustomProperties customProperties;     ///< Its `custom_property` records.

        friend bool operator==(const SheetPin&, const SheetPin&) = default;

    private:
        /// The smallest axis-aligned box containing the text, from
        /// qicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors), and the stylesheet's prototypes for the pin's shape
        /// (see SchematicStyles::sheetPins).  The pin is hit in the text's box or
        /// anywhere inside the shape.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.  The
    /// assembly flags, stroke and fill are required, so are always written.
    struct SheetItem : qicad::PositionedItem {
    public:
        /// An empty sheet symbol whose top left corner is at `position`.
        explicit SheetItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        Vector2d size;                                          ///< Its width and height.
        bool excludeFromSimulation = false;                     ///< Whether what it holds is left out of simulation.
        bool inBom = true;                                      ///< Whether what it holds is in the bill of materials.
        bool onBoard = true;                                    ///< Whether what it holds is on the board.
        bool doNotPopulate = false;                             ///< Whether what it holds is left unpopulated.
        bool fieldsAutoplaced = false;                          ///< Whether its fields were placed automatically.
        Stroke stroke;                                          ///< How its outline is drawn.
        Fill fill;                                              ///< How it is filled.
        std::vector<Property> properties;                       ///< Its fields, the sheet's name and file among them.
        std::vector<SheetPin> pins;                             ///< Its pins.
        std::vector<InstanceProject<SheetInstance>> instances;  ///< Its page numbers, for each project.
        CustomProperties customProperties;                      ///< Its `custom_property` records.

        /// The `Sheetname` and `Sheetfile` property values, if present.
        [[nodiscard]] std::optional<std::string> sheetName() const;
        /// The `Sheetfile` property's value, if present.
        [[nodiscard]] std::optional<std::string> sheetFile() const;

        friend bool operator==(const SheetItem&, const SheetItem&) = default;

    private:
        /// The box from the position to the position plus `size`, widened on
        /// every side by half the stroke width.  Pins and properties are not
        /// included.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
