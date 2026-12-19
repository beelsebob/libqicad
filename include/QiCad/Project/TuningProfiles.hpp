/// @file
/// Tuning profiles of the project file (`tuning_profiles`).  The conventions of
/// Project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// Impedance profile type.  As with PinConflict, other values are retained.
    enum class TuningProfileType : std::int64_t {
        SingleEnded = 0,   ///< For single tracks.
        Differential = 1,  ///< For differential pairs.
    };

    /// `layer_entries[]` of an impedance profile.
    struct TuningLayerEntry {
        std::optional<std::string> signalLayer;           ///< `signal_layer`: the layer the track is on.
        std::optional<std::string> topReferenceLayer;     ///< `top_reference_layer`: the reference layer above it.
        std::optional<std::string> bottomReferenceLayer;  ///< `bottom_reference_layer`: the reference layer below it.
        std::optional<std::int64_t> width;                ///< Internal PCB units
        std::optional<std::int64_t> differentialPairGap;  ///< Internal PCB units
        std::optional<std::int64_t> delay;                ///< Picoseconds
        Json extra = Json::object();                      ///< Members this library does not type, kept as read.

        friend bool operator==(const TuningLayerEntry&, const TuningLayerEntry&) = default;
    };

    /// `via_overrides[]` of an impedance profile.
    struct TuningViaOverride {
        std::optional<std::string> signalLayerFrom;  ///< `signal_layer_from`: the layer a signal enters the via from.
        std::optional<std::string> signalLayerTo;    ///< `signal_layer_to`: the layer a signal leaves the via to.
        std::optional<std::string> viaLayerFrom;     ///< `via_layer_from`: the layer the via starts at.
        std::optional<std::string> viaLayerTo;       ///< `via_layer_to`: the layer the via ends at.
        std::optional<std::int64_t> delay;           ///< Picoseconds
        Json extra = Json::object();                 ///< Members this library does not type, kept as read.

        friend bool operator==(const TuningViaOverride&, const TuningViaOverride&) = default;
    };

    /// `tuning_profiles.tuning_profiles_impedance_geometric[]`
    struct ImpedanceProfile {
        std::optional<std::string> profileName;                      ///< `profile_name`: the name net classes use for it.
        std::optional<TuningProfileType> type;                       ///< `type`: whether it is for single tracks or differential pairs.
        std::optional<double> targetImpedance;                       ///< `target_impedance`: the impedance wanted, in ohms.
        std::optional<double> frequency;                             ///< Hz
        std::optional<bool> modelSolderMask;                         ///< `model_solder_mask`: whether the solder mask is taken into account.
        std::optional<bool> enableTimeDomainTuning;                  ///< `enable_time_domain_tuning`: whether lengths are tuned as delays.
        std::optional<std::int64_t> viaPropagationDelay;             ///< Picoseconds
        std::optional<std::int64_t> netChainBridgePropagationDelay;  ///< Picoseconds
        std::vector<TuningLayerEntry> layerEntries;                  ///< `layer_entries`: the track that gives the impedance, and its delay, on each layer.
        std::vector<TuningViaOverride> viaOverrides;                 ///< `via_overrides`: the delay of vias that differ from `via_prop_delay`.
        Json extra = Json::object();                                 ///< Members this library does not type, kept as read.

        friend bool operator==(const ImpedanceProfile&, const ImpedanceProfile&) = default;
    };

    /// `tuning_profiles`: the tracks that give a wanted impedance or delay.
    struct TuningProfiles {
        std::optional<Metadata> metadata;                                ///< `meta`: the version of the schema it is in.
        std::vector<ImpedanceProfile> tuningProfilesImpedanceGeometric;  ///< `tuning_profiles_impedance_geometric`: the profiles.
        Json extra = Json::object();                                     ///< Members this library does not type, kept as read.

        friend bool operator==(const TuningProfiles&, const TuningProfiles&) = default;
    };

}  // namespace qicad::project
