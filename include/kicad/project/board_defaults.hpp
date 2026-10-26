// Default item properties of the project file's board design settings
// (`board.design_settings.defaults`).  The conventions of project.hpp apply.
#pragma once

#include <map>
#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad::project {

    /// An object whose members are all scalars (numbers or booleans), used where
    /// the specification gives value kinds but not member names.
    struct ScalarGroup {
        std::map<std::string, Scalar> values;
        Json extra = Json::object();

        friend bool operator==(const ScalarGroup&, const ScalarGroup&) = default;
    };

    /// `board.design_settings.defaults.pads`
    struct PadDefaults {
        std::optional<double> width;   ///< mm
        std::optional<double> height;  ///< mm
        std::optional<double> drill;   ///< mm
        Json extra = Json::object();

        friend bool operator==(const PadDefaults&, const PadDefaults&) = default;
    };

    /// Text defaults for one layer class, stored flat in `defaults` as
    /// `<layer>_text_size_h`, `<layer>_text_size_v`, `<layer>_text_thickness`,
    /// `<layer>_text_italic` and `<layer>_text_upright`.
    struct TextDefaults {
        std::optional<double> size_h;     ///< mm
        std::optional<double> size_v;     ///< mm
        std::optional<double> thickness;  ///< mm
        std::optional<bool> italic;
        std::optional<bool> upright;

        friend bool operator==(const TextDefaults&, const TextDefaults&) = default;
    };

    /// `board.design_settings.defaults`.  The members of `zones` and
    /// `dimensions` are not individually named by the specification.
    struct BoardDefaults {
        std::optional<double> board_outline_line_width;  ///< mm
        std::optional<double> copper_line_width;         ///< mm
        std::optional<double> courtyard_line_width;      ///< mm
        std::optional<double> fab_line_width;            ///< mm
        std::optional<double> other_line_width;          ///< mm
        std::optional<double> silk_line_width;           ///< mm
        TextDefaults copper_text;                        ///< JSON: copper_text_*
        TextDefaults fab_text;                           ///< JSON: fab_text_*
        TextDefaults other_text;                         ///< JSON: other_text_*
        TextDefaults silk_text;                          ///< JSON: silk_text_*
        std::optional<bool> apply_defaults_to_fp_fields;
        std::optional<bool> apply_defaults_to_fp_text;
        std::optional<bool> apply_defaults_to_fp_shapes;
        std::optional<bool> apply_defaults_to_fp_dimensions;
        std::optional<bool> apply_defaults_to_fp_barcodes;
        std::optional<PadDefaults> pads;
        std::optional<ScalarGroup> zones;       ///< Reals, integer and boolean choices.
        std::optional<ScalarGroup> dimensions;  ///< Integer formats, booleans and lengths.
        Json extra = Json::object();

        friend bool operator==(const BoardDefaults&, const BoardDefaults&) = default;
    };

}  // namespace kicad::project
