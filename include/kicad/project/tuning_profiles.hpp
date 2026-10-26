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
        std::optional<std::string> signal_layer;
        std::optional<std::string> top_reference_layer;
        std::optional<std::string> bottom_reference_layer;
        std::optional<std::int64_t> width;          ///< Internal PCB units
        std::optional<std::int64_t> diff_pair_gap;  ///< Internal PCB units
        std::optional<std::int64_t> delay;          ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningLayerEntry&, const TuningLayerEntry&) = default;
    };

    /// `via_overrides[]` of an impedance profile.
    struct TuningViaOverride {
        std::optional<std::string> signal_layer_from;
        std::optional<std::string> signal_layer_to;
        std::optional<std::string> via_layer_from;
        std::optional<std::string> via_layer_to;
        std::optional<std::int64_t> delay;  ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningViaOverride&, const TuningViaOverride&) = default;
    };

    /// `tuning_profiles.tuning_profiles_impedance_geometric[]`
    struct ImpedanceProfile {
        std::optional<std::string> profile_name;
        std::optional<TuningProfileType> type;
        std::optional<double> target_impedance;
        std::optional<double> frequency;  ///< Hz
        std::optional<bool> model_solder_mask;
        std::optional<bool> enable_time_domain_tuning;
        std::optional<std::int64_t> via_prop_delay;               ///< Picoseconds
        std::optional<std::int64_t> net_chain_bridge_prop_delay;  ///< Picoseconds
        std::optional<std::vector<TuningLayerEntry>> layer_entries;
        std::optional<std::vector<TuningViaOverride>> via_overrides;
        Json extra = Json::object();

        friend bool operator==(const ImpedanceProfile&, const ImpedanceProfile&) = default;
    };

    struct TuningProfiles {
        std::optional<Meta> meta;
        std::optional<std::vector<ImpedanceProfile>> tuning_profiles_impedance_geometric;
        Json extra = Json::object();

        friend bool operator==(const TuningProfiles&, const TuningProfiles&) = default;
    };

}  // namespace kicad::project
