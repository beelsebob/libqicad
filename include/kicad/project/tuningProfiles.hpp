// Tuning profiles of the project file (`tuning_profiles`).  The conventions of
// project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::project {

    /// Impedance profile type.  As with PinConflict, other values are retained.
    enum class TuningProfileType : std::int64_t {
        SingleEnded = 0,
        Differential = 1,
    };

    /// `layer_entries[]` of an impedance profile.
    struct TuningLayerEntry {
        std::optional<std::string> signalLayer;
        std::optional<std::string> topReferenceLayer;
        std::optional<std::string> bottomReferenceLayer;
        std::optional<std::int64_t> width;        ///< Internal PCB units
        std::optional<std::int64_t> diffPairGap;  ///< Internal PCB units
        std::optional<std::int64_t> delay;        ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningLayerEntry&, const TuningLayerEntry&) = default;
    };

    /// `via_overrides[]` of an impedance profile.
    struct TuningViaOverride {
        std::optional<std::string> signalLayerFrom;
        std::optional<std::string> signalLayerTo;
        std::optional<std::string> viaLayerFrom;
        std::optional<std::string> viaLayerTo;
        std::optional<std::int64_t> delay;  ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningViaOverride&, const TuningViaOverride&) = default;
    };

    /// `tuning_profiles.tuning_profiles_impedance_geometric[]`
    struct ImpedanceProfile {
        std::optional<std::string> profileName;
        std::optional<TuningProfileType> type;
        std::optional<double> targetImpedance;
        std::optional<double> frequency;  ///< Hz
        std::optional<bool> modelSolderMask;
        std::optional<bool> enableTimeDomainTuning;
        std::optional<std::int64_t> viaPropDelay;             ///< Picoseconds
        std::optional<std::int64_t> netChainBridgePropDelay;  ///< Picoseconds
        std::optional<std::vector<TuningLayerEntry>> layerEntries;
        std::optional<std::vector<TuningViaOverride>> viaOverrides;
        Json extra = Json::object();

        friend bool operator==(const ImpedanceProfile&, const ImpedanceProfile&) = default;
    };

    struct TuningProfiles {
        std::optional<Meta> meta;
        std::optional<std::vector<ImpedanceProfile>> tuningProfilesImpedanceGeometric;
        Json extra = Json::object();

        friend bool operator==(const TuningProfiles&, const TuningProfiles&) = default;
    };

}  // namespace kicad::project
