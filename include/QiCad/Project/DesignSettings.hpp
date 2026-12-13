// Board design settings of the project file (`board.designSettings`).  The
// conventions of Project.hpp apply.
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
        Json extra = Json::object();

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.designSettings.diff_pair_dimensions[]`
    struct DifferentialPairDimension {
        std::optional<double> width;   ///< mm
        std::optional<double> gap;     ///< mm
        std::optional<double> viaGap;  ///< mm
        Json extra = Json::object();

        friend bool operator==(const DifferentialPairDimension&, const DifferentialPairDimension&) = default;
    };

    /// `board.designSettings.rules`.  Future rules land in `extra`.
    struct DesignRules {
        /// Members whose names begin with "min_" (except min_resolved_spokes):
        /// millimetre real limits.  Keys must begin with "min_".
        std::map<std::string, double> minLimits;
        std::optional<std::int64_t> minResolvedSpokes;
        std::optional<double> maxError;                     ///< mm
        std::optional<double> solderMaskClearance;          ///< mm
        std::optional<double> solderMaskMinWidth;           ///< mm
        std::optional<double> solderMaskToCopperClearance;  ///< mm
        std::optional<double> solderPasteClearance;         ///< mm
        std::optional<double> solderPasteMarginRatio;       ///< Dimensionless
        std::optional<bool> useHeightForLengthCalculations;
        Json extra = Json::object();

        friend bool operator==(const DesignRules&, const DesignRules&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        std::optional<bool> onPthPad;
        std::optional<bool> onSmdPad;
        std::optional<bool> onTrackEnd;
        std::optional<bool> onVia;
        std::optional<bool> onRoundShapesOnly;
        std::optional<bool> allowUseTwoTracks;
        std::optional<bool> onPadInZone;
        std::optional<std::int64_t> curveSegmentCount;
        std::optional<double> heightRatio;
        std::optional<double> lengthRatio;
        std::optional<double> maxHeight;
        std::optional<double> maxLength;
        std::optional<double> widthToSizeFilterRatio;
        std::optional<std::string> targetName;
        std::optional<bool> enabled;  ///< `td_enabled`, read from 10.0.7 under the same schema.
        Json extra = Json::object();

        friend bool operator==(const TeardropOptions&, const TeardropOptions&) = default;
    };

    struct TuningPatternDefaults {
        std::optional<double> spacing;       ///< mm
        std::optional<double> minAmplitude;  ///< mm
        std::optional<double> maxAmplitude;  ///< mm
        std::optional<std::int64_t> cornerRadiusPercentage;
        std::optional<std::int64_t> cornerStyle;
        std::optional<bool> singleSided;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternDefaults&, const TuningPatternDefaults&) = default;
    };

    struct TuningPatternSettings {
        std::optional<TuningPatternDefaults> singleTrackDefaults;
        std::optional<TuningPatternDefaults> differentialPairDefaults;
        std::optional<TuningPatternDefaults> differentialPairSkewDefaults;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// `board.designSettings`
    struct DesignSettings {
        std::optional<Metadata> metadata;
        std::vector<double> trackWidths;  ///< mm
        std::vector<ViaDimension> viaDimensions;
        std::vector<DifferentialPairDimension> differentialPairDimensions;
        /// `drc_exclusions`, as objects (see drc::decodeExclusion()).  Reading turns
        /// a valid legacy entry into one, and keeps any other as it is.
        std::optional<Json> drcExclusions;
        std::optional<std::map<std::string, Severity>> ruleSeverities;
        std::optional<DesignRules> rules;
        std::optional<BoardDefaults> defaults;
        std::optional<std::vector<TeardropOptions>> teardropOptions;
        std::optional<std::vector<TeardropOptions>> teardropParameters;
        std::optional<TuningPatternSettings> tuningPatternSettings;
        /// `zones_allow_external_fillets`, false by default: whether zone corner
        /// smoothing can retain fillets or chamfers at concave corners that
        /// extend beyond the zone outline.  A member of the same name directly
        /// under `board` has no effect; nothing moves it, as moving it into
        /// `design_settings` would activate it.
        std::optional<bool> zonesAllowExternalFillets;
        Json extra = Json::object();

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

}  // namespace qicad::project
