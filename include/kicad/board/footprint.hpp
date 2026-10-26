// Footprints, on a board or in a footprint file.  The conventions of board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint_text.hpp"
#include "kicad/board/footprint_variant.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/image.hpp"
#include "kicad/board/model_3d.hpp"
#include "kicad/board/pad.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/table.hpp"
#include "kicad/board/text.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::board {

    /// `(transform (translate X Y) (rotate DEGREES) (scale SX SY))`.  Child
    /// geometry is in the footprint's own coordinate system.
    struct FootprintTransform {
        Point translate;
        double rotate = 0.0;
        Point scale{1.0, 1.0};

        friend bool operator==(const FootprintTransform&, const FootprintTransform&) = default;
    };

    /// `(unit (name STRING) (pins PAD-NUMBER ...))`: gate-swap metadata.
    struct FootprintUnit {
        std::string name;
        StringList pins;
        Extra extra;

        friend bool operator==(const FootprintUnit&, const FootprintUnit&) = default;
    };

    /// A child of a footprint: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: barcodes, constraints, ...).
    using FootprintItem = std::variant<FootprintProperty, FootprintText, Graphic, TextBox, Table, Image, Dimension, Pad, Zone, Group, Model3D, ExtrudedBody,
                                       FootprintVariant, ReferencePoint, Comment, Unrecognized>;

    /// `(footprint LIB-ID MEMBER ...)`; `module` is accepted as the legacy name.
    struct Footprint {
        std::string lib_id;
        std::optional<std::int64_t> version;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        std::optional<FootprintTransform> transform;
        std::optional<bool> locked;
        std::optional<bool> placed;
        std::optional<std::string> descr;
        std::optional<std::string> tags;
        std::optional<std::string> path;
        std::optional<std::string> sheetname;
        std::optional<std::string> sheetfile;
        /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
        /// read as `exclude_from_pos_files` and `exclude_from_bom`.
        std::optional<StringList> attributes;
        std::optional<StringList> private_layers;
        std::optional<double> height;
        std::optional<StringList> net_tie_pad_groups;
        std::optional<bool> duplicate_pad_numbers_are_jumpers;
        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        std::optional<std::vector<StringList>> jumper_pad_groups;
        std::optional<double> solder_mask_margin;
        std::optional<double> solder_paste_margin;
        std::optional<double> solder_paste_margin_ratio;
        std::optional<double> clearance;
        std::optional<std::int64_t> zone_connect;  ///< As for Pad::zone_connect.
        /// `(component_classes (class NAME) ...)`
        std::optional<StringList> component_classes;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;
        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        std::optional<StringList> stackup;
        /// `(units (unit ...) ...)`
        std::optional<std::vector<FootprintUnit>> units;
        CustomProperties custom_properties;
        std::vector<FootprintItem> items;
        /// Set when the footprint was read in the legacy `at` frame with children
        /// that cannot be mapped into its own frame (text boxes, whose legacy frame
        /// is not specified, and zones with an outline record other than `xy` or
        /// `arc`): those are kept as read, expressed under this placement.  The footprint can then only be
        /// written with this same placement (as `at`), not moved, nor written
        /// into a library without it unless it is the identity.
        std::optional<FootprintTransform> unresolved_frame;

        friend bool operator==(const Footprint&, const Footprint&) = default;
    };

}  // namespace kicad::board
