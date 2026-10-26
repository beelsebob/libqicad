// Board design settings of the project file (`board.designSettings`).  The
// conventions of project.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/boardDefaults.hpp"

namespace kicad::project {

    /// `board.designSettings.via_dimensions[]`
    struct ViaDimension {
        std::optional<double> diameter;  ///< mm
        std::optional<double> drill;     ///< mm
        Json extra = Json::object();

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.designSettings.diff_pair_dimensions[]`
    struct DiffPairDimension {
        std::optional<double> width;   ///< mm
        std::optional<double> gap;     ///< mm
        std::optional<double> viaGap;  ///< mm
        Json extra = Json::object();

        friend bool operator==(const DiffPairDimension&, const DiffPairDimension&) = default;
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
        std::optional<bool> useHeightForLengthCalcs;
        Json extra = Json::object();

        friend bool operator==(const DesignRules&, const DesignRules&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        std::optional<bool> tdOnpthpad;
        std::optional<bool> tdOnsmdpad;
        std::optional<bool> tdOntrackend;
        std::optional<bool> tdOnvia;
        std::optional<bool> tdOnroundshapesonly;
        std::optional<bool> tdAllowUseTwoTracks;
        std::optional<bool> tdOnPadInZone;
        std::optional<std::int64_t> tdCurveSegcount;
        std::optional<double> tdHeightRatio;
        std::optional<double> tdLengthRatio;
        std::optional<double> tdMaxheight;
        std::optional<double> tdMaxlen;
        std::optional<double> tdWidthToSizeFilterRatio;
        std::optional<std::string> tdTargetName;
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
        std::optional<TuningPatternDefaults> diffPairDefaults;
        std::optional<TuningPatternDefaults> diffPairSkewDefaults;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// The legacy members of DesignSettings (DesignSettings::_legacy).
    struct DesignSettingsLegacy {
        std::optional<Json> drcExclusions;  ///< `drc_exclusions`: legacy data; retained verbatim.

        friend bool operator==(const DesignSettingsLegacy&, const DesignSettingsLegacy&) = default;
    };

    /// `board.designSettings`
    struct DesignSettings {
        std::optional<Metadata> metadata;
        std::vector<double> trackWidths;  ///< mm
        std::vector<ViaDimension> viaDimensions;
        std::vector<DiffPairDimension> diffPairDimensions;
        std::optional<std::map<std::string, Severity>> ruleSeverities;
        std::optional<DesignRules> rules;
        std::optional<BoardDefaults> defaults;
        std::optional<std::vector<TeardropOptions>> teardropOptions;
        std::optional<std::vector<TeardropOptions>> teardropParameters;
        std::optional<TuningPatternSettings> tuningPatternSettings;
        /// Kept only for older files; the leading underscore marks it as legacy.
        DesignSettingsLegacy _legacy;
        Json extra = Json::object();

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

}  // namespace kicad::project
