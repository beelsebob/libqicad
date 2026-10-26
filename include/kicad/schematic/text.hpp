// Schematic text, labels and text boxes.  The conventions of schematic.hpp
// apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/property.hpp"

namespace kicad {

    enum class SchTextKind {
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

    /// `text` and the labels: `(KIND "TEXT" ...)`.  Label angles must be
    /// cardinal when written.  Text from files before 20210606 has its `~TEXT~`
    /// overbars converted to `~{TEXT}`.
    ///
    /// In a library symbol (in a symbol library, or cached in a schematic's
    /// `lib_symbols`) the angle of a `text` is stored, and held here, in tenths
    /// of a degree; library text is hidden by `(hide yes)` in its effects (or a
    /// historical bare `hide` there).  Library text carrying `uuid`, `locked`,
    /// `exclude_from_sim`, `fields_autoplaced` or fields is not valid graphic
    /// text and is kept whole, verbatim.
    struct SchText {
        SchTextKind kind = SchTextKind::Text;
        /// `(text private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::string text;
        std::optional<bool> exclude_from_sim;  ///< `text`
        Placement at;                          ///< Required, with an angle.
        std::optional<LabelShape> shape;       ///< Required for global, hierarchical, directive labels.
        std::optional<double> length;          ///< Directive labels.
        std::optional<bool> fields_autoplaced;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::vector<SchProperty> properties;  ///< Label fields.
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchText&, const SchText&) = default;
    };

    /// `(margins LEFT TOP RIGHT BOTTOM)`
    struct Margins {
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;

        friend bool operator==(const Margins&, const Margins&) = default;
    };

    /// `(text_box "TEXT" (exclude_from_sim ..) (at X Y A) (size W H) ...)`.
    /// Older `(start)`/`(end)` boxes are converted to `at` (angle 0) and `size`
    /// on read.
    struct SchTextBox {
        /// `(text_box private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::string text;
        std::optional<bool> exclude_from_sim;
        Placement at;
        Size size;
        std::optional<Margins> margins;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchTextBox&, const SchTextBox&) = default;
    };

}  // namespace kicad
