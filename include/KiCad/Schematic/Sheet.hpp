// Hierarchical sheets and their pins.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/Graphic.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/Text.hpp"

namespace kicad::schematic {

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
    /// `text` holds the text, its placement and its effects (see kicad::Text).
    struct SheetPin {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.
        std::optional<Uuid> uuid;
        Extra extra;

        /// The smallest axis-aligned box containing the text as placed, from
        /// kicad::Text::measure (which see for `fontPaths`, `useSystemFonts`
        /// and the errors).
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const std::vector<std::filesystem::path>& fontPaths = {}, bool useSystemFonts = true) const;

        friend bool operator==(const SheetPin&, const SheetPin&) = default;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.
    struct Sheet {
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
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Sheet&, const Sheet&) = default;
    };

}  // namespace kicad::schematic
