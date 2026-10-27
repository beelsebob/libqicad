// Schematic text, labels and text boxes.  The conventions of Schematic.hpp
// apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Item.hpp"

namespace kicad::schematic {

    enum class TextKind {
        Text,
        Label,
        GlobalLabel,
        HierarchicalLabel,
        DirectiveLabel
    };

    /// Label and sheet-pin shapes.  Sheet pins use the first five; global,
    /// hierarchical and directive labels also accept Dot..Rectangle.
    enum class LabelShape {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        Dot,
        Round,
        Diamond,
        Rectangle
    };

    /// `text` and the labels: `(KIND "TEXT" ...)`.  `text` holds the text, its
    /// `(at X Y ANGLE)` placement (required, with an angle) and its effects
    /// (see kicad::Text).  Label angles must be cardinal when written.  Text from files before 20210606
    /// has its `~TEXT~` overbars converted to `~{TEXT}`.
    ///
    /// In a library symbol (in a symbol library, or cached in a schematic's
    /// `lib_symbols`) the angle of a `text` is stored in tenths of a degree: it
    /// is read as AngleUnit::TenthsOfDegree, and written in tenths whatever
    /// unit it is held in.  Library text is hidden by `(hide yes)` in its
    /// effects (or a historical bare `hide` there).  Library text carrying `uuid`, `locked`,
    /// `exclude_from_sim`, `fields_autoplaced` or fields is not valid graphic
    /// text and is kept whole, verbatim.
    struct TextItem : kicad::Item {
        TextKind kind = TextKind::Text;
        /// `(text private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> excludeFromSimulation;  ///< `text`
        std::optional<LabelShape> shape;            ///< Required for global, hierarchical, directive labels.
        std::optional<double> length;               ///< Directive labels.
        std::optional<bool> fieldsAutoplaced;
        std::optional<Uuid> uuid;
        std::vector<Property> properties;  ///< Label fields.
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The smallest axis-aligned box containing the text as placed, from
        /// kicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        /// The outlines of the text's glyphs as placed, from
        /// kicad::Text::polygons (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<std::vector<geometry::Polygon2d>> polygons(const Environment& environment) const;

        friend bool operator==(const TextItem&, const TextItem&) = default;
    };

    /// `(text_box "TEXT" (exclude_from_sim ..) (at X Y A) (size W H) ...)`.
    /// `text` holds the text, its placement and its effects (see kicad::Text).
    /// Older `(start)`/`(end)` boxes are converted to `at` (angle 0) and `size`
    /// on read.
    struct TextBoxItem : kicad::Item {
        /// `(text_box private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> excludeFromSimulation;
        Vector2d size;
        std::optional<Margins> margins;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The smallest axis-aligned box containing the box: `size` from the
        /// placement's position, turned about it by its angle, widened on every
        /// side by half the stroke width.  The text inside is not measured.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        /// The outlines of the text's glyphs, set inside the box: the box less
        /// its margins (none when absent), with the text placed at the edge or
        /// middle its justification names on each axis (centred when absent;
        /// mirrored text starts from the opposite side) and turned with the
        /// box, then outlined by kicad::Text::polygons (which see for
        /// the fonts looked up in `environment` and the errors).  Lines are not
        /// wrapped to the box's width.
        [[nodiscard]] Result<std::vector<geometry::Polygon2d>> polygons(const Environment& environment) const;

        friend bool operator==(const TextBoxItem&, const TextBoxItem&) = default;
    };

}  // namespace kicad::schematic
