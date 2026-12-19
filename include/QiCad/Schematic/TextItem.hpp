/// @file
/// Schematic text, labels and text boxes.  The conventions of Schematic.hpp
/// apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"

namespace qicad::schematic {

    /// What a text item is: plain text, or a label of some kind.
    enum class TextKind {
        Text,               ///< `text`: plain text.
        Label,              ///< `label`: a label of its own sheet.
        GlobalLabel,        ///< `global_label`: a label of the whole design.
        HierarchicalLabel,  ///< `hierarchical_label`: a label joined to a pin of the sheet's symbol.
        DirectiveLabel      ///< A label that gives a net its settings, not a name.
    };

    /// Label and sheet-pin shapes.  Sheet pins use the first five; global,
    /// hierarchical and directive labels also accept Dot..Rectangle.
    enum class LabelShape {
        Input,          ///< `input`.
        Output,         ///< `output`.
        Bidirectional,  ///< `bidirectional`.
        TriState,       ///< `tri_state`.
        Passive,        ///< `passive`.
        Dot,            ///< `dot`.
        Round,          ///< `round`.
        Diamond,        ///< `diamond`.
        Rectangle       ///< `rectangle`.
    };

    /// `text` and the labels: `(KIND "TEXT" ...)`.  `text` holds the text and
    /// its effects (see qicad::Text); the item's position is its `(at X Y
    /// ANGLE)` placement (required, with an angle).  Label angles must be cardinal when written.  Text from files before 20210606
    /// has its `~TEXT~` overbars converted to `~{TEXT}`.
    ///
    /// In a library symbol (in a symbol library, or cached in a schematic's
    /// `lib_symbols`) the angle of a `text` is stored in tenths of a degree: it
    /// is read as AngleUnit::TenthsOfDegree, and written in tenths whatever
    /// unit it is held in.  Library text is hidden by `(hide yes)` in its
    /// effects (or a historical bare `hide` there).  Library text carrying `uuid`, `locked`,
    /// `exclude_from_sim`, `fields_autoplaced` or fields is not valid graphic
    /// text and is kept whole, verbatim.
    struct TextItem : qicad::PositionedItem {
    public:
        /// An empty text at `position`.
        explicit TextItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        TextKind kind = TextKind::Text;  ///< What it is.
        /// `(text private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        qicad::Text text;  ///< The text and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        bool excludeFromSimulation = false;    ///< Whether it is left out of simulation.
        std::optional<LabelShape> shape;       ///< Required for global, hierarchical, directive labels.
        std::optional<double> length;          ///< Directive labels.
        std::optional<bool> fieldsAutoplaced;  ///< Whether its fields were placed automatically.
        std::vector<Property> properties;      ///< Label fields.
        CustomProperties customProperties;     ///< Its `custom_property` records.

        /// The outlines of the text's glyphs as placed, from
        /// qicad::Text::polygons (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const Environment& environment) const;

        friend bool operator==(const TextItem&, const TextItem&) = default;

    private:
        /// The box the text fills in its own frame, from
        /// qicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(text_box "TEXT" (exclude_from_sim ..) (at X Y A) (size W H) ...)`.
    /// `text` holds the text and its effects (see qicad::Text); the item's
    /// position is its placement.  Older `(start)`/`(end)` boxes are converted
    /// to `at` (angle 0) and `size` on read.
    struct TextBoxItem : qicad::PositionedItem {
    public:
        /// An empty text box at `position`.
        explicit TextBoxItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        /// `(text_box private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        qicad::Text text;  ///< The text in it and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        bool excludeFromSimulation = false;  ///< Whether it is left out of simulation.
        Vector2d size;                       ///< Its width and height.
        std::optional<Margins> margins;      ///< The space between its edges and its text.
        std::optional<Stroke> stroke;        ///< How its outline is drawn.
        std::optional<Fill> fill;            ///< How it is filled.
        CustomProperties customProperties;   ///< Its `custom_property` records.

        /// The outlines of the text's glyphs, set inside the box: the box less
        /// its margins (none when absent), with the text placed at the edge or
        /// middle its justification names on each axis (centred when absent;
        /// mirrored text starts from the opposite side) and turned with the
        /// box, then outlined by qicad::Text::polygons (which see for
        /// the fonts looked up in `environment` and the errors).  Lines are not
        /// wrapped to the box's width.
        [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const Environment& environment) const;

        friend bool operator==(const TextBoxItem&, const TextBoxItem&) = default;

    private:
        /// The box `size` from the origin of its own frame, widened on every
        /// side by half the stroke width.  The text inside is not measured.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
