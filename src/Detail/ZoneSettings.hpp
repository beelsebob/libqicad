/// @file
/// Internal: a zone's settings, and how a pad meets a zone of its net, which filling zones
/// and checking design rules share.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Angle.hpp"

namespace qicad::detail {

    /// How a pad meets a zone of its net.
    enum class Connection {
        None,     ///< Not at all.
        Thermal,  ///< By spokes.
        Solid,    ///< Solidly.
    };

    /// A `zone_connect` code: 0 none, 1 thermal reliefs, 2 solid, 3
    /// thermal reliefs for through-hole pads only; others (-1, inherited)
    /// none.
    [[nodiscard]] std::optional<Connection> connectionOf(std::optional<std::int64_t> code, const board::PadItem& pad);

    /// The zone's settings, each its own, else the project's zone
    /// default, else the library's.
    struct ZoneSettings {
        /// The zone's own connection to its net's pads, as a
        /// `zone_connect` code.
        std::int64_t connection = 1;
        /// Its `connect_pads` clearance.
        double clearance = 0.5;
        double thermalGap = 0.5;
        double spokeWidth = 0.5;
        /// How many spokes a thermal relief has, unless its pad's template places them.
        std::int64_t spokeCount = 4;
        double minThickness = 0.25;
        board::IslandRemoval islands = board::IslandRemoval::Always;
        double islandAreaMin = 10.0;
        std::optional<board::ZoneSmoothing> smoothing;
        double radius = 0.0;
        board::ZoneFillMode mode = board::ZoneFillMode::Polygon;
        /// A hatched fill's grid (see hatched()).
        double hatchThickness = 1.0;
        double hatchGap = 1.5;
        /// The gaps that follow it in turn, before it comes again.
        std::vector<double> furtherHatchGaps;
        geo::Angled hatchOrientation;
        std::int64_t hatchSmoothingLevel = 0;
        double hatchSmoothingValue = 0.1;
        double hatchMinHoleArea = 0.15;
        /// A thieving fill's pattern (see thieved()).
        std::optional<board::ZoneThieving> thieving;
    };

    [[nodiscard]] ZoneSettings settingsOf(const board::ZoneItem& zone, const Environment& environment);

    /// The padstack layer of `pad` for `layer`, of the copper layers `stack`, if it has one.
    [[nodiscard]] const board::PadstackLayer* padstackLayer(const board::PadItem& pad, const std::vector<std::string>& stack, const std::string& layer);

    /// How the pad `pad` of `footprint`, at `at`, meets `zone`, at `self` with `settings`, on
    /// `layer`: its padstack layer's connection, else its own, else a `zone_connection`
    /// rule's, else its footprint's, else the zone's.  A teardrop area connects solidly.
    [[nodiscard]] Connection padConnection(const ClearanceResolver& clearances, const std::vector<std::string>& stack, const board::PadItem& pad,
                                           const board::FootprintInstanceItem& footprint, const board::ZoneItem& zone, const ZoneSettings& settings,
                                           const board::ItemReference& self, const board::ItemReference& at, const std::string& layer);

    /// The thermal gap of the pad `pad`, at `at`, to the zone at `self` with `settings`, on
    /// `layer`: its padstack layer's, else its own, else a `thermal_relief_gap` rule's, else
    /// the zone's.
    [[nodiscard]] double padThermalGap(const ClearanceResolver& clearances, const std::vector<std::string>& stack, const board::PadItem& pad,
                                       const ZoneSettings& settings, const board::ItemReference& self, const board::ItemReference& at, const std::string& layer);

    /// How many thermal-template vectors (`gr_vector`) a custom pad's effective primitives on
    /// `layer` have: its padstack layer's, else its own.  None for a pad of another shape, whose
    /// thermal relief has the zone's number of spokes.
    [[nodiscard]] std::size_t thermalVectors(const board::PadItem& pad, const std::vector<std::string>& stack, const std::string& layer);

}  // namespace qicad::detail
