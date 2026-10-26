// Board design settings of the project file (`board.design_settings`).  The
// conventions of project.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/board_defaults.hpp"

namespace kicad::project {

    /// `board.design_settings.via_dimensions[]`
    struct ViaDimension {
        std::optional<double> diameter;  ///< mm
        std::optional<double> drill;     ///< mm
        Json extra = Json::object();

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.design_settings.diff_pair_dimensions[]`
    struct DiffPairDimension {
        std::optional<double> width;    ///< mm
        std::optional<double> gap;      ///< mm
        std::optional<double> via_gap;  ///< mm
        Json extra = Json::object();

        friend bool operator==(const DiffPairDimension&, const DiffPairDimension&) = default;
    };

    /// `board.design_settings.rules`.  Future rules land in `extra`.
    struct DesignRules {
        /// Members whose names begin with "min_" (except min_resolved_spokes):
        /// millimetre real limits.  Keys must begin with "min_".
        std::map<std::string, double> min_limits;
        std::optional<std::int64_t> min_resolved_spokes;
        std::optional<double> max_error;                        ///< mm
        std::optional<double> solder_mask_clearance;            ///< mm
        std::optional<double> solder_mask_min_width;            ///< mm
        std::optional<double> solder_mask_to_copper_clearance;  ///< mm
        std::optional<double> solder_paste_clearance;           ///< mm
        std::optional<double> solder_paste_margin_ratio;        ///< Dimensionless
        std::optional<bool> use_height_for_length_calcs;
        Json extra = Json::object();

        friend bool operator==(const DesignRules&, const DesignRules&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        std::optional<bool> td_onpthpad;
        std::optional<bool> td_onsmdpad;
        std::optional<bool> td_ontrackend;
        std::optional<bool> td_onvia;
        std::optional<bool> td_onroundshapesonly;
        std::optional<bool> td_allow_use_two_tracks;
        std::optional<bool> td_on_pad_in_zone;
        std::optional<std::int64_t> td_curve_segcount;
        std::optional<double> td_height_ratio;
        std::optional<double> td_length_ratio;
        std::optional<double> td_maxheight;
        std::optional<double> td_maxlen;
        std::optional<double> td_width_to_size_filter_ratio;
        std::optional<std::string> td_target_name;
        Json extra = Json::object();

        friend bool operator==(const TeardropOptions&, const TeardropOptions&) = default;
    };

    struct TuningPatternDefaults {
        std::optional<double> spacing;        ///< mm
        std::optional<double> min_amplitude;  ///< mm
        std::optional<double> max_amplitude;  ///< mm
        std::optional<std::int64_t> corner_radius_percentage;
        std::optional<std::int64_t> corner_style;
        std::optional<bool> single_sided;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternDefaults&, const TuningPatternDefaults&) = default;
    };

    struct TuningPatternSettings {
        std::optional<TuningPatternDefaults> single_track_defaults;
        std::optional<TuningPatternDefaults> diff_pair_defaults;
        std::optional<TuningPatternDefaults> diff_pair_skew_defaults;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// `board.design_settings`
    struct DesignSettings {
        std::optional<Meta> meta;
        std::optional<std::vector<double>> track_widths;  ///< mm
        std::optional<std::vector<ViaDimension>> via_dimensions;
        std::optional<std::vector<DiffPairDimension>> diff_pair_dimensions;
        std::optional<Json> drc_exclusions;  ///< Legacy data; retained verbatim.
        std::optional<std::map<std::string, Severity>> rule_severities;
        std::optional<DesignRules> rules;
        std::optional<BoardDefaults> defaults;
        std::optional<std::vector<TeardropOptions>> teardrop_options;
        std::optional<std::vector<TeardropOptions>> teardrop_parameters;
        std::optional<TuningPatternSettings> tuning_pattern_settings;
        Json extra = Json::object();

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

}  // namespace kicad::project
