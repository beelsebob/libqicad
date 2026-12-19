/// @file
/// Board design settings of the project file (`board.designSettings`).  The
/// conventions of Project.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project/BoardDefaults.hpp"

namespace qicad::project {

    /// `board.designSettings.via_dimensions[]`
    struct ViaDimension {
        std::optional<double> diameter;  ///< mm
        std::optional<double> drill;     ///< mm
        Json extra = Json::object();     ///< Members this library does not type, kept as read.

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.designSettings.diff_pair_dimensions[]`
    struct DifferentialPairDimension {
        std::optional<double> width;   ///< mm
        std::optional<double> gap;     ///< mm
        std::optional<double> viaGap;  ///< mm
        Json extra = Json::object();   ///< Members this library does not type, kept as read.

        friend bool operator==(const DifferentialPairDimension&, const DifferentialPairDimension&) = default;
    };

    /// `board.designSettings.rules`.  Future rules land in `extra`.
    struct DesignRules {
        /// Members whose names begin with "min_" (except min_resolved_spokes):
        /// millimetre real limits.  Keys must begin with "min_".
        std::map<std::string, double> minLimits;
        std::optional<std::int64_t> minResolvedSpokes;      ///< `min_resolved_spokes`: the fewest spokes a thermal relief may have.
        std::optional<double> maxError;                     ///< mm
        std::optional<double> solderMaskClearance;          ///< mm
        std::optional<double> solderMaskMinWidth;           ///< mm
        std::optional<double> solderMaskToCopperClearance;  ///< mm
        std::optional<double> solderPasteClearance;         ///< mm
        std::optional<double> solderPasteMarginRatio;       ///< Dimensionless
        /// `use_height_for_length_calcs`: whether a length counts the height of the vias on the way.
        std::optional<bool> useHeightForLengthCalculations;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const DesignRules&, const DesignRules&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        std::optional<bool> onPthPad;                   ///< `td_onpthpad`: whether through-hole pads get teardrops.
        std::optional<bool> onSmdPad;                   ///< `td_onsmdpad`: whether surface-mount pads get teardrops.
        std::optional<bool> onTrackEnd;                 ///< `td_ontrackend`: whether track ends get teardrops.
        std::optional<bool> onVia;                      ///< `td_onvia`: whether vias get teardrops.
        std::optional<bool> onRoundShapesOnly;          ///< `td_onroundshapesonly`: whether only round shapes get teardrops.
        std::optional<bool> allowUseTwoTracks;          ///< `td_allow_use_two_tracks`: whether a teardrop may run on into a second track.
        std::optional<bool> onPadInZone;                ///< `td_on_pad_in_zone`: whether pads a zone connects to get teardrops.
        std::optional<std::int64_t> curveSegmentCount;  ///< `td_curve_segcount`: how many segments a curved side has.
        std::optional<double> heightRatio;              ///< `td_height_ratio`: how wide a teardrop is, as a part of the size of what it widens into.
        std::optional<double> lengthRatio;              ///< `td_length_ratio`: how long a teardrop is, as a part of the size of what it widens into.
        std::optional<double> maxHeight;                ///< `td_maxheight`: the widest a teardrop may be, in mm.
        std::optional<double> maxLength;                ///< `td_maxlen`: the longest a teardrop may be, in mm.
        /// `td_width_to_size_filter_ratio`: how wide a track may be, as a part of the size of what it
        /// meets, and still get one.
        std::optional<double> widthToSizeFilterRatio;
        /// `td_target_name`: what the entry is for: `td_round_shape`, `td_rect_shape` or
        /// `td_track_end`.
        std::optional<std::string> targetName;
        std::optional<bool> enabled;  ///< `td_enabled`, read from 10.0.7 under the same schema.
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const TeardropOptions&, const TeardropOptions&) = default;
    };

    /// What a new tuning pattern of one kind is.
    struct TuningPatternDefaults {
        std::optional<double> spacing;                       ///< mm
        std::optional<double> minAmplitude;                  ///< mm
        std::optional<double> maxAmplitude;                  ///< mm
        std::optional<std::int64_t> cornerRadiusPercentage;  ///< `corner_radius_percentage`: how round its corners are, as a percentage.
        std::optional<std::int64_t> cornerStyle;             ///< `corner_style`: the code of how its corners are drawn.
        std::optional<bool> singleSided;                     ///< `single_sided`: whether it meanders to one side alone.
        Json extra = Json::object();                         ///< Members this library does not type, kept as read.

        friend bool operator==(const TuningPatternDefaults&, const TuningPatternDefaults&) = default;
    };

    /// `tuning_pattern_settings`: what a new tuning pattern is.
    struct TuningPatternSettings {
        std::optional<TuningPatternDefaults> singleTrackDefaults;       ///< `single_track_defaults`: for the length of one track.
        std::optional<TuningPatternDefaults> differentialPairDefaults;  ///< `diff_pair_defaults`: for the length of a differential pair.
        /// `diff_pair_skew_defaults`: for the skew within a differential pair.
        std::optional<TuningPatternDefaults> differentialPairSkewDefaults;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// `board.designSettings`
    struct DesignSettings {
        std::optional<Metadata> metadata;         ///< `meta`: the version of the schema it is in.
        std::vector<double> trackWidths;          ///< mm
        std::vector<ViaDimension> viaDimensions;  ///< `via_dimensions`: the via sizes offered for routing.
        /// `diff_pair_dimensions`: the differential pair sizes offered for routing.
        std::vector<DifferentialPairDimension> differentialPairDimensions;
        /// `drc_exclusions`, as objects (see drc::decodeExclusion()).  Reading turns
        /// a valid legacy entry into one, and keeps any other as it is.
        std::optional<Json> drcExclusions;
        /// `rule_severities`: the severity of each design rule check, by its identifier.
        std::optional<std::map<std::string, Severity>> ruleSeverities;
        std::optional<DesignRules> rules;                             ///< `rules`: the limits that apply where no custom rule does.
        std::optional<BoardDefaults> defaults;                        ///< `defaults`: what new items are.
        std::optional<std::vector<TeardropOptions>> teardropOptions;  ///< `teardrop_options`: which items get teardrops.
        /// `teardrop_parameters`: the size of the teardrops of each kind of target.
        std::optional<std::vector<TeardropOptions>> teardropParameters;
        std::optional<TuningPatternSettings> tuningPatternSettings;  ///< `tuning_pattern_settings`: what a new tuning pattern is.
        /// `zones_allow_external_fillets`, false by default: whether zone corner
        /// smoothing can retain fillets or chamfers at concave corners that
        /// extend beyond the zone outline.  A member of the same name directly
        /// under `board` has no effect; nothing moves it, as moving it into
        /// `design_settings` would activate it.
        std::optional<bool> zonesAllowExternalFillets;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

}  // namespace qicad::project
